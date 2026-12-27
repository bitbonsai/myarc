//! `myarc mcp install` and `myarc mcp status`: add this binary as an MCP
//! server to the config of each coding agent found in the home directory.
//!
//! These files belong to other programs and can hold tokens. Only the
//! `command` and `args` of the `myarc` entry are ever set: JSON is spliced as
//! text and TOML goes through `toml_edit`, so other servers, keys, order and
//! formatting stay. A file that doesn't parse is left alone, and messages
//! never quote a file's contents.

use std::fs::{self, OpenOptions, Permissions};
use std::io::{self, ErrorKind, Write};
use std::ops::Range;
use std::os::unix::fs::{OpenOptionsExt, PermissionsExt};
use std::path::{Path, PathBuf};
use std::process::ExitCode;

use serde_json::{Value, json};
use toml_edit::{Array, DocumentMut, InlineTable, Item, Table, TableLike};

use crate::{VERSION, output, print, write_line};

const SERVER: &str = "myarc";
const JSON_SERVERS: &str = "mcpServers";
const TOML_SERVERS: &str = "mcp_servers";
/// Largest config file read.
const MAX_CONFIG_BYTES: u64 = 64 * 1024 * 1024;

#[derive(Clone, Copy)]
enum Format {
    Json,
    Toml,
}

/// A coding agent, found by a file or directory it creates itself.
struct Harness {
    name: &'static str,
    label: &'static str,
    marker: PathBuf,
    config: PathBuf,
    format: Format,
}

impl Harness {
    fn detected(&self) -> bool {
        self.marker.exists()
    }
}

fn harnesses(home: &Path) -> [Harness; 4] {
    let codex = home.join(".codex");
    let cursor = home.join(".cursor");
    let antigravity = home.join(".gemini").join("antigravity");
    [
        Harness {
            name: "claude",
            label: "Claude Code",
            marker: home.join(".claude.json"),
            config: home.join(".claude.json"),
            format: Format::Json,
        },
        Harness {
            name: "codex",
            label: "Codex",
            config: codex.join("config.toml"),
            marker: codex,
            format: Format::Toml,
        },
        Harness {
            name: "cursor",
            label: "Cursor",
            config: cursor.join("mcp.json"),
            marker: cursor,
            format: Format::Json,
        },
        Harness {
            name: "antigravity",
            label: "Antigravity",
            config: antigravity.join("mcp_config.json"),
            marker: antigravity,
            format: Format::Json,
        },
    ]
}

/// Keys that name a remote server's address in one agent or another.
const URL_KEYS: [&str; 3] = ["url", "serverUrl", "httpUrl"];
const NOT_STDIO: &str = "its myarc entry uses a URL or a transport other than stdio; \
    remove or rename that entry, then run myarc mcp install";

/// The `myarc` entry a config holds.
#[derive(Debug, PartialEq)]
struct Entry {
    command: Option<String>,
    /// Whether `args` is exactly `["mcp"]`.
    serves_mcp: bool,
    /// Whether it has no URL and no `type` other than `stdio`.
    stdio: bool,
}

impl Entry {
    /// Whether this entry starts `command`, directly or through a symlink.
    fn is_current(&self, command: &str) -> bool {
        self.stdio
            && self.serves_mcp
            && self.command.as_deref().is_some_and(|configured| {
                configured == command
                    || (Path::new(configured).is_absolute()
                        && fs::canonicalize(configured).is_ok_and(|real| {
                            fs::canonicalize(command).is_ok_and(|ours| real == ours)
                        }))
            })
    }
}

#[derive(Debug, PartialEq)]
enum Change {
    Current,
    Added(String),
    Updated(String),
}

pub fn install(dry_run: bool) -> ExitCode {
    let (home, command) = match context() {
        Ok(context) => context,
        Err(message) => return fail(&message),
    };
    let (lines, errors) = install_all(&home, &command, dry_run);
    let printed = print(&lines.join("\n"));
    if errors.is_empty() {
        return printed;
    }
    for error in &errors {
        write_line(&mut io::stderr(), &format!("myarc: {error}"));
    }
    ExitCode::FAILURE
}

pub fn status(json_output: bool) -> ExitCode {
    match context() {
        Ok((home, command)) => print(&status_report(&home, &command, json_output)),
        Err(message) => fail(&message),
    }
}

fn fail(message: &str) -> ExitCode {
    write_line(&mut io::stderr(), &format!("myarc: {message}"));
    ExitCode::FAILURE
}

