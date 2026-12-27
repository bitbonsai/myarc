use std::process::{Command, Output};

use myarc_control::{PROTOCOL_VERSION, registry};
use serde_json::{Value, json};

/// What the binary reports: the build's `MYARC_VERSION`, else the crate
/// version marked `-dev`, the same rule as `VERSION` in main.rs.
const EXPECTED_VERSION: &str = match option_env!("MYARC_VERSION") {
    Some(version) => version,
    None => concat!(env!("CARGO_PKG_VERSION"), "-dev"),
};

/// Runs myarc with a control directory that doesn't exist, so a test can
/// never reach a real browser.
fn myarc(args: &[&str]) -> Output {
    let missing = std::env::temp_dir().join(format!("myarc-none-{}", std::process::id()));
    Command::new(env!("CARGO_BIN_EXE_myarc"))
        .args(args)
        .env("MYARC_CONTROL_DIR", missing)
        .output()
        .expect("myarc should start")
}

fn stdout(output: &Output) -> String {
    String::from_utf8(output.stdout.clone()).expect("stdout should be UTF-8")
}

fn stderr(output: &Output) -> String {
    String::from_utf8(output.stderr.clone()).expect("stderr should be UTF-8")
}

fn json_stdout(output: &Output) -> Value {
    serde_json::from_str(stdout(output).trim()).expect("stdout should be one JSON value")
}

#[test]
fn commands_lists_implemented_entries_unless_all() {
    let output = myarc(&["commands"]);
    assert_eq!(output.status.code(), Some(0));
    let text = stdout(&output);
    let implemented: Vec<_> = registry().iter().filter(|spec| spec.implemented).collect();
    assert_eq!(text.lines().count(), implemented.len() + 1);
    assert!(!text.contains("IMPLEMENTED"), "{text}");
    for spec in registry() {
        let listed = text
            .lines()
            .any(|line| line.split_whitespace().next() == Some(spec.id));
        assert_eq!(listed, spec.implemented, "{}", spec.id);
    }

    let output = myarc(&["commands", "--all"]);
    assert_eq!(output.status.code(), Some(0));
    let text = stdout(&output);
    assert_eq!(text.lines().count(), registry().len() + 1);
    for spec in registry() {
        let line = text
            .lines()
            .find(|line| line.split_whitespace().next() == Some(spec.id))
            .unwrap_or_else(|| panic!("{} missing from commands", spec.id));
        assert!(line.contains(spec.summary), "{line}");
    }
    let create = text
        .lines()
        .find(|line| line.starts_with("space.create "))
        .expect("space.create listed");
    assert!(
        create.contains("workspace") && create.contains("yes"),
        "{create}"
    );
}

#[test]
fn commands_json_has_id_area_implemented_and_summary() {
    let output = myarc(&["commands", "--json"]);
    assert_eq!(output.status.code(), Some(0));
    let implemented = json_stdout(&output);
    assert!(
        implemented
            .as_array()
            .unwrap()
            .iter()
            .all(|entry| entry["implemented"] == true)
    );
    let output = myarc(&["commands", "--all", "--json"]);
    assert_eq!(output.status.code(), Some(0));
    let list = json_stdout(&output);
    let list = list.as_array().expect("an array");
    assert_eq!(list.len(), registry().len());
    for (entry, spec) in list.iter().zip(registry()) {
        let keys: Vec<&str> = entry
            .as_object()
            .expect("an object")
            .keys()
            .map(String::as_str)
            .collect();
        assert_eq!(keys.len(), 4, "{entry}");
        assert_eq!(entry["id"], spec.id);
        assert_eq!(entry["implemented"], spec.implemented);
        assert_eq!(entry["summary"], spec.summary);
        assert!(entry["area"].is_string());
    }
    let tab_open = list.iter().find(|entry| entry["id"] == "tab.open").unwrap();
    assert_eq!(tab_open["area"], "tabs");
    assert_eq!(tab_open["implemented"], true);
}

