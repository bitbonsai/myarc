//! Short commands such as `myarc open <url>` and `myarc click @e4`.
//! Each one sends registry commands through the same `ipc::Client` that
//! `run` uses. A small per-user state file remembers the current tab and the
//! revision this CLI last printed, so the browser's stale check still
//! protects the agent: the CLI never fetches a newer revision on its own.
//!
//! Setting `MYARC_ECHO_REQUESTS` to a non-empty value writes each outgoing
//! request to stderr as `request: <json>`. Tests use it; it isn't in `--help`.

use std::fs::{self, OpenOptions};
use std::io::{self, Read, Write};
use std::os::unix::fs::{OpenOptionsExt, PermissionsExt};
use std::path::{Path, PathBuf};
use std::process::ExitCode;

use myarc_control::ipc::{self, Client};
use myarc_control::{Outcome, Request, Response, actions, parse_tab_handle};
use serde_json::{Value, json};

use crate::output::{self, Sink, Target, random_suffix};
use crate::{EXIT_NOT_CONNECTED, UNATTENDED_HINT, call, connect, request_id, write_line};

const ECHO_ENV: &str = "MYARC_ECHO_REQUESTS";
const STATE_ENV: &str = "MYARC_CLI_STATE_PATH";
const STATE_FILE: &str = "cli-state.json";
/// Largest state file the CLI reads back.
const MAX_STATE_BYTES: u64 = 64 * 1024;

#[derive(Clone, Debug, PartialEq)]
pub enum Short {
    Open {
        url: String,
    },
    Snapshot {
        interactive: bool,
    },
    Text {
        element: Option<String>,
    },
    Click {
        element: String,
    },
    DoubleClick {
        element: String,
    },
    Hover {
        element: String,
    },
    Focus {
        element: String,
    },
    ScrollIntoView {
        element: String,
    },
    Fill {
        element: String,
        text: String,
    },
    Select {
        element: String,
        value: String,
    },
    Press {
        key: String,
        element: Option<String>,
    },
    Scroll {
        direction: String,
        element: Option<String>,
    },
    /// `page.upload`: put local files into a file input.
    Upload {
        element: String,
        paths: Vec<String>,
    },
    /// `page.dialog`: answer the page's open alert, confirm or prompt.
    Dialog {
        accept: bool,
        text: Option<String>,
    },
    Wait {
        timeout_ms: Option<u64>,
    },
    Screenshot {
        path: Option<PathBuf>,
    },
    Back,
    Forward,
    Reload,
    Close,
    Tabs,
    Show,
    Use {
        tab: String,
    },
    /// `page.batch`: a JSON array of actions on the current snapshot.
    Batch {
        steps: Value,
    },
    /// `page.eval`: evaluate JavaScript in the current Agent Space tab.
    Eval {
        script: String,
    },
    /// `page.console`: read captured console messages for the tab.
    Console,
    /// `page.network`: read captured network request metadata for the tab.
    Network,
    /// `page.viewport`: emulate a viewport size or reset to native.
    Viewport {
        reset: bool,
        width: u32,
        height: u32,
    },
}

/// `--tab`, `--rev`, `--state-file`, `-i`, `-q`, `--no-wait`, `--offset`,
/// `--limit`, `-o` and `--force` for short commands.
#[derive(Clone, Debug, Default, PartialEq)]
pub struct Overrides {
    pub tab: Option<String>,
    pub revision: Option<String>,
    pub state_file: Option<PathBuf>,
    pub interactive: bool,
    pub quiet: bool,
    pub no_wait: bool,
    pub offset: Option<u64>,
    pub limit: Option<u64>,
    pub output: Option<PathBuf>,
    pub force: bool,
    pub ephemeral: bool,
    pub level: Option<String>,
    pub clear: bool,
    pub keep: bool,
    pub errors_only: bool,
    pub scale: Option<f64>,
}

/// Parses a short command, or `None` when `positional` names another
/// subcommand.
pub fn parse(positional: &[&str]) -> Option<Result<Short, String>> {
    let (name, args) = positional.split_first()?;
    let text = |value: &str| value.to_owned();
    let short = match (*name, args) {
        ("open", [url]) => Ok(Short::Open { url: text(url) }),
        ("open", _) => Err(String::from("open takes one URL")),
        ("snapshot", []) => Ok(Short::Snapshot { interactive: false }),
        ("snapshot", ["-i"]) => Ok(Short::Snapshot { interactive: true }),
        ("snapshot", _) => Err(String::from("snapshot takes only -i")),
        ("text", []) => Ok(Short::Text { element: None }),
        ("text", [element]) => parse_ref(element).map(|element| Short::Text {
            element: Some(element),
        }),
        ("text", _) => Err(String::from("text takes an optional ref, such as @e4")),
        ("click", [element]) => parse_ref(element).map(|element| Short::Click { element }),
        ("click", _) => Err(String::from("click takes one ref, such as @e4")),
        ("dblclick", [element]) => parse_ref(element).map(|element| Short::DoubleClick { element }),
        ("dblclick", _) => Err(String::from("dblclick takes one ref, such as @e4")),
        ("hover", [element]) => parse_ref(element).map(|element| Short::Hover { element }),
        ("hover", _) => Err(String::from("hover takes one ref, such as @e4")),
        ("focus", [element]) => parse_ref(element).map(|element| Short::Focus { element }),
        ("focus", _) => Err(String::from("focus takes one ref, such as @e4")),
        ("scrollintoview", [element]) => {
            parse_ref(element).map(|element| Short::ScrollIntoView { element })
        }
        ("scrollintoview", _) => Err(String::from("scrollintoview takes one ref, such as @e4")),
        ("fill", [element, value]) => parse_ref(element).map(|element| Short::Fill {
            element,
            text: text(value),
        }),
        ("fill", _) => Err(String::from(
            "fill takes a ref and the text; quote the text",
        )),
        ("select", [element, value]) => parse_ref(element).map(|element| Short::Select {
            element,
            value: text(value),
        }),
        ("select", _) => Err(String::from("select takes a ref and an option; quote it")),
        ("press", [key]) => Ok(Short::Press {
            key: text(key),
            element: None,
        }),
        ("press", [key, element]) => parse_ref(element).map(|element| Short::Press {
            key: text(key),
            element: Some(element),
        }),
        ("press", _) => Err(String::from("press takes a key and an optional ref")),
        ("scroll", [direction]) => parse_direction(direction).map(|direction| Short::Scroll {
            direction,
            element: None,
        }),
        ("scroll", [direction, element]) => parse_direction(direction).and_then(|direction| {
            parse_ref(element).map(|element| Short::Scroll {
                direction,
                element: Some(element),
            })
        }),
        ("scroll", _) => Err(String::from(
            "scroll takes up|down|left|right and an optional ref",
        )),
        ("upload", [element, first, rest @ ..]) => {
            parse_ref(element).map(|element| Short::Upload {
                element,
                paths: std::iter::once(first)
                    .chain(rest)
                    .map(|path| text(path))
                    .collect(),
            })
        }
        ("upload", _) => Err(String::from(
            "upload takes a file input's ref and one or more file paths",
        )),
        ("dialog", ["accept"]) => Ok(Short::Dialog {
            accept: true,
            text: None,
        }),
        ("dialog", ["accept", value]) => Ok(Short::Dialog {
            accept: true,
            text: Some(text(value)),
        }),
        ("dialog", ["dismiss"]) => Ok(Short::Dialog {
            accept: false,
            text: None,
        }),
        ("dialog", _) => Err(String::from(
            "dialog takes accept, with an optional text for a prompt (quote it), or dismiss",
        )),
        ("wait", []) => Ok(Short::Wait { timeout_ms: None }),
        ("wait", [ms]) => ms
            .parse::<u64>()
            .map(|ms| Short::Wait {
                timeout_ms: Some(ms),
            })
            .map_err(|_| String::from("wait takes milliseconds (0..30000)")),
        ("wait", _) => Err(String::from(
            "wait takes an optional timeout in milliseconds",
        )),
        ("screenshot", []) => Ok(Short::Screenshot { path: None }),
        ("screenshot", [path]) => Ok(Short::Screenshot {
            path: Some(PathBuf::from(path)),
        }),
        ("screenshot", _) => Err(String::from("screenshot takes an optional file path")),
        ("back", []) => Ok(Short::Back),
        ("forward", []) => Ok(Short::Forward),
        ("reload", []) => Ok(Short::Reload),
        ("close", []) => Ok(Short::Close),
        ("tabs", []) => Ok(Short::Tabs),
        ("show", []) => Ok(Short::Show),
        ("back" | "forward" | "reload" | "close" | "tabs" | "show", _) => {
            Err(format!("{name} takes no arguments"))
        }
        ("use", [tab]) => parse_tab(tab).map(|tab| Short::Use { tab }),
        ("use", _) => Err(String::from("use takes one tab handle, such as t12")),
        ("batch", [steps]) => parse_steps(steps).map(|steps| Short::Batch { steps }),
        ("batch", _) => Err(String::from(
            "batch takes one JSON array of actions, such as '[{\"action\":\"click\",\"ref\":\"@e4\"}]'",
        )),
        ("eval", [script]) => Ok(Short::Eval {
            script: text(script),
        }),
        ("eval", _) => Err(String::from(
            "eval takes one JavaScript expression or script; quote it",
        )),
        ("console", []) => Ok(Short::Console),
        ("console", _) => Err(String::from(
            "console takes no positional arguments; use --level, --limit, --clear, --keep",
        )),
        ("network", []) => Ok(Short::Network),
        ("network", _) => Err(String::from(
            "network takes no positional arguments; use --errors-only, --limit, --clear",
        )),
        ("viewport", ["reset"]) => Ok(Short::Viewport {
            reset: true,
            width: 0,
            height: 0,
        }),
        ("viewport", [spec]) => parse_viewport_size(spec).map(|(width, height)| Short::Viewport {
            reset: false,
            width,
            height,
        }),
        ("viewport", _) => Err(String::from("viewport takes <WxH> (e.g. 390x844) or reset")),
        _ => return None,
    };
    Some(short)
}

/// A snapshot reference written as `@e4` or `e4`, returned as `e4`.
pub fn parse_ref(text: &str) -> Result<String, String> {
    let element = text.strip_prefix('@').unwrap_or(text);
    actions::check_ref(element)
        .map(|()| element.to_owned())
        .map_err(|_| {
            format!(
                "{:?} is not a ref from the outline, such as @e4",
                crate::mcp::bounded(text)
            )
        })
}

/// The absolute paths `page.upload` takes, resolved against the working
/// directory, which the browser doesn't share. Symlinks stay as they are, so
/// the page sees the name the user gave. The browser checks the files again.
fn upload_paths(paths: &[String]) -> Result<Vec<String>, String> {
    if paths.len() > actions::MAX_UPLOAD_FILES {
        return Err(format!(
            "upload takes at most {} files",
            actions::MAX_UPLOAD_FILES
        ));
    }
    paths
        .iter()
        .map(|path| {
            let meta =
                fs::metadata(path).map_err(|error| format!("can't upload {path}: {error}"))?;
            if !meta.is_file() {
                return Err(format!("can't upload {path}: not a regular file"));
            }
            std::path::absolute(path)
                .map_err(|error| format!("can't upload {path}: {error}"))?
                .into_os_string()
                .into_string()
                .map_err(|_| format!("can't upload {path}: its full path is not valid UTF-8"))
        })
        .collect()
}

/// Longest `batch` argument the CLI accepts.
const MAX_BATCH_BYTES: usize = 64 * 1024;

/// The JSON array `myarc batch` takes. The browser checks each action's
/// parameters; this checks only that the argument is a JSON array.
pub fn parse_steps(text: &str) -> Result<Value, String> {
    if text.len() > MAX_BATCH_BYTES {
        return Err(format!(
            "batch actions exceed {MAX_BATCH_BYTES} bytes; split the batch"
        ));
    }
    match serde_json::from_str::<Value>(text) {
        Ok(Value::Array(mut steps)) => {
            for step in &mut steps {
                if let Some(Value::String(element)) = step.get_mut("ref")
                    && let Some(stripped) = element.strip_prefix('@')
                {
                    *element = stripped.to_owned();
                }
            }
            Ok(Value::Array(steps))
        }
        Ok(_) => Err(String::from(
            "batch takes a JSON array of actions, such as '[{\"action\":\"click\",\"ref\":\"@e4\"}]'",
        )),
        Err(error) => Err(format!("batch actions are not valid JSON: {error}")),
    }
}

