//! Messages that two pairing devices exchange over `myarc/pair/1`.
//!
//! Each one is a 4-byte big-endian length and a JSON body of at most 64 KiB.

use anyhow::{Result, anyhow, ensure};
use iroh::EndpointId;
use iroh::endpoint::{Connection, RecvStream, SendStream};
use serde::{Deserialize, Serialize};
use tokio::time::timeout;

use crate::helper::clean_name;
use crate::now_ms;

pub const ALPN: &[u8] = b"myarc/pair/1";
const MAX_FRAME_BYTES: usize = 64 * 1024;
/// How long the last message may take to arrive before the connection closes.
const FLUSH_TIMEOUT: std::time::Duration = std::time::Duration::from_secs(2);

/// Largest epoch accepted: the largest whole number JSON readers agree on.
pub const MAX_EPOCH: u64 = (1 << 53) - 1;

/// Whose content wins when two devices sync for the first time, as seen by the
/// device that holds the value.
#[derive(Debug, Default, Clone, Copy, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "snake_case")]
pub enum Mode {
    #[default]
    Merge,
    /// This device is the main one.
    PreferSelf,
    /// The other device is the main one.
    PreferPeer,
}

impl Mode {
    /// The same choice as the other device sees it.
    pub fn flipped(self) -> Self {
        match self {
            Self::Merge => Self::Merge,
            Self::PreferSelf => Self::PreferPeer,
            Self::PreferPeer => Self::PreferSelf,
        }
    }

    /// The epoch both devices use for this choice, which names the replacement.
    pub fn new_epoch(self) -> u64 {
        match self {
            Self::Merge => 0,
            _ => now_ms(),
        }
    }
}

/// What two devices agreed on, as this one sees it.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct Paired {
    /// The other device's id, unless it runs an older version that keeps it.
    pub peer: Option<EndpointId>,
    /// The other device's name, empty if it gave none.
    pub name: String,
    pub mode: Mode,
    /// 0 for a merge.
    pub replace_epoch: u64,
}

/// Checks the epoch the other device chose.
pub fn check_epoch(mode: Mode, epoch: u64) -> Result<()> {
    let valid = (mode == Mode::Merge) == (epoch == 0) && epoch <= MAX_EPOCH;
    ensure!(valid, unexpected());
    Ok(())
}

/// An older version ignores the choice of a main device, and would then merge
/// while this one replaces.
pub fn too_old() -> anyhow::Error {
    anyhow!("update myArc on the other device to choose a main device")
}

/// How a device introduces itself.
#[derive(Clone, Serialize, Deserialize)]
pub struct Hello {
    pub name: String,
    pub os: String,
}

impl Hello {
    /// Cleans up what another device claims about itself.
    pub fn checked(self) -> Option<Self> {
        let name = clean_name(&self.name);
        let known_os = matches!(self.os.as_str(), "macos" | "linux");
        (known_os && !name.is_empty()).then_some(Self { name, os: self.os })
    }
}

// No `Debug`: some of these hold a ticket.
#[derive(Serialize, Deserialize)]
#[serde(tag = "type", rename_all = "snake_case")]
pub enum Frame {
    /// Numeric comparison, in the order the messages are sent.
    Hello {
        #[serde(flatten)]
        hello: Hello,
        /// The initiator's choice, repeated by the other device to show that it
        /// understood. Each side states it as it sees it.
        #[serde(default, skip_serializing_if = "Option::is_none")]
        mode: Option<Mode>,
    },
    Busy,
    Commit {
        hash: [u8; 32],
    },
    Nonce {
        nonce: [u8; 32],
    },
    Verdict {
        accept: bool,
    },
    Ticket {
        ticket: String,
        #[serde(default)]
        replace_epoch: u64,
    },
    /// The receiver of a ticket opened the document, or failed to.
    Joined {
        ok: bool,
    },
    /// The same after pairing by code, with what the receiver kept to itself
    /// until the host had proven that it knows the code.
    JoinedByCode {
        hello: Hello,
        mode: Mode,
        /// The receiver's lasting id, since codes use a temporary endpoint.
        #[serde(default, skip_serializing_if = "Option::is_none")]
        node_id: Option<EndpointId>,
    },
    /// Pairing by code.
    Pake {
        message: Vec<u8>,
    },
    Confirm {
        mac: [u8; 32],
    },
    Refused,
    Welcome {
        mac: [u8; 32],
        ticket: String,
        /// Missing from older versions, which don't know modes either.
        #[serde(default, skip_serializing_if = "Option::is_none")]
        hello: Option<Hello>,
        /// Counts only if the receiver chooses a main device.
        #[serde(default)]
        replace_epoch: u64,
    },
}

pub async fn write_frame(send: &mut SendStream, frame: &Frame) -> Result<()> {
    let body = serde_json::to_vec(frame)?;
    ensure!(body.len() <= MAX_FRAME_BYTES, "pairing message is too long");
    let mut bytes = (body.len() as u32).to_be_bytes().to_vec();
    bytes.extend(body);
    send.write_all(&bytes).await.map_err(|_| lost())
}

pub async fn read_frame(recv: &mut RecvStream) -> Result<Frame> {
    let mut len = [0; 4];
    recv.read_exact(&mut len).await.map_err(|_| lost())?;
    let len = u32::from_be_bytes(len) as usize;
    ensure!(len <= MAX_FRAME_BYTES, "pairing message is too long");
    let mut body = vec![0; len];
    recv.read_exact(&mut body).await.map_err(|_| lost())?;
    // serde_json errors can quote the input, so they are dropped.
    serde_json::from_slice(&body).map_err(|_| unexpected())
}

fn lost() -> anyhow::Error {
    anyhow!("the other device disconnected")
}

pub fn unexpected() -> anyhow::Error {
    anyhow!("the other device sent an unexpected message")
}

/// Closes a connection after the messages already written have arrived.
pub async fn close(connection: &Connection, mut send: SendStream) {
    if send.finish().is_ok() {
        timeout(FLUSH_TIMEOUT, send.stopped()).await.ok();
    }
    connection.close(0u32.into(), b"");
}
