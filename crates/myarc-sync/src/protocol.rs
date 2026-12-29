//! The JSON-lines protocol spoken with the browser over stdio.
//!
//! Lines and payloads are capped at [`MAX_BYTES`]. Error text never quotes the
//! input, because a rejected line may hold a pairing ticket.

use std::io::{self, BufRead, Write};

use serde::{Deserialize, Serialize};
use serde_json::Number;

use crate::helper::clean_name;
use crate::profile::{Kind, Push, Slot, encode_envelope};
use crate::wire::{MAX_EPOCH, Mode};

/// Longest protocol line (without its newline) and largest synced payload.
pub const MAX_BYTES: usize = 8 * 1024 * 1024;
/// Longest command id echoed back in a reply.
const MAX_ID_BYTES: usize = 128;

/// One line read from the browser.
#[derive(Debug, PartialEq, Eq)]
pub enum Line {
    Text(Vec<u8>),
    TooLong,
    Eof,
}

/// Reads one line and never buffers more than `max` bytes of it. The rest of an
/// overlong line is discarded, so the next read starts at the following line.
pub fn read_line(reader: &mut impl BufRead, max: usize) -> io::Result<Line> {
    let mut line = Vec::new();
    let mut too_long = false;
    loop {
        let chunk = match reader.fill_buf() {
            Ok(chunk) => chunk,
            Err(err) if err.kind() == io::ErrorKind::Interrupted => continue,
            Err(err) => return Err(err),
        };
        if chunk.is_empty() {
            return Ok(match (too_long, line.is_empty()) {
                (true, _) => Line::TooLong,
                (false, true) => Line::Eof,
                (false, false) => Line::Text(line),
            });
        }
        let newline = chunk.iter().position(|&byte| byte == b'\n');
        let part = &chunk[..newline.unwrap_or(chunk.len())];
        if line.len() + part.len() > max {
            too_long = true;
            line = Vec::new();
        } else if !too_long {
            line.extend_from_slice(part);
        }
        let used = newline.map_or(chunk.len(), |at| at + 1);
        reader.consume(used);
        if newline.is_some() {
            return Ok(if too_long {
                Line::TooLong
            } else {
                Line::Text(line)
            });
        }
    }
}

// No `Debug`: join commands hold a ticket or a code.
pub enum Command {
    Start,
    ExportTicket,
    JoinTicket(String),
    /// Pairs with the nearby device that has this id.
    PairPeer {
        node_id: String,
        mode: Mode,
    },
    PairRespond {
        session_id: String,
        accept: bool,
    },
    StartCodePair,
    CancelCodePair,
    /// Joins with a short code, or with a ticket typed into the same field.
    JoinCode {
        code: String,
        mode: Mode,
    },
    Push(Push),
    SyncNow,
    Leave,
    Shutdown,
}

#[derive(Deserialize)]
struct RawCommand {
    id: String,
    cmd: String,
    ticket: Option<String>,
    json: Option<String>,
    node_id: Option<String>,
    session_id: Option<String>,
    accept: Option<bool>,
    code: Option<String>,
    mode: Option<String>,
    profile_key: Option<String>,
    profile_name: Option<String>,
    replace_epoch: Option<Number>,
}

/// The profile a push without a `profile_key` belongs to.
const DEFAULT_PROFILE: &str = "default";

fn parse_mode(mode: Option<&str>) -> Result<Mode, &'static str> {
    match mode {
        None | Some("merge") => Ok(Mode::Merge),
        Some("prefer_self") => Ok(Mode::PreferSelf),
        Some("prefer_peer") => Ok(Mode::PreferPeer),
        Some(_) => Err("mode must be merge, prefer_self or prefer_peer"),
    }
}

/// Reads an epoch. Chromium writes times past 32 bits as `1735412000000.0`.
fn parse_epoch(epoch: Option<&Number>) -> Result<u64, &'static str> {
    let Some(epoch) = epoch else { return Ok(0) };
    let whole = |value: f64| {
        (value.fract() == 0.0 && (0.0..=MAX_EPOCH as f64).contains(&value)).then_some(value as u64)
    };
    epoch
        .as_u64()
        .or_else(|| epoch.as_f64().and_then(whole))
        .filter(|epoch| *epoch <= MAX_EPOCH)
        .ok_or("replace_epoch is not valid")
}