pub fn parse_tab(text: &str) -> Result<String, String> {
    match parse_tab_handle(text) {
        Some(_) => Ok(text.to_owned()),
        None => Err(format!(
            "{:?} is not a tab handle, such as t12; myarc tabs lists them",
            crate::mcp::bounded(text)
        )),
    }
}

fn parse_direction(text: &str) -> Result<String, String> {
    let lower = text.to_ascii_lowercase();
    // The browser validates the same four directions; reuse its parser so the
    // CLI can't accept one it will reject.
    myarc_control::actions::parse_direction(&lower).map(|direction| direction.as_str().to_owned())
}

/// What the CLI remembers between calls: the current tab and the revision
/// it last printed for that tab.
#[derive(Clone, Debug, Default, PartialEq)]
pub struct State {
    pub tab: Option<String>,
    pub revision: Option<String>,
}

impl State {
    /// Reads the state file. A missing, oversized or malformed file reads as
    /// an empty state. So does one that is a symlink or someone else's, or
    /// one in a directory open to group or others; those print a warning.
    pub fn load(path: &Path) -> Self {
        let checked = path
            .parent()
            .filter(|dir| !dir.as_os_str().is_empty())
            .map_or(Ok(()), ipc::check_private_dir)
            .and_then(|()| ipc::check_own_file(path));
        match checked {
            Ok(()) => {}
            Err(error) if error.kind() == io::ErrorKind::NotFound => return Self::default(),
            Err(error) => {
                warn(&format!("ignoring the saved current tab: {error}"));
                return Self::default();
            }
        }
        let mut text = String::new();
        let read = fs::File::open(path)
            .and_then(|file| file.take(MAX_STATE_BYTES + 1).read_to_string(&mut text));
        if !matches!(read, Ok(len) if len as u64 <= MAX_STATE_BYTES) {
            return Self::default();
        }
        let Ok(value) = serde_json::from_str::<Value>(&text) else {
            return Self::default();
        };
        let tab = value["tab"]
            .as_str()
            .filter(|tab| parse_tab_handle(tab).is_some());
        let revision = value["revision"]
            .as_str()
            .filter(|revision| tab.is_some() && actions::check_revision(revision).is_ok());
        Self {
            tab: tab.map(str::to_owned),
            revision: revision.map(str::to_owned),
        }
    }

    /// Writes the state file with mode 0600 through a new temporary file with
    /// a random name and a rename. Its directory must be this user's with mode
    /// 0700; a missing one is created that way. A symlink at the state path
    /// is replaced, never followed.
    pub fn save(&self, path: &Path) -> io::Result<()> {
        let dir = path
            .parent()
            .filter(|dir| !dir.as_os_str().is_empty())
            .unwrap_or(Path::new("."));
        ipc::ensure_private_dir(dir)?;
        if let Err(error) = ipc::check_own_file(path)
            && error.kind() != io::ErrorKind::NotFound
        {
            warn(&format!("replacing the saved current tab: {error}"));
        }
        let value = json!({
            "tab": self.tab,
            "revision": self.revision,
        });
        let temp = dir.join(format!(".{STATE_FILE}.{}.tmp", random_suffix()?));
        let written = (|| {
            let mut file = OpenOptions::new()
                .write(true)
                .create_new(true)
                .mode(0o600)
                .open(&temp)?;
            file.set_permissions(fs::Permissions::from_mode(0o600))?;
            file.write_all(value.to_string().as_bytes())?;
            fs::rename(&temp, path)
        })();
        if written.is_err() {
            let _ = fs::remove_file(&temp);
        }
        written
    }

    /// The tab a call acts on: `--tab`, else the current tab.
    fn tab(&self, overrides: &Overrides) -> Result<String, String> {
        overrides
            .tab
            .clone()
            .or_else(|| self.tab.clone())
            .ok_or_else(|| String::from("no current tab; run myarc open <url> or myarc use <tab>"))
    }

    /// The revision a call on `tab` uses: `--rev`, else the revision last
    /// printed for that tab.
    fn revision(&self, tab: &str, overrides: &Overrides) -> Result<String, String> {
        if let Some(revision) = &overrides.revision {
            return Ok(revision.clone());
        }
        match &self.revision {
            Some(revision) if self.tab.as_deref() == Some(tab) => Ok(revision.clone()),
            _ => Err(format!("no revision for {tab}; run myarc snapshot first")),
        }
    }

    /// Takes the tab and revision a response carries. A tab command's answer
    /// clears the revision, since the page navigated or the tab changed, and
    /// closing the current tab clears both.
    pub fn apply(&mut self, response: &Response) {
        let (data, success) = match &response.outcome {
            Outcome::Success { data } => (data, true),
            Outcome::OutcomeUnknown {
                data: Some(data), ..
            } => (data, false),
            _ => return,
        };
        match &data["tab"] {
            Value::String(handle) => {
                if self.tab.as_deref() != Some(handle) {
                    *self = Self {
                        tab: Some(handle.clone()),
                        ..Self::default()
                    };
                }
            }
            Value::Object(tab) => {
                if let Some(handle) = tab.get("handle").and_then(Value::as_str) {
                    if data["closed"] == true {
                        if self.tab.as_deref() == Some(handle) {
                            *self = Self::default();
                        }
                        return;
                    }
                    *self = Self {
                        tab: Some(handle.to_owned()),
                        ..Self::default()
                    };
                }
            }
            _ => {}
        }
        if !success {
            return;
        }
        match data["revision"].as_str() {
            Some(revision) => self.revision = Some(revision.to_owned()),
            // A quiet action that navigated carries no revision: the old one
            // is unusable, so forget it rather than send it again.
            None if data["navigated"] == true => self.revision = None,
            None => {}
        }
    }
}

/// Why the CLI has no state file to use.
#[derive(Clone, Debug, PartialEq)]
pub enum StatePathError {
    /// No override was given and there is no control directory.
    NoEndpoint,
    /// An override was given and can't be used.
    Unusable(String),
}

/// Where the state lives: `--state-file`, else a non-empty
/// `MYARC_CLI_STATE_PATH`, else `cli-state.json` inside the control
/// directory, which only this user can enter. The parent of
/// `MYARC_CONTROL_DIR` may be a shared directory such as `/tmp`, so the
/// default state never goes there. An override that can't be used is an
/// error; the CLI never falls back to the control directory.
pub fn state_path(overrides: &Overrides) -> Result<PathBuf, StatePathError> {
    let env = std::env::var_os(STATE_ENV)
        .filter(|value| !value.is_empty())
        .map(PathBuf::from);
    let default = ipc::default_dir().map(|dir| dir.join(STATE_FILE));
    resolve_state_path(overrides.state_file.as_deref(), env.as_deref(), default)
}

fn resolve_state_path(
    flag: Option<&Path>,
    env: Option<&Path>,
    default: Option<PathBuf>,
) -> Result<PathBuf, StatePathError> {
    if let Some(path) = flag {
        return usable_state_path(path, "--state-file").map_err(StatePathError::Unusable);
    }
    if let Some(path) = env {
        return usable_state_path(path, STATE_ENV).map_err(StatePathError::Unusable);
    }
    default.ok_or(StatePathError::NoEndpoint)
}

/// Makes sure an override path can hold the state, or says why not: it names
/// a file, not a directory, in this user's directory with mode 700 that is
/// writable, and an existing file is this user's and not a symlink.
fn usable_state_path(path: &Path, source: &str) -> Result<PathBuf, String> {
    if path.as_os_str().is_empty() {
        return Err(format!("{source} needs a path to a state file"));
    }
    let dir = path
        .parent()
        .filter(|dir| !dir.as_os_str().is_empty())
        .unwrap_or(Path::new("."));
    match fs::metadata(path) {
        Ok(meta) if meta.is_dir() => {
            return Err(format!(
                "{} is a directory; {source} needs a path to a state file",
                path.display()
            ));
        }
        Ok(_) => {}
        Err(error) if error.kind() == io::ErrorKind::NotFound => {}
        Err(error) => {
            return Err(format!("can't use {source} {}: {error}", path.display()));
        }
    }
    ipc::ensure_private_dir(dir).map_err(|error| {
        format!(
            "can't use {source} {}: {error}; point it at a file in a new directory",
            path.display()
        )
    })?;
    let mode = fs::metadata(dir)
        .map_err(|error| format!("can't use {source} {}: {error}", path.display()))?
        .permissions()
        .mode();
    if mode & 0o300 != 0o300 {
        return Err(format!(
            "{} is not writable; run chmod 700 on it or pick another {source}",
            dir.display()
        ));
    }
    if let Err(error) = ipc::check_own_file(path)
        && error.kind() != io::ErrorKind::NotFound
    {
        return Err(format!(
            "can't use {source} {}: {error}; remove it and run the command again",
            path.display()
        ));
    }
    Ok(path.to_owned())
}

fn warn(message: &str) {
    write_line(&mut io::stderr(), &format!("myarc: {message}"));
}

/// Splits a line into runs outside and inside double quotes. A quoted run
/// keeps its quotes; backslash escapes stay inside it.
fn segments(line: &str) -> Vec<(bool, &str)> {
    let bytes = line.as_bytes();
    let mut out = Vec::new();
    let (mut start, mut quoted, mut i) = (0, false, 0);
    while i < bytes.len() {
        match bytes[i] {
            b'\\' if quoted => {
                i += 2;
                continue;
            }
            b'"' if quoted => {
                out.push((true, &line[start..=i]));
                start = i + 1;
                quoted = false;
            }
            b'"' => {
                if start < i {
                    out.push((false, &line[start..i]));
                }
                start = i;
                quoted = true;
            }
            _ => {}
        }
        i += 1;
    }
    if start < line.len() {
        out.push((quoted, &line[start..]));
    }
    out
}

/// Whether an outline line carries `[ref=eN]` outside its quoted page text
/// and before a link target.
pub fn has_ref(line: &str) -> bool {
    for (quoted, run) in segments(line) {
        if quoted {
            continue;
        }
        let (before, target) = match run.split_once(" -> ") {
            Some((before, _)) => (before, true),
            None => (run, false),
        };
        if before.contains("[ref=e") {
            return true;
        }
        if target {
            return false;
        }
    }
    false
}

/// A link line's quoted name and the byte offset of its ` -> ` target, or
/// `None` for other lines.
fn link_parts(line: &str) -> Option<(&str, Option<usize>)> {
    let trimmed = line.trim_start();
    if !trimmed.starts_with("link \"") {
        return None;
    }
    let indent = line.len() - trimmed.len();
    let parts = segments(trimmed);
    let name = parts.iter().find(|(quoted, _)| *quoted)?.1;
    let mut offset = indent;
    for (quoted, run) in &parts {
        if !quoted && let Some(at) = run.find(" -> ") {
            return Some((name, Some(offset + at)));
        }
        offset += run.len();
    }
    Some((name, None))
}

fn starts_with_kind(line: &str, kind: &str) -> bool {
    line.trim_start()
        .strip_prefix(kind)
        .is_some_and(|rest| rest.starts_with(" \""))
}

