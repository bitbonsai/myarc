//! MCP server over stdio. Messages are newline-delimited JSON-RPC 2.0: one per
//! line on stdin, replies one per line on stdout, diagnostics on stderr. Tools
//! come from `registry()`. Calls go to the running myArc over one control
//! connection, opened on the first call and reopened when it was lost or idle,
//! or with `--local` to one `ControlService` that lives for the whole session.

use std::io::{self, BufRead, Read, Write};
use std::path::PathBuf;
use std::time::Instant;

use myarc_control::ipc::{self, Client};
use myarc_control::{ControlService, Outcome, Request, Response, registry};
use serde_json::{Map, Value, json};

use crate::VERSION;
use crate::output::{self, Target};

/// The tools whose answer is page text: untrusted, possibly large, and an
/// indirect prompt-injection vector. A caller may send it to a file instead.
const SPOOLED: [&str; 2] = ["page.text", "page.snapshot"];
/// The tools that accept `ephemeral: true` to close the tab after running.
const EPHEMERAL: [&str; 2] = ["tab.open", "page.batch"];
/// Longest `output_path` accepted, in bytes.
const MAX_PATH_BYTES: usize = 4096;

/// Longest message line accepted; longer lines get an error reply.
pub const MAX_LINE_BYTES: usize = 1024 * 1024;
/// Revision sent when the client asks for one this server does not list.
const LATEST_PROTOCOL_VERSION: &str = "2025-06-18";
const SUPPORTED_PROTOCOL_VERSIONS: &[&str] = &["2025-06-18", "2025-03-26", "2024-11-05"];
/// Longest piece of client input quoted in an error message.
const MAX_QUOTED_BYTES: usize = 64;

const PARSE_ERROR: i64 = -32700;
const INVALID_REQUEST: i64 = -32600;
const METHOD_NOT_FOUND: i64 = -32601;
const INVALID_PARAMS: i64 = -32602;
const INTERNAL_ERROR: i64 = -32603;

type RpcError = (i64, String);

/// Where tool calls run.
pub enum Backend {
    Local(Box<ControlService>),
    /// The running myArc, with the open connection and when it last answered.
    Remote(Option<(Client, Instant)>),
}

impl Backend {
    pub fn remote() -> Self {
        Self::Remote(None)
    }

    /// `Err` means the request was never sent, with the reason why.
    fn handle(&mut self, request: Request) -> Result<Response, String> {
        let connection = match self {
            Self::Local(service) => return Ok(service.handle(request)),
            Self::Remote(connection) => connection,
        };
        // The server closes connections idle for IDLE_TIMEOUT. Reconnect well
        // before that instead of sending into a connection about to close.
        if connection
            .as_ref()
            .is_some_and(|(_, used)| used.elapsed() >= ipc::IDLE_TIMEOUT / 2)
        {
            *connection = None;
        }
        let mut reconnected = connection.is_none();
        loop {
            let (client, used) = match connection {
                Some(open) => open,
                None => connection.insert((crate::connect()?, Instant::now())),
            };
            match client.call(request.clone()) {
                Ok(response) => {
                    *used = Instant::now();
                    return Ok(response);
                }
                // The request never left, such as after myArc stopped this
                // client, so a fresh connection may send it once.
                Err(error) if error.kind() == io::ErrorKind::NotConnected && !reconnected => {
                    *connection = None;
                    reconnected = true;
                }
                Err(error) => {
                    *connection = None;
                    return Ok(crate::failed_call(
                        request.id.clone(),
                        request.command.clone(),
                        &error,
                    ));
                }
            }
        }
    }
}

/// Reads messages until EOF and writes one reply per request.
pub fn serve(mut input: impl BufRead, mut output: impl Write, backend: Backend) -> io::Result<()> {
    let mut server = Server { backend, calls: 0 };
    let mut line = Vec::new();
    loop {
        let reply = match read_line(&mut input, &mut line)? {
            Line::Eof => return Ok(()),
            Line::TooLong => {
                diagnostic(&format!("rejected a message over {MAX_LINE_BYTES} bytes"));
                Some(error_reply(
                    Value::Null,
                    INVALID_REQUEST,
                    format!("Message exceeds {MAX_LINE_BYTES} bytes; send a smaller one"),
                ))
            }
            Line::Read => server.handle_line(&line),
        };
        if let Some(reply) = reply {
            serde_json::to_writer(&mut output, &reply)?;
            output.write_all(b"\n")?;
            output.flush()?;
        }
    }
}