/// The home directory and the command to register: this binary with symlinks
/// resolved, so a link such as `~/.local/bin/myarc` may go away later.
fn context() -> Result<(PathBuf, String), String> {
    let home = std::env::var_os("HOME")
        .filter(|home| !home.is_empty())
        .ok_or("HOME is not set")?;
    let exe = std::env::current_exe()
        .and_then(fs::canonicalize)
        .map_err(|error| format!("can't find the path of this myarc binary: {error}"))?;
    let command = exe
        .into_os_string()
        .into_string()
        .map_err(|_| "the path of this myarc binary is not valid UTF-8")?;
    Ok((PathBuf::from(home), command))
}

/// Report lines for stdout and errors for stderr. One agent's broken config
/// doesn't stop the others.
fn install_all(home: &Path, command: &str, dry_run: bool) -> (Vec<String>, Vec<String>) {
    let mut lines = Vec::new();
    let mut errors = Vec::new();
    let mut detected = false;
    let mut changed = false;
    for harness in harnesses(home) {
        let label = harness.label;
        if !harness.detected() {
            lines.push(format!(
                "Skipped {label}: {} not found",
                harness.marker.display()
            ));
            continue;
        }
        detected = true;
        let config = harness.config.display();
        let (verb, preposition) = match install_one(&harness, command, dry_run) {
            Ok(Change::Current) => {
                lines.push(format!("{label} already has myarc in {config}"));
                continue;
            }
            Ok(Change::Added(_)) if dry_run => ("Would add", "to"),
            Ok(Change::Added(_)) => ("Added", "to"),
            Ok(Change::Updated(_)) if dry_run => ("Would update", "in"),
            Ok(Change::Updated(_)) => ("Updated", "in"),
            Err(error) => {
                errors.push(format!("{label}: {error}"));
                continue;
            }
        };
        changed = true;
        lines.push(format!("{verb} myarc {preposition} {label} ({config})"));
    }
    if changed {
        lines.push(format!("Entry: command {command:?}, args [\"mcp\"]"));
        lines.push(String::from(if dry_run {
            "Dry run: nothing was written"
        } else {
            "Restart the agent to load it"
        }));
    } else if !detected {
        lines.push(String::from("No supported agent was found"));
    }
    (lines, errors)
}

fn install_one(harness: &Harness, command: &str, dry_run: bool) -> Result<Change, String> {
    let path = &harness.config;
    let describe = |error: String| format!("{}: {error}", path.display());
    let original = read_config(path).map_err(describe)?;
    let text = original.as_deref().unwrap_or_default();
    let change = plan(harness.format, text, command).map_err(describe)?;
    if let Change::Added(updated) | Change::Updated(updated) = &change
        && !dry_run
    {
        write_config(path, original.as_deref(), updated).map_err(describe)?;
    }
    Ok(change)
}

fn plan(format: Format, text: &str, command: &str) -> Result<Change, String> {
    let existing = find_entry(format, text)?;
    if existing.as_ref().is_some_and(|entry| !entry.stdio) {
        return Err(String::from(NOT_STDIO));
    }
    if existing
        .as_ref()
        .is_some_and(|entry| entry.is_current(command))
    {
        return Ok(Change::Current);
    }
    let updated = match format {
        Format::Json => merge_json(text, command)?,
        Format::Toml => merge_toml(text, command)?,
    };
    Ok(if existing.is_some() {
        Change::Updated(updated)
    } else {
        Change::Added(updated)
    })
}

/// `None` when the file doesn't exist.
fn read_config(path: &Path) -> Result<Option<String>, String> {
    let meta = match fs::metadata(path) {
        Ok(meta) => meta,
        // A dangling symlink is not a missing file: creating one would
        // replace the link.
        Err(error)
            if error.kind() == ErrorKind::NotFound && fs::symlink_metadata(path).is_err() =>
        {
            return Ok(None);
        }
        Err(error) => return Err(format!("can't read it: {error}")),
    };
    if !meta.is_file() {
        return Err(String::from("not a regular file"));
    }
    if meta.len() > MAX_CONFIG_BYTES {
        return Err(format!("larger than {MAX_CONFIG_BYTES} bytes"));
    }
    fs::read_to_string(path)
        .map(Some)
        .map_err(|error| format!("can't read it: {error}"))
}

