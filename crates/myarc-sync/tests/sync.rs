//! Runs real `myarc-sync` processes that sync over QUIC on this machine.
//!
//! Every process gets a relay URL nobody listens on, which also switches off
//! public address lookup, so the tests need no internet and publish nothing.

use std::fs;
use std::io::{BufRead, BufReader, Read, Write};
use std::os::unix::fs::PermissionsExt;
use std::path::{Path, PathBuf};
use std::process::{Child, ChildStdin, Command, ExitStatus, Stdio};
use std::sync::atomic::{AtomicU32, Ordering};
use std::sync::mpsc::{Receiver, channel};
use std::thread::JoinHandle;
use std::time::{Duration, Instant};

use serde_json::{Value, json};

const BIN: &str = env!("CARGO_BIN_EXE_myarc-sync");
const DEAD_RELAY: &str = "http://127.0.0.1:9";
const MAX_BYTES: usize = 8 * 1024 * 1024;
const PATIENCE: Duration = Duration::from_secs(60);

struct TempDir(PathBuf);

impl TempDir {
    fn new() -> Self {
        static NEXT: AtomicU32 = AtomicU32::new(0);
        let name = format!(
            "myarc-sync-test-{}-{}",
            std::process::id(),
            NEXT.fetch_add(1, Ordering::Relaxed)
        );
        let path = std::env::temp_dir().join(name);
        fs::create_dir(&path).unwrap();
        Self(path)
    }
}

impl Drop for TempDir {
    fn drop(&mut self) {
        fs::remove_dir_all(&self.0).ok();
    }
}

struct Device {
    child: Child,
    stdin: Option<ChildStdin>,
    events: Receiver<Value>,
    stderr: Option<JoinHandle<String>>,
    seen: Vec<Value>,
    next_id: u32,
}

impl Device {
    fn spawn(dir: &Path, name: &str, os: &str) -> Self {
        let mut child = Command::new(BIN)
            .args(["--data-dir", dir.to_str().unwrap()])
            .args(["--device-name", name, "--os", os])
            .args(["--relay-url", DEAD_RELAY])
            .stdin(Stdio::piped())
            .stdout(Stdio::piped())
            .stderr(Stdio::piped())
            .spawn()
            .unwrap();
        let stdout = BufReader::new(child.stdout.take().unwrap());
        let (sender, events) = channel();
        std::thread::spawn(move || {
            for line in stdout.lines() {
                let event = serde_json::from_str(&line.unwrap()).unwrap();
                if sender.send(event).is_err() {
                    break;
                }
            }
        });
        let mut stderr = child.stderr.take().unwrap();
        let stderr = std::thread::spawn(move || {
            let mut text = String::new();
            stderr.read_to_string(&mut text).unwrap();
            text
        });
        Self {
            stdin: child.stdin.take(),
            child,
            events,
            stderr: Some(stderr),
            seen: Vec::new(),
            next_id: 0,
        }
    }

    fn started(dir: &Path, name: &str, os: &str) -> (Self, String) {
        let mut device = Self::spawn(dir, name, os);
        let reply = device.ok(json!({"cmd": "start"}));
        assert_eq!(reply["has_doc"], true);
        let id = reply["node_id"].as_str().unwrap().to_owned();
        (device, id)
    }

    fn send_line(&mut self, line: &[u8]) {
        let stdin = self.stdin.as_mut().unwrap();
        stdin.write_all(line).unwrap();
        stdin.write_all(b"\n").unwrap();
        stdin.flush().unwrap();
    }

    /// Sends a command and returns its reply.
    fn call(&mut self, mut command: Value) -> Value {
        self.next_id += 1;
        let id = self.next_id.to_string();
        command["id"] = json!(id);
        self.send_line(command.to_string().as_bytes());
        self.wait("reply", |event| {
            event["type"] == "reply" && event["id"] == id.as_str()
        })
    }

    fn ok(&mut self, command: Value) -> Value {
        let reply = self.call(command);
        assert_eq!(reply["ok"], true, "{reply}");
        reply
    }

    fn refused(&mut self, command: Value) -> String {
        let reply = self.call(command);
        assert_eq!(reply["ok"], false, "{reply}");
        reply["error"].as_str().unwrap().to_owned()
    }

    fn ticket(&mut self) -> String {
        let reply = self.ok(json!({"cmd": "export_ticket"}));
        reply["ticket"].as_str().unwrap().to_owned()
    }

    fn next(&mut self, patience: Duration) -> Option<Value> {
        let event = self.events.recv_timeout(patience).ok()?;
        self.seen.push(event.clone());
        Some(event)
    }