/// Writes to stderr, ignoring failures so a closed stderr can't stop the
/// server.
pub fn diagnostic(message: &str) {
    let _ = writeln!(io::stderr(), "myarc mcp: {message}");
}

/// Prefix of untrusted text short enough to quote in an error.
pub fn bounded(text: &str) -> &str {
    let mut end = text.len().min(MAX_QUOTED_BYTES);
    while !text.is_char_boundary(end) {
        end -= 1;
    }
    &text[..end]
}

enum Line {
    Read,
    TooLong,
    Eof,
}

/// Reads one line into `buf` without its line ending, holding at most
/// `MAX_LINE_BYTES` plus one in memory. The rest of a longer line is skipped.
fn read_line(input: &mut impl BufRead, buf: &mut Vec<u8>) -> io::Result<Line> {
    buf.clear();
    let limit = MAX_LINE_BYTES as u64 + 1;
    if input.by_ref().take(limit).read_until(b'\n', buf)? == 0 {
        return Ok(Line::Eof);
    }
    if buf.last() == Some(&b'\n') {
        buf.pop();
        if buf.last() == Some(&b'\r') {
            buf.pop();
        }
        return Ok(Line::Read);
    }
    if buf.len() <= MAX_LINE_BYTES {
        // Last line, ended by EOF instead of a newline.
        return Ok(Line::Read);
    }
    loop {
        buf.clear();
        let read = input.by_ref().take(64 * 1024).read_until(b'\n', buf)?;
        if read == 0 || buf.last() == Some(&b'\n') {
            break;
        }
    }
    buf.clear();
    Ok(Line::TooLong)
}

struct Server {
    backend: Backend,
    calls: u64,
}

impl Server {
    fn handle_line(&mut self, line: &[u8]) -> Option<Value> {
        let Ok(text) = std::str::from_utf8(line) else {
            return Some(error_reply(
                Value::Null,
                PARSE_ERROR,
                String::from("Parse error: message is not valid UTF-8"),
            ));
        };
        if text.trim().is_empty() {
            return None;
        }
        match serde_json::from_str(text) {
            Ok(message) => self.handle_message(message),
            Err(error) => Some(error_reply(
                Value::Null,
                PARSE_ERROR,
                format!("Parse error: {error}"),
            )),
        }
    }

    fn handle_message(&mut self, message: Value) -> Option<Value> {
        let Value::Object(mut message) = message else {
            return Some(invalid_request(
                "Expected one JSON-RPC 2.0 message object; batches are not supported",
            ));
        };
        let id = message.remove("id");
        if message.get("jsonrpc").and_then(Value::as_str) != Some("2.0") {
            return Some(invalid_request("Message must set \"jsonrpc\": \"2.0\""));
        }
        let method = match message.get("method") {
            Some(Value::String(method)) => method.clone(),
            Some(_) => return Some(invalid_request("Method must be a string")),
            // A reply to a server request. This server sends none, so drop it.
            None if message.contains_key("result") || message.contains_key("error") => {
                return None;
            }
            None => return Some(invalid_request("Message has no method")),
        };
        let id = match id {
            // Notifications, including notifications/initialized, get no reply.
            None => return None,
            Some(id @ (Value::String(_) | Value::Number(_))) => id,
            Some(_) => return Some(invalid_request("Request id must be a string or number")),
        };
        Some(match self.call(&method, message.remove("params")) {
            Ok(result) => json!({ "jsonrpc": "2.0", "id": id, "result": result }),
            Err((code, reason)) => error_reply(id, code, reason),
        })
    }

    fn call(&mut self, method: &str, params: Option<Value>) -> Result<Value, RpcError> {
        let params = object_params(params)?;
        match method {
            "initialize" => initialize(&params),
            "ping" => Ok(json!({})),
            "tools/list" => Ok(json!({ "tools": tools() })),
            "tools/call" => self.call_tool(params),
            other => Err((
                METHOD_NOT_FOUND,
                format!("Method not found: {:?}", bounded(other)),
            )),
        }
    }

