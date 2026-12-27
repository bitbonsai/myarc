//! Runs the short commands against `myarc serve-local`, which has no pages
//! and answers the tab and page commands with an error. `MYARC_ECHO_REQUESTS`
//! makes each command write the request it sends, so these tests check that
//! the short commands build the right requests from the state file and flags.

use std::io::{BufRead, BufReader};
use std::os::unix::fs::PermissionsExt;
use std::path::{Path, PathBuf};
use std::process::{Child, Command, Output, Stdio};
use std::sync::Arc;
use std::sync::atomic::{AtomicBool, AtomicU32, Ordering};

use myarc_control::ipc::Server;
use myarc_control::{Outcome, Request, Response};
use serde_json::{Value, json};

/// A `serve-local` process whose control directory sits alone in a temp
/// directory, so the state file inside it is the test's own.
struct Stub {
    child: Child,
    base: PathBuf,
}

impl Stub {
    fn start() -> Self {
        static NEXT: AtomicU32 = AtomicU32::new(0);
        let n = NEXT.fetch_add(1, Ordering::Relaxed);
        let base = std::env::temp_dir().join(format!("mcs-{}-{n}", std::process::id()));
        let _ = std::fs::remove_dir_all(&base);
        std::fs::create_dir_all(&base).unwrap();
        let mut child = Command::new(env!("CARGO_BIN_EXE_myarc"))
            .arg("serve-local")
            .arg("--dir")
            .arg(base.join("control"))
            .stdin(Stdio::null())
            .stdout(Stdio::piped())
            .stderr(Stdio::inherit())
            .spawn()
            .expect("serve-local should start");
        let mut ready = String::new();
        BufReader::new(child.stdout.take().expect("stdout"))
            .read_line(&mut ready)
            .expect("serve-local should print a ready line");
        assert!(ready.contains("serving an in-memory workspace"), "{ready}");
        Self { child, base }
    }

    fn state_path(&self) -> PathBuf {
        self.base.join("control").join("cli-state.json")
    }

    fn write_state(&self, state: Value) {
        std::fs::write(self.state_path(), state.to_string()).unwrap();
    }

    fn state(&self) -> Value {
        state_at(&self.state_path())
    }

    fn myarc(&self, args: &[&str]) -> Output {
        self.myarc_env(args, &[])
    }

    fn myarc_env(&self, args: &[&str], envs: &[(&str, &str)]) -> Output {
        let mut command = Command::new(env!("CARGO_BIN_EXE_myarc"));
        command
            .args(args)
            .env("MYARC_CONTROL_DIR", self.base.join("control"))
            .env("MYARC_ECHO_REQUESTS", "1")
            .env_remove("MYARC_CLI_STATE_PATH");
        for (key, value) in envs {
            command.env(key, value);
        }
        command.output().expect("myarc should start")
    }
}

impl Drop for Stub {
    fn drop(&mut self) {
        let _ = self.child.kill();
        let _ = self.child.wait();
        // A test may have locked the control directory.
        let _ = std::fs::set_permissions(
            self.base.join("control"),
            std::fs::Permissions::from_mode(0o700),
        );
        let _ = std::fs::remove_dir_all(&self.base);
    }
}

fn state_at(path: &Path) -> Value {
    serde_json::from_slice(&std::fs::read(path).unwrap()).unwrap()
}

fn stderr(output: &Output) -> String {
    String::from_utf8(output.stderr.clone()).unwrap()
}

/// The `{command, params}` of each request the command echoed.
fn requests(output: &Output) -> Vec<Value> {
    stderr(output)
        .lines()
        .filter_map(|line| line.strip_prefix("request: "))
        .map(|text| {
            let request: Value = serde_json::from_str(text).unwrap();
            assert!(request["id"].as_str().unwrap().starts_with("cli-"));
            json!({ "command": request["command"], "params": request["params"] })
        })
        .collect()
}

/// Runs a command the stub answers with an error and returns its request.
fn sent(stub: &Stub, args: &[&str]) -> Value {
    let output = stub.myarc(args);
    assert_eq!(
        output.status.code(),
        Some(1),
        "{args:?}: {}",
        stderr(&output)
    );
    assert!(output.stdout.is_empty(), "{args:?}");
    let mut requests = requests(&output);
    assert_eq!(requests.len(), 1, "{args:?}");
    requests.remove(0)
}

/// A control endpoint that answers each command with `answer`, so a test can
/// stage answers `serve-local` never produces.
struct FakeBrowser {
    dir: PathBuf,
    stop: Arc<AtomicBool>,
    serve: Option<std::thread::JoinHandle<()>>,
}