    fn wait(&mut self, what: &str, matches: impl Fn(&Value) -> bool) -> Value {
        let deadline = Instant::now() + PATIENCE;
        while let Some(event) = self.next(deadline.saturating_duration_since(Instant::now())) {
            if matches(&event) {
                return event;
            }
        }
        let recent: Vec<_> = self.seen.iter().rev().take(8).map(brief).collect();
        panic!("no {what}; latest events first: {recent:#?}");
    }

    fn wait_remote(&mut self, kind: &str, payload: &str) -> Value {
        self.wait(kind, |event| {
            event["type"] == kind && event["json"] == payload
        })
    }

    fn wait_status(&mut self, state: &str, device_ids: &[&str]) -> Value {
        self.wait(&format!("{state} status"), |event| {
            event["type"] == "status"
                && event["state"] == state
                && device_ids.iter().all(|id| {
                    let devices = event["devices"].as_array().unwrap();
                    devices.iter().any(|device| device["node_id"] == *id)
                })
        })
    }

    /// Collects events for a while and returns the payload events so far.
    fn remote_events(&mut self, patience: Duration) -> Vec<Value> {
        let deadline = Instant::now() + patience;
        while self
            .next(deadline.saturating_duration_since(Instant::now()))
            .is_some()
        {}
        let is_remote = |event: &&Value| event["type"].as_str().unwrap().starts_with("remote_");
        self.seen.iter().filter(is_remote).cloned().collect()
    }

    /// Closes stdin and checks the exit deadline. Returns stderr.
    fn close(mut self) -> String {
        self.stdin = None;
        let status = self.wait_exit(Duration::from_secs(2));
        assert!(status.success());
        self.stderr.take().unwrap().join().unwrap()
    }

    fn wait_exit(&mut self, limit: Duration) -> ExitStatus {
        let start = Instant::now();
        loop {
            if let Some(status) = self.child.try_wait().unwrap() {
                return status;
            }
            assert!(start.elapsed() < limit, "still running after {limit:?}");
            std::thread::sleep(Duration::from_millis(10));
        }
    }
}

impl Drop for Device {
    fn drop(&mut self) {
        self.child.kill().ok();
        self.child.wait().ok();
    }
}

fn brief(event: &Value) -> String {
    event.to_string().chars().take(400).collect()
}

/// A valid JSON payload of exactly `len` bytes.
fn payload(len: usize) -> String {
    format!("\"{}\"", "x".repeat(len - 2))
}