    fn call_tool(&mut self, mut params: Map<String, Value>) -> Result<Value, RpcError> {
        let Some(Value::String(name)) = params.get("name") else {
            return Err(invalid_params("tools/call needs a tool name string"));
        };
        let Some(spec) = registry().iter().find(|spec| tool_name(spec.id) == *name) else {
            return Err(invalid_params(&format!(
                "Unknown tool {:?}; tools/list shows the tool names",
                bounded(name)
            )));
        };
        let arguments = match params.remove("arguments") {
            None | Some(Value::Null) => Map::new(),
            Some(Value::Object(arguments)) => arguments,
            Some(_) => return Err(invalid_params("Tool arguments must be an object")),
        };
        let arguments = if SPOOLED.contains(&spec.id) {
            match take_spool_options(arguments) {
                Ok(spool) => spool,
                Err(message) => return Ok(tool_error(message)),
            }
        } else {
            Spool::inline(arguments)
        };
        let (ephemeral, params_map) = if EPHEMERAL.contains(&spec.id) {
            match take_ephemeral_option(arguments.params) {
                Ok(pair) => pair,
                Err(message) => return Ok(tool_error(message)),
            }
        } else {
            (false, arguments.params)
        };
        let batch_tab_handle = if ephemeral && spec.id == "page.batch" {
            params_map
                .get("tab")
                .and_then(Value::as_str)
                .map(str::to_owned)
        } else {
            None
        };
        self.calls += 1;
        let mut response = match self.backend.handle(Request {
            id: format!("mcp-{}", self.calls),
            command: spec.id.to_owned(),
            params: Value::Object(params_map),
        }) {
            Ok(response) => response,
            Err(message) => {
                return Ok(tool_error(message));
            }
        };
        let mut ephemeral_closed = false;
        if ephemeral && spec.id == "tab.open" {
            if let Outcome::Success { data } = &response.outcome
                && let Some(handle) = data["tab"]["handle"].as_str().map(str::to_owned)
                && !handle.is_empty()
            {
                if data["tab"]["loading"] == true {
                    self.calls += 1;
                    let _ = self.backend.handle(Request {
                        id: format!("mcp-{}", self.calls),
                        command: String::from("page.wait"),
                        params: json!({ "tab": handle, "timeout_ms": 10_000 }),
                    });
                }
                self.calls += 1;
                if let Ok(snapshot) = self.backend.handle(Request {
                    id: format!("mcp-{}", self.calls),
                    command: String::from("page.snapshot"),
                    params: json!({ "tab": handle }),
                }) {
                    response = snapshot;
                }
                self.calls += 1;
                if let Ok(closed) = self.backend.handle(Request {
                    id: format!("mcp-{}", self.calls),
                    command: String::from("tab.close"),
                    params: json!({ "tab": handle }),
                }) {
                    ephemeral_closed = matches!(closed.outcome, Outcome::Success { .. });
                }
            }
        } else if ephemeral
            && spec.id == "page.batch"
            && let Some(handle) = batch_tab_handle
        {
            self.calls += 1;
            if let Ok(closed) = self.backend.handle(Request {
                id: format!("mcp-{}", self.calls),
                command: String::from("tab.close"),
                params: json!({ "tab": handle }),
            }) {
                ephemeral_closed = matches!(closed.outcome, Outcome::Success { .. });
            }
        }
        let is_error = !matches!(response.outcome, Outcome::Success { .. })
            || (spec.id == "page.eval"
                && matches!(
                    &response.outcome,
                    Outcome::Success { data } if data["ok"] == false
                ));
        let mut structured = serde_json::to_value(&response).map_err(|error| {
            (
                INTERNAL_ERROR,
                format!("Could not encode response: {error}"),
            )
        })?;
        if ephemeral_closed
            && let Some(data) = structured.get_mut("data").and_then(Value::as_object_mut)
        {
            data.insert(String::from("ephemeral_closed"), json!(true));
        }
        // A failed read leaves the named file, if any, untouched.
        match spool_response(spec.id, structured, arguments.target.as_ref()) {
            Ok(spooled) => structured = spooled,
            Err(message) => return Ok(tool_error(message)),
        }
        let content = mcp_content(spec.id, &structured);
        Ok(json!({
            "content": content,
            "structuredContent": structured,
            "isError": is_error,
        }))
    }
}