/// The outline for `snapshot -i`: lines with a ref, the ancestor lines they
/// sit under, the nearest heading before each and the text line right
/// before it, such as the item a "Details" link belongs to. A link keeps its
/// target only when another kept link shares its name.
pub fn interactive(text: &str) -> String {
    let lines: Vec<&str> = text.lines().collect();
    let mut keep = vec![false; lines.len()];
    // Open ancestors by indentation, the latest heading, and the latest
    // text since the previous ref line.
    let mut stack: Vec<(usize, usize)> = Vec::new();
    let mut heading = None;
    let mut last_text = None;
    for (index, line) in lines.iter().enumerate() {
        let depth = line.len() - line.trim_start_matches(' ').len();
        while stack.last().is_some_and(|(open, _)| *open >= depth) {
            stack.pop();
        }
        if has_ref(line) {
            for (_, ancestor) in &stack {
                keep[*ancestor] = true;
            }
            for extra in [heading, last_text.take()].into_iter().flatten() {
                keep[extra] = true;
            }
            keep[index] = true;
        } else if starts_with_kind(line, "heading") {
            heading = Some(index);
            last_text = None;
        } else if starts_with_kind(line, "text") {
            last_text = Some(index);
        }
        stack.push((depth, index));
    }
    let mut names: std::collections::HashMap<&str, usize> = std::collections::HashMap::new();
    for (index, line) in lines.iter().enumerate() {
        if keep[index]
            && has_ref(line)
            && let Some((name, _)) = link_parts(line)
        {
            *names.entry(name).or_default() += 1;
        }
    }
    let mut out = Vec::new();
    for (index, line) in lines.iter().enumerate() {
        if !keep[index] {
            continue;
        }
        match link_parts(line) {
            Some((name, Some(at))) if has_ref(line) && names.get(name) == Some(&1) => {
                out.push(&line[..at]);
            }
            _ => out.push(line),
        }
    }
    out.join("\n")
}

/// The `changes` of an action as short lines, such as `changed e1 value`,
/// or `changes: many (see outline)` when the outline says more.
pub fn change_lines(changes: &Value) -> Vec<String> {
    if changes["many"] == true {
        return vec![String::from("changes: many (see outline)")];
    }
    let mut lines = Vec::new();
    for key in ["added", "removed", "changed"] {
        let list: Vec<&str> = changes[key]
            .as_array()
            .into_iter()
            .flatten()
            .filter_map(Value::as_str)
            .collect();
        if !list.is_empty() {
            lines.push(format!("{key} {}", list.join(", ")));
        }
    }
    if let Some(more) = changes["more"].as_u64() {
        lines.push(format!("({more} more changes)"));
    }
    lines
}

/// Page text, such as a title, as a JSON string so it can't break the line.
fn quoted(value: &Value) -> String {
    Value::String(value.as_str().unwrap_or_default().to_owned()).to_string()
}

/// `t12 · rev 1.2 · "Title" · https://example.com/`, plus `loading` and
/// `truncated` when they hold.
pub fn snapshot_header(data: &Value) -> String {
    let mut parts = vec![data["tab"].as_str().unwrap_or("?").to_owned()];
    // A page held by a dialog has no outline, so no revision either.
    if data["revision"].is_string() || data["dialog"].is_null() {
        parts.push(format!("rev {}", data["revision"].as_str().unwrap_or("?")));
    }
    parts.push(quoted(&data["title"]));
    parts.push(data["url"].as_str().unwrap_or_default().to_owned());
    if data["loading"] == true {
        parts.push(String::from("loading"));
    }
    if data["truncated"] == true {
        parts.push(String::from("truncated"));
    }
    parts.join(" · ")
}

/// The page's open dialog as one line, such as `dialog confirm "Delete it?"
/// · page waiting · run myarc dialog accept or myarc dialog dismiss`, or
/// nothing. The message is page text, so it stays inside quotes.
pub fn dialog_line(dialog: &Value) -> String {
    let Some(kind) = dialog["type"].as_str() else {
        return String::new();
    };
    let quote =
        |value: &Value| myarc_control::snapshot::quote(value.as_str().unwrap_or_default(), false);
    let mut line = format!("dialog {kind} {}", quote(&dialog["message"]));
    if dialog["default_text"]
        .as_str()
        .is_some_and(|text| !text.is_empty())
    {
        line.push_str(&format!(" · default {}", quote(&dialog["default_text"])));
    }
    if dialog["blocking"] == true {
        line.push_str(" · page waiting");
    }
    line.push_str(" · run myarc dialog accept or myarc dialog dismiss");
    line
}

/// A `page.snapshot` answer: the header, an open dialog, then the outline.
pub fn render_snapshot(data: &Value, interactive_only: bool) -> String {
    let text = data["text"].as_str().unwrap_or_default();
    let text = if interactive_only {
        interactive(text)
    } else {
        text.to_owned()
    };
    join_nonempty(&[snapshot_header(data), dialog_line(&data["dialog"]), text])
}

/// A `page.text` answer: a header line, the text, then what was left out and
/// the offset that reads the rest.
pub fn render_text(data: &Value) -> String {
    let mut header = vec![
        data["tab"].as_str().unwrap_or("?").to_owned(),
        quoted(&data["title"]),
        data["url"].as_str().unwrap_or_default().to_owned(),
    ];
    if let Some(element) = data["ref"].as_str() {
        header.push(element.to_owned());
    }
    header.push(format!(
        "{} bytes · offset {}",
        data["total_bytes"].as_u64().unwrap_or(0),
        data["offset"].as_u64().unwrap_or(0)
    ));
    let mut lines = vec![header.join(" · ")];
    lines.push(data["text"].as_str().unwrap_or_default().to_owned());
    if data["truncated"] == true {
        lines.push(format!(
            "truncated: --offset {} reads the rest",
            data["next_offset"].as_u64().unwrap_or(0)
        ));
    }
    if let Some(cut) = data["cut"].as_str() {
        lines.push(format!("cut: {cut}"));
    }
    join_nonempty(&lines)
}

/// A `page.wait` answer, with the dialog that ended the wait early, if any.
pub fn render_wait(data: &Value) -> String {
    let tab = &data["tab"];
    join_nonempty(&[
        format!(
            "ok wait {} · {} · {}",
            tab["handle"].as_str().unwrap_or("?"),
            quoted(&tab["title"]),
            tab["url"].as_str().unwrap_or_default()
        ),
        dialog_line(&tab["dialog"]),
    ])
}

/// An action's answer: `ok click e4 · rev 1.5 · navigated`, an open dialog, the
/// changes, then the new outline.
#[cfg(test)]
pub fn render_action(label: &str, data: &Value) -> String {
    render_action_with(label, data, false)
}

pub fn render_action_with(label: &str, data: &Value, interactive_only: bool) -> String {
    let snapshot = &data["snapshot"];
    let mut status = vec![format!("ok {label}")];
    if let Some(revision) = data["revision"].as_str() {
        status.push(format!("rev {revision}"));
    }
    if data["navigated"] == true {
        status.push(String::from("navigated"));
        status.push(data["url"].as_str().unwrap_or_default().to_owned());
    }
    if data["settled"] == false {
        status.push(String::from("not settled"));
    }
    if data["quiet"] == true {
        status.push(String::from("quiet"));
    }
    if snapshot["truncated"] == true {
        status.push(String::from("truncated"));
    }
    let mut lines = vec![status.join(" · ")];
    lines.push(dialog_line(&data["dialog"]));
    lines.push(data["note"].as_str().unwrap_or_default().to_owned());
    lines.extend(change_lines(&data["changes"]));
    let outline = snapshot["text"].as_str().unwrap_or_default();
    lines.push(if interactive_only {
        interactive(outline)
    } else {
        outline.to_owned()
    });
    join_nonempty(&lines)
}

/// `tabs.list` with `*` before the current tab.
pub fn render_tabs(data: &Value, current: Option<&str>) -> String {
    let tabs = data["tabs"]
        .as_array()
        .map(Vec::as_slice)
        .unwrap_or_default();
    if tabs.is_empty() {
        return String::from("no tabs in the agent Space");
    }
    tabs.iter()
        .map(|tab| {
            let handle = tab["handle"].as_str().unwrap_or("?");
            let mark = if Some(handle) == current { '*' } else { ' ' };
            let mut line = format!(
                "{mark} {handle} {} {}",
                quoted(&tab["title"]),
                tab["url"].as_str().unwrap_or_default()
            );
            if tab["shared"] == true {
                if let Some(space) = tab["space"].as_str().filter(|s| !s.is_empty()) {
                    line.push_str(&format!(" · shared ({space})"));
                } else {
                    line.push_str(" · shared");
                }
            }
            if tab["loading"] == true {
                line.push_str(" · loading");
            }
            if let Some(kind) = tab["dialog"]["type"].as_str() {
                line.push_str(&format!(" · {kind} dialog open"));
            }
            line
        })
        .collect::<Vec<_>>()
        .join("\n")
}

/// One line for a result other than success, named as in the protocol.
pub fn render_failure(response: &Response) -> String {
    let url = |data: &Value| {
        data["url"]
            .as_str()
            .or(data["tab"]["url"].as_str())
            .map(|url| format!(" · {url}"))
            .unwrap_or_default()
    };
    match &response.outcome {
        Outcome::Success { .. } => String::from("ok"),
        Outcome::Denied { reason } => format!("denied: {reason}"),
        Outcome::Unsupported { reason, .. } => format!("unsupported: {reason}"),
        Outcome::Stale { reason } if response.command.starts_with("page.") => {
            let again = format!("; {}", myarc_control::snapshot::AGAIN);
            let reason = reason.strip_suffix(&again).unwrap_or(reason);
            format!("stale: take a new snapshot ({reason})")
        }
        Outcome::Stale { reason } => format!("stale: {reason}"),
        Outcome::Cancelled => String::from("cancelled"),
        Outcome::Timeout => String::from("timeout"),
        Outcome::OutcomeUnknown { reason, data } => format!(
            "outcome_unknown: {}{}",
            short_names(reason),
            data.as_ref().map(url).unwrap_or_default()
        ),
        Outcome::Invalid { reason } => format!("invalid: {}", short_names(reason)),
    }
}

/// Names the short commands in a browser hint instead of the wire ones.
fn short_names(reason: &str) -> String {
    reason
        .replace("reload it and take page.snapshot", "run reload")
        .replace("reload it with tab.reload", "run reload")
        .replace("take page.snapshot", "run snapshot")
        .replace(
            "answer it with page.dialog first",
            "run myarc dialog accept or myarc dialog dismiss first",
        )
}

fn join_nonempty(parts: &[String]) -> String {
    parts
        .iter()
        .filter(|part| !part.is_empty())
        .cloned()
        .collect::<Vec<_>>()
        .join("\n")
}