#[test]
fn two_devices_sync_and_resume_after_restart() {
    let (dir_a, dir_b) = (TempDir::new(), TempDir::new());
    let (mut a, id_a) = Device::started(&dir_a.0, "Studio", "macos");
    a.wait_status("idle", &[&id_a]);
    let ticket = a.ticket();
    assert!(ticket.starts_with("doc"));

    let (mut b, id_b) = Device::started(&dir_b.0, "Laptop", "linux");
    assert_ne!(id_a, id_b);
    let joined = b.ok(json!({"cmd": "join_ticket", "ticket": ticket}));
    assert_eq!(joined["node_id"], id_b.as_str());

    let first = r#"{"spaces":["Work \"1\"","é"]}"#;
    a.ok(json!({"cmd": "push_workspace", "json": first}));
    a.ok(json!({"cmd": "push_settings", "json": r#"{"theme":"dark"}"#}));
    let from_a = b.wait_remote("remote_workspace", first);
    assert_eq!(from_a["author"].as_str().unwrap().len(), 64);
    assert!(from_a["timestamp_us"].as_u64().unwrap() > 1_700_000_000_000_000);
    if !b
        .seen
        .iter()
        .any(|event| event["type"] == "remote_settings")
    {
        b.wait_remote("remote_settings", r#"{"theme":"dark"}"#);
    }

    for (device, own) in [(&mut a, &id_a), (&mut b, &id_b)] {
        device.ok(json!({"cmd": "sync_now"}));
        let status = device.wait_status("synced", &[&id_a, &id_b]);
        assert_eq!(status["node_id"], own.as_str());
        assert_eq!(status["error"], "");
        assert!(status["last_sync_ms"].as_u64().unwrap() > 0);
        let devices = status["devices"].as_array().unwrap();
        assert_eq!(devices.len(), 2);
        for device in devices {
            let is_a = device["node_id"] == id_a.as_str();
            assert_eq!(device["name"], if is_a { "Studio" } else { "Laptop" });
            assert_eq!(device["os"], if is_a { "macos" } else { "linux" });
            assert_eq!(device["is_self"], device["node_id"] == own.as_str());
            assert!(device["updated_ms"].as_u64().unwrap() > 0);
        }
    }

    // Pushing back what just arrived is not a change, so it must not bounce.
    b.ok(json!({"cmd": "push_workspace", "json": first}));
    let second = r#"{"spaces":["Work","Home"]}"#;
    b.ok(json!({"cmd": "push_workspace", "json": second}));
    let from_b = a.wait_remote("remote_workspace", second);
    assert_ne!(from_b["author"], from_a["author"]);
    let events = a.remote_events(Duration::from_secs(1));
    assert_eq!(events, [from_b], "A saw its own writes or an echo");

    // A changes while B is off, and B picks it up without pairing again.
    let stderr_b = b.close();
    let third = r#"{"spaces":[]}"#;
    a.ok(json!({"cmd": "push_workspace", "json": third}));
    let (mut b, again) = Device::started(&dir_b.0, "Laptop", "linux");
    assert_eq!(again, id_b);
    b.wait_remote("remote_workspace", third);
    b.wait_status("synced", &[&id_a, &id_b]);

    // Now both restart, and a change made by A still arrives.
    let stderr_a = a.close();
    let stderr_b = stderr_b + &b.close();
    let (mut b, _) = Device::started(&dir_b.0, "Laptop", "linux");
    let (mut a, again) = Device::started(&dir_a.0, "Studio", "macos");
    assert_eq!(again, id_a);
    let fourth = r#"{"spaces":[4]}"#;
    a.ok(json!({"cmd": "push_workspace", "json": fourth}));
    let latest = b.wait_remote("remote_workspace", fourth);
    // Neither side repeats what it delivered before the restart.
    assert_eq!(b.remote_events(Duration::from_secs(1)), [latest]);
    assert_eq!(a.remote_events(Duration::ZERO), [] as [Value; 0]);

    for stderr in [stderr_a, stderr_b, a.close(), b.close()] {
        assert_eq!(stderr, "");
    }
}

#[test]
fn large_payloads_sync_and_oversized_ones_are_refused() {
    let (dir_a, dir_b) = (TempDir::new(), TempDir::new());
    let (mut a, _) = Device::started(&dir_a.0, "A", "macos");
    let ticket = a.ticket();
    let (mut b, _) = Device::started(&dir_b.0, "B", "linux");
    b.ok(json!({"cmd": "join_ticket", "ticket": ticket}));

    let line = json!({"id": "x", "cmd": "push_workspace", "json": payload(MAX_BYTES + 1)});
    a.send_line(line.to_string().as_bytes());
    let error = a.wait("error", |event| event["type"] == "error");
    assert_eq!(error["message"], "line exceeds the 8 MiB limit");

    // Fits in the command line but not in the event other devices would send.
    let envelope = json!({"id": "2", "cmd": "push_workspace", "json": ""});
    let edge = payload(MAX_BYTES - envelope.to_string().len() - 8);
    let error = a.refused(json!({"cmd": "push_workspace", "json": edge}));
    assert_eq!(error, "payload exceeds the 8 MiB limit");
    let error = a.refused(json!({"cmd": "push_settings", "json": "{"}));
    assert_eq!(error, "payload is not valid JSON");

    // The process keeps working, and the largest usable payload gets through.
    let large = payload(MAX_BYTES - 256);
    a.ok(json!({"cmd": "push_workspace", "json": large}));
    b.wait_remote("remote_workspace", &large);
    assert_eq!(b.remote_events(Duration::ZERO).len(), 1);
}

#[test]
fn leaving_forgets_the_document() {
    let (dir_a, dir_b) = (TempDir::new(), TempDir::new());
    let (mut a, _) = Device::started(&dir_a.0, "A", "macos");
    a.ok(json!({"cmd": "push_settings", "json": "1"}));
    let ticket = a.ticket();
    assert_eq!(
        a.refused(json!({"cmd": "join_ticket", "ticket": ticket})),
        "the ticket was exported by this device"
    );
    let (mut b, id_b) = Device::started(&dir_b.0, "B", "linux");
    b.ok(json!({"cmd": "join_ticket", "ticket": ticket}));
    b.wait_remote("remote_settings", "1");

    b.ok(json!({"cmd": "leave"}));
    let status = b.wait_status("idle", &[]);
    assert_eq!(status["devices"], json!([]));
    assert_eq!(
        b.refused(json!({"cmd": "push_settings", "json": "2"})),
        "no active document"
    );
    b.close();
    let state = fs::read_to_string(dir_b.0.join("state.json")).unwrap();
    let state: Value = serde_json::from_str(&state).unwrap();
    assert_eq!(state["namespace"], Value::Null);
    assert_eq!(state["peers"], json!([]));

    // A fresh document has a new key, and joining again pulls the content again.
    let (mut b, _) = Device::started(&dir_b.0, "B", "linux");
    b.wait_status("idle", &[&id_b]);
    assert_ne!(b.ticket()[..60], ticket[..60]);
    b.ok(json!({"cmd": "join_ticket", "ticket": ticket}));
    b.wait_remote("remote_settings", "1");
}

#[test]
fn hostile_devices_cannot_exceed_the_limits() {
    use iroh::{Endpoint, endpoint::presets, protocol::Router};
    use iroh_blobs::{BlobsProtocol, store::mem::MemStore};
    use iroh_docs::{DocTicket, protocol::Docs};
    use iroh_gossip::net::Gossip;

    let dir = TempDir::new();
    let (mut device, _) = Device::started(&dir.0, "A", "macos");
    let ticket: DocTicket = device.ticket().parse().unwrap();

    let runtime = tokio::runtime::Runtime::new().unwrap();
    let (_router, doc, author) = runtime.block_on(async {
        let endpoint = Endpoint::bind(presets::Minimal).await.unwrap();
        let blobs = MemStore::default();
        let gossip = Gossip::builder().spawn(endpoint.clone());
        let docs = Docs::memory()
            .spawn(endpoint.clone(), (*blobs).clone(), gossip.clone())
            .await
            .unwrap();
        let author = docs.author_default().await.unwrap();
        let doc = docs.import(ticket).await.unwrap();
        // Honest about being too large.
        doc.set_bytes(author, "workspace", payload(MAX_BYTES + 1))
            .await
            .unwrap();
        // Claims 10 bytes, but the content is far larger.
        let lie = blobs.add_bytes(payload(3 * MAX_BYTES)).await.unwrap();
        doc.set_hash(author, "settings", lie.hash, 10)
            .await
            .unwrap();
        // A forged record for a device that isn't one.
        doc.set_bytes(author, "devices/nobody", "{}").await.unwrap();
        let router = Router::builder(endpoint)
            .accept(iroh_blobs::ALPN, BlobsProtocol::new(&blobs, None))
            .accept(iroh_gossip::ALPN, gossip)
            .accept(iroh_docs::ALPN, docs)
            .spawn();
        (router, doc, author)
    });

    let error = device.wait("error", |event| event["type"] == "error");
    assert_eq!(error["message"], "remote workspace exceeds the 8 MiB limit");
    assert_eq!(
        device.remote_events(Duration::from_secs(4)),
        [] as [Value; 0]
    );
    let stored: u64 = walk(&dir.0.join("blobs"));
    assert!(stored < 2 * MAX_BYTES as u64, "{stored} bytes on disk");

    // Not JSON, then a good write from the same device.
    runtime
        .block_on(doc.set_bytes(author, "workspace", "docsecret"))
        .unwrap();
    let error = device.wait("error", |event| event["type"] == "error");
    assert_eq!(error["message"], "remote workspace is not valid JSON");
    runtime
        .block_on(doc.set_bytes(author, "workspace", "[1]"))
        .unwrap();
    device.wait_remote("remote_workspace", "[1]");
    let errors = device.seen.iter().filter(|event| event["type"] == "error");
    assert_eq!(errors.count(), 2, "an entry was reported more than once");
    let status = device.seen.iter().rfind(|event| event["type"] == "status");
    assert_eq!(status.unwrap()["devices"].as_array().unwrap().len(), 1);
}

/// Bytes allocated on disk under `path`, so sparse files count what they use.
fn walk(path: &Path) -> u64 {
    use std::os::unix::fs::MetadataExt;
    let entries = fs::read_dir(path).unwrap().map(|entry| entry.unwrap());
    entries
        .map(|entry| {
            let meta = entry.metadata().unwrap();
            if meta.is_dir() {
                walk(&entry.path())
            } else {
                meta.blocks() * 512
            }
        })
        .sum()
}

#[test]
fn commands_fail_cleanly_and_secrets_stay_out_of_the_output() {
    let dir = TempDir::new();
    let data = dir.0.join("new/profile");
    let mut device = Device::spawn(&data, "A", "macos");
    for cmd in ["export_ticket", "sync_now", "leave"] {
        assert_eq!(device.refused(json!({"cmd": cmd})), "sync is not started");
    }
    let reply = device.ok(json!({"cmd": "start"}));
    // Starting twice keeps the same document.
    assert_eq!(
        device.ok(json!({"cmd": "start"}))["node_id"],
        reply["node_id"]
    );

    let ticket = device.ticket();
    let broken = &ticket[..ticket.len() - 5];
    let error = device.refused(json!({"cmd": "join_ticket", "ticket": broken}));
    assert_eq!(error, "the ticket is not valid");
    assert_eq!(device.refused(json!({"cmd": ticket})), "unknown command");
    device
        .send_line(format!(r#"{{"id":"9","cmd":"join_ticket","ticket":["{ticket}"]}}"#).as_bytes());
    device.wait("error", |event| event["type"] == "error");
    device.send_line(b"\xff");
    device.wait("error", |event| event["type"] == "error");

    let key = fs::read(data.join("secret-key")).unwrap();
    let key: String = key.iter().map(|byte| format!("{byte:02x}")).collect();
    let mode = |path: &Path| fs::metadata(path).unwrap().permissions().mode() & 0o777;
    assert_eq!(mode(&data), 0o700);
    assert_eq!(mode(&data.join("secret-key")), 0o600);
    assert_eq!(mode(&data.join("state.json")), 0o600);

    // A second process on the same directory is refused, not corrupted.
    let mut second = Device::spawn(&data, "A", "macos");
    let error = second.refused(json!({"cmd": "start"}));
    assert!(error.contains("another myarc-sync"), "{error}");

    device.ok(json!({"cmd": "shutdown"}));
    assert!(device.wait_exit(Duration::from_secs(2)).success());
    let stderr = device.stderr.take().unwrap().join().unwrap();
    assert_eq!(stderr, "");
    let mut output = String::new();
    for event in &device.seen {
        assert!(!event.to_string().contains(&key));
        if event["ticket"].is_null() {
            output += &event.to_string();
        }
    }
    // The part of the ticket that holds the write key.
    assert!(!output.contains(&ticket[..60]));
}

#[test]
fn an_existing_data_dir_is_tightened_and_a_damaged_state_is_kept() {
    let dir = TempDir::new();
    fs::set_permissions(&dir.0, fs::Permissions::from_mode(0o755)).unwrap();
    fs::write(dir.0.join("state.json"), "{damaged").unwrap();
    let mut device = Device::spawn(&dir.0, "A", "linux");
    assert_eq!(device.wait_exit(PATIENCE).code(), Some(1));
    let stderr = device.stderr.take().unwrap().join().unwrap();
    assert!(
        stderr.contains("the sync state file is damaged"),
        "{stderr}"
    );
    let mode = fs::metadata(&dir.0).unwrap().permissions().mode();
    assert_eq!(mode & 0o777, 0o700);
    let state = fs::read_to_string(dir.0.join("state.json")).unwrap();
    assert_eq!(state, "{damaged");
}

#[test]
fn end_of_input_stops_the_process_in_time() {
    let dir = TempDir::new();
    // Before start, and with a sync running.
    Device::spawn(&dir.0, "A", "macos").close();
    let (device, _) = Device::started(&dir.0, "A", "macos");
    device.close();
    // Commands sent just before the end still run.
    let mut device = Device::spawn(&dir.0, "A", "macos");
    device.send_line(br#"{"id":"s","cmd":"start"}"#);
    device.send_line(br#"{"id":"p","cmd":"push_settings","json":"[7]"}"#);
    device.stdin = None;
    assert!(device.wait_exit(Duration::from_secs(2)).success());
    device.wait("reply", |event| event["id"] == "p" && event["ok"] == true);
}

#[test]
fn version_and_bad_arguments() {
    let version =
        option_env!("MYARC_VERSION").unwrap_or(concat!(env!("CARGO_PKG_VERSION"), "-dev"));
    let output = Command::new(BIN).arg("--version").output().unwrap();
    assert!(output.status.success());
    assert_eq!(
        String::from_utf8(output.stdout).unwrap(),
        format!("myarc-sync {version}\n")
    );

    let dir = TempDir::new();
    let data = dir.0.join("unused");
    let good = [
        "--data-dir",
        data.to_str().unwrap(),
        "--device-name",
        "A",
        "--os",
        "macos",
    ];
    let with = |at: usize, value: &'static str| {
        let mut args = good.to_vec();
        args[at] = value;
        args
    };
    for args in [
        vec![],
        good[..5].to_vec(),
        good[2..].to_vec(),
        with(0, "--nope"),
        with(3, " "),
        with(5, "windows"),
        [&good[..], &["--os", "linux"]].concat(),
        [&good[..], &["--relay-url", "ftp://relay.example"]].concat(),
    ] {
        let output = Command::new(BIN).args(&args).output().unwrap();
        assert_eq!(output.status.code(), Some(2), "{args:?}");
        assert!(output.stdout.is_empty());
    }
    assert!(!data.exists());
}