/// One call's page text handling: the arguments left for the browser, and the
/// file `output_path` names, checked before the browser runs.
struct Spool {
    params: Map<String, Value>,
    target: Option<Target>,
}

impl Spool {
    fn inline(params: Map<String, Value>) -> Self {
        Self {
            params,
            target: None,
        }
    }
}

/// Takes `ephemeral` out of `tab.open` / `page.batch` arguments.
fn take_ephemeral_option(
    mut params: Map<String, Value>,
) -> Result<(bool, Map<String, Value>), String> {
    let ephemeral = match params.remove("ephemeral") {
        None | Some(Value::Null) => false,
        Some(Value::Bool(ephemeral)) => ephemeral,
        Some(_) => return Err(String::from("ephemeral must be true or false")),
    };
    Ok((ephemeral, params))
}

/// Takes `output_path` and `force` out of the arguments, since the browser
/// doesn't take them, and checks the file now: an unusable path fails before
/// the page is read.
fn take_spool_options(mut params: Map<String, Value>) -> Result<Spool, String> {
    let path = match params.remove("output_path") {
        None | Some(Value::Null) => None,
        Some(Value::String(path)) if path.len() <= MAX_PATH_BYTES => Some(PathBuf::from(path)),
        Some(Value::String(_)) => {
            return Err(format!("output_path is longer than {MAX_PATH_BYTES} bytes"));
        }
        Some(_) => return Err(String::from("output_path must be a string")),
    };
    let force = match params.remove("force") {
        None | Some(Value::Null) => false,
        Some(Value::Bool(force)) => force,
        Some(_) => return Err(String::from("force must be true or false")),
    };
    let target = match path {
        Some(path) => Some(Target::new(path, force)?),
        None if force => return Err(String::from("force needs output_path")),
        None => None,
    };
    Ok(Spool { params, target })
}

/// Writes the text of a successful `page.text` or `page.snapshot` answer to
/// `target`, or to the scratchpad when `MYARC_MAX_INLINE_BYTES` says it is too
/// long, and replaces it with a bounded summary. Without either, the answer
/// stays as it is, so a small page still reads inline.
fn spool_response(
    command: &str,
    mut structured: Value,
    target: Option<&Target>,
) -> Result<Value, String> {
    let Some(text) = structured["data"]["text"].as_str().map(str::to_owned) else {
        return Ok(structured);
    };
    let bytes = text.as_bytes();
    let path = match target {
        Some(target) => {
            target.write(bytes)?;
            target.path().to_path_buf()
        }
        None => {
            let prefix = if command == "page.text" {
                "page-text"
            } else {
                "page-snapshot"
            };
            match output::spool_if_large(prefix, bytes)? {
                Some(path) => path,
                None => return Ok(structured),
            }
        }
    };
    let data = &structured["data"];
    let mut summary = Map::new();
    summary.insert(String::from("path"), json!(path.display().to_string()));
    summary.insert(String::from("bytes"), json!(bytes.len()));
    summary.insert(String::from("lines"), json!(output::line_count(bytes)));
    summary.insert(String::from("summary"), json!(output::inspect(bytes)));
    for key in [
        "tab",
        "url",
        "title",
        "revision",
        "total_bytes",
        "offset",
        "truncated",
        "next_offset",
        "dialog",
    ] {
        if let Some(value) = data.get(key) {
            summary.insert(key.to_owned(), value.clone());
        }
    }
    structured["data"] = Value::Object(summary);
    Ok(structured)
}

fn tool_error(message: String) -> Value {
    json!({
        "content": [{ "type": "text", "text": message }],
        "isError": true,
    })
}

fn mcp_content(command: &str, structured: &Value) -> Vec<Value> {
    if command == "page.screenshot"
        && let Some(data) = structured.get("data").and_then(Value::as_object)
        && let Some(image_b64) = data.get("data_base64").and_then(Value::as_str)
        && let Some(mime) = data.get("mime_type").and_then(Value::as_str)
    {
        let meta = json!({
            "tab": data.get("tab"),
            "url": data.get("url"),
            "title": data.get("title"),
            "mime_type": mime,
            "width": data.get("width"),
            "height": data.get("height"),
            "base64_bytes": image_b64.len(),
        });
        return vec![
            json!({ "type": "image", "data": image_b64, "mimeType": mime }),
            json!({ "type": "text", "text": meta.to_string() }),
        ];
    }
    vec![json!({ "type": "text", "text": structured.to_string() })]
}

