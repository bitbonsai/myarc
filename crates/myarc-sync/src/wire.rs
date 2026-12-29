//! Messages that two pairing devices exchange over `myarc/pair/1`.
//!
//! Each one is a 4-byte big-endian length and a JSON body of at most 64 KiB.

use anyhow::{Result, anyhow, ensure};
use iroh::endpoint::{Connection, RecvStream, SendStream};
use serde::{Deserialize, Serialize};
use tokio::time::timeout;

use crate::helper::clean_name;

pub const ALPN: &[u8] = b"myarc/pair/1";
const MAX_FRAME_BYTES: usize = 64 * 1024;
/// How long the last message may take to arrive before the connection closes.
const FLUSH_TIMEOUT: std::time::Duration = std::time::Duration::from_secs(2);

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
    Hello(Hello),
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
    },
    /// The receiver of a ticket opened the document, or failed to.
    Joined {
        ok: bool,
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
