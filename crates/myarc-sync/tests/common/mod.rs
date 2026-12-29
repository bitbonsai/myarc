//! Drives real `myarc-sync` processes over their stdio protocol.

// Every test binary uses a different part of this.
#![allow(dead_code)]

use std::fs;
use std::io::{BufRead, BufReader, Read, Write};
use std::net::Ipv4Addr;
use std::path::{Path, PathBuf};
use std::process::{Child, ChildStdin, Command, ExitStatus, Stdio};
use std::sync::atomic::{AtomicU32, Ordering};
use std::sync::mpsc::{Receiver, channel};
use std::thread::JoinHandle;
use std::time::{Duration, Instant};

use iroh_relay::server::{RelayConfig, Server, ServerConfig};
use serde_json::{Value, json};

pub const BIN: &str = env!("CARGO_BIN_EXE_myarc-sync");
pub const DEAD_RELAY: &str = "http://127.0.0.1:9";
pub const MAX_BYTES: usize = 8 * 1024 * 1024;
pub const PATIENCE: Duration = Duration::from_secs(60);

pub struct TempDir(pub PathBuf);

impl TempDir {
    pub fn new() -> Self {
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

pub struct Device {
    pub child: Child,
    pub stdin: Option<ChildStdin>,
    pub events: Receiver<Value>,
    pub stderr: Option<JoinHandle<String>>,
    pub seen: Vec<Value>,
    pub next_id: u32,
}

impl Device {
    /// Starts a process that stays off the local network.
    pub fn spawn(dir: &Path, name: &str, os: &str) -> Self {
        let relay = ["--relay-url", DEAD_RELAY];
        Self::spawn_with(
            dir,
            name,
            os,
            &[&relay[..], &["--no-lan-discovery"]].concat(),
        )
    }

    pub fn spawn_with(dir: &Path, name: &str, os: &str, args: &[&str]) -> Self {
        let mut child = Command::new(BIN)
            .args(["--data-dir", dir.to_str().unwrap()])
            .args(["--device-name", name, "--os", os])
            .args(args)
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

    pub fn started(dir: &Path, name: &str, os: &str) -> (Self, String) {
        let mut device = Self::spawn(dir, name, os);
        let id = device.start();
        (device, id)
    }

    /// Starts syncing and returns the device id.
    pub fn start(&mut self) -> String {
        let reply = self.ok(json!({"cmd": "start"}));
        assert_eq!(reply["has_doc"], true);
        reply["node_id"].as_str().unwrap().to_owned()
    }

    pub fn send_line(&mut self, line: &[u8]) {
        let stdin = self.stdin.as_mut().unwrap();
        stdin.write_all(line).unwrap();
        stdin.write_all(b"\n").unwrap();
        stdin.flush().unwrap();
    }

    /// Sends a command and returns its reply.
    pub fn call(&mut self, mut command: Value) -> Value {
        self.next_id += 1;
        let id = self.next_id.to_string();
        command["id"] = json!(id);
        self.send_line(command.to_string().as_bytes());
        self.wait("reply", |event| {
            event["type"] == "reply" && event["id"] == id.as_str()
        })
    }

    pub fn ok(&mut self, command: Value) -> Value {
        let reply = self.call(command);
        assert_eq!(reply["ok"], true, "{reply}");
        reply
    }

    pub fn refused(&mut self, command: Value) -> String {
        let reply = self.call(command);
        assert_eq!(reply["ok"], false, "{reply}");
        reply["error"].as_str().unwrap().to_owned()
    }

    pub fn ticket(&mut self) -> String {
        let reply = self.ok(json!({"cmd": "export_ticket"}));
        reply["ticket"].as_str().unwrap().to_owned()
    }

    pub fn next(&mut self, patience: Duration) -> Option<Value> {
        let event = self.events.recv_timeout(patience).ok()?;
        self.seen.push(event.clone());
        Some(event)
    }

    pub fn wait(&mut self, what: &str, matches: impl Fn(&Value) -> bool) -> Value {
        let deadline = Instant::now() + PATIENCE;
        while let Some(event) = self.next(deadline.saturating_duration_since(Instant::now())) {
            if matches(&event) {
                return event;
            }
        }
        let recent: Vec<_> = self.seen.iter().rev().take(8).map(brief).collect();
        panic!("no {what}; latest events first: {recent:#?}");
    }

    /// Like [`Self::wait`], but an event read by an earlier call counts too.
    pub fn wait_seen(&mut self, what: &str, matches: impl Fn(&Value) -> bool) -> Value {
        match self.seen.iter().find(|event| matches(event)) {
            Some(event) => event.clone(),
            None => self.wait(what, matches),
        }
    }

    pub fn wait_remote(&mut self, kind: &str, payload: &str) -> Value {
        self.wait(kind, |event| {
            event["type"] == kind && event["json"] == payload
        })
    }

    pub fn wait_status(&mut self, state: &str, device_ids: &[&str]) -> Value {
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
    pub fn remote_events(&mut self, patience: Duration) -> Vec<Value> {
        let deadline = Instant::now() + patience;
        while self
            .next(deadline.saturating_duration_since(Instant::now()))
            .is_some()
        {}
        let is_remote = |event: &&Value| event["type"].as_str().unwrap().starts_with("remote_");
        self.seen.iter().filter(is_remote).cloned().collect()
    }

    /// Closes stdin and checks the exit deadline. Returns stderr.
    pub fn close(self) -> String {
        self.close_within(Duration::from_secs(2))
    }

    pub fn close_within(mut self, limit: Duration) -> String {
        self.stdin = None;
        let status = self.wait_exit(limit);
        assert!(status.success());
        self.stderr.take().unwrap().join().unwrap()
    }

    pub fn wait_exit(&mut self, limit: Duration) -> ExitStatus {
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

/// A relay on this machine and the runtime it lives in.
pub struct Relay {
    pub url: String,
    _server: Server,
    _runtime: tokio::runtime::Runtime,
}

impl Relay {
    pub fn start() -> Self {
        let runtime = tokio::runtime::Runtime::new().unwrap();
        let mut config = ServerConfig::default();
        config.relay = Some(RelayConfig::new((Ipv4Addr::LOCALHOST, 0)));
        let server = runtime.block_on(Server::spawn(config)).unwrap();
        Self {
            url: format!("http://{}", server.http_addr().unwrap()),
            _server: server,
            _runtime: runtime,
        }
    }

    pub fn device(&self, dir: &TempDir, name: &str, ttl: &str) -> (Device, String) {
        let args = [
            "--relay-url",
            &self.url,
            "--no-lan-discovery",
            "--code-ttl",
            ttl,
        ];
        let mut device = Device::spawn_with(&dir.0, name, "linux", &args);
        let id = device.start();
        (device, id)
    }

    /// Starts a device that reaches others through this relay only, like one
    /// behind a firewall that drops whatever comes in directly.
    pub fn firewalled(&self, dir: &TempDir, name: &str) -> (Device, String) {
        let args = [
            "--relay-url",
            &self.url,
            "--no-lan-discovery",
            "--relay-only",
        ];
        let mut device = Device::spawn_with(&dir.0, name, "linux", &args);
        let id = device.start();
        (device, id)
    }
}

pub fn brief(event: &Value) -> String {
    event.to_string().chars().take(400).collect()
}