fn parse_push(kind: Kind, raw: RawPush) -> Result<Push, &'static str> {
    let key = raw.profile_key.as_deref().unwrap_or(DEFAULT_PROFILE);
    let slot = Slot::new(kind, key).ok_or("profile_key is not valid")?;
    let profile_name = if slot.is_global() {
        String::new()
    } else {
        clean_name(raw.profile_name.as_deref().unwrap_or_default())
    };
    Ok(Push {
        slot,
        profile_name,
        replace_epoch: parse_epoch(raw.replace_epoch.as_ref())?,
        json: raw.json.ok_or("missing json")?,
    })
}

/// The fields of a push command.
struct RawPush {
    json: Option<String>,
    profile_key: Option<String>,
    profile_name: Option<String>,
    replace_epoch: Option<Number>,
}

/// A rejected line. `id` is set when a reply can name the command.
#[derive(Debug, PartialEq, Eq)]
pub struct Rejected {
    pub id: Option<String>,
    pub message: &'static str,
}

pub fn parse_command(line: &[u8]) -> Result<(String, Command), Rejected> {
    // serde_json errors can quote the offending value, so they are dropped.
    let raw: RawCommand = serde_json::from_slice(line).map_err(|_| Rejected {
        id: None,
        message: "invalid command: expected a JSON object with string \"id\" and \"cmd\"",
    })?;
    if raw.id.len() > MAX_ID_BYTES {
        return Err(Rejected {
            id: None,
            message: "invalid command: id is too long",
        });
    }
    let mode = parse_mode(raw.mode.as_deref());
    let pushed = RawPush {
        json: raw.json,
        profile_key: raw.profile_key,
        profile_name: raw.profile_name,
        replace_epoch: raw.replace_epoch,
    };
    let command = match raw.cmd.as_str() {
        "start" => Ok(Command::Start),
        "export_ticket" => Ok(Command::ExportTicket),
        "join_ticket" => raw.ticket.map(Command::JoinTicket).ok_or("missing ticket"),
        "pair_peer" => match raw.node_id {
            Some(node_id) => mode.map(|mode| Command::PairPeer { node_id, mode }),
            None => Err("missing node_id"),
        },
        "pair_respond" => match (raw.session_id, raw.accept) {
            (Some(session_id), Some(accept)) => Ok(Command::PairRespond { session_id, accept }),
            _ => Err("missing session_id or accept"),
        },
        "start_code_pair" => Ok(Command::StartCodePair),
        "cancel_code_pair" => Ok(Command::CancelCodePair),
        "join_code" => match raw.code {
            Some(code) => mode.map(|mode| Command::JoinCode { code, mode }),
            None => Err("missing code"),
        },
        "push_workspace" => parse_push(Kind::Workspace, pushed).map(Command::Push),
        "push_settings" => parse_push(Kind::Settings, pushed).map(Command::Push),
        "sync_now" => Ok(Command::SyncNow),
        "leave" => Ok(Command::Leave),
        "shutdown" => Ok(Command::Shutdown),
        _ => Err("unknown command"),
    };
    match command {
        Ok(command) => Ok((raw.id, command)),
        Err(message) => Err(Rejected {
            id: Some(raw.id),
            message,
        }),
    }
}

/// Whether `bytes` holds exactly one JSON value.
pub fn is_json(bytes: &[u8]) -> bool {
    serde_json::from_slice::<serde::de::IgnoredAny>(bytes).is_ok()
}

/// Checks a payload before it is stored. The size check covers the event line
/// other devices will emit for it, so nothing is accepted here that they would
/// have to refuse. Returns what to store.
pub fn check_payload(push: &Push) -> Result<Vec<u8>, &'static str> {
    const TOO_LARGE: &str = "payload exceeds the 8 MiB limit";
    if push.json.len() > MAX_BYTES {
        return Err(TOO_LARGE);
    }
    if !is_json(push.json.as_bytes()) {
        return Err("payload is not valid JSON");
    }
    // An author id is 64 hex digits.
    encode(&push.event("0".repeat(64), u64::MAX)).map_err(|_| TOO_LARGE)?;
    let envelope = encode_envelope(push).map_err(|_| "cannot encode the payload")?;
    if envelope.len() > MAX_BYTES {
        return Err(TOO_LARGE);
    }
    Ok(envelope)
}

#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize)]
#[serde(rename_all = "lowercase")]
pub enum SyncState {
    Idle,
    Syncing,
    Synced,
    Offline,
    Error,
}