/// The first request a short command sends, or a usage error.
pub fn request(
    short: &Short,
    state: &State,
    overrides: &Overrides,
) -> Result<(String, Value), String> {
    let tab = || state.tab(overrides);
    let act = |command: &str, element: Option<&str>| -> Result<(String, Value), String> {
        let tab = tab()?;
        let revision = state.revision(&tab, overrides)?;
        let mut params = json!({ "tab": tab, "revision": revision });
        if let Some(element) = element {
            params["ref"] = json!(element);
        }
        if overrides.quiet {
            params["quiet"] = json!(true);
        }
        Ok((command.to_owned(), params))
    };
    let on_tab = |command: &str| Ok((command.to_owned(), json!({ "tab": tab()? })));
    match short {
        Short::Open { url } => Ok((String::from("tab.open"), json!({ "url": url }))),
        Short::Snapshot { .. } => on_tab("page.snapshot"),
        Short::Text { element } => {
            let tab = tab()?;
            let mut params = json!({ "tab": tab });
            if let Some(element) = element {
                params["revision"] = json!(state.revision(&tab, overrides)?);
                params["ref"] = json!(element);
            }
            if let Some(offset) = overrides.offset {
                params["offset"] = json!(offset);
            }
            if let Some(limit) = overrides.limit {
                params["limit"] = json!(limit);
            }
            Ok((String::from("page.text"), params))
        }
        Short::Click { element } => act("page.click", Some(element)),
        Short::DoubleClick { element } => act("page.dblclick", Some(element)),
        Short::Hover { element } => act("page.hover", Some(element)),
        Short::Focus { element } => act("page.focus", Some(element)),
        Short::ScrollIntoView { element } => act("page.scroll_into_view", Some(element)),
        Short::Fill { element, text } => act("page.fill", Some(element)).map(|(c, mut p)| {
            p["text"] = json!(text);
            (c, p)
        }),
        Short::Select { element, value } => act("page.select", Some(element)).map(|(c, mut p)| {
            p["value"] = json!(value);
            (c, p)
        }),
        Short::Press { key, element } => act("page.press", element.as_deref()).map(|(c, mut p)| {
            p["key"] = json!(key);
            (c, p)
        }),
        Short::Scroll { direction, element } => {
            act("page.scroll", element.as_deref()).map(|(c, mut p)| {
                p["direction"] = json!(direction);
                (c, p)
            })
        }
        Short::Upload { element, paths } => {
            let (command, mut params) = act("page.upload", Some(element))?;
            params["paths"] = json!(upload_paths(paths)?);
            Ok((command, params))
        }
        Short::Dialog { accept, text } => {
            let mut params = json!({
                "tab": tab()?,
                "action": if *accept { "accept" } else { "dismiss" },
            });
            if let Some(text) = text {
                params["text"] = json!(text);
            }
            Ok((String::from("page.dialog"), params))
        }
        Short::Wait { timeout_ms } => Ok((
            String::from("page.wait"),
            json!({ "tab": tab()?, "timeout_ms": timeout_ms.unwrap_or(10_000) }),
        )),
        Short::Screenshot { .. } => on_tab("page.screenshot"),
        Short::Back => on_tab("tab.back"),
        Short::Forward => on_tab("tab.forward"),
        Short::Reload => on_tab("tab.reload"),
        Short::Close => on_tab("tab.close"),
        Short::Tabs => Ok((String::from("tabs.list"), json!({}))),
        Short::Show => Ok((String::from("space.show_agent"), json!({}))),
        Short::Use { tab } => Ok((String::new(), json!({ "tab": tab }))),
        Short::Batch { steps } => {
            let tab = tab()?;
            let revision = state.revision(&tab, overrides)?;
            Ok((
                String::from("page.batch"),
                json!({
                    "tab": tab,
                    "revision": revision,
                    "actions": steps,
                    "quiet": overrides.quiet,
                }),
            ))
        }
        Short::Eval { script } => Ok((
            String::from("page.eval"),
            json!({
                "tab": tab()?,
                "script": script,
            }),
        )),
        Short::Console => {
            let mut params = serde_json::Map::new();
            params.insert(String::from("tab"), Value::String(tab()?));
            if let Some(level) = &overrides.level {
                params.insert(String::from("level"), Value::String(level.clone()));
            }
            if let Some(limit) = overrides.limit {
                params.insert(String::from("limit"), json!(limit));
            }
            if overrides.clear {
                params.insert(String::from("clear"), Value::Bool(true));
            }
            if overrides.keep {
                params.insert(String::from("keep"), Value::Bool(true));
            }
            Ok((String::from("page.console"), Value::Object(params)))
        }
        Short::Network => {
            let mut params = serde_json::Map::new();
            params.insert(String::from("tab"), Value::String(tab()?));
            if overrides.errors_only {
                params.insert(String::from("errors_only"), Value::Bool(true));
            }
            if let Some(limit) = overrides.limit {
                params.insert(String::from("limit"), json!(limit));
            }
            if overrides.clear {
                params.insert(String::from("clear"), Value::Bool(true));
            }
            Ok((String::from("page.network"), Value::Object(params)))
        }
        Short::Viewport {
            reset,
            width,
            height,
        } => {
            let mut params = serde_json::Map::new();
            params.insert(String::from("tab"), Value::String(tab()?));
            if *reset {
                params.insert(String::from("reset"), Value::Bool(true));
            } else {
                params.insert(String::from("width"), json!(width));
                params.insert(String::from("height"), json!(height));
                if let Some(scale) = overrides.scale {
                    params.insert(String::from("scale"), json!(scale));
                }
            }
            Ok((String::from("page.viewport"), Value::Object(params)))
        }
    }
}

fn parse_viewport_size(spec: &str) -> Result<(u32, u32), String> {
    let Some((w, h)) = spec.split_once('x').or_else(|| spec.split_once('X')) else {
        return Err(String::from(
            "viewport size must be <W>x<H>, such as 390x844",
        ));
    };
    let width = w
        .parse::<u32>()
        .map_err(|_| String::from("viewport width must be an integer (320..3840)"))?;
    let height = h
        .parse::<u32>()
        .map_err(|_| String::from("viewport height must be an integer (320..3840)"))?;
    if !(320..=3840).contains(&width) || !(320..=3840).contains(&height) {
        return Err(String::from(
            "viewport width and height must be between 320 and 3840",
        ));
    }
    Ok((width, height))
}

/// How an action names itself in its status line, such as `click e4`.
fn label(short: &Short) -> String {
    match short {
        Short::Click { element } => format!("click {element}"),
        Short::DoubleClick { element } => format!("dblclick {element}"),
        Short::Hover { element } => format!("hover {element}"),
        Short::Focus { element } => format!("focus {element}"),
        Short::ScrollIntoView { element } => format!("scrollintoview {element}"),
        Short::Fill { element, .. } => format!("fill {element}"),
        Short::Select { element, .. } => format!("select {element}"),
        Short::Press {
            key,
            element: Some(element),
        } => format!("press {key} {element}"),
        Short::Press { key, .. } => format!("press {key}"),
        Short::Scroll {
            direction,
            element: Some(element),
        } => format!("scroll {direction} {element}"),
        Short::Scroll { direction, .. } => format!("scroll {direction}"),
        Short::Upload { element, .. } => format!("upload {element}"),
        Short::Dialog { accept: true, .. } => String::from("dialog accept"),
        Short::Dialog { accept: false, .. } => String::from("dialog dismiss"),
        Short::Wait { .. } => String::from("wait"),
        Short::Screenshot { .. } => String::from("screenshot"),
        Short::Open { .. } => String::from("open"),
        Short::Back => String::from("back"),
        Short::Forward => String::from("forward"),
        Short::Reload => String::from("reload"),
        Short::Show => String::from("show"),
        Short::Batch { .. } => String::from("batch"),
        Short::Eval { .. } => String::from("eval"),
        Short::Console => String::from("console"),
        Short::Network => String::from("network"),
        Short::Viewport { .. } => String::from("viewport"),
        _ => String::new(),
    }
}

/// Runs a short command against the running myArc and prints its result.
pub fn run(short: Short, overrides: Overrides, json_output: bool) -> ExitCode {
    let path = match state_path(&overrides) {
        Ok(path) => path,
        Err(StatePathError::NoEndpoint) => {
            write_line(
                &mut io::stderr(),
                &format!(
                    "myarc: can't find the control endpoint; set {} or HOME",
                    ipc::DIR_ENV
                ),
            );
            write_line(&mut io::stderr(), &format!("myarc: {UNATTENDED_HINT}"));
            return ExitCode::from(EXIT_NOT_CONNECTED);
        }
        Err(StatePathError::Unusable(message)) => {
            write_line(&mut io::stderr(), &format!("myarc: {message}"));
            return ExitCode::FAILURE;
        }
    };
    let target = match &overrides.output {
        Some(path) => match Target::new(path.clone(), overrides.force) {
            Ok(target) => Some(target),
            Err(message) => {
                write_line(&mut io::stderr(), &format!("myarc: {message}"));
                return ExitCode::FAILURE;
            }
        },
        None => None,
    };
    let initial_state = State::load(&path);
    let mut state = initial_state.clone();
    let (command, params) = match request(&short, &state, &overrides) {
        Ok(request) => request,
        Err(message) => return crate::usage_error(&message),
    };
    if let Short::Use { tab } = &short {
        state = State {
            tab: Some(tab.clone()),
            ..State::default()
        };
        let text = if json_output {
            json!({ "tab": tab }).to_string()
        } else {
            format!("current tab {tab}")
        };
        let mut out = Output::new(json_output, target);
        let printed = out.line(&text);
        let wrote = out.finish("use");
        return finish(&state, &path, printed && wrote);
    }
    let mut client = match connect() {
        Ok(client) => client,
        Err(failure) => return failure.report(),
    };
    let name = command.clone();
    let batch_tab_handle = if matches!(short, Short::Batch { .. }) {
        params["tab"].as_str().map(str::to_owned)
    } else {
        None
    };
    let first = send(&mut client, command, params);
    state.apply(&first);
    let mut out = Output::new(json_output, target);
    out.response(&first);
    let navigates = matches!(
        short,
        Short::Open { .. } | Short::Back | Short::Forward | Short::Reload
    );
    let mut ephemeral_tab_to_close: Option<String> = None;
    if overrides.ephemeral {
        if matches!(short, Short::Open { .. })
            && let Outcome::Success { data } = &first.outcome
            && let Some(handle) = data["tab"]["handle"].as_str()
            && !handle.is_empty()
        {
            ephemeral_tab_to_close = Some(handle.to_owned());
        } else if matches!(short, Short::Batch { .. }) {
            ephemeral_tab_to_close = batch_tab_handle;
        }
    }
    let ok = match &first.outcome {
        Outcome::Success { data } if navigates => {
            let handle = data["tab"]["handle"]
                .as_str()
                .unwrap_or_default()
                .to_owned();
            let mut wait_failure: Option<Response> = None;
            if !overrides.no_wait && data["tab"]["loading"] == true {
                let waited = send(
                    &mut client,
                    String::from("page.wait"),
                    json!({ "tab": handle, "timeout_ms": 10_000 }),
                );
                state.apply(&waited);
                out.response(&waited);
                if !matches!(waited.outcome, Outcome::Success { .. }) {
                    wait_failure = Some(waited);
                }
            }
            if overrides.quiet {
                let url = data["tab"]["url"].as_str().unwrap_or_default();
                out.text(&format!("ok {} {handle} · {url}", label(&short)));
                // --no-wait is the way to return early on purpose; a failed
                // wait after a committed navigation is a failed command.
                match &wait_failure {
                    Some(failed) => {
                        out.diagnostic(&format!(
                            "myarc: {} committed {url} but page.wait did not finish: {}",
                            label(&short),
                            render_failure(failed)
                        ));
                        false
                    }
                    None => true,
                }
            } else {
                let snapshot = send(
                    &mut client,
                    String::from("page.snapshot"),
                    json!({ "tab": handle }),
                );
                state.apply(&snapshot);
                out.response(&snapshot);
                match &snapshot.outcome {
                    Outcome::Success { data } => {
                        out.text(&format!(
                            "ok {} {}",
                            label(&short),
                            render_snapshot(data, overrides.interactive)
                        ));
                        true
                    }
                    _ => {
                        let url = data["tab"]["url"].as_str().unwrap_or_default();
                        out.text(&format!("ok {} {handle} · {url}", label(&short)));
                        out.failure(&snapshot);
                        false
                    }
                }
            }
        }
        Outcome::Success { data } => match &short {
            Short::Screenshot { path } => {
                if json_output {
                    true
                } else {
                    match save_screenshot(data, path.as_deref()) {
                        Ok(summary) => {
                            out.text(&summary);
                            true
                        }
                        Err(error) => {
                            write_line(&mut io::stderr(), &format!("myarc: screenshot: {error}"));
                            false
                        }
                    }
                }
            }
            Short::Wait { .. } => {
                out.text(&render_wait(data));
                true
            }
            Short::Dialog { .. } => {
                let handle = data["tab"].as_str().unwrap_or("?").to_owned();
                let answered = format!(
                    "ok {} · {} {}",
                    label(&short),
                    data["dialog"]["type"].as_str().unwrap_or("dialog"),
                    myarc_control::snapshot::quote(
                        data["dialog"]["message"].as_str().unwrap_or_default(),
                        false
                    )
                );
                out.text(&answered);
                if overrides.quiet {
                    true
                } else {
                    after_dialog(&mut client, &mut state, &mut out, &handle, &overrides)
                }
            }
            Short::Snapshot { interactive } => {
                let text = render_snapshot(data, *interactive || overrides.interactive);
                out.page("page-snapshot", "page.snapshot", &text);
                true
            }
            Short::Text { .. } => {
                out.page("page-text", "page.text", &render_text(data));
                true
            }
            Short::Tabs => {
                out.text(&render_tabs(data, state.tab.as_deref()));
                true
            }
            Short::Show => {
                out.text(&format!(
                    "ok show {} · sidebar and window in front",
                    quoted(&data["space"]["name"])
                ));
                true
            }
            Short::Close => {
                out.text(&format!(
                    "ok close {}",
                    data["tab"]["handle"].as_str().unwrap_or_default()
                ));
                true
            }
            Short::Eval { .. } => {
                if data["ok"] == false {
                    if !json_output {
                        let error = data["error"].as_str().unwrap_or("evaluation failed");
                        out.diagnostic(&format!("myarc: eval error: {error}"));
                    }
                    false
                } else {
                    let rendered = match &data["value"] {
                        Value::String(s) => s.clone(),
                        other => serde_json::to_string_pretty(other)
                            .unwrap_or_else(|_| other.to_string()),
                    };
                    out.text(&rendered);
                    true
                }
            }
            Short::Console => {
                out.page("page-console", "page.console", &render_console(data));
                true
            }
            Short::Network => {
                out.page("page-network", "page.network", &render_network(data));
                true
            }
            Short::Viewport { .. } => {
                let tab = data["tab"].as_str().unwrap_or("?");
                if data["reset"] == true {
                    out.text(&format!("ok viewport {tab} · reset to native"));
                } else {
                    let w = data["width"].as_u64().unwrap_or(0);
                    let h = data["height"].as_u64().unwrap_or(0);
                    let scale = data["scale"].as_f64().unwrap_or(0.0);
                    if scale > 0.0 {
                        out.text(&format!("ok viewport {tab} · {w}x{h} @{scale}x"));
                    } else {
                        out.text(&format!("ok viewport {tab} · {w}x{h}"));
                    }
                }
                true
            }
            _ => {
                out.text(&render_action_with(
                    &label(&short),
                    data,
                    overrides.interactive,
                ));
                true
            }
        },
        _ => {
            out.failure(&first);
            false
        }
    };
    if let Some(handle) = ephemeral_tab_to_close {
        let closed = send(
            &mut client,
            String::from("tab.close"),
            json!({ "tab": handle }),
        );
        out.response(&closed);
        if matches!(short, Short::Open { .. }) {
            // An ephemeral open should not clobber the user's saved current tab.
            state = initial_state.clone();
        } else {
            state.apply(&closed);
        }
    }
    if state != initial_state {
        finish(&state, &path, ok && out.printed && out.finish(&name))
    } else if ok && out.printed && out.finish(&name) {
        ExitCode::SUCCESS
    } else {
        ExitCode::FAILURE
    }
}