/// Replaces the file through a temporary one in the same directory, keeping
/// its mode and any symlink that leads to it.
fn write_config(path: &Path, original: Option<&str>, updated: &str) -> Result<(), String> {
    let (path, mode) = match original {
        Some(_) => {
            let real = fs::canonicalize(path).map_err(|error| error.to_string())?;
            let meta = fs::metadata(&real).map_err(|error| error.to_string())?;
            (real, meta.permissions().mode() & 0o7777)
        }
        None => (path.to_path_buf(), 0o600),
    };
    let dir = path.parent().ok_or("it has no parent directory")?;
    let suffix = output::random_suffix().map_err(|error| error.to_string())?;
    let temp = dir.join(format!(".myarc-mcp-{suffix}.tmp"));
    let written = (|| {
        let mut file = OpenOptions::new()
            .write(true)
            .create_new(true)
            .mode(0o600)
            .open(&temp)?;
        file.write_all(updated.as_bytes())?;
        file.set_permissions(Permissions::from_mode(mode))?;
        file.sync_all()
    })()
    .map_err(|error: io::Error| format!("can't write it: {error}"))
    .and_then(|()| {
        // A running agent may save its own config at any time.
        if read_config(&path)?.as_deref() != original {
            return Err(String::from("it changed while being updated; try again"));
        }
        fs::rename(&temp, &path).map_err(|error| format!("can't replace it: {error}"))
    });
    if written.is_err() {
        let _ = fs::remove_file(&temp);
    }
    written
}

fn status_report(home: &Path, command: &str, json_output: bool) -> String {
    let mut targets = Vec::new();
    let mut lines = vec![format!("myarc MCP server (command {command:?})")];
    for harness in harnesses(home) {
        let entry = if harness.detected() {
            read_config(&harness.config)
                .and_then(|text| find_entry(harness.format, text.as_deref().unwrap_or_default()))
                .map(Some)
        } else {
            Ok(None)
        };
        let mut configured = None;
        let mut error = None;
        let status = match entry {
            Ok(None) => "not detected",
            Ok(Some(None)) => "not installed",
            Ok(Some(Some(entry))) => {
                let current = entry.is_current(command);
                configured = entry.command;
                if !entry.stdio {
                    error = Some(String::from(NOT_STDIO));
                    "conflict"
                } else if current {
                    "installed (current)"
                } else {
                    "outdated"
                }
            }
            Err(message) => {
                error = Some(message);
                "unreadable"
            }
        };
        let path = harness.config.display().to_string();
        let mut line = format!("  {:<12} {status:<20} {path}", harness.name);
        if let Some(message) = &error {
            line.push_str(&format!(" ({message})"));
        } else if status == "outdated"
            && let Some(configured) = &configured
        {
            line.push_str(&format!(" (command {configured:?})"));
        }
        lines.push(line);
        targets.push(json!({
            "name": harness.name,
            "path": path,
            "status": status,
            "command": configured,
            "error": error,
        }));
    }
    if json_output {
        json!({ "version": VERSION, "command": command, "targets": targets }).to_string()
    } else {
        lines.join("\n")
    }
}

fn find_entry(format: Format, text: &str) -> Result<Option<Entry>, String> {
    match format {
        Format::Json => json_entry(&parse_json(text)?),
        Format::Toml => toml_entry(&parse_toml(text)?),
    }
}

fn not_a_table(key: &str) -> String {
    format!("{key} has an unexpected type")
}

// JSON

/// An empty file counts as an empty object.
fn parse_json(text: &str) -> Result<Value, String> {
    if text.trim().is_empty() {
        return Ok(json!({}));
    }
    let value: Value =
        serde_json::from_str(text).map_err(|error| format!("not valid JSON: {error}"))?;
    if value.is_object() {
        Ok(value)
    } else {
        Err(String::from("not a JSON object"))
    }
}

fn json_entry(root: &Value) -> Result<Option<Entry>, String> {
    let Some(servers) = root.get(JSON_SERVERS) else {
        return Ok(None);
    };
    let servers = servers
        .as_object()
        .ok_or_else(|| not_a_table(JSON_SERVERS))?;
    let Some(entry) = servers.get(SERVER) else {
        return Ok(None);
    };
    let entry = entry
        .as_object()
        .ok_or_else(|| not_a_table("mcpServers.myarc"))?;
    Ok(Some(Entry {
        command: entry
            .get("command")
            .and_then(Value::as_str)
            .map(str::to_owned),
        serves_mcp: entry.get("args") == Some(&json!(["mcp"])),
        stdio: !URL_KEYS.iter().any(|key| entry.contains_key(*key))
            && entry.get("type").is_none_or(|kind| kind == "stdio"),
    }))
}