#[test]
fn run_space_create_prints_one_line_and_exits_0() {
    let output = myarc(&["run", "space.create", r#"{"name":"Work"}"#, "--local"]);
    assert_eq!(output.status.code(), Some(0), "{}", stderr(&output));
    let text = stdout(&output);
    assert_eq!(text.lines().count(), 1, "{text}");
    assert!(text.starts_with("space.create: ok "), "{text}");
    assert!(text.contains(r#""name":"Work""#), "{text}");
}

#[test]
fn run_json_prints_the_response() {
    let output = myarc(&[
        "run",
        "space.rename",
        r#"{"space_id":1,"name":"Work"}"#,
        "--json",
        "--local",
    ]);
    assert_eq!(output.status.code(), Some(0), "{}", stderr(&output));
    let response = json_stdout(&output);
    assert!(response["id"].as_str().unwrap().starts_with("cli-"));
    assert_eq!(response["command"], "space.rename");
    assert_eq!(response["status"], "success");
    assert_eq!(response["data"]["space"]["id"], 1);
    assert_eq!(response["data"]["space"]["name"], "Work");
}

#[test]
fn each_run_starts_from_a_fresh_workspace() {
    myarc(&["run", "space.create", r#"{"name":"Work"}"#, "--local"]);
    let response = json_stdout(&myarc(&["run", "space.list", "--json", "--local"]));
    assert_eq!(response["data"]["spaces"].as_array().unwrap().len(), 1);
}

#[test]
fn unsupported_command_exits_1() {
    let output = myarc(&[
        "--local",
        "run",
        "tab.open",
        r#"{"url":"https://example.com"}"#,
    ]);
    assert_eq!(output.status.code(), Some(1));
    assert!(stdout(&output).is_empty());
    assert!(
        stderr(&output).starts_with("tab.open: unsupported: "),
        "{}",
        stderr(&output)
    );

    let output = myarc(&["run", "tab.open", "--json", "--local"]);
    assert_eq!(output.status.code(), Some(1));
    let response = json_stdout(&output);
    assert_eq!(response["status"], "unsupported");
    assert_eq!(response["command"], "tab.open");
}

#[test]
fn invalid_params_and_unknown_commands_exit_1() {
    let output = myarc(&[
        "run",
        "space.rename",
        r#"{"space_id":99,"name":"x"}"#,
        "--local",
    ]);
    assert_eq!(output.status.code(), Some(1));
    assert!(stderr(&output).contains("invalid: Space 99 does not exist"));

    let output = myarc(&["run", "space.explode", "--local"]);
    assert_eq!(output.status.code(), Some(1));
    assert!(stderr(&output).contains("Unknown command"));
}

#[test]
fn bad_json_params_exit_2() {
    let output = myarc(&["run", "space.create", "{name"]);
    assert_eq!(output.status.code(), Some(2));
    assert!(stdout(&output).is_empty());
    assert!(stderr(&output).contains("params are not valid JSON"));
    assert!(stderr(&output).contains("Usage:"));
}

#[test]
fn usage_errors_exit_2() {
    for args in [
        &[][..],
        &["launch"][..],
        &["run"][..],
        &["run", "space.list", "{}", "extra"][..],
        &["commands", "--verbose"][..],
        &["mcp", "now"][..],
        &["commands", "--local"][..],
        &["run", "space.list", "--all"][..],
        &["run", "space.list", "--dir", "/tmp"][..],
        &["run", "space.list", "--force"][..],
        &["commands", "-o", "/tmp/out.txt"][..],
        &["run", "space.list", "-o"][..],
        &["serve-local", "--dir"][..],
        &["serve-local", "now"][..],
    ] {
        let output = myarc(args);
        assert_eq!(output.status.code(), Some(2), "{args:?}");
        assert!(stdout(&output).is_empty(), "{args:?}");
        assert!(stderr(&output).contains("Usage:"), "{args:?}");
    }
}

#[test]
fn help_mentions_local_and_the_dev_stub() {
    let output = myarc(&["--help"]);
    assert_eq!(output.status.code(), Some(0));
    let text = stdout(&output);
    assert!(text.contains("fresh in-memory"), "{text}");
    assert!(text.contains("serve-local"), "{text}");
    assert!(text.contains("Development stub"), "{text}");
    assert!(text.contains("myarc skill"), "{text}");
    assert!(text.contains("Unattended runs:"), "{text}");
    assert!(
        text.contains("These flags launch the myArc browser, not the myarc CLI."),
        "{text}"
    );
    for flag in [
        "--myarc-enable-control",
        "--myarc-auto-approve-control",
        "--myarc-allow-control-eval",
        "--myarc-skip-onboarding",
    ] {
        assert!(text.contains(flag), "{flag} missing: {text}");
    }
    assert!(text.contains("chmod 700 \"$MYARC_CONTROL_DIR\""), "{text}");
    assert!(
        text.contains("--user-data-dir=\"$(mktemp -d)\" \\\n"),
        "{text}"
    );
    assert!(text.contains("$MYARC_CONTROL_DIR/control.json"), "{text}");
    assert!(
        text.contains("/opt/myarc/helpers/myarc open http://localhost:3000"),
        "{text}"
    );
    assert!(text.contains("never the user's real profile"), "{text}");
}

#[test]
fn skill_prints_the_embedded_agent_guide() {
    let output = myarc(&["skill"]);
    assert_eq!(output.status.code(), Some(0));
    let text = stdout(&output);
    assert!(text.contains("Driving myArc with the myarc CLI"), "{text}");
    assert!(text.contains("myarc screenshot"), "{text}");
    assert!(text.contains("## Unattended runs"), "{text}");
    assert!(text.contains("/opt/myarc/helpers/myarc"), "{text}");
    assert!(
        text.contains("`helpers/myarc` inside the extracted `.tar.xz`"),
        "{text}"
    );
    assert!(text.contains("--myarc-auto-approve-control"), "{text}");
    assert!(text.contains("myarc text"), "{text}");
    assert!(text.contains("--ephemeral"), "{text}");

    let bad = myarc(&["skill", "extra"]);
    assert_eq!(bad.status.code(), Some(2));
}

#[test]
fn run_without_a_browser_exits_3() {
    for args in [
        &["run", "space.list"][..],
        &["run", "space.list", "--json"][..],
    ] {
        let output = myarc(args);
        assert_eq!(output.status.code(), Some(3), "{args:?}");
        assert!(stdout(&output).is_empty(), "{args:?}");
        let text = stderr(&output);
        assert!(text.starts_with("myarc: myArc isn't running"), "{text}");
        assert!(text.contains("myarc-none-"), "{text}");
        assert!(text.contains("--local"), "{text}");
        assert!(text.contains("myarc --help"), "{text}");
        assert!(text.contains("Unattended runs"), "{text}");
    }
}

#[test]
fn version_prints_build_and_protocol_versions() {
    let output = myarc(&["--version"]);
    assert_eq!(output.status.code(), Some(0));
    assert_eq!(
        stdout(&output).trim(),
        format!(
            "myarc {} (control protocol {PROTOCOL_VERSION})",
            EXPECTED_VERSION
        )
    );
}

#[test]
fn version_without_myarc_version_is_the_crate_version_marked_dev() {
    if option_env!("MYARC_VERSION").is_some() {
        return;
    }
    let output = myarc(&["--version"]);
    assert_eq!(
        stdout(&output).trim(),
        format!(
            "myarc {}-dev (control protocol {PROTOCOL_VERSION})",
            env!("CARGO_PKG_VERSION")
        )
    );
}

#[test]
fn a_declined_client_exits_4_and_says_what_to_do() {
    use myarc_control::ipc::{APPROVAL_TIMEOUT, Host, Incoming, REPLY_TIMEOUT};
    let dir = std::env::temp_dir().join(format!("myarc-deny-{}", std::process::id()));
    let _ = std::fs::remove_dir_all(&dir);
    let host = Host::start_gated(&dir, REPLY_TIMEOUT, APPROVAL_TIMEOUT).unwrap();
    let child = Command::new(env!("CARGO_BIN_EXE_myarc"))
        .args(["run", "space.list"])
        .env("MYARC_CONTROL_DIR", &dir)
        .stdout(std::process::Stdio::piped())
        .stderr(std::process::Stdio::piped())
        .spawn()
        .expect("myarc should start");
    match host.next_incoming() {
        Some(Incoming::Hello(approval)) => {
            assert_eq!(approval.name(), "myarc");
            approval.decide(false);
        }
        other => panic!("expected a hello, got {other:?}"),
    }
    let output = child.wait_with_output().unwrap();
    host.stop();
    let _ = std::fs::remove_dir_all(&dir);
    assert_eq!(output.status.code(), Some(4));
    let text = stderr(&output);
    assert!(
        text.starts_with("myarc: denied: the user declined; "),
        "{text}"
    );
    assert!(text.contains("Ask the user"), "{text}");
}

fn output_dir(name: &str) -> std::path::PathBuf {
    let dir = std::env::temp_dir().join(format!("myarc-out-{}-{name}", std::process::id()));
    let _ = std::fs::remove_dir_all(&dir);
    std::fs::create_dir_all(&dir).unwrap();
    dir
}

#[test]
fn run_saves_the_full_payload_to_an_output_file() {
    let dir = output_dir("run");
    let direct = myarc(&["run", "space.list", "--local"]);
    assert_eq!(direct.status.code(), Some(0), "{}", stderr(&direct));

    let path = dir.join("spaces.txt");
    let saved = myarc(&["run", "space.list", "--local", "-o", path.to_str().unwrap()]);
    assert_eq!(saved.status.code(), Some(0), "{}", stderr(&saved));
    assert_eq!(
        std::fs::read(&path).unwrap(),
        direct.stdout,
        "byte for byte"
    );
    let confirmation = stdout(&saved);
    assert!(
        confirmation.starts_with(&format!(
            "ok space.list {} ({} bytes, 1 line)",
            path.display(),
            direct.stdout.len()
        )),
        "{confirmation}"
    );

    // --json saves the raw response, still one complete payload.
    let json_path = dir.join("spaces.json");
    let saved = myarc(&[
        "run",
        "space.list",
        "--local",
        "--json",
        "--output",
        json_path.to_str().unwrap(),
    ]);
    assert_eq!(saved.status.code(), Some(0), "{}", stderr(&saved));
    assert!(
        stdout(&saved).starts_with("ok space.list "),
        "{}",
        stdout(&saved)
    );
    let response: Value = serde_json::from_slice(&std::fs::read(&json_path).unwrap()).unwrap();
    assert_eq!(response["command"], "space.list");
    assert_eq!(response["status"], "success");
    assert_eq!(response["data"]["spaces"][0]["name"], "Everyday");

    let _ = std::fs::remove_dir_all(&dir);
}

#[test]
fn workspace_preservation_commands_run_locally() {
    use myarc_workspace::json_codec::decode_workspace_json;

    let dir = output_dir("workspace-export");
    let destination = dir.join("workspace.json");
    let output = myarc(&[
        "run",
        "workspace.export",
        json!({ "destination": destination.to_str().unwrap() })
            .to_string()
            .as_str(),
        "--local",
    ]);
    assert_eq!(output.status.code(), Some(0), "{}", stderr(&output));
    assert!(
        stdout(&output).starts_with("workspace.export: ok "),
        "{}",
        stdout(&output)
    );
    let exported = decode_workspace_json(&std::fs::read(&destination).unwrap()).unwrap();
    assert_eq!(exported.spaces.len(), 1);
    assert_eq!(exported.spaces[0].name, "Everyday");

    let output = myarc(&[
        "run",
        "workspace.export",
        json!({ "destination": destination.to_str().unwrap() })
            .to_string()
            .as_str(),
        "--local",
        "--json",
    ]);
    assert_eq!(output.status.code(), Some(0), "{}", stderr(&output));
    let response = json_stdout(&output);
    assert_eq!(response["status"], "success");
    assert_eq!(
        response["data"]["destination"],
        destination.to_str().unwrap()
    );
    assert!(response["data"]["bytes"].as_u64().unwrap() > 0);

    for (params, expected) in [
        (r#"{"destination":""}"#, "must not be empty"),
        (
            r#"{"destination":"/does/not/exist/out.json"}"#,
            "does not exist",
        ),
        (
            json!({ "destination": dir.to_str().unwrap() })
                .to_string()
                .as_str(),
            "directory",
        ),
        (r#"{"destination":5}"#, "must be a string"),
        (r#"{}"#, "Missing required parameter destination"),
    ] {
        let output = myarc(&["run", "workspace.export", params, "--local"]);
        assert_eq!(
            output.status.code(),
            Some(1),
            "{params}: {}",
            stderr(&output)
        );
        assert!(
            stderr(&output).contains("invalid:") && stderr(&output).contains(expected),
            "{params}: {}",
            stderr(&output)
        );
    }

    for (command, params, expected) in [
        ("node.move", r#"{"node_id":1}"#, "Item 1 does not exist"),
        (
            "tab.restore",
            r#"{"archived_id":1}"#,
            "Archived tab 1 does not exist",
        ),
        ("tab.pin", r#"{"tab":"t1"}"#, "stale:"),
        ("tab.archive", r#"{"tab":"t1"}"#, "stale:"),
    ] {
        let output = myarc(&["run", command, params, "--local", "--json"]);
        assert_eq!(output.status.code(), Some(1), "{command}");
        let response = json_stdout(&output);
        assert!(response["id"].as_str().unwrap().starts_with("cli-"));
        assert_eq!(response["command"], command);
        if expected == "stale:" {
            assert_eq!(response["status"], "stale", "{response}");
            assert!(
                response["reason"]
                    .as_str()
                    .unwrap()
                    .contains("closed or unknown")
            );
        } else {
            assert_eq!(response["status"], "invalid", "{response}");
            assert!(
                response["reason"].as_str().unwrap().contains(expected),
                "{response}"
            );
        }
    }

    let output = myarc(&["commands"]);
    let text = stdout(&output);
    for command in [
        "node.move",
        "tab.pin",
        "tab.archive",
        "tab.restore",
        "workspace.export",
    ] {
        assert!(
            text.lines()
                .any(|line| line.starts_with(&format!("{command} "))),
            "{command} missing from commands:\n{text}"
        );
    }
    let _ = std::fs::remove_dir_all(&dir);
}