/// Shows what the page did once its dialog was answered: waits for a load the
/// answer started, then prints a new outline, or the page's next dialog.
fn after_dialog(
    client: &mut Client,
    state: &mut State,
    out: &mut Output,
    handle: &str,
    overrides: &Overrides,
) -> bool {
    let mut retry = !overrides.no_wait;
    let snapshot = loop {
        if !overrides.no_wait {
            let waited = send(
                client,
                String::from("page.wait"),
                json!({ "tab": handle, "timeout_ms": 10_000 }),
            );
            state.apply(&waited);
            out.response(&waited);
        }
        let snapshot = send(
            client,
            String::from("page.snapshot"),
            json!({ "tab": handle }),
        );
        state.apply(&snapshot);
        out.response(&snapshot);
        // The page's script goes on after the dialog's answer, so a navigation
        // it starts may show only now. Wait for that one too.
        let leaving = matches!(&snapshot.outcome, Outcome::Success { data }
            if data["loading"] == true && data["dialog"]["blocking"] != true);
        if !(retry && leaving) {
            break snapshot;
        }
        retry = false;
    };
    match &snapshot.outcome {
        Outcome::Success { data } => {
            out.text(&render_snapshot(data, overrides.interactive));
            true
        }
        _ => {
            out.failure(&snapshot);
            false
        }
    }
}

fn render_console(data: &Value) -> String {
    let tab = data["tab"].as_str().unwrap_or("?");
    let entries = data["entries"].as_array();
    let total = entries.map_or(0, Vec::len);
    let dropped = data["dropped"].as_u64().unwrap_or(0);
    let cleared = data["cleared"].as_bool().unwrap_or(false);
    let mut header = format!(
        "console {tab} · {total} {}",
        if total == 1 { "entry" } else { "entries" }
    );
    if dropped > 0 {
        header.push_str(&format!(" ({dropped} dropped)"));
    }
    if cleared {
        header.push_str(" · cleared");
    }
    let mut lines = vec![header];
    if let Some(entries) = entries {
        for entry in entries {
            let level = entry["level"].as_str().unwrap_or("info");
            let text = entry["text"].as_str().unwrap_or_default();
            let source = entry["source"].as_str().unwrap_or_default();
            let line = entry["line"].as_u64().unwrap_or(0);
            if source.is_empty() {
                lines.push(format!("[{level}] {text}"));
            } else if line > 0 {
                lines.push(format!("[{level}] {text} ({source}:{line})"));
            } else {
                lines.push(format!("[{level}] {text} ({source})"));
            }
        }
    }
    lines.join("\n")
}

fn render_network(data: &Value) -> String {
    let tab = data["tab"].as_str().unwrap_or("?");
    let entries = data["entries"].as_array();
    let total = entries.map_or(0, Vec::len);
    let dropped = data["dropped"].as_u64().unwrap_or(0);
    let cleared = data["cleared"].as_bool().unwrap_or(false);
    let mut header = format!(
        "network {tab} · {total} {}",
        if total == 1 { "request" } else { "requests" }
    );
    if dropped > 0 {
        header.push_str(&format!(" ({dropped} dropped)"));
    }
    if cleared {
        header.push_str(" · cleared");
    }
    let mut lines = vec![header];
    if let Some(entries) = entries {
        for entry in entries {
            let status = entry["status"].as_i64().unwrap_or(0);
            let net_error = entry["net_error"].as_i64().unwrap_or(0);
            let error_text = entry["error_text"].as_str().unwrap_or_default();
            let method = entry["method"].as_str().unwrap_or("GET");
            let url = entry["url"].as_str().unwrap_or_default();
            let kind = entry["resource_type"].as_str().unwrap_or("other");
            let duration = entry["duration_ms"].as_u64().unwrap_or(0);
            let badge = if net_error != 0 {
                if error_text.is_empty() {
                    format!("ERR({net_error})")
                } else {
                    error_text.to_owned()
                }
            } else if status > 0 {
                status.to_string()
            } else {
                String::from("---")
            };
            lines.push(format!("{badge} {method} {url} ({kind}, {duration}ms)"));
        }
    }
    lines.join("\n")
}

fn finish(state: &State, path: &Path, ok: bool) -> ExitCode {
    if let Err(error) = state.save(path) {
        write_line(
            &mut io::stderr(),
            &format!("myarc: can't save {}: {error}", path.display()),
        );
        return ExitCode::FAILURE;
    }
    if ok {
        ExitCode::SUCCESS
    } else {
        ExitCode::FAILURE
    }
}

fn send(client: &mut Client, command: String, params: Value) -> Response {
    let request = Request {
        id: request_id(),
        command,
        params,
    };
    if std::env::var_os(ECHO_ENV).is_some_and(|value| !value.is_empty()) {
        if let Ok(text) = serde_json::to_string(&request) {
            write_line(&mut io::stderr(), &format!("request: {text}"));
        }
    }
    call(client, request).unwrap_or_else(|response| response)
}

/// Prints plain text, or each raw response as one JSON line with `--json`,
/// to the terminal or into an `-o` file.
struct Output {
    json: bool,
    printed: bool,
    sink: Sink,
}

impl Output {
    fn new(json: bool, target: Option<Target>) -> Self {
        Self {
            json,
            printed: true,
            sink: Sink::new(target),
        }
    }

    fn response(&mut self, response: &Response) {
        if !self.json {
            return;
        }
        let printed = match serde_json::to_string(response) {
            Ok(text) => self.sink.line(&text),
            Err(error) => self.sink.error(&format!("myarc: {error}")),
        };
        self.printed &= printed;
    }

    fn line(&mut self, text: &str) -> bool {
        let printed = self.sink.line(text);
        self.printed &= printed;
        printed
    }

    fn text(&mut self, text: &str) {
        if !self.json {
            self.printed &= self.sink.line(text);
        }
    }

    /// Prints page text, or spools it to the scratchpad and prints the safe
    /// summary line when `MYARC_MAX_INLINE_BYTES` says it is too long.
    fn page(&mut self, prefix: &str, name: &str, text: &str) {
        if self.json || self.sink.to_file() {
            self.text(text);
            return;
        }
        match output::spool_if_large(prefix, text.as_bytes()) {
            Ok(None) => self.text(text),
            Ok(Some(path)) => {
                let line = output::saved_line(name, &path, text.as_bytes());
                self.printed &= self.sink.line(&line);
            }
            Err(message) => {
                self.printed = false;
                self.sink.error(&format!("myarc: {message}"));
            }
        }
    }

    fn failure(&mut self, response: &Response) {
        if !self.json {
            self.sink.error(&render_failure(response));
        }
    }

    /// Writes one diagnostic line to stderr, even with `--json`.
    fn diagnostic(&mut self, text: &str) {
        self.sink.error(text);
    }

    fn finish(self, name: &str) -> bool {
        self.sink.finish(name)
    }
}

/// Decodes a `page.screenshot` payload and writes the image file to `path`,
/// or a unique file in the system temp directory when `path` is `None`.
fn save_screenshot(data: &Value, path: Option<&Path>) -> Result<String, String> {
    let encoded = data["data_base64"]
        .as_str()
        .ok_or_else(|| String::from("response has no data_base64"))?;
    let bytes = decode_base64(encoded)?;
    let mime = data["mime_type"].as_str().unwrap_or("image/png");
    let ext = if mime.contains("jpeg") { "jpg" } else { "png" };
    let target = match path {
        Some(path) => path.to_path_buf(),
        None => {
            let suffix = random_suffix().map_err(|error| error.to_string())?;
            std::env::temp_dir().join(format!("myarc-screenshot-{suffix}.{ext}"))
        }
    };
    // A default file lands in a shared temp directory: create it new and
    // private instead of following a symlink or trusting the umask. An
    // explicit path is the user's choice and keeps plain overwrite.
    let written = match path {
        Some(path) => fs::write(path, &bytes),
        None => OpenOptions::new()
            .write(true)
            .create_new(true)
            .mode(0o600)
            .open(&target)
            .and_then(|mut file| file.write_all(&bytes)),
    };
    written.map_err(|error| format!("can't write {}: {error}", target.display()))?;
    let w = data["width"].as_u64().unwrap_or(0);
    let h = data["height"].as_u64().unwrap_or(0);
    Ok(format!(
        "ok screenshot {} ({} bytes, {w}x{h} {mime})",
        target.display(),
        bytes.len()
    ))
}

/// Strict standard base64 decoder (RFC 4648) with no external dependency.
fn decode_base64(input: &str) -> Result<Vec<u8>, String> {
    let bytes: Vec<u8> = input
        .bytes()
        .filter(|byte| !byte.is_ascii_whitespace())
        .collect();
    if bytes.len() % 4 != 0 {
        return Err(String::from("invalid base64 length"));
    }
    let mut out = Vec::with_capacity(bytes.len() / 4 * 3);
    for chunk in bytes.chunks_exact(4) {
        let mut vals = [0u8; 4];
        let mut pad = 0usize;
        for (i, &b) in chunk.iter().enumerate() {
            if b == b'=' {
                if i < 2 || (i == 2 && chunk[3] != b'=') {
                    return Err(String::from("invalid base64 padding"));
                }
                pad += 1;
                vals[i] = 0;
            } else {
                vals[i] = match b {
                    b'A'..=b'Z' => b - b'A',
                    b'a'..=b'z' => b - b'a' + 26,
                    b'0'..=b'9' => b - b'0' + 52,
                    b'+' => 62,
                    b'/' => 63,
                    _ => return Err(String::from("invalid base64 character")),
                };
            }
        }
        out.push((vals[0] << 2) | (vals[1] >> 4));
        if pad < 2 {
            out.push((vals[1] << 4) | (vals[2] >> 2));
        }
        if pad == 0 {
            out.push((vals[2] << 6) | vals[3]);
        }
    }
    Ok(out)
}