#[derive(Debug, Clone, PartialEq, Eq, Serialize)]
pub struct Device {
    pub node_id: String,
    pub name: String,
    pub os: String,
    pub updated_ms: u64,
    pub is_self: bool,
    /// Whether the paired devices agreed that this is the main one. False for
    /// all of them if they only ever merged.
    pub is_main: bool,
}

/// A device on the local network that isn't in the document.
#[derive(Debug, Clone, PartialEq, Eq, Serialize)]
pub struct Nearby {
    pub node_id: String,
    pub name: String,
    pub os: String,
}

#[derive(Debug, Clone, PartialEq, Eq, Serialize)]
pub struct Status {
    pub state: SyncState,
    pub node_id: String,
    pub devices: Vec<Device>,
    pub nearby: Vec<Nearby>,
    pub last_sync_ms: u64,
    pub error: String,
}

#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize)]
#[serde(rename_all = "lowercase")]
pub enum Direction {
    Outgoing,
    Incoming,
}

/// What the browser does right after pairing.
#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize)]
#[serde(rename_all = "snake_case")]
pub enum InitialSync {
    Merge,
    /// This device is the main one and pushes everything it has.
    SendAuthoritative,
    /// What the other device pushes replaces what this one has.
    ReceiveAuthoritative,
}

impl From<Mode> for InitialSync {
    fn from(mode: Mode) -> Self {
        match mode {
            Mode::Merge => Self::Merge,
            Mode::PreferSelf => Self::SendAuthoritative,
            Mode::PreferPeer => Self::ReceiveAuthoritative,
        }
    }
}

#[derive(Serialize)]
#[serde(tag = "type", rename_all = "snake_case")]
pub enum Event<'a> {
    Reply {
        id: &'a str,
        ok: bool,
        #[serde(skip_serializing_if = "Option::is_none")]
        node_id: Option<String>,
        #[serde(skip_serializing_if = "Option::is_none")]
        has_doc: Option<bool>,
        #[serde(skip_serializing_if = "Option::is_none")]
        ticket: Option<String>,
        #[serde(skip_serializing_if = "Option::is_none")]
        session_id: Option<String>,
        #[serde(skip_serializing_if = "Option::is_none")]
        code: Option<String>,
        #[serde(skip_serializing_if = "Option::is_none")]
        expires_in_secs: Option<u64>,
        #[serde(skip_serializing_if = "Option::is_none")]
        peer_name: Option<String>,
        #[serde(skip_serializing_if = "Option::is_none")]
        initial_sync: Option<InitialSync>,
        #[serde(skip_serializing_if = "Option::is_none")]
        replace_epoch: Option<u64>,
        #[serde(skip_serializing_if = "Option::is_none")]
        error: Option<String>,
    },
    Status(&'a Status),
    PairRequest {
        session_id: &'a str,
        peer_node_id: String,
        peer_name: &'a str,
        peer_os: &'a str,
        code: &'a str,
        direction: Direction,
        /// As this device's user sees it: `prefer_self` makes this device the
        /// main one, whoever asked.
        mode: Mode,
        expires_ms: u64,
    },
    PairResult {
        session_id: &'a str,
        ok: bool,
        #[serde(skip_serializing_if = "Option::is_none")]
        peer_name: Option<&'a str>,
        #[serde(skip_serializing_if = "Option::is_none")]
        initial_sync: Option<InitialSync>,
        #[serde(skip_serializing_if = "Option::is_none")]
        replace_epoch: Option<u64>,
        #[serde(skip_serializing_if = "Option::is_none")]
        error: Option<&'a str>,
    },
    RemoteWorkspace {
        profile_key: &'a str,
        profile_name: &'a str,
        replace_epoch: u64,
        author: String,
        timestamp_us: u64,
        json: &'a str,
    },
    RemoteSettings {
        profile_key: &'a str,
        profile_name: &'a str,
        replace_epoch: u64,
        author: String,
        timestamp_us: u64,
        json: &'a str,
    },
    Error {
        message: &'a str,
    },
}

/// Encodes an event without its newline, refusing lines over [`MAX_BYTES`].
pub fn encode(event: &Event<'_>) -> io::Result<Vec<u8>> {
    let line = serde_json::to_vec(event)?;
    if line.len() > MAX_BYTES {
        return Err(io::Error::new(
            io::ErrorKind::InvalidData,
            "event exceeds the 8 MiB line limit",
        ));
    }
    Ok(line)
}