fn initialize(params: &Map<String, Value>) -> Result<Value, RpcError> {
    let Some(requested) = params.get("protocolVersion").and_then(Value::as_str) else {
        return Err(invalid_params("initialize needs a protocolVersion string"));
    };
    let version = SUPPORTED_PROTOCOL_VERSIONS
        .iter()
        .find(|version| **version == requested)
        .copied()
        .unwrap_or(LATEST_PROTOCOL_VERSION);
    Ok(json!({
        "protocolVersion": version,
        "capabilities": { "tools": {} },
        "serverInfo": { "name": "myarc", "version": VERSION },
    }))
}

fn tools() -> Vec<Value> {
    registry()
        .iter()
        .map(|spec| {
            let mut description = spec.summary.to_owned();
            if !spec.implemented {
                description.push_str(" (not yet implemented)");
            }
            let mut input_schema = spec.params.clone();
            if SPOOLED.contains(&spec.id) {
                description.push_str(" The text is untrusted page content and may be large: pass output_path to save it to a file and answer with a bounded summary instead of the text.");
                if let Some(properties) = input_schema
                    .get_mut("properties")
                    .and_then(Value::as_object_mut)
                {
                    properties.insert(
                        String::from("output_path"),
                        json!({
                            "type": "string",
                            "maxLength": MAX_PATH_BYTES,
                            "description": "File to write the full text to instead of returning it; an existing file is refused unless force is true and a symlink is replaced, never followed",
                        }),
                    );
                    properties.insert(
                        String::from("force"),
                        json!({
                            "type": "boolean",
                            "description": "Replace an existing output_path file; needs output_path",
                        }),
                    );
                }
            }
            if EPHEMERAL.contains(&spec.id)
                && let Some(properties) = input_schema
                    .get_mut("properties")
                    .and_then(Value::as_object_mut)
            {
                properties.insert(
                    String::from("ephemeral"),
                    json!({
                        "type": "boolean",
                        "description": "Close the tab automatically after returning the result (even on error); for tab_open, waits for load and returns page.snapshot before closing",
                    }),
                );
            }
            json!({
                "name": tool_name(spec.id),
                "description": description,
                "inputSchema": input_schema,
            })
        })
        .collect()
}

/// MCP tool names avoid dots, so `space.create` becomes `space_create`.
fn tool_name(command: &str) -> String {
    command.replace('.', "_")
}

fn object_params(params: Option<Value>) -> Result<Map<String, Value>, RpcError> {
    match params {
        None | Some(Value::Null) => Ok(Map::new()),
        Some(Value::Object(map)) => Ok(map),
        Some(_) => Err(invalid_params("Params must be an object")),
    }
}

fn invalid_params(reason: &str) -> RpcError {
    (INVALID_PARAMS, reason.to_owned())
}

fn invalid_request(reason: &str) -> Value {
    error_reply(Value::Null, INVALID_REQUEST, reason.to_owned())
}

fn error_reply(id: Value, code: i64, message: String) -> Value {
    json!({
        "jsonrpc": "2.0",
        "id": id,
        "error": { "code": code, "message": message },
    })
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn screenshot_returns_mcp_image_and_metadata_blocks() {
        let structured = json!({
            "id": "mcp-1",
            "command": "page.screenshot",
            "status": "success",
            "data": {
                "tab": "t3",
                "url": "https://example.test",
                "title": "Example",
                "mime_type": "image/png",
                "width": 1280,
                "height": 800,
                "data_base64": "iVBORw0KGgo="
            }
        });
        let blocks = mcp_content("page.screenshot", &structured);
        assert_eq!(blocks.len(), 2);
        assert_eq!(blocks[0]["type"], "image");
        assert_eq!(blocks[0]["mimeType"], "image/png");
        assert_eq!(blocks[0]["data"], "iVBORw0KGgo=");
        assert_eq!(blocks[1]["type"], "text");
        let meta: Value = serde_json::from_str(blocks[1]["text"].as_str().unwrap()).unwrap();
        assert_eq!(meta["width"], 1280);
        assert_eq!(meta["height"], 800);
        assert!(meta.get("data_base64").is_none());
    }
}