#[cfg(test)]
mod tests {
    use super::*;

    const OUTLINE: &str = "\
main
  heading \"Agent page one\" [level=1]
  form
    textbox \"Email\" [ref=e1] [required] value=\"\"
    checkbox \"Send me news\" [ref=e2]
    group \"Plan\"
      text \"Pick one\"
      combobox \"Plan\" [ref=e3] [collapsed] value=\"Pro\"
    button \"Send\" [ref=e4] [focused]
  text \"Fake button \\\"x\\\" [ref=e9]\"
  link \"Docs\" [ref=e5] -> /docs.html
  text \"Read more\"
footer
  text \"(c) 2026\"";

    fn response(command: &str, outcome: Outcome) -> Response {
        Response {
            id: String::from("cli-1"),
            command: command.to_owned(),
            outcome,
        }
    }

    fn success(command: &str, data: Value) -> Response {
        response(command, Outcome::Success { data })
    }

    fn temp_base(name: &str) -> PathBuf {
        let dir = std::env::temp_dir().join(format!("myarc-unit-{}-{name}", std::process::id()));
        let _ = fs::remove_dir_all(&dir);
        dir
    }

    fn temp_path(name: &str) -> PathBuf {
        temp_base(name).join("nested").join(STATE_FILE)
    }

    fn action_data() -> Value {
        json!({
            "tab": "t12",
            "url": "https://example.test/",
            "revision": "1.5",
            "navigated": false,
            "settled": true,
            "changes": {
                "added": ["e6"],
                "changed": ["e1 value"],
            },
            "snapshot": {
                "tab": "t12",
                "revision": "1.5",
                "text": "form\n  textbox \"Email\" [ref=e1] [focused] [required] value=\"me@example.test\"\n  button \"Send\" [ref=e4]",
            },
        })
    }

    #[test]
    fn refs_accept_an_at_sign_or_none() {
        assert_eq!(parse_ref("@e4"), Ok(String::from("e4")));
        assert_eq!(parse_ref("e12"), Ok(String::from("e12")));
        for bad in [
            "", "@", "4", "@e", "e0", "e04", "@@e4", "E4", "e4x", "ref=e4",
        ] {
            assert!(parse_ref(bad).is_err(), "{bad}");
        }
        assert!(parse_ref("x").unwrap_err().contains("such as @e4"));
    }

    #[test]
    fn parse_builds_short_commands() {
        assert_eq!(
            parse(&["click", "@e4"]),
            Some(Ok(Short::Click {
                element: String::from("e4")
            }))
        );
        assert_eq!(
            parse(&["hover", "@e2"]),
            Some(Ok(Short::Hover {
                element: String::from("e2")
            }))
        );
        assert_eq!(
            parse(&["dblclick", "e4"]),
            Some(Ok(Short::DoubleClick {
                element: String::from("e4")
            }))
        );
        assert_eq!(
            parse(&["focus", "@e1"]),
            Some(Ok(Short::Focus {
                element: String::from("e1")
            }))
        );
        assert_eq!(
            parse(&["scrollintoview", "@e4"]),
            Some(Ok(Short::ScrollIntoView {
                element: String::from("e4")
            }))
        );
        assert!(matches!(parse(&["hover"]), Some(Err(_))));
        assert_eq!(
            parse(&["press", "Enter", "e1"]),
            Some(Ok(Short::Press {
                key: String::from("Enter"),
                element: Some(String::from("e1"))
            }))
        );
        assert_eq!(
            parse(&["snapshot", "-i"]),
            Some(Ok(Short::Snapshot { interactive: true }))
        );
        assert_eq!(
            parse(&["fill", "e1", "-i"]),
            Some(Ok(Short::Fill {
                element: String::from("e1"),
                text: String::from("-i")
            }))
        );
        assert!(matches!(parse(&["click"]), Some(Err(_))));
        assert!(matches!(parse(&["use", "tab12"]), Some(Err(_))));
        assert!(matches!(parse(&["back", "now"]), Some(Err(_))));
        assert_eq!(parse(&["show"]), Some(Ok(Short::Show)));
        assert!(matches!(parse(&["show", "extra"]), Some(Err(_))));
        assert_eq!(parse(&["run", "space.list"]), None);
        assert_eq!(parse(&[]), None);
    }

    #[test]
    fn parse_builds_text_commands() {
        assert_eq!(parse(&["text"]), Some(Ok(Short::Text { element: None })));
        assert_eq!(
            parse(&["text", "@e4"]),
            Some(Ok(Short::Text {
                element: Some(String::from("e4"))
            }))
        );
        assert!(parse(&["text", "4"]).unwrap().is_err());
        assert!(parse(&["text", "e1", "e2"]).unwrap().is_err());
    }

    #[test]
    fn parse_and_request_eval_commands() {
        assert_eq!(
            parse(&["eval", "document.title"]),
            Some(Ok(Short::Eval {
                script: String::from("document.title"),
            }))
        );
        assert!(parse(&["eval"]).unwrap().is_err());
        assert!(parse(&["eval", "1", "+ 1"]).unwrap().is_err());

        let state = State {
            tab: Some(String::from("t7")),
            ..State::default()
        };
        let short = Short::Eval {
            script: String::from("1 + 2"),
        };
        let (cmd, params) = request(&short, &state, &Overrides::default()).unwrap();
        assert_eq!(cmd, "page.eval");
        assert_eq!(params, json!({ "tab": "t7", "script": "1 + 2" }));

        let overrides = Overrides {
            tab: Some(String::from("t12")),
            ..Overrides::default()
        };
        let (cmd, params) = request(&short, &State::default(), &overrides).unwrap();
        assert_eq!(cmd, "page.eval");
        assert_eq!(params, json!({ "tab": "t12", "script": "1 + 2" }));
    }

    #[test]
    fn text_requests_use_the_state_and_the_window_flags() {
        let state = State {
            tab: Some(String::from("t12")),
            revision: Some(String::from("1.5")),
        };
        let none = Overrides::default();
        assert_eq!(
            request(&Short::Text { element: None }, &state, &none),
            Ok((String::from("page.text"), json!({ "tab": "t12" })))
        );
        assert_eq!(
            request(
                &Short::Text {
                    element: Some(String::from("e4"))
                },
                &state,
                &none
            ),
            Ok((
                String::from("page.text"),
                json!({ "tab": "t12", "revision": "1.5", "ref": "e4" })
            ))
        );
        let window = Overrides {
            offset: Some(4096),
            limit: Some(2048),
            ..Overrides::default()
        };
        assert_eq!(
            request(&Short::Text { element: None }, &state, &window),
            Ok((
                String::from("page.text"),
                json!({ "tab": "t12", "offset": 4096, "limit": 2048 })
            ))
        );
        // A ref needs the revision the CLI last printed for the tab.
        assert!(
            request(
                &Short::Text {
                    element: Some(String::from("e4"))
                },
                &State {
                    tab: Some(String::from("t12")),
                    revision: None,
                },
                &none
            )
            .unwrap_err()
            .contains("no revision for t12")
        );
        assert!(
            request(&Short::Text { element: None }, &State::default(), &none)
                .unwrap_err()
                .contains("no current tab")
        );
    }

    #[test]
    fn render_text_shows_the_header_the_text_and_what_is_left() {
        let data = json!({
            "tab": "t12",
            "url": "https://jira.example.test/rest/api/3/search/jql",
            "title": "Search results",
            "text": "{\n  \"issues\": []\n}",
            "total_bytes": 17211,
            "offset": 0,
            "returned_bytes": 17211,
            "truncated": false,
        });
        assert_eq!(
            render_text(&data),
            "t12 · \"Search results\" · https://jira.example.test/rest/api/3/search/jql · 17211 bytes · offset 0\n{\n  \"issues\": []\n}"
        );
        let cut = json!({
            "tab": "t12",
            "url": "https://example.test/",
            "title": "Page",
            "ref": "e4",
            "text": "abc",
            "total_bytes": 9,
            "offset": 4,
            "returned_bytes": 3,
            "truncated": true,
            "next_offset": 7,
            "cut": "the page has more than 5000 accessibility nodes; Chromium stopped there",
        });
        assert_eq!(
            render_text(&cut),
            "t12 · \"Page\" · https://example.test/ · e4 · 9 bytes · offset 4\nabc\ntruncated: --offset 7 reads the rest\ncut: the page has more than 5000 accessibility nodes; Chromium stopped there"
        );
    }

    #[test]
    fn interactive_keeps_ref_lines_their_ancestors_heading_and_text() {
        assert_eq!(
            interactive(OUTLINE),
            "\
main
  heading \"Agent page one\" [level=1]
  form
    textbox \"Email\" [ref=e1] [required] value=\"\"
    checkbox \"Send me news\" [ref=e2]
    group \"Plan\"
      text \"Pick one\"
      combobox \"Plan\" [ref=e3] [collapsed] value=\"Pro\"
    button \"Send\" [ref=e4] [focused]
  text \"Fake button \\\"x\\\" [ref=e9]\"
  link \"Docs\" [ref=e5]"
        );
        assert_eq!(interactive("heading \"x\"\ntext \"[ref=e1]\""), "");
    }

    /// The list page of the 2026-11-06 dogfood: five "Details" links that
    /// differ only by target.
    const LIST: &str = "\
heading \"Lanterns\" [level=1]
searchbox \"Search\" [ref=e1] value=\"\"
text \"Item 1: Copper storm lantern\"
link \"Details\" [ref=e2] -> /details.html?id=1
text \"Item 2: Paper festival lantern\"
link \"Details\" [ref=e3] -> /details.html?id=2
text \"Item 3: Brass ship lantern\"
link \"Details\" [ref=e4] -> /details.html?id=3
text \"5 lanterns\"
link \"Help\" [ref=e7] -> /help.html
heading \"Footer\" [level=2]
text \"Made with care\"";

    #[test]
    fn interactive_keeps_list_items_and_targets_only_where_names_repeat() {
        assert_eq!(
            interactive(LIST),
            "\
heading \"Lanterns\" [level=1]
searchbox \"Search\" [ref=e1] value=\"\"
text \"Item 1: Copper storm lantern\"
link \"Details\" [ref=e2] -> /details.html?id=1
text \"Item 2: Paper festival lantern\"
link \"Details\" [ref=e3] -> /details.html?id=2
text \"Item 3: Brass ship lantern\"
link \"Details\" [ref=e4] -> /details.html?id=3
text \"5 lanterns\"
link \"Help\" [ref=e7]"
        );
        // The details page: the heading names the item above its button.
        assert_eq!(
            interactive(
                "heading \"Item 3: Brass ship lantern\" [level=1]\ntext \"Stock 12, shelf B3\"\nbutton \"Delete\" [ref=e1]\nlink \"Back to list\" [ref=e2] -> /list.html"
            ),
            "heading \"Item 3: Brass ship lantern\" [level=1]\ntext \"Stock 12, shelf B3\"\nbutton \"Delete\" [ref=e1]\nlink \"Back to list\" [ref=e2]"
        );
        // A quoted " -> " in a link's name is page text, not its target.
        assert_eq!(
            interactive("link \"a -> b\" [ref=e1] -> /x"),
            "link \"a -> b\" [ref=e1]"
        );
    }

    #[test]
    fn has_ref_ignores_quoted_text_and_link_targets() {
        assert!(has_ref("button \"Send\" [ref=e4]"));
        assert!(!has_ref("text \"button [ref=e4]\""));
        assert!(!has_ref("text \"a \\\" [ref=e4]\""));
        assert!(!has_ref("link \"x\" -> /a[ref=e1]"));
        assert!(!has_ref("link \"x\" -> \"/a?[ref=e1]\""));
        assert!(has_ref("link \"x\" [ref=e2] -> \"/a?[ref=e1]\""));
        assert!(!has_ref("heading \"x\" [level=1]"));
    }