/// Writes events to the browser.
pub struct Output<W>(pub W);

impl<W: Write> Output<W> {
    pub fn emit(&mut self, event: &Event<'_>) -> io::Result<()> {
        let mut line = encode(event)?;
        line.push(b'\n');
        self.0.write_all(&line)?;
        self.0.flush()
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn lines_are_bounded_and_resynchronize() {
        let mut input: &[u8] = b"12345\n123456\n\nabc";
        assert_eq!(
            read_line(&mut input, 5).unwrap(),
            Line::Text(b"12345".into())
        );
        assert_eq!(read_line(&mut input, 5).unwrap(), Line::TooLong);
        assert_eq!(read_line(&mut input, 5).unwrap(), Line::Text(vec![]));
        assert_eq!(read_line(&mut input, 5).unwrap(), Line::Text(b"abc".into()));
        assert_eq!(read_line(&mut input, 5).unwrap(), Line::Eof);
        // A tiny buffer splits lines over many chunks.
        let mut input = io::BufReader::with_capacity(2, &b"1234567\nok\n"[..]);
        assert_eq!(read_line(&mut input, 5).unwrap(), Line::TooLong);
        assert_eq!(read_line(&mut input, 5).unwrap(), Line::Text(b"ok".into()));
        let mut input: &[u8] = b"1234567";
        assert_eq!(read_line(&mut input, 5).unwrap(), Line::TooLong);
        assert_eq!(read_line(&mut input, 5).unwrap(), Line::Eof);
    }

    #[test]
    fn rejections_never_quote_the_input() {
        for line in [
            &br#"{"id":"1","cmd":{"docsecret":1}}"#[..],
            br#"{"id":"1","cmd":"docsecret"}"#,
            br#"{"id":1,"cmd":"join_ticket","ticket":"docsecret"}"#,
            br#"docsecret"#,
            b"\xff\xfe",
        ] {
            let rejected = parse_command(line).err().unwrap();
            assert!(!rejected.message.contains("docsecret"));
        }
        let missing = parse_command(br#"{"id":"7","cmd":"join_ticket"}"#)
            .err()
            .unwrap();
        assert_eq!(missing.id.as_deref(), Some("7"));
        assert_eq!(missing.message, "missing ticket");
    }

    #[test]
    fn payloads_are_checked() {
        let check = |json: String| {
            check_payload(&Push {
                slot: Slot::new(Kind::Workspace, "default").unwrap(),
                profile_name: String::new(),
                replace_epoch: 0,
                json,
            })
        };
        assert!(check("{}".into()).is_ok());
        assert!(check(String::new()).is_err());
        assert!(check("{} {}".into()).is_err());
        let string = |len: usize| format!("\"{}\"", "a".repeat(len - 2));
        assert!(check(string(MAX_BYTES + 1)).is_err());
        // Fits on its own, but not inside the event line.
        assert!(check(string(MAX_BYTES)).is_err());
        assert!(check(string(MAX_BYTES - 256)).is_ok());
    }

    #[test]
    fn pushes_name_a_profile_and_an_epoch() {
        let push = |fields: &str| {
            let line = format!(r#"{{"id":"1","cmd":"push_settings","json":"{{}}"{fields}}}"#);
            match parse_command(line.as_bytes()) {
                Ok((_, Command::Push(push))) => Ok(push),
                Ok(_) => panic!("not a push"),
                Err(rejected) => Err(rejected.message),
            }
        };
        let plain = push("").unwrap();
        assert_eq!(plain.slot.key(), "profiles/default/settings");
        assert_eq!((plain.profile_name.as_str(), plain.replace_epoch), ("", 0));
        for key in ["", "__global__"] {
            let global = push(&format!(r#","profile_key":"{key}","profile_name":"x""#)).unwrap();
            assert_eq!(global.slot.key(), "global/settings");
            assert_eq!(global.profile_name, "");
        }
        for epoch in ["1735412000000", "1735412000000.0"] {
            let push = push(&format!(r#","replace_epoch":{epoch}"#)).unwrap();
            assert_eq!(push.replace_epoch, 1_735_412_000_000);
        }
        for epoch in ["-1", "0.5", "1e300", "18446744073709551615"] {
            let error = push(&format!(r#","replace_epoch":{epoch}"#)).err();
            assert_eq!(error, Some("replace_epoch is not valid"), "{epoch}");
        }
        let error = push(r#","profile_key":"../work""#).err();
        assert_eq!(error, Some("profile_key is not valid"));
        // Only settings can be global.
        let line = br#"{"id":"1","cmd":"push_workspace","json":"{}","profile_key":""}"#;
        assert!(parse_command(line).is_err());
    }

    #[test]
    fn modes_are_checked() {
        let mode = |fields: &str| {
            let line = format!(r#"{{"id":"1","cmd":"pair_peer","node_id":"a"{fields}}}"#);
            match parse_command(line.as_bytes()) {
                Ok((_, Command::PairPeer { mode, .. })) => Some(mode),
                _ => None,
            }
        };
        assert_eq!(mode(""), Some(Mode::Merge));
        assert_eq!(mode(r#","mode":"merge""#), Some(Mode::Merge));
        assert_eq!(mode(r#","mode":"prefer_self""#), Some(Mode::PreferSelf));
        assert_eq!(mode(r#","mode":"prefer_peer""#), Some(Mode::PreferPeer));
        assert_eq!(mode(r#","mode":"replace""#), None);
    }

    #[test]
    fn events_match_the_protocol() {
        let text = |event: &Event<'_>| String::from_utf8(encode(event).unwrap()).unwrap();
        assert_eq!(
            text(&Event::Reply {
                id: "1",
                ok: true,
                node_id: Some("ab".into()),
                has_doc: Some(true),
                ticket: None,
                session_id: None,
                code: None,
                expires_in_secs: None,
                peer_name: None,
                initial_sync: None,
                replace_epoch: None,
                error: None,
            }),
            r#"{"type":"reply","id":"1","ok":true,"node_id":"ab","has_doc":true}"#
        );
        assert_eq!(
            text(&Event::Status(&Status {
                state: SyncState::Synced,
                node_id: "ab".into(),
                devices: vec![Device {
                    node_id: "ab".into(),
                    name: "Studio".into(),
                    os: "macos".into(),
                    updated_ms: 2,
                    is_self: true,
                    is_main: true,
                }],
                nearby: vec![Nearby {
                    node_id: "cd".into(),
                    name: "x1".into(),
                    os: "linux".into(),
                }],
                last_sync_ms: 3,
                error: String::new(),
            })),
            r#"{"type":"status","state":"synced","node_id":"ab","devices":[{"node_id":"ab","name":"Studio","os":"macos","updated_ms":2,"is_self":true,"is_main":true}],"nearby":[{"node_id":"cd","name":"x1","os":"linux"}],"last_sync_ms":3,"error":""}"#
        );
        assert_eq!(
            text(&Event::PairRequest {
                session_id: "s",
                peer_node_id: "cd".into(),
                peer_name: "x1",
                peer_os: "linux",
                code: "482 917",
                direction: Direction::Incoming,
                mode: Mode::PreferPeer,
                expires_ms: 60_000,
            }),
            r#"{"type":"pair_request","session_id":"s","peer_node_id":"cd","peer_name":"x1","peer_os":"linux","code":"482 917","direction":"incoming","mode":"prefer_peer","expires_ms":60000}"#
        );
        assert_eq!(
            text(&Event::PairResult {
                session_id: "s",
                ok: false,
                peer_name: None,
                initial_sync: None,
                replace_epoch: None,
                error: Some("Cancelled"),
            }),
            r#"{"type":"pair_result","session_id":"s","ok":false,"error":"Cancelled"}"#
        );
        assert_eq!(
            text(&Event::PairResult {
                session_id: "s",
                ok: true,
                peer_name: Some("x1"),
                initial_sync: Some(Mode::PreferPeer.into()),
                replace_epoch: Some(7),
                error: None,
            }),
            r#"{"type":"pair_result","session_id":"s","ok":true,"peer_name":"x1","initial_sync":"receive_authoritative","replace_epoch":7}"#
        );
        assert_eq!(
            text(
                &Push {
                    slot: Slot::new(Kind::Workspace, "work").unwrap(),
                    profile_name: "Work".into(),
                    replace_epoch: 7,
                    json: "{}".into(),
                }
                .event("cd".into(), 5)
            ),
            r#"{"type":"remote_workspace","profile_key":"work","profile_name":"Work","replace_epoch":7,"author":"cd","timestamp_us":5,"json":"{}"}"#
        );
    }
}
