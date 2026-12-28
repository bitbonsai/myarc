//! The JSON-lines protocol spoken with the browser over stdio.
//!
//! Lines and payloads are capped at [`MAX_BYTES`]. Error text never quotes the
//! input, because a rejected line may hold a pairing ticket.

use std::io::{self, BufRead, Write};

use serde::{Deserialize, Serialize};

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

/// The two payloads the browser mirrors.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Payload {
    Workspace,
    Settings,
}

impl Payload {
    pub const ALL: [Self; 2] = [Self::Workspace, Self::Settings];

    /// The key inside the synced document.
    pub fn key(self) -> &'static str {
        match self {
            Self::Workspace => "workspace",
            Self::Settings => "settings",
        }
    }

    pub fn event(self, author: String, timestamp_us: u64, json: &str) -> Event<'_> {
        match self {
            Self::Workspace => Event::RemoteWorkspace {
                author,
                timestamp_us,
                json,
            },
            Self::Settings => Event::RemoteSettings {
                author,
                timestamp_us,
                json,
            },
        }
    }
}

// No `Debug`: a join command holds a ticket.
pub enum Command {
    Start,
    ExportTicket,
    JoinTicket(String),
    Push(Payload, String),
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
    let command = match (raw.cmd.as_str(), raw.ticket, raw.json) {
        ("start", ..) => Ok(Command::Start),
        ("export_ticket", ..) => Ok(Command::ExportTicket),
        ("join_ticket", Some(ticket), _) => Ok(Command::JoinTicket(ticket)),
        ("join_ticket", None, _) => Err("missing ticket"),
        ("push_workspace", _, Some(json)) => Ok(Command::Push(Payload::Workspace, json)),
        ("push_settings", _, Some(json)) => Ok(Command::Push(Payload::Settings, json)),
        ("push_workspace" | "push_settings", _, None) => Err("missing json"),
        ("sync_now", ..) => Ok(Command::SyncNow),
        ("leave", ..) => Ok(Command::Leave),
        ("shutdown", ..) => Ok(Command::Shutdown),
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
/// have to refuse.
pub fn check_payload(payload: Payload, json: &str) -> Result<(), &'static str> {
    const TOO_LARGE: &str = "payload exceeds the 8 MiB limit";
    if json.len() > MAX_BYTES {
        return Err(TOO_LARGE);
    }
    if !is_json(json.as_bytes()) {
        return Err("payload is not valid JSON");
    }
    // An author id is 64 hex digits.
    let event = payload.event("0".repeat(64), u64::MAX, json);
    match encode(&event) {
        Ok(_) => Ok(()),
        Err(_) => Err(TOO_LARGE),
    }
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
}

#[derive(Debug, Clone, PartialEq, Eq, Serialize)]
pub struct Status {
    pub state: SyncState,
    pub node_id: String,
    pub devices: Vec<Device>,
    pub last_sync_ms: u64,
    pub error: String,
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
        error: Option<String>,
    },
    Status(&'a Status),
    RemoteWorkspace {
        author: String,
        timestamp_us: u64,
        json: &'a str,
    },
    RemoteSettings {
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
        assert!(check_payload(Payload::Settings, "{}").is_ok());
        assert!(check_payload(Payload::Settings, "").is_err());
        assert!(check_payload(Payload::Settings, "{} {}").is_err());
        let string = |len: usize| format!("\"{}\"", "a".repeat(len - 2));
        assert!(check_payload(Payload::Workspace, &string(MAX_BYTES + 1)).is_err());
        // Fits on its own, but not inside the event line.
        assert!(check_payload(Payload::Workspace, &string(MAX_BYTES)).is_err());
        assert!(check_payload(Payload::Workspace, &string(MAX_BYTES - 256)).is_ok());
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
                error: None,
            }),
            r#"{"type":"reply","id":"1","ok":true,"node_id":"ab","has_doc":true}"#
        );
        assert_eq!(
            text(&Event::Status(&Status {
                state: SyncState::Synced,
                node_id: "ab".into(),
                devices: vec![],
                last_sync_ms: 3,
                error: String::new(),
            })),
            r#"{"type":"status","state":"synced","node_id":"ab","devices":[],"last_sync_ms":3,"error":""}"#
        );
        assert_eq!(
            text(&Payload::Workspace.event("cd".into(), 5, "{}")),
            r#"{"type":"remote_workspace","author":"cd","timestamp_us":5,"json":"{}"}"#
        );
    }
}