    #[test]
    fn interactive_handles_quoted_link_targets() {
        let outline = "\
link \"Cancel\" [ref=e1] -> \"/cancel?[ref=e9]\"
link \"More\" [ref=e2] -> \"/a b\"
link \"More\" [ref=e3] -> \"/c[d]\"";
        assert_eq!(
            interactive(outline),
            "\
link \"Cancel\" [ref=e1]
link \"More\" [ref=e2] -> \"/a b\"
link \"More\" [ref=e3] -> \"/c[d]\""
        );
    }

    #[test]
    fn changes_print_short_or_give_way_to_the_outline() {
        let changes = json!({
            "added": ["e6", "e7"],
            "removed": ["e5"],
            "changed": ["e1 value", "e3 name checked"],
            "more": 2,
        });
        assert_eq!(
            change_lines(&changes),
            vec![
                "added e6, e7",
                "removed e5",
                "changed e1 value, e3 name checked",
                "(2 more changes)",
            ]
        );
        assert_eq!(
            change_lines(&json!({ "many": true })),
            vec!["changes: many (see outline)"]
        );
        assert!(change_lines(&json!({})).is_empty());
    }

    #[test]
    fn action_output_has_status_changes_and_outline() {
        assert_eq!(
            render_action("click e4", &action_data()),
            "\
ok click e4 · rev 1.5
added e6
changed e1 value
form
  textbox \"Email\" [ref=e1] [focused] [required] value=\"me@example.test\"
  button \"Send\" [ref=e4]"
        );
        let mut data = action_data();
        data["navigated"] = json!(true);
        data["settled"] = json!(false);
        data.as_object_mut().unwrap().remove("changes");
        let text = render_action("press Enter", &data);
        assert!(
            text.starts_with(
                "ok press Enter · rev 1.5 · navigated · https://example.test/ · not settled\nform"
            ),
            "{text}"
        );
    }

    #[test]
    fn a_quiet_navigation_without_a_revision_omits_the_rev_segment() {
        let data = json!({
            "tab": "t12",
            "url": "https://example.test/",
            "navigated": true,
            "quiet": true,
            "snapshot": { "truncated": false, "text": "" },
        });
        assert_eq!(
            render_action("click e4", &data),
            "ok click e4 · navigated · https://example.test/ · quiet"
        );
    }

    #[test]
    fn snapshot_and_tabs_output() {
        let data = json!({
            "tab": "t12", "url": "https://example.test/", "title": "Two\nlines",
            "revision": "1.2", "loading": true, "truncated": false, "text": OUTLINE,
        });
        let text = render_snapshot(&data, true);
        assert!(
            text.starts_with(
                "t12 · rev 1.2 · \"Two\\nlines\" · https://example.test/ · loading\nmain\n  heading "
            ),
            "{text}"
        );
        let tabs = json!({ "tabs": [
            { "handle": "t3", "title": "A", "url": "https://a.test/", "loading": false },
            { "handle": "t12", "title": "B", "url": "https://b.test/", "loading": true },
        ]});
        assert_eq!(
            render_tabs(&tabs, Some("t12")),
            "  t3 \"A\" https://a.test/\n* t12 \"B\" https://b.test/ · loading"
        );
        assert_eq!(
            render_tabs(&json!({ "tabs": [] }), None),
            "no tabs in the agent Space"
        );
    }

    #[test]
    fn failures_name_the_result() {
        let stale = response(
            "page.click",
            Outcome::Stale {
                reason: String::from("revision 1.2 is old"),
            },
        );
        assert_eq!(
            render_failure(&stale),
            "stale: take a new snapshot (revision 1.2 is old)"
        );
        let wire = response(
            "page.click",
            Outcome::Stale {
                reason: format!("revision 1.2 is old; {}", myarc_control::snapshot::AGAIN),
            },
        );
        assert_eq!(
            render_failure(&wire),
            "stale: take a new snapshot (revision 1.2 is old)"
        );
        let unknown = response(
            "page.click",
            Outcome::OutcomeUnknown {
                reason: String::from("timed out"),
                data: Some(json!({ "tab": "t1", "url": "https://x.test/" })),
            },
        );
        assert_eq!(
            render_failure(&unknown),
            "outcome_unknown: timed out · https://x.test/"
        );
        let crashed = response(
            "page.click",
            Outcome::OutcomeUnknown {
                reason: String::from(
                    "The page crashed during the action; reload it and take page.snapshot",
                ),
                data: None,
            },
        );
        assert_eq!(
            render_failure(&crashed),
            "outcome_unknown: The page crashed during the action; run reload"
        );
        let gone = response(
            "page.snapshot",
            Outcome::Invalid {
                reason: String::from("The page crashed; reload it with tab.reload first"),
            },
        );
        assert_eq!(
            render_failure(&gone),
            "invalid: The page crashed; run reload first"
        );
    }

    #[test]
    fn state_path_prefers_the_flag_then_the_env_var_then_the_default() {
        let base = temp_base("state-order");
        fs::create_dir_all(&base).unwrap();
        let flag = base.join("flag").join(STATE_FILE);
        let env = base.join("env").join(STATE_FILE);
        let default = base.join("control").join(STATE_FILE);

        assert_eq!(
            resolve_state_path(Some(&flag), Some(&env), Some(default.clone())),
            Ok(flag.clone())
        );
        assert_eq!(
            resolve_state_path(None, Some(&env), Some(default.clone())),
            Ok(env.clone())
        );
        assert_eq!(
            resolve_state_path(None, None, Some(default.clone())),
            Ok(default)
        );
        assert_eq!(
            resolve_state_path(None, None, None),
            Err(StatePathError::NoEndpoint)
        );
        // The override's directory is created private, like the default one.
        let mode = |path: &Path| fs::metadata(path).unwrap().permissions().mode() & 0o777;
        assert_eq!(mode(flag.parent().unwrap()), 0o700);
        assert_eq!(mode(env.parent().unwrap()), 0o700);
        // The default branch creates nothing.
        assert!(!base.join("control").exists());
        let _ = fs::remove_dir_all(&base);
    }

    #[test]
    fn state_path_refuses_unusable_overrides() {
        let base = temp_base("state-invalid");
        fs::create_dir_all(&base).unwrap();
        let unusable = |error: StatePathError| match error {
            StatePathError::Unusable(message) => message,
            StatePathError::NoEndpoint => panic!("expected an unusable path"),
        };

        let message = unusable(resolve_state_path(Some(Path::new("")), None, None).unwrap_err());
        assert!(message.contains("--state-file needs a path"), "{message}");

        let directory = base.join("directory");
        fs::create_dir_all(&directory).unwrap();
        fs::set_permissions(&directory, fs::Permissions::from_mode(0o700)).unwrap();
        let message = unusable(resolve_state_path(Some(&directory), None, None).unwrap_err());
        assert!(message.contains("is a directory"), "{message}");

        let locked = base.join("locked");
        fs::create_dir_all(&locked).unwrap();
        fs::set_permissions(&locked, fs::Permissions::from_mode(0o500)).unwrap();
        let message =
            unusable(resolve_state_path(None, Some(&locked.join(STATE_FILE)), None).unwrap_err());
        assert!(message.contains(STATE_ENV), "{message}");
        assert!(message.contains("not writable"), "{message}");
        fs::set_permissions(&locked, fs::Permissions::from_mode(0o700)).unwrap();

        let shared = base.join("shared");
        fs::create_dir_all(&shared).unwrap();
        fs::set_permissions(&shared, fs::Permissions::from_mode(0o777)).unwrap();
        let message =
            unusable(resolve_state_path(Some(&shared.join(STATE_FILE)), None, None).unwrap_err());
        assert!(message.contains("mode 700"), "{message}");

        let link = base.join("link").join(STATE_FILE);
        let link_dir = link.parent().unwrap();
        fs::create_dir_all(link_dir).unwrap();
        fs::set_permissions(link_dir, fs::Permissions::from_mode(0o700)).unwrap();
        let victim = base.join("victim");
        fs::write(&victim, "precious").unwrap();
        std::os::unix::fs::symlink(&victim, &link).unwrap();
        let message = unusable(resolve_state_path(Some(&link), None, None).unwrap_err());
        assert!(message.contains("is a symlink"), "{message}");
        assert_eq!(fs::read_to_string(&victim).unwrap(), "precious");

        fs::set_permissions(&shared, fs::Permissions::from_mode(0o700)).unwrap();
        let _ = fs::remove_dir_all(&base);
    }