impl FakeBrowser {
    fn start(answer: fn(&str) -> Outcome) -> Self {
        static NEXT: AtomicU32 = AtomicU32::new(1_000);
        let n = NEXT.fetch_add(1, Ordering::Relaxed);
        let dir = std::env::temp_dir().join(format!("mcf-{}-{n}", std::process::id()));
        let _ = std::fs::remove_dir_all(&dir);
        let server = Server::bind(&dir).unwrap();
        let stop = Arc::new(AtomicBool::new(false));
        let flag = Arc::clone(&stop);
        let serve = std::thread::spawn(move || {
            server
                .serve(
                    |request: Request| Response {
                        id: request.id,
                        command: request.command.clone(),
                        outcome: answer(&request.command),
                    },
                    &flag,
                )
                .unwrap();
        });
        Self {
            dir,
            stop,
            serve: Some(serve),
        }
    }

    fn myarc(&self, args: &[&str]) -> Output {
        Command::new(env!("CARGO_BIN_EXE_myarc"))
            .args(args)
            .env("MYARC_CONTROL_DIR", &self.dir)
            .env_remove("MYARC_CLI_STATE_PATH")
            .output()
            .expect("myarc should start")
    }
}

impl Drop for FakeBrowser {
    fn drop(&mut self) {
        self.stop.store(true, Ordering::Release);
        if let Some(serve) = self.serve.take() {
            let _ = serve.join();
        }
        let _ = std::fs::remove_dir_all(&self.dir);
    }
}

#[test]
fn a_quiet_open_whose_wait_fails_exits_non_zero() {
    let browser = FakeBrowser::start(|command| match command {
        "tab.open" => Outcome::Success {
            data: json!({
                "tab": { "handle": "t12", "url": "https://example.test/", "loading": true },
            }),
        },
        "page.wait" => Outcome::Timeout,
        other => panic!("unexpected {other}"),
    });
    let output = browser.myarc(&["open", "--quiet", "https://example.test/"]);
    assert_eq!(output.status.code(), Some(1), "{}", stderr(&output));
    let text = stderr(&output);
    assert!(text.contains("https://example.test/"), "{text}");
    assert!(text.contains("timeout"), "{text}");
    let printed = String::from_utf8_lossy(&output.stdout).into_owned();
    assert!(printed.contains("https://example.test/"), "{printed}");
}

#[test]
fn short_commands_build_registry_requests() {
    let stub = Stub::start();
    stub.write_state(json!({ "tab": "t12", "revision": "1.5" }));
    let cases = [
        (
            &["open", "https://example.test/"][..],
            json!({ "command": "tab.open", "params": { "url": "https://example.test/" } }),
        ),
        (
            &["snapshot", "-i"][..],
            json!({ "command": "page.snapshot", "params": { "tab": "t12" } }),
        ),
        (
            &["text"][..],
            json!({ "command": "page.text", "params": { "tab": "t12" } }),
        ),
        (
            &["text", "@e4"][..],
            json!({ "command": "page.text", "params": { "tab": "t12", "revision": "1.5", "ref": "e4" } }),
        ),
        (
            &["text", "@e4", "--offset", "4096", "--limit", "2048"][..],
            json!({ "command": "page.text", "params": { "tab": "t12", "revision": "1.5", "ref": "e4", "offset": 4096, "limit": 2048 } }),
        ),
        (
            &["click", "@e4"][..],
            json!({ "command": "page.click", "params": { "tab": "t12", "revision": "1.5", "ref": "e4" } }),
        ),
        (
            &["dblclick", "@e4"][..],
            json!({ "command": "page.dblclick", "params": { "tab": "t12", "revision": "1.5", "ref": "e4" } }),
        ),
        (
            &["hover", "e2"][..],
            json!({ "command": "page.hover", "params": { "tab": "t12", "revision": "1.5", "ref": "e2" } }),
        ),
        (
            &["focus", "@e1"][..],
            json!({ "command": "page.focus", "params": { "tab": "t12", "revision": "1.5", "ref": "e1" } }),
        ),
        (
            &["scrollintoview", "@e4"][..],
            json!({ "command": "page.scroll_into_view", "params": { "tab": "t12", "revision": "1.5", "ref": "e4" } }),
        ),
        (
            &["fill", "e1", "me@example.test"][..],
            json!({ "command": "page.fill", "params": { "tab": "t12", "revision": "1.5", "ref": "e1", "text": "me@example.test" } }),
        ),
        (
            &["fill", "e1", "--", "--dash"][..],
            json!({ "command": "page.fill", "params": { "tab": "t12", "revision": "1.5", "ref": "e1", "text": "--dash" } }),
        ),
        (
            &["select", "@e3", "Pro"][..],
            json!({ "command": "page.select", "params": { "tab": "t12", "revision": "1.5", "ref": "e3", "value": "Pro" } }),
        ),
        (
            &["press", "Enter"][..],
            json!({ "command": "page.press", "params": { "tab": "t12", "revision": "1.5", "key": "Enter" } }),
        ),
        (
            &["press", "Enter", "@e1"][..],
            json!({ "command": "page.press", "params": { "tab": "t12", "revision": "1.5", "key": "Enter", "ref": "e1" } }),
        ),
        (
            &["upload", "@e4", "/bin/sh"][..],
            json!({ "command": "page.upload", "params": { "tab": "t12", "revision": "1.5", "ref": "e4", "paths": ["/bin/sh"] } }),
        ),
        (
            &["dialog", "accept"][..],
            json!({ "command": "page.dialog", "params": { "tab": "t12", "action": "accept" } }),
        ),
        (
            &["dialog", "accept", "Ada Lovelace"][..],
            json!({ "command": "page.dialog", "params": { "tab": "t12", "action": "accept", "text": "Ada Lovelace" } }),
        ),
        (
            &["dialog", "dismiss"][..],
            json!({ "command": "page.dialog", "params": { "tab": "t12", "action": "dismiss" } }),
        ),
        (
            &["back"][..],
            json!({ "command": "tab.back", "params": { "tab": "t12" } }),
        ),
        (
            &["forward"][..],
            json!({ "command": "tab.forward", "params": { "tab": "t12" } }),
        ),
        (
            &["reload"][..],
            json!({ "command": "tab.reload", "params": { "tab": "t12" } }),
        ),
        (
            &["close"][..],
            json!({ "command": "tab.close", "params": { "tab": "t12" } }),
        ),
        (
            &["tabs"][..],
            json!({ "command": "tabs.list", "params": {} }),
        ),
        (
            &["click", "e4", "--tab", "t3", "--rev", "2.1"][..],
            json!({ "command": "page.click", "params": { "tab": "t3", "revision": "2.1", "ref": "e4" } }),
        ),
    ];
    for (args, expected) in cases {
        assert_eq!(sent(&stub, args), expected, "{args:?}");
    }
    // Errors leave the state alone.
    assert_eq!(stub.state()["tab"], "t12");
    assert_eq!(stub.state()["revision"], "1.5");
}