/// Sets the entry in `text`, which [`json_entry`] accepted, and checks that
/// the result means the same as setting it in the parsed value.
fn merge_json(text: &str, command: &str) -> Result<String, String> {
    let mut expected = parse_json(text)?;
    expected[JSON_SERVERS][SERVER]["command"] = json!(command);
    expected[JSON_SERVERS][SERVER]["args"] = json!(["mcp"]);

    let mut merged = if text.trim().is_empty() {
        String::from("{}\n")
    } else {
        text.to_owned()
    };
    let root = skip_space(merged.as_bytes(), 0);
    let servers = ensure_object(&mut merged, root, JSON_SERVERS);
    let entry = ensure_object(&mut merged, servers, SERVER);
    set_member(&mut merged, entry, "command", &json!(command).to_string());
    set_member(&mut merged, entry, "args", r#"["mcp"]"#);

    if serde_json::from_str::<Value>(&merged).ok().as_ref() == Some(&expected) {
        Ok(merged)
    } else {
        Err(String::from("couldn't add myarc without changing the rest"))
    }
}

/// Where the object `key` starts inside the object at `object`, added empty
/// when missing.
fn ensure_object(text: &mut String, object: usize, key: &str) -> usize {
    if let Some(member) = find_member(text, object, key) {
        return member.value.start;
    }
    set_member(text, object, key, "{}");
    find_member(text, object, key).map_or(object, |member| member.value.start)
}

/// Replaces or appends one member of the object starting at `object`. A new
/// member follows the layout of the one before it.
fn set_member(text: &mut String, object: usize, key: &str, value: &str) {
    if let Some(member) = find_member(text, object, key) {
        text.replace_range(member.value, value);
        return;
    }
    let bytes = text.as_bytes();
    if let Some(last) = members(text, object).pop() {
        let mut gap = last.key.start;
        while bytes[gap - 1].is_ascii_whitespace() {
            gap -= 1;
        }
        let gap = text[gap..last.key.start].to_owned();
        let colon = if text[last.key.end..last.value.start].ends_with(':') {
            ":"
        } else {
            ": "
        };
        text.insert_str(last.value.end, &format!(",{gap}\"{key}\"{colon}{value}"));
        return;
    }
    let close = skip_space(bytes, object + 1);
    // A one-line file with content stays one line.
    let member = if text.trim_end().contains('\n') || text.trim() == "{}" {
        let line = text[..object].rfind('\n').map_or(0, |newline| newline + 1);
        let indent: String = text[line..object]
            .chars()
            .take_while(|c| matches!(c, ' ' | '\t'))
            .collect();
        let unit = if indent.starts_with('\t') { "\t" } else { "  " };
        format!("\n{indent}{unit}\"{key}\": {value}\n{indent}")
    } else {
        format!("\"{key}\":{value}")
    };
    text.replace_range(object + 1..close, &member);
}

struct Member {
    /// The key with its quotes.
    key: Range<usize>,
    value: Range<usize>,
}

/// The last member named `key`, the one parsers use when a key repeats.
fn find_member(text: &str, object: usize, key: &str) -> Option<Member> {
    members(text, object).into_iter().rfind(|member| {
        serde_json::from_str::<String>(&text[member.key.clone()]).is_ok_and(|name| name == key)
    })
}

/// The members of the object starting at `object`. `text` is valid JSON.
fn members(text: &str, object: usize) -> Vec<Member> {
    let bytes = text.as_bytes();
    let mut members = Vec::new();
    let mut at = skip_space(bytes, object + 1);
    while bytes.get(at) == Some(&b'"') {
        let key = at..value_end(bytes, at);
        let colon = skip_space(bytes, key.end);
        let start = skip_space(bytes, colon + 1);
        let value = start..value_end(bytes, start);
        at = skip_space(bytes, value.end);
        members.push(Member { key, value });
        if bytes.get(at) == Some(&b',') {
            at = skip_space(bytes, at + 1);
        }
    }
    members
}

fn skip_space(bytes: &[u8], mut at: usize) -> usize {
    while bytes.get(at).is_some_and(u8::is_ascii_whitespace) {
        at += 1;
    }
    at
}

/// The index just past the value starting at `at`.
fn value_end(bytes: &[u8], mut at: usize) -> usize {
    let mut depth = 0usize;
    while let Some(&byte) = bytes.get(at) {
        at += 1;
        match byte {
            b'"' => {
                while let Some(&byte) = bytes.get(at) {
                    at += if byte == b'\\' { 2 } else { 1 };
                    if byte == b'"' {
                        break;
                    }
                }
            }
            b'{' | b'[' => depth += 1,
            b'}' | b']' => depth = depth.saturating_sub(1),
            _ if depth > 0 => continue,
            // A number, true, false or null.
            _ => {
                while bytes.get(at).is_some_and(|&byte| {
                    !byte.is_ascii_whitespace() && !matches!(byte, b',' | b'}' | b']')
                }) {
                    at += 1;
                }
            }
        }
        if depth == 0 {
            break;
        }
    }
    at
}

// TOML

fn parse_toml(text: &str) -> Result<DocumentMut, String> {
    // The error's Display quotes the offending line, which may hold a token.
    text.parse::<DocumentMut>().map_err(|error| {
        let line = error
            .span()
            .and_then(|span| text.get(..span.start))
            .map_or(1, |before| before.matches('\n').count() + 1);
        format!("not valid TOML at line {line}")
    })
}

fn toml_entry(doc: &DocumentMut) -> Result<Option<Entry>, String> {
    let Some(servers) = doc.get(TOML_SERVERS) else {
        return Ok(None);
    };
    let servers = servers
        .as_table_like()
        .ok_or_else(|| not_a_table(TOML_SERVERS))?;
    let Some(entry) = servers.get(SERVER) else {
        return Ok(None);
    };
    let entry = entry
        .as_table_like()
        .ok_or_else(|| not_a_table("mcp_servers.myarc"))?;
    Ok(Some(Entry {
        command: entry
            .get("command")
            .and_then(Item::as_str)
            .map(str::to_owned),
        serves_mcp: entry
            .get("args")
            .and_then(Item::as_array)
            .is_some_and(|args| {
                args.len() == 1 && args.get(0).and_then(|arg| arg.as_str()) == Some("mcp")
            }),
        stdio: !URL_KEYS.iter().any(|key| entry.contains_key(key))
            && entry
                .get("type")
                .is_none_or(|kind| kind.as_str() == Some("stdio")),
    }))
}

fn merge_toml(text: &str, command: &str) -> Result<String, String> {
    let mut doc = parse_toml(text)?;
    let keep_args = toml_entry(&doc)?.is_some_and(|entry| entry.serves_mcp);
    let servers = doc.entry(TOML_SERVERS).or_insert_with(|| {
        let mut table = Table::new();
        // Print only [mcp_servers.myarc], not an empty [mcp_servers].
        table.set_implicit(true);
        Item::Table(table)
    });
    let inline = servers.is_value();
    let servers = servers
        .as_table_like_mut()
        .ok_or_else(|| not_a_table(TOML_SERVERS))?;
    if servers.get(SERVER).is_none() {
        let entry = if inline {
            toml_edit::value(InlineTable::new())
        } else {
            Item::Table(Table::new())
        };
        servers.insert(SERVER, entry);
    }
    let entry = servers
        .get_mut(SERVER)
        .and_then(Item::as_table_like_mut)
        .ok_or_else(|| not_a_table("mcp_servers.myarc"))?;
    set_toml(entry, "command", command.into());
    // Rewriting an array that is already right would drop comments inside it.
    if !keep_args {
        set_toml(entry, "args", Array::from_iter(["mcp"]).into());
    }

    let merged = doc.to_string();
    let entry = parse_toml(&merged).and_then(|doc| toml_entry(&doc))?;
    if entry.is_some_and(|entry| entry.serves_mcp && entry.command.as_deref() == Some(command)) {
        Ok(merged)
    } else {
        Err(String::from("couldn't add myarc without changing the rest"))
    }
}

/// Sets one key, keeping the spacing and comment around an existing value.
fn set_toml(table: &mut dyn TableLike, key: &str, mut value: toml_edit::Value) {
    if let Some(old) = table.get_mut(key).and_then(Item::as_value_mut) {
        *value.decor_mut() = old.decor().clone();
        *old = value;
    } else {
        table.insert(key, Item::Value(value));
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::sync::atomic::{AtomicUsize, Ordering};

    const COMMAND: &str = "/opt/myarc/helpers/myarc";

    /// A temporary home directory, removed on drop.
    struct Home(PathBuf);

    impl Home {
        fn new() -> Self {
            static NEXT: AtomicUsize = AtomicUsize::new(0);
            let n = NEXT.fetch_add(1, Ordering::Relaxed);
            let home =
                std::env::temp_dir().join(format!("myarc-mcp-install-{}-{n}", std::process::id()));
            let _ = fs::remove_dir_all(&home);
            fs::create_dir_all(&home).expect("create home");
            Self(home)
        }

        fn write(&self, path: &str, text: &str) -> PathBuf {
            let path = self.0.join(path);
            fs::create_dir_all(path.parent().expect("parent")).expect("create parent");
            fs::write(&path, text).expect("write config");
            path
        }

        fn read(&self, path: &str) -> String {
            fs::read_to_string(self.0.join(path)).expect("read config")
        }

        fn json(&self, path: &str) -> Value {
            serde_json::from_str(&self.read(path)).expect("config is JSON")
        }

        fn install(&self) -> Vec<String> {
            let (lines, errors) = install_all(&self.0, COMMAND, false);
            assert_eq!(errors, Vec::<String>::new());
            lines
        }

        /// The status of each agent, by name.
        fn status(&self, name: &str) -> Value {
            let report: Value =
                serde_json::from_str(&status_report(&self.0, COMMAND, true)).expect("JSON status");
            report["targets"]
                .as_array()
                .expect("targets")
                .iter()
                .find(|target| target["name"] == name)
                .expect("known agent")
                .clone()
        }
    }

    impl Drop for Home {
        fn drop(&mut self) {
            let _ = fs::remove_dir_all(&self.0);
        }
    }

    fn all_agents() -> Home {
        let home = Home::new();
        home.write(".claude.json", "{}");
        for dir in [".codex", ".cursor", ".gemini/antigravity"] {
            fs::create_dir_all(home.0.join(dir)).expect("create agent directory");
        }
        home
    }

    #[test]
    fn installs_into_every_detected_agent_and_is_idempotent() {
        let home = all_agents();
        home.install();
        let entry = json!({ "command": COMMAND, "args": ["mcp"] });
        let files = [
            ".claude.json",
            ".cursor/mcp.json",
            ".gemini/antigravity/mcp_config.json",
        ];
        for file in files {
            assert_eq!(
                home.json(file),
                json!({ "mcpServers": { "myarc": entry } }),
                "{file}"
            );
        }
        assert_eq!(
            home.read(".codex/config.toml"),
            format!("[mcp_servers.myarc]\ncommand = \"{COMMAND}\"\nargs = [\"mcp\"]\n")
        );
        assert_eq!(
            home.read(".cursor/mcp.json"),
            format!(
                "{{\n  \"mcpServers\": {{\n    \"myarc\": {{\n      \"command\": \"{COMMAND}\",\n      \"args\": [\"mcp\"]\n    }}\n  }}\n}}\n"
            )
        );

        let before: Vec<String> = files.iter().map(|file| home.read(file)).collect();
        let toml = home.read(".codex/config.toml");
        let lines = home.install();
        assert_eq!(lines.len(), 4, "{lines:?}");
        assert!(
            lines.iter().all(|line| line.contains("already has myarc")),
            "{lines:?}"
        );
        let after: Vec<String> = files.iter().map(|file| home.read(file)).collect();
        assert_eq!(before, after);
        assert_eq!(toml, home.read(".codex/config.toml"));
        for name in ["claude", "codex", "cursor", "antigravity"] {
            assert_eq!(home.status(name)["status"], "installed (current)", "{name}");
        }
    }

    #[test]
    fn missing_agents_are_skipped_and_nothing_is_created() {
        let home = Home::new();
        // Gemini without Antigravity is not a match.
        fs::create_dir_all(home.0.join(".gemini")).expect("create .gemini");
        let lines = home.install();
        assert_eq!(lines.len(), 5, "{lines:?}");
        assert!(lines[4].contains("No supported agent"), "{lines:?}");
        for path in [".claude.json", ".codex", ".cursor", ".gemini/antigravity"] {
            assert!(!home.0.join(path).exists(), "{path}");
        }
        assert_eq!(home.status("claude")["status"], "not detected");
    }

    #[test]
    fn dry_run_writes_nothing() {
        let home = all_agents();
        home.write(
            ".codex/config.toml",
            "[mcp_servers.myarc]\ncommand = \"x\"\n",
        );
        let (lines, errors) = install_all(&home.0, COMMAND, true);
        assert!(errors.is_empty(), "{errors:?}");
        assert!(lines[0].starts_with("Would add"), "{lines:?}");
        assert!(lines[1].starts_with("Would update"), "{lines:?}");
        assert!(lines.last().expect("lines").contains("nothing was written"));
        assert_eq!(home.read(".claude.json"), "{}");
        assert_eq!(
            home.read(".codex/config.toml"),
            "[mcp_servers.myarc]\ncommand = \"x\"\n"
        );
        assert!(!home.0.join(".cursor/mcp.json").exists());
    }

    #[test]
    fn json_keeps_other_servers_keys_order_and_layout() {
        let original = r#"{
    "zeta": 1.10,
    "big": 123456789012345678901234567890,
    "tricky": "}, \"mcpServers\": {\\",
    "projects": {"/a": {"mcpServers": {}}},
    "mcpServers": {
        "other": {
            "command": "npx",
            "env": {"TOKEN": "keep"}
        }
    },
    "alpha": [1, {"b": []}]
}
"#;
        let Ok(Change::Added(merged)) = plan(Format::Json, original, COMMAND) else {
            panic!("expected an added entry");
        };
        let inserted = format!(
            r#"            "env": {{"TOKEN": "keep"}}
        }},
        "myarc": {{
          "command": "{COMMAND}",
          "args": ["mcp"]
        }}
    }},"#
        );
        let expected = original.replace(
            "            \"env\": {\"TOKEN\": \"keep\"}\n        }\n    },",
            &inserted,
        );
        assert_eq!(merged, expected);
    }

    #[test]
    fn json_handles_minified_empty_and_repeated_keys() {
        for (original, expected) in [
            (
                r#"{"a":1}"#,
                r#"{"a":1,"mcpServers":{"myarc":{"command":"/m","args":["mcp"]}}}"#,
            ),
            (
                r#"{"mcpServers":{ },"a":[]}"#,
                r#"{"mcpServers":{"myarc":{"command":"/m","args":["mcp"]}},"a":[]}"#,
            ),
            (
                r#"{"mcpServers":{},"mcpServers":{"x":{}}}"#,
                r#"{"mcpServers":{},"mcpServers":{"x":{},"myarc":{"command":"/m","args":["mcp"]}}}"#,
            ),
        ] {
            assert_eq!(merge_json(original, "/m").as_deref(), Ok(expected));
        }
        let quoted = merge_json(" \n", "/a \"b\"/m").expect("empty file");
        assert_eq!(
            parse_json(&quoted).expect("valid")["mcpServers"]["myarc"]["command"],
            "/a \"b\"/m"
        );
    }

    #[test]
    fn updating_an_entry_keeps_its_other_settings() {
        let home = Home::new();
        home.write(
            ".claude.json",
            r#"{"mcpServers":{"myarc":{"args":["old"],"env":{"MYARC_MAX_INLINE_BYTES":"32768"}}}}"#,
        );
        home.write(
            ".codex/config.toml",
            "[mcp_servers.myarc]\ncommand = \"/old/myarc\" # mine\nargs = [\"mcp\"]\nstartup_timeout_sec = 20\n",
        );
        let claude = home.status("claude");
        assert_eq!(claude["status"], "outdated");
        assert_eq!(home.status("codex")["command"], "/old/myarc");

        let lines = home.install();
        assert!(lines[0].starts_with("Updated"), "{lines:?}");
        assert_eq!(
            home.json(".claude.json")["mcpServers"]["myarc"],
            json!({
                "command": COMMAND,
                "args": ["mcp"],
                "env": { "MYARC_MAX_INLINE_BYTES": "32768" },
            })
        );
        assert_eq!(
            home.read(".codex/config.toml"),
            format!(
                "[mcp_servers.myarc]\ncommand = \"{COMMAND}\" # mine\nargs = [\"mcp\"]\nstartup_timeout_sec = 20\n"
            )
        );
    }

    #[test]
    fn an_entry_with_another_transport_is_refused() {
        let json = |extra: &str| {
            format!(
                r#"{{"mcpServers":{{"myarc":{{"command":"{COMMAND}","args":["mcp"]{extra}}}}}}}"#
            )
        };
        for extra in [
            r#","url":"https://example.test""#,
            r#","serverUrl":"https://example.test""#,
            r#","type":"http""#,
            r#","type":"stdio","url":"https://example.test""#,
        ] {
            let error = plan(Format::Json, &json(extra), COMMAND).expect_err(extra);
            assert_eq!(error, NOT_STDIO);
        }
        assert_eq!(
            plan(Format::Json, &json(r#","type":"stdio""#), COMMAND),
            Ok(Change::Current)
        );

        let home = all_agents();
        let claude = r#"{"mcpServers":{"myarc":{"type":"http","url":"https://example.test"}}}"#;
        let codex = format!(
            "[mcp_servers.myarc]\nurl = \"https://example.test\"\ncommand = \"{COMMAND}\"\nargs = [\"mcp\"]\n"
        );
        home.write(".claude.json", claude);
        home.write(".codex/config.toml", &codex);
        let (_, errors) = install_all(&home.0, COMMAND, false);
        assert_eq!(errors.len(), 2, "{errors:?}");
        assert_eq!(home.read(".claude.json"), claude);
        assert_eq!(home.read(".codex/config.toml"), codex);
        for name in ["claude", "codex"] {
            assert_eq!(home.status(name)["status"], "conflict", "{name}");
        }
    }

    #[test]
    fn toml_args_that_are_already_right_keep_their_comments() {
        let original = "[mcp_servers.myarc]\ncommand = \"/old\"\nargs = [\n  # serve over stdio\n  \"mcp\", # keep\n]\n";
        assert_eq!(
            merge_toml(original, COMMAND),
            Ok(original.replace("/old", COMMAND))
        );
    }

    #[test]
    fn toml_keeps_comments_servers_and_tables() {
        let original = "# my config\nmodel = \"x\"   # fast\n\n[mcp_servers.other]\ncommand = \"npx\"\n\n[mcp_servers.other.env]\nTOKEN = \"keep\"\n\n[projects.\"/a\"]\ntrust_level = \"trusted\"\n";
        let merged = merge_toml(original, COMMAND).expect("merge");
        let table = format!("[mcp_servers.myarc]\ncommand = \"{COMMAND}\"\nargs = [\"mcp\"]\n");
        assert!(merged.contains(&table), "{merged}");
        assert_eq!(merged.replacen(&format!("\n{table}"), "", 1), original);

        let inline = merge_toml("mcp_servers = { a = { command = \"b\" } }\n", COMMAND)
            .expect("inline tables");
        let doc = parse_toml(&inline).expect("valid");
        assert_eq!(doc["mcp_servers"]["a"]["command"].as_str(), Some("b"));
        assert_eq!(
            doc["mcp_servers"]["myarc"]["command"].as_str(),
            Some(COMMAND)
        );
    }

    #[test]
    fn broken_configs_are_left_alone_and_never_quoted() {
        let home = all_agents();
        let broken = [
            (".claude.json", "{\"token\": \"hunter2\", // no\n}"),
            (".codex/config.toml", "ok = 1\ntoken = hunter2\n"),
            (".cursor/mcp.json", "{\"mcpServers\": [\"hunter2\"]}"),
        ];
        for (path, text) in broken {
            home.write(path, text);
        }
        let (lines, errors) = install_all(&home.0, COMMAND, false);
        assert_eq!(errors.len(), 3, "{errors:?}");
        assert!(errors[1].contains("line 2"), "{errors:?}");
        for (path, text) in broken {
            assert_eq!(home.read(path), text);
        }
        assert!(
            lines
                .iter()
                .any(|line| line.starts_with("Added myarc to Antigravity")),
            "{lines:?}"
        );
        assert_eq!(home.status("cursor")["status"], "unreadable");
        let report = status_report(&home.0, COMMAND, false);
        assert!(
            !format!("{errors:?}{lines:?}{report}").contains("hunter2"),
            "{report}"
        );
    }

    #[test]
    fn writing_keeps_the_mode_and_a_symlinked_config() {
        let home = Home::new();
        let real = home.write("dotfiles/claude.json", "{}");
        fs::set_permissions(&real, Permissions::from_mode(0o640)).expect("chmod");
        let link = home.0.join(".claude.json");
        std::os::unix::fs::symlink(&real, &link).expect("symlink");
        fs::create_dir_all(home.0.join(".cursor")).expect("create .cursor");
        home.install();

        assert!(link.is_symlink());
        assert_eq!(
            home.json("dotfiles/claude.json")["mcpServers"]["myarc"]["command"],
            COMMAND
        );
        let mode = |path: &Path| fs::metadata(path).expect("stat").permissions().mode() & 0o777;
        assert_eq!(mode(&real), 0o640);
        assert_eq!(mode(&home.0.join(".cursor/mcp.json")), 0o600);
        let leftovers = fs::read_dir(home.0.join("dotfiles")).expect("list").count();
        assert_eq!(leftovers, 1);
    }

    #[test]
    fn a_config_changed_meanwhile_is_not_overwritten() {
        let home = Home::new();
        let path = home.write(".claude.json", "{\"new\":1}");
        let error = write_config(&path, Some("{}"), "{\"mine\":1}").expect_err("stale original");
        assert!(error.contains("changed"), "{error}");
        assert_eq!(home.read(".claude.json"), "{\"new\":1}");
        assert_eq!(fs::read_dir(&home.0).expect("list").count(), 1);
    }

    #[test]
    fn a_command_linked_to_this_binary_is_current() {
        let home = Home::new();
        let binary = home.write("helpers/myarc", "");
        let link = home.0.join("myarc");
        std::os::unix::fs::symlink(&binary, &link).expect("symlink");
        let entry = |command: &Path| Entry {
            command: Some(command.display().to_string()),
            serves_mcp: true,
            stdio: true,
        };
        let command = binary.display().to_string();
        assert!(entry(&link).is_current(&command));
        assert!(!entry(Path::new("myarc")).is_current(&command));
        assert!(!entry(&home.0.join("gone")).is_current(&command));
    }
}