    #[test]
    fn state_file_is_private_and_round_trips() {
        let path = temp_path("roundtrip");
        assert_eq!(State::load(&path), State::default());
        let state = State {
            tab: Some(String::from("t12")),
            revision: Some(String::from("1.5")),
        };
        state.save(&path).unwrap();
        let mode = |path: &Path| fs::metadata(path).unwrap().permissions().mode() & 0o777;
        assert_eq!(mode(&path), 0o600);
        assert_eq!(mode(path.parent().unwrap()), 0o700);
        assert_eq!(State::load(&path), state);

        // An existing file that others can read becomes private again.
        fs::set_permissions(&path, fs::Permissions::from_mode(0o644)).unwrap();
        state.save(&path).unwrap();
        assert_eq!(mode(&path), 0o600);

        // Bad values read as missing.
        fs::write(&path, r#"{"tab":"tab 1","revision":"1.5"}"#).unwrap();
        assert_eq!(State::load(&path), State::default());
        fs::write(&path, "not json").unwrap();
        assert_eq!(State::load(&path), State::default());
        let _ = fs::remove_dir_all(path.parent().unwrap().parent().unwrap());
    }

    #[test]
    fn state_file_never_follows_a_planted_symlink() {
        let path = temp_path("symlink");
        let dir = path.parent().unwrap().to_owned();
        let base = dir.parent().unwrap().to_owned();
        fs::create_dir_all(&dir).unwrap();
        fs::set_permissions(&dir, fs::Permissions::from_mode(0o700)).unwrap();
        let victim = base.join("victim");
        fs::write(&victim, r#"{"tab":"t9","revision":"9.9"}"#).unwrap();
        fs::set_permissions(&victim, fs::Permissions::from_mode(0o644)).unwrap();
        std::os::unix::fs::symlink(&victim, &path).unwrap();
        // The temporary names the old code used, planted as well.
        let pid = std::process::id();
        std::os::unix::fs::symlink(&victim, path.with_extension(format!("tmp-{pid}"))).unwrap();

        assert_eq!(State::load(&path), State::default());
        let state = State {
            tab: Some(String::from("t1")),
            revision: None,
        };
        state.save(&path).unwrap();
        assert_eq!(
            fs::read_to_string(&victim).unwrap(),
            r#"{"tab":"t9","revision":"9.9"}"#
        );
        let mode = fs::metadata(&victim).unwrap().permissions().mode() & 0o777;
        assert_eq!(mode, 0o644);
        assert!(fs::symlink_metadata(&path).unwrap().file_type().is_file());
        assert_eq!(State::load(&path), state);
        let _ = fs::remove_dir_all(&base);
    }

    #[test]
    fn state_file_refuses_a_directory_others_can_enter() {
        let path = temp_path("shared");
        let dir = path.parent().unwrap().to_owned();
        fs::create_dir_all(&dir).unwrap();
        fs::set_permissions(&dir, fs::Permissions::from_mode(0o777)).unwrap();
        fs::write(&path, r#"{"tab":"t9","revision":null}"#).unwrap();
        assert_eq!(State::load(&path), State::default());
        let state = State {
            tab: Some(String::from("t1")),
            revision: None,
        };
        let error = state.save(&path).unwrap_err();
        assert_eq!(error.kind(), io::ErrorKind::PermissionDenied);
        assert_eq!(
            fs::read_to_string(&path).unwrap(),
            r#"{"tab":"t9","revision":null}"#
        );
        // The directory keeps the mode it had.
        let mode = fs::metadata(&dir).unwrap().permissions().mode() & 0o777;
        assert_eq!(mode, 0o777);
        let _ = fs::remove_dir_all(dir.parent().unwrap());
    }

    #[test]
    fn responses_update_the_state() {
        let mut state = State::default();
        state.apply(&success(
            "tab.open",
            json!({ "tab": { "handle": "t12", "url": "https://example.test/" } }),
        ));
        assert_eq!(state.tab.as_deref(), Some("t12"));
        assert_eq!(state.revision, None);

        state.apply(&success(
            "page.snapshot",
            json!({ "tab": "t12", "revision": "1.1", "text": OUTLINE }),
        ));
        assert_eq!(state.revision.as_deref(), Some("1.1"));

        state.apply(&success("page.click", action_data()));
        assert_eq!(state.revision.as_deref(), Some("1.5"));

        // A failed action keeps the revision; the browser decides if it's stale.
        state.apply(&response(
            "page.click",
            Outcome::Stale {
                reason: String::new(),
            },
        ));
        assert_eq!(state.revision.as_deref(), Some("1.5"));

        // Navigation clears the revision.
        state.apply(&success("tab.back", json!({ "tab": { "handle": "t12" } })));
        assert_eq!(state.revision, None);

        // A quiet action that navigated without a replacement revision clears
        // the stale one, so the next action doesn't send it.
        state.revision = Some(String::from("2.2"));
        state.apply(&success(
            "page.click",
            json!({ "tab": "t12", "navigated": true, "quiet": true }),
        ));
        assert_eq!(state.revision, None);

        // Closing another tab leaves the current one; closing it clears all.
        state.revision = Some(String::from("2.1"));
        state.apply(&success(
            "tab.close",
            json!({ "tab": { "handle": "t3" }, "closed": true }),
        ));
        assert_eq!(state.tab.as_deref(), Some("t12"));
        state.apply(&success(
            "tab.close",
            json!({ "tab": { "handle": "t12" }, "closed": true }),
        ));
        assert_eq!(state, State::default());
    }

    #[test]
    fn requests_use_the_state_and_the_overrides() {
        let state = State {
            tab: Some(String::from("t12")),
            revision: Some(String::from("1.5")),
        };
        let none = Overrides::default();
        let click = Short::Click {
            element: String::from("e4"),
        };
        assert_eq!(
            request(&click, &state, &none),
            Ok((
                String::from("page.click"),
                json!({ "tab": "t12", "revision": "1.5", "ref": "e4" })
            ))
        );
        // --rev replaces the revision; --tab alone has no revision to use.
        let rev = Overrides {
            revision: Some(String::from("1.4")),
            ..Overrides::default()
        };
        assert_eq!(request(&click, &state, &rev).unwrap().1["revision"], "1.4");
        let tab = Overrides {
            tab: Some(String::from("t3")),
            ..Overrides::default()
        };
        assert!(
            request(&click, &state, &tab)
                .unwrap_err()
                .contains("no revision for t3")
        );
        assert_eq!(
            request(&Short::Snapshot { interactive: false }, &state, &tab),
            Ok((String::from("page.snapshot"), json!({ "tab": "t3" })))
        );
        assert!(
            request(&Short::Back, &State::default(), &none)
                .unwrap_err()
                .contains("no current tab")
        );
        let press = Short::Press {
            key: String::from("Enter"),
            element: None,
        };
        assert_eq!(
            request(&press, &state, &none).unwrap().1,
            json!({ "tab": "t12", "revision": "1.5", "key": "Enter" })
        );
    }

    #[test]
    fn parse_and_build_screenshot_scroll_and_wait() {
        assert_eq!(
            parse(&["screenshot"]),
            Some(Ok(Short::Screenshot { path: None }))
        );
        assert_eq!(
            parse(&["screenshot", "/tmp/a.png"]),
            Some(Ok(Short::Screenshot {
                path: Some(PathBuf::from("/tmp/a.png"))
            }))
        );
        assert_eq!(
            parse(&["scroll", "down"]),
            Some(Ok(Short::Scroll {
                direction: String::from("down"),
                element: None
            }))
        );
        assert_eq!(
            parse(&["scroll", "UP", "@e4"]),
            Some(Ok(Short::Scroll {
                direction: String::from("up"),
                element: Some(String::from("e4"))
            }))
        );
        assert!(parse(&["scroll", "sideways"]).unwrap().is_err());
        // The browser's parser only knows four directions.
        for unsupported in ["top", "bottom"] {
            let error = parse(&["scroll", unsupported]).unwrap().unwrap_err();
            assert!(error.contains("use up, down, left or right"), "{error}");
        }
        assert_eq!(parse(&["wait"]), Some(Ok(Short::Wait { timeout_ms: None })));
        assert_eq!(
            parse(&["wait", "2500"]),
            Some(Ok(Short::Wait {
                timeout_ms: Some(2500)
            }))
        );
        assert!(parse(&["wait", "nope"]).unwrap().is_err());

        let state = State {
            tab: Some(String::from("t12")),
            revision: Some(String::from("1.5")),
        };
        let none = Overrides::default();
        assert_eq!(
            request(
                &Short::Scroll {
                    direction: String::from("down"),
                    element: Some(String::from("e4"))
                },
                &state,
                &none
            ),
            Ok((
                String::from("page.scroll"),
                json!({ "tab": "t12", "revision": "1.5", "ref": "e4", "direction": "down" })
            ))
        );
        assert_eq!(
            request(&Short::Wait { timeout_ms: None }, &state, &none),
            Ok((
                String::from("page.wait"),
                json!({ "tab": "t12", "timeout_ms": 10_000 })
            ))
        );
        assert_eq!(
            request(&Short::Screenshot { path: None }, &state, &none),
            Ok((String::from("page.screenshot"), json!({ "tab": "t12" })))
        );
    }

    #[test]
    fn decode_base64_and_save_screenshot() {
        assert_eq!(decode_base64("SGVsbG8=").unwrap(), b"Hello");
        assert_eq!(decode_base64("Zm9v").unwrap(), b"foo");
        assert_eq!(decode_base64("Zm8=").unwrap(), b"fo");
        assert_eq!(decode_base64("Zg==").unwrap(), b"f");
        assert!(decode_base64("abc").is_err());
        assert!(decode_base64("!!!!").is_err());

        let out = std::env::temp_dir().join(format!("myarc-unit-shot-{}.png", std::process::id()));
        let _ = fs::remove_file(&out);
        let data = json!({
            "tab": "t12",
            "mime_type": "image/png",
            "width": 10,
            "height": 20,
            "data_base64": "SGVsbG8="
        });
        let summary = save_screenshot(&data, Some(&out)).unwrap();
        assert!(summary.contains("ok screenshot"));
        assert!(summary.contains("5 bytes"));
        assert!(summary.contains("10x20"));
        assert_eq!(fs::read(&out).unwrap(), b"Hello");
        let _ = fs::remove_file(&out);
    }

    #[test]
    fn default_screenshot_file_is_private() {
        let data = json!({
            "tab": "t12",
            "mime_type": "image/png",
            "width": 1,
            "height": 1,
            "data_base64": "SGVsbG8="
        });
        let summary = save_screenshot(&data, None).unwrap();
        let path = PathBuf::from(summary.split_whitespace().nth(2).unwrap());
        let mode = fs::metadata(&path).unwrap().permissions().mode() & 0o777;
        assert_eq!(mode, 0o600, "default screenshot mode is {mode:o}");
        let _ = fs::remove_file(&path);
    }

    #[test]
    fn render_action_interactive_filters_prose() {
        let data = json!({
            "tab": "t12",
            "url": "https://example.test/",
            "revision": "1.5",
            "navigated": false,
            "settled": true,
            "changes": {},
            "snapshot": { "text": OUTLINE, "truncated": false }
        });
        let full = render_action_with("click e4", &data, false);
        let compact = render_action_with("click e4", &data, true);
        assert!(full.contains("footer"));
        assert!(!compact.contains("footer"));
        assert!(compact.contains("button \"Send\" [ref=e4]"));
    }

    #[test]
    fn parse_upload_and_dialog() {
        assert_eq!(
            parse(&["upload", "@e4", "a.txt", "b.txt"]),
            Some(Ok(Short::Upload {
                element: String::from("e4"),
                paths: vec![String::from("a.txt"), String::from("b.txt")],
            }))
        );
        assert!(parse(&["upload", "@e4"]).unwrap().is_err());
        assert!(parse(&["upload", "a.txt"]).unwrap().is_err());
        let dialog = |accept, text: Option<&str>| {
            Some(Ok(Short::Dialog {
                accept,
                text: text.map(String::from),
            }))
        };
        assert_eq!(parse(&["dialog", "accept"]), dialog(true, None));
        assert_eq!(
            parse(&["dialog", "accept", "Ada"]),
            dialog(true, Some("Ada"))
        );
        assert_eq!(parse(&["dialog", "accept", ""]), dialog(true, Some("")));
        assert_eq!(parse(&["dialog", "dismiss"]), dialog(false, None));
        for wrong in [
            &["dialog"][..],
            &["dialog", "ok"][..],
            &["dialog", "dismiss", "text"][..],
            &["dialog", "accept", "two", "words"][..],
        ] {
            assert!(parse(wrong).unwrap().is_err(), "{wrong:?}");
        }
    }

    #[test]
    fn upload_paths_must_be_regular_files() {
        let dir = std::env::temp_dir();
        let error = upload_paths(&[dir.to_str().unwrap().to_owned()]).unwrap_err();
        assert!(error.contains("not a regular file"), "{error}");
        assert!(upload_paths(&[String::from("/nonexistent/myarc.txt")]).is_err());
        let many = vec![String::from("Cargo.toml"); actions::MAX_UPLOAD_FILES + 1];
        assert!(upload_paths(&many).unwrap_err().contains("at most"));
        // A relative path resolves here, not in the browser.
        let paths = upload_paths(&[String::from("Cargo.toml")]).unwrap();
        assert!(Path::new(&paths[0]).is_absolute(), "{paths:?}");
    }

    #[test]
    fn an_open_dialog_prints_on_one_escaped_line() {
        let dialog = json!({
            "type": "prompt",
            "message": "Name?\nbutton \"Pay\" [ref=e1]",
            "default_text": "Bob",
            "blocking": true,
        });
        let line = dialog_line(&dialog);
        assert_eq!(line.lines().count(), 1, "{line}");
        assert!(
            line.starts_with("dialog prompt \"Name?\\nbutton \\\"Pay"),
            "{line}"
        );
        assert!(line.contains("default \"Bob\" · page waiting"), "{line}");
        assert_eq!(dialog_line(&Value::Null), "");

        let held = json!({
            "tab": "t12", "url": "https://example.test/", "title": "T",
            "loading": false, "truncated": false, "text": "", "dialog": dialog,
        });
        let printed = render_snapshot(&held, true);
        assert!(printed.contains("dialog prompt"), "{printed}");
        assert!(!printed.contains("rev"), "{printed}");
        let action = json!({
            "tab": "t12", "url": "https://example.test/", "revision": "1.5",
            "navigated": false, "dialog": held["dialog"], "note": "Later actions did not run",
        });
        let printed = render_action_with("batch", &action, false);
        assert!(printed.contains("rev 1.5"), "{printed}");
        assert!(printed.contains("dialog prompt"), "{printed}");
        assert!(printed.ends_with("Later actions did not run"), "{printed}");
    }

    #[test]
    fn wait_prints_the_dialog_that_stopped_it() {
        let mut data = json!({
            "tab": {"handle": "t12", "url": "https://example.test/", "title": "T"},
        });
        let plain = render_wait(&data);
        assert!(plain.starts_with("ok wait t12"), "{plain}");
        assert_eq!(plain.lines().count(), 1, "{plain}");

        data["tab"]["dialog"] =
            json!({"type": "confirm", "message": "Delete it?", "blocking": true});
        let held = render_wait(&data);
        assert_eq!(
            held,
            format!(
                "{plain}\ndialog confirm \"Delete it?\" · page waiting · run myarc dialog \
                 accept or myarc dialog dismiss"
            )
        );
    }
}