#[test]
fn quiet_keeps_the_outline_out_and_the_snapshot_shared() {
    let stub = Stub::start();
    stub.write_state(json!({ "tab": "t12", "revision": "1.5" }));
    assert_eq!(
        sent(&stub, &["click", "@e4", "-q"]),
        json!({ "command": "page.click", "params": { "tab": "t12", "revision": "1.5", "ref": "e4", "quiet": true } })
    );
    assert_eq!(
        sent(&stub, &["fill", "@e1", "hi", "--quiet"]),
        json!({ "command": "page.fill", "params": { "tab": "t12", "revision": "1.5", "ref": "e1", "text": "hi", "quiet": true } })
    );
    // Without the flag nothing changes.
    assert_eq!(
        sent(&stub, &["click", "@e4"]),
        json!({ "command": "page.click", "params": { "tab": "t12", "revision": "1.5", "ref": "e4" } })
    );
}

#[test]
fn batch_sends_one_request_of_quiet_actions() {
    let stub = Stub::start();
    stub.write_state(json!({ "tab": "t12", "revision": "1.5" }));
    assert_eq!(
        sent(
            &stub,
            &[
                "batch",
                r#"[{"action":"fill","ref":"@e1","text":"hi"},{"action":"click","ref":"@e4"}]"#,
            ]
        ),
        json!({
            "command": "page.batch",
            "params": {
                "tab": "t12",
                "revision": "1.5",
                "actions": [
                    { "action": "fill", "ref": "e1", "text": "hi" },
                    { "action": "click", "ref": "e4" },
                ],
                "quiet": false,
            },
        })
    );
    // -q passes through, so the batch's own answer has no outline either.
    assert_eq!(
        sent(
            &stub,
            &["batch", r#"[{"action":"click","ref":"@e4"}]"#, "-q"]
        )["params"]["quiet"],
        true
    );
}

#[test]
fn batch_takes_one_json_array_and_nothing_else() {
    let stub = Stub::start();
    for args in [
        &["batch"][..],
        &["batch", "not json"][..],
        &["batch", r#"{"action":"click","ref":"@e4"}"#][..],
        &["batch", r#"[{"action":"click","ref":"@e4"}]"#, "extra"][..],
    ] {
        let output = stub.myarc(args);
        assert_eq!(output.status.code(), Some(2), "{args:?}");
        assert!(requests(&output).is_empty(), "{args:?}");
    }
}

#[test]
fn show_brings_the_agent_space_to_the_front_in_the_stub() {
    let stub = Stub::start();
    let output = stub.myarc(&["show"]);
    assert_eq!(output.status.code(), Some(0), "{}", stderr(&output));
    assert_eq!(
        String::from_utf8_lossy(&output.stdout),
        "ok show \"Agent\" · sidebar and window in front\n"
    );
    assert_eq!(
        requests(&output),
        [json!({ "command": "space.show_agent", "params": {} })]
    );
    let listed = stub.myarc(&["run", "space.list", "--json"]);
    assert_eq!(listed.status.code(), Some(0), "{}", stderr(&listed));
    let response: Value = serde_json::from_slice(&listed.stdout).unwrap();
    let selected = response["data"]["spaces"]
        .as_array()
        .unwrap()
        .iter()
        .find(|space| space["selected"] == true)
        .expect("a selected Space");
    assert_eq!(selected["agent"], true);
}

#[test]
fn use_sets_the_tab_and_actions_need_a_revision() {
    let stub = Stub::start();
    let output = stub.myarc(&["use", "t7"]);
    assert_eq!(output.status.code(), Some(0), "{}", stderr(&output));
    assert_eq!(String::from_utf8_lossy(&output.stdout), "current tab t7\n");
    assert!(requests(&output).is_empty());
    let mode = std::fs::metadata(stub.state_path())
        .unwrap()
        .permissions()
        .mode();
    assert_eq!(mode & 0o777, 0o600);
    assert_eq!(stub.state()["tab"], "t7");
    assert_eq!(stub.state()["revision"], Value::Null);

    assert_eq!(
        sent(&stub, &["snapshot"]),
        json!({ "command": "page.snapshot", "params": { "tab": "t7" } })
    );
    let output = stub.myarc(&["click", "@e4"]);
    assert_eq!(output.status.code(), Some(2));
    assert!(stderr(&output).contains("no revision for t7; run myarc snapshot"));
    assert!(requests(&output).is_empty());
}

#[test]
fn usage_errors_send_nothing() {
    let stub = Stub::start();
    for args in [
        &["click", "@e4"][..],
        &["back"][..],
        &["click", "4"][..],
        &["hover", "4"][..],
        &["dblclick", "e4", "extra"][..],
        &["focus"][..],
        &["scrollintoview", "ref=e4"][..],
        &["click", "@e4", "extra"][..],
        &["upload", "@e4"][..],
        &["dialog"][..],
        &["dialog", "maybe"][..],
        &["dialog", "dismiss", "text"][..],
        &["use", "12"][..],
        &["snapshot", "--tab", "x"][..],
        &["snapshot", "--rev", "latest"][..],
        &["text", "--offset"][..],
        &["text", "--limit", "lots"][..],
        &["click", "@e4", "--offset", "1"][..],
        &["run", "space.list", "--tab", "t1"][..],
        &["open", "https://example.test/", "--local"][..],
    ] {
        let output = stub.myarc(args);
        assert_eq!(output.status.code(), Some(2), "{args:?}");
        assert!(stderr(&output).contains("Usage:"), "{args:?}");
        assert!(requests(&output).is_empty(), "{args:?}");
    }
    let output = stub.myarc(&["click", "@e4"]);
    assert!(stderr(&output).contains("no current tab"));
}

#[test]
fn json_prints_the_raw_response() {
    let stub = Stub::start();
    let output = stub.myarc(&["open", "https://example.test/", "--json"]);
    assert_eq!(output.status.code(), Some(1));
    let response: Value = serde_json::from_slice(&output.stdout).unwrap();
    assert_eq!(response["command"], "tab.open");
    assert_ne!(response["status"], "success");
}

#[test]
fn short_commands_without_a_browser_exit_3() {
    let base = std::env::temp_dir().join(format!("mcs-none-{}", std::process::id()));
    for args in [&["open", "https://example.test/"][..], &["tabs"][..]] {
        let output = Command::new(env!("CARGO_BIN_EXE_myarc"))
            .args(args)
            .env("MYARC_CONTROL_DIR", base.join("control"))
            .output()
            .unwrap();
        assert_eq!(output.status.code(), Some(3), "{args:?}");
        let text = stderr(&output);
        assert!(text.starts_with("myarc: myArc isn't running"), "{text}");
        assert!(text.contains("myarc --help"), "{text}");
        assert!(text.contains("Unattended runs"), "{text}");
    }
    assert!(!base.exists());
}

#[test]
fn a_state_file_outside_a_read_only_control_dir_persists() {
    let stub = Stub::start();
    let control = stub.base.join("control");
    std::fs::set_permissions(&control, std::fs::Permissions::from_mode(0o500)).unwrap();

    // Without an override the read-only control directory can't hold the state.
    let output = stub.myarc(&["use", "t1"]);
    assert_eq!(output.status.code(), Some(1), "{}", stderr(&output));
    assert!(
        stderr(&output).contains("can't save"),
        "{}",
        stderr(&output)
    );

    let flag_path = stub.base.join("flag-state").join("cli-state.json");
    let output = stub.myarc(&["use", "t2", "--state-file", flag_path.to_str().unwrap()]);
    assert_eq!(output.status.code(), Some(0), "{}", stderr(&output));
    assert!(stderr(&output).is_empty(), "{}", stderr(&output));
    assert_eq!(state_at(&flag_path)["tab"], "t2");
    let mode = std::fs::metadata(&flag_path).unwrap().permissions().mode() & 0o777;
    assert_eq!(mode, 0o600);
    let mode = std::fs::metadata(flag_path.parent().unwrap())
        .unwrap()
        .permissions()
        .mode()
        & 0o777;
    assert_eq!(mode, 0o700);

    let env_path = stub.base.join("env-state").join("cli-state.json");
    let output = stub.myarc_env(
        &["use", "t3"],
        &[("MYARC_CLI_STATE_PATH", env_path.to_str().unwrap())],
    );
    assert_eq!(output.status.code(), Some(0), "{}", stderr(&output));
    assert!(stderr(&output).is_empty(), "{}", stderr(&output));
    assert_eq!(state_at(&env_path)["tab"], "t3");

    // The stored tab and revision are read back from the override path.
    std::fs::write(&flag_path, r#"{"tab":"t12","revision":"1.5"}"#).unwrap();
    let output = stub.myarc(&["click", "@e4", "--state-file", flag_path.to_str().unwrap()]);
    assert_eq!(output.status.code(), Some(1), "{}", stderr(&output));
    assert_eq!(
        requests(&output)[0]["params"],
        json!({ "tab": "t12", "revision": "1.5", "ref": "e4" })
    );

    // The flag wins over the environment variable.
    let output = stub.myarc_env(
        &["use", "t4", "--state-file", flag_path.to_str().unwrap()],
        &[("MYARC_CLI_STATE_PATH", env_path.to_str().unwrap())],
    );
    assert_eq!(output.status.code(), Some(0), "{}", stderr(&output));
    assert_eq!(state_at(&flag_path)["tab"], "t4");
    assert_eq!(state_at(&env_path)["tab"], "t3");

    std::fs::set_permissions(&control, std::fs::Permissions::from_mode(0o700)).unwrap();
}

#[test]
fn unusable_state_paths_are_errors_not_fallbacks() {
    let stub = Stub::start();

    let output = stub.myarc(&["use", "t1", "--state-file", ""]);
    assert_eq!(output.status.code(), Some(1), "{}", stderr(&output));
    assert!(
        stderr(&output).contains("--state-file needs a path"),
        "{}",
        stderr(&output)
    );

    let directory = stub.base.join("a-directory");
    std::fs::create_dir_all(&directory).unwrap();
    std::fs::set_permissions(&directory, std::fs::Permissions::from_mode(0o700)).unwrap();
    let output = stub.myarc(&["use", "t1", "--state-file", directory.to_str().unwrap()]);
    assert_eq!(output.status.code(), Some(1), "{}", stderr(&output));
    assert!(
        stderr(&output).contains("is a directory"),
        "{}",
        stderr(&output)
    );

    let locked = stub.base.join("locked");
    std::fs::create_dir_all(&locked).unwrap();
    std::fs::set_permissions(&locked, std::fs::Permissions::from_mode(0o500)).unwrap();
    let locked_path = locked.join("cli-state.json");
    let output = stub.myarc(&["use", "t1", "--state-file", locked_path.to_str().unwrap()]);
    assert_eq!(output.status.code(), Some(1), "{}", stderr(&output));
    assert!(
        stderr(&output).contains("not writable"),
        "{}",
        stderr(&output)
    );

    let output = stub.myarc_env(
        &["use", "t1"],
        &[("MYARC_CLI_STATE_PATH", locked_path.to_str().unwrap())],
    );
    assert_eq!(output.status.code(), Some(1), "{}", stderr(&output));
    assert!(
        stderr(&output).contains("MYARC_CLI_STATE_PATH"),
        "{}",
        stderr(&output)
    );

    // No silent fallback: the control directory's state file stays absent.
    assert!(!stub.state_path().exists());
    std::fs::set_permissions(&locked, std::fs::Permissions::from_mode(0o700)).unwrap();
}

#[test]
fn a_planted_state_symlink_leaves_its_target_alone() {
    let stub = Stub::start();
    let victim = stub.base.join("victim");
    std::fs::write(&victim, "precious").unwrap();
    std::fs::set_permissions(&victim, std::fs::Permissions::from_mode(0o644)).unwrap();
    std::os::unix::fs::symlink(&victim, stub.state_path()).unwrap();
    let output = stub.myarc(&["use", "t1"]);
    assert_eq!(output.status.code(), Some(0), "{}", stderr(&output));
    assert!(
        stderr(&output).contains("is a symlink"),
        "{}",
        stderr(&output)
    );
    assert_eq!(std::fs::read_to_string(&victim).unwrap(), "precious");
    let mode = std::fs::metadata(&victim).unwrap().permissions().mode();
    assert_eq!(mode & 0o777, 0o644);
    let meta = std::fs::symlink_metadata(stub.state_path()).unwrap();
    assert!(meta.file_type().is_file());
    assert_eq!(stub.state()["tab"], "t1");
}

/// A stand-in browser that answers `page.text` and `page.snapshot` with one
/// long page, so output-file tests can compare against what stdout holds.
struct Browser {
    base: PathBuf,
    control: PathBuf,
    stop: std::sync::Arc<std::sync::atomic::AtomicBool>,
    thread: Option<std::thread::JoinHandle<()>>,
}

impl Browser {
    fn start(text: String) -> Self {
        static NEXT: AtomicU32 = AtomicU32::new(0);
        let n = NEXT.fetch_add(1, Ordering::Relaxed);
        let base = std::env::temp_dir().join(format!("mcb-{}-{n}", std::process::id()));
        let control = base.join("control");
        let _ = std::fs::remove_dir_all(&base);
        let server = myarc_control::ipc::Server::bind(&control).unwrap();
        let state_path = control.join("cli-state.json");
        std::fs::write(&state_path, r#"{"tab":"t12","revision":"1.5"}"#).unwrap();
        std::fs::set_permissions(&state_path, std::fs::Permissions::from_mode(0o600)).unwrap();
        let stop = std::sync::Arc::new(std::sync::atomic::AtomicBool::new(false));
        let thread_stop = stop.clone();
        let thread = std::thread::spawn(move || {
            server
                .serve(
                    move |request| {
                        let data = match request.command.as_str() {
                            "page.text" => json!({
                                "tab": "t12",
                                "title": "Long page",
                                "url": "https://example.test/long",
                                "total_bytes": text.len(),
                                "offset": 0,
                                "text": text,
                                "truncated": false,
                            }),
                            _ => json!({
                                "tab": "t12",
                                "revision": "1.5",
                                "title": "Long page",
                                "url": "https://example.test/long",
                                "loading": false,
                                "truncated": false,
                                "text": text,
                            }),
                        };
                        myarc_control::Response {
                            id: request.id.clone(),
                            command: request.command.clone(),
                            outcome: myarc_control::Outcome::Success { data },
                        }
                    },
                    &thread_stop,
                )
                .unwrap();
        });
        Self {
            base,
            control,
            stop,
            thread: Some(thread),
        }
    }

    fn myarc(&self, args: &[&str]) -> Output {
        self.myarc_env(args, &[])
    }

    fn myarc_env(&self, args: &[&str], envs: &[(&str, &str)]) -> Output {
        let mut command = Command::new(env!("CARGO_BIN_EXE_myarc"));
        command
            .args(args)
            .env("MYARC_CONTROL_DIR", &self.control)
            .env("MYARC_ECHO_REQUESTS", "1")
            .env_remove("MYARC_CLI_STATE_PATH")
            .env_remove("MYARC_SCRATCH_DIR")
            .env_remove("MYARC_MAX_INLINE_BYTES");
        for (key, value) in envs {
            command.env(key, value);
        }
        command.output().expect("myarc should start")
    }
}

impl Drop for Browser {
    fn drop(&mut self) {
        self.stop.store(true, Ordering::Release);
        if let Some(thread) = self.thread.take() {
            let _ = thread.join();
        }
        let _ = std::fs::remove_dir_all(&self.base);
    }
}

fn long_text() -> String {
    let mut text = String::new();
    for i in 0..20_000 {
        text.push_str(&format!("line {i} of a long page\n"));
    }
    text
}

#[test]
fn output_files_hold_the_exact_stdout_bytes() {
    let text = long_text();
    let browser = Browser::start(text.clone());
    let direct = browser.myarc(&["text"]);
    assert_eq!(direct.status.code(), Some(0), "{}", stderr(&direct));
    assert!(direct.stdout.len() > 400_000, "{}", direct.stdout.len());

    let path = browser.base.join("page.txt");
    let saved = browser.myarc(&["text", "-o", path.to_str().unwrap()]);
    assert_eq!(saved.status.code(), Some(0), "{}", stderr(&saved));
    assert_eq!(
        std::fs::read(&path).unwrap(),
        direct.stdout,
        "byte for byte"
    );
    let confirmation = String::from_utf8_lossy(&saved.stdout);
    assert!(
        confirmation.starts_with(&format!(
            "ok page.text {} ({} bytes, ",
            path.display(),
            direct.stdout.len()
        )),
        "{confirmation}"
    );
    assert!(confirmation.ends_with(" lines)\n"), "{confirmation}");
    let mode = std::fs::metadata(&path).unwrap().permissions().mode() & 0o777;
    assert_eq!(mode, 0o600);

    let snapshot = browser.myarc(&["snapshot"]);
    assert_eq!(snapshot.status.code(), Some(0), "{}", stderr(&snapshot));
    let snapshot_path = browser.base.join("snapshot.txt");
    let saved = browser.myarc(&["snapshot", "-o", snapshot_path.to_str().unwrap()]);
    assert_eq!(saved.status.code(), Some(0), "{}", stderr(&saved));
    assert_eq!(
        std::fs::read(&snapshot_path).unwrap(),
        snapshot.stdout,
        "byte for byte"
    );

    // --json saves the whole response, readable back as one JSON value.
    let json_path = browser.base.join("page.json");
    let saved = browser.myarc(&["text", "--json", "-o", json_path.to_str().unwrap()]);
    assert_eq!(saved.status.code(), Some(0), "{}", stderr(&saved));
    let response: Value = serde_json::from_slice(&std::fs::read(&json_path).unwrap()).unwrap();
    assert_eq!(response["command"], "page.text");
    assert_eq!(response["status"], "success");
    assert_eq!(response["data"]["text"].as_str().unwrap(), text);
}

#[test]
fn output_files_refuse_to_overwrite_without_force() {
    let browser = Browser::start(String::from("page text"));
    let direct = browser.myarc(&["text"]);
    assert_eq!(direct.status.code(), Some(0), "{}", stderr(&direct));

    let path = browser.base.join("page.txt");
    std::fs::write(&path, "keep").unwrap();
    let refused = browser.myarc(&["text", "-o", path.to_str().unwrap()]);
    assert_eq!(refused.status.code(), Some(1), "{}", stderr(&refused));
    assert!(refused.stdout.is_empty());
    let text = stderr(&refused);
    assert!(text.contains("already exists"), "{text}");
    assert!(text.contains("--force"), "{text}");
    assert!(requests(&refused).is_empty(), "no request before refusal");
    assert_eq!(std::fs::read_to_string(&path).unwrap(), "keep");

    let forced = browser.myarc(&["text", "-o", path.to_str().unwrap(), "--force"]);
    assert_eq!(forced.status.code(), Some(0), "{}", stderr(&forced));
    assert_eq!(std::fs::read(&path).unwrap(), direct.stdout);

    // A directory is never a target, and a missing parent names the cause.
    let failed = browser.myarc(&["text", "-o", browser.base.to_str().unwrap()]);
    assert_eq!(failed.status.code(), Some(1));
    assert!(
        stderr(&failed).contains("is a directory"),
        "{}",
        stderr(&failed)
    );

    let missing = browser.base.join("missing").join("page.txt");
    let failed = browser.myarc(&["text", "-o", missing.to_str().unwrap()]);
    assert_eq!(failed.status.code(), Some(1));
    assert!(failed.stdout.is_empty());
    assert!(
        stderr(&failed).contains("create the directory first"),
        "{}",
        stderr(&failed)
    );
    assert!(!missing.exists());
}

/// The scratchpad a `MYARC_MAX_INLINE_BYTES` test spools into.
fn scratch(base: &Path) -> PathBuf {
    base.join("scratch")
}

#[test]
fn text_over_the_inline_limit_goes_to_the_scratchpad() {
    let text = long_text();
    let browser = Browser::start(text.clone());
    let direct = browser.myarc(&["text"]);
    assert_eq!(direct.status.code(), Some(0), "{}", stderr(&direct));

    let dir = scratch(&browser.base);
    let dir_arg = dir.to_str().unwrap().to_owned();
    let spooled = browser.myarc_env(
        &["text"],
        &[
            ("MYARC_MAX_INLINE_BYTES", "100"),
            ("MYARC_SCRATCH_DIR", &dir_arg),
        ],
    );
    assert_eq!(spooled.status.code(), Some(0), "{}", stderr(&spooled));
    let line = String::from_utf8_lossy(&spooled.stdout);
    let path = line
        .split(" (")
        .next()
        .and_then(|head| head.strip_prefix("ok page.text "))
        .unwrap_or_else(|| panic!("{line}"));
    assert!(path.contains("page-text-"), "{line}");
    assert!(path.ends_with(".txt"), "{line}");
    // The spooled file holds what stdout would have held, without the newline
    // `write_line` adds after it.
    let spooled_bytes = &direct.stdout[..direct.stdout.len() - 1];
    assert!(
        line.contains(&format!("({} bytes, ", spooled_bytes.len())),
        "{line}"
    );
    assert!(line.ends_with(" lines)\n"), "{line}");
    assert_eq!(std::fs::read(path).unwrap(), spooled_bytes, "byte for byte");

    let mode = std::fs::metadata(&dir).unwrap().permissions().mode() & 0o777;
    assert_eq!(mode, 0o700, "the scratchpad is private");
    let mode = std::fs::metadata(path).unwrap().permissions().mode() & 0o777;
    assert_eq!(mode, 0o600, "the spooled file is private");

    // A snapshot spools under its own prefix.
    let snapshot = browser.myarc_env(
        &["snapshot"],
        &[
            ("MYARC_MAX_INLINE_BYTES", "100"),
            ("MYARC_SCRATCH_DIR", &dir_arg),
        ],
    );
    assert_eq!(snapshot.status.code(), Some(0), "{}", stderr(&snapshot));
    assert!(
        String::from_utf8_lossy(&snapshot.stdout).contains("page-snapshot-"),
        "{}",
        String::from_utf8_lossy(&snapshot.stdout)
    );

    let _ = std::fs::remove_dir_all(&dir);
}

#[test]
fn text_under_the_inline_limit_stays_inline() {
    let browser = Browser::start(String::from("short page text"));
    let direct = browser.myarc(&["text"]);
    assert_eq!(direct.status.code(), Some(0), "{}", stderr(&direct));
    let dir = scratch(&browser.base);
    let dir_arg = dir.to_str().unwrap().to_owned();
    let inline = browser.myarc_env(
        &["text"],
        &[
            ("MYARC_MAX_INLINE_BYTES", "1000000"),
            ("MYARC_SCRATCH_DIR", &dir_arg),
        ],
    );
    assert_eq!(inline.status.code(), Some(0), "{}", stderr(&inline));
    assert_eq!(inline.stdout, direct.stdout);
    assert!(!dir.exists(), "nothing is spooled below the limit");
}

#[test]
fn an_invalid_inline_limit_is_an_error() {
    let browser = Browser::start(String::from("short page text"));
    for value in ["big", "0", "-1"] {
        let failed = browser.myarc_env(&["text"], &[("MYARC_MAX_INLINE_BYTES", value)]);
        assert_eq!(failed.status.code(), Some(1), "{value}");
        assert!(failed.stdout.is_empty(), "{value}");
        let text = stderr(&failed);
        assert!(text.contains("MYARC_MAX_INLINE_BYTES"), "{text}");
        assert!(text.contains("positive number"), "{text}");
    }
}

#[test]
fn an_unusable_scratchpad_is_an_error() {
    let browser = Browser::start(long_text());
    let shared = scratch(&browser.base);
    std::fs::create_dir_all(&shared).unwrap();
    std::fs::set_permissions(&shared, std::fs::Permissions::from_mode(0o755)).unwrap();
    let failed = browser.myarc_env(
        &["text"],
        &[
            ("MYARC_MAX_INLINE_BYTES", "10"),
            ("MYARC_SCRATCH_DIR", shared.to_str().unwrap()),
        ],
    );
    assert_eq!(failed.status.code(), Some(1));
    let text = stderr(&failed);
    assert!(text.contains("MYARC_SCRATCH_DIR"), "{text}");
    assert!(failed.stdout.is_empty());

    // A symlink at the scratchpad path is refused too, never followed.
    let linked = browser.base.join("linked");
    std::os::unix::fs::symlink(&shared, &linked).unwrap();
    let failed = browser.myarc_env(
        &["text"],
        &[
            ("MYARC_MAX_INLINE_BYTES", "10"),
            ("MYARC_SCRATCH_DIR", linked.to_str().unwrap()),
        ],
    );
    assert_eq!(failed.status.code(), Some(1));
    assert!(stderr(&failed).contains("MYARC_SCRATCH_DIR"));
    std::fs::set_permissions(&shared, std::fs::Permissions::from_mode(0o700)).unwrap();
    let _ = std::fs::remove_dir_all(&browser.base);
}

#[test]
fn output_files_ignore_the_inline_limit() {
    let text = long_text();
    let browser = Browser::start(text.clone());
    let dir = scratch(&browser.base);
    let path = browser.base.join("page.txt");
    let saved = browser.myarc_env(
        &["text", "-o", path.to_str().unwrap()],
        &[
            ("MYARC_MAX_INLINE_BYTES", "10"),
            ("MYARC_SCRATCH_DIR", dir.to_str().unwrap()),
        ],
    );
    assert_eq!(saved.status.code(), Some(0), "{}", stderr(&saved));
    let direct = browser.myarc(&["text"]);
    assert_eq!(direct.status.code(), Some(0), "{}", stderr(&direct));
    assert_eq!(
        std::fs::read(&path).unwrap(),
        direct.stdout,
        "byte for byte"
    );
    assert!(!dir.exists(), "-o already names the file");
}
