//! Syncs several Profiles through one document between real processes.

mod common;

use std::time::Duration;

use serde_json::{Value, json};

use common::{Device, TempDir};

const PROFILES: [(&str, &str); 3] = [
    ("personal", "Personal"),
    ("work", "Work"),
    ("bitbonsai", "BitBonsai"),
];

fn push(device: &mut Device, kind: &str, key: &str, name: &str, json: &str) {
    device.ok(json!({
        "cmd": format!("push_{kind}"),
        "profile_key": key,
        "profile_name": name,
        "json": json,
    }));
}

/// Waits for a payload of one Profile, whenever it arrived.
fn wait(device: &mut Device, kind: &str, key: &str, json: &str) -> Value {
    let kind = format!("remote_{kind}");
    device.wait_seen(&format!("{kind} of {key}"), |event| {
        event["type"] == kind.as_str() && event["profile_key"] == key && event["json"] == json
    })
}

fn pair(a: &mut Device, b: &mut Device) {
    let ticket = a.ticket();
    b.ok(json!({"cmd": "join_ticket", "ticket": ticket}));
}

#[test]
fn profiles_sync_side_by_side() {
    let (dir_a, dir_b) = (TempDir::new(), TempDir::new());
    let (mut a, _) = Device::started(&dir_a.0, "Studio", "macos");
    let (mut b, _) = Device::started(&dir_b.0, "x1", "linux");
    pair(&mut a, &mut b);

    // A fills everything, with content that names where it belongs.
    for (key, name) in PROFILES {
        for kind in ["workspace", "settings"] {
            push(
                &mut a,
                kind,
                key,
                name,
                &format!(r#"{{"{kind}":"{key} a"}}"#),
            );
        }
    }
    push(&mut a, "settings", "__global__", "", r#"{"global":"a"}"#);
    for (key, name) in PROFILES {
        for kind in ["workspace", "settings"] {
            let event = wait(&mut b, kind, key, &format!(r#"{{"{kind}":"{key} a"}}"#));
            assert_eq!(event["profile_name"], name);
            assert_eq!(event["replace_epoch"], 0);
        }
    }
    let event = wait(&mut b, "settings", "__global__", r#"{"global":"a"}"#);
    assert_eq!(event["profile_name"], "");
    let events = b.remote_events(Duration::from_secs(1));
    assert_eq!(events.len(), 7, "a payload arrived twice: {events:#?}");

    // An empty key means the global settings too. Then one Profile changes on
    // each side at once, and nothing else is sent again.
    push(&mut b, "settings", "", "", r#"{"global":"b"}"#);
    push(
        &mut b,
        "workspace",
        "work",
        "Work",
        r#"{"workspace":"work b"}"#,
    );
    push(
        &mut a,
        "workspace",
        "personal",
        "Personal",
        r#"{"workspace":"personal a2"}"#,
    );
    wait(&mut a, "settings", "__global__", r#"{"global":"b"}"#);
    wait(&mut a, "workspace", "work", r#"{"workspace":"work b"}"#);
    wait(
        &mut b,
        "workspace",
        "personal",
        r#"{"workspace":"personal a2"}"#,
    );
    assert_eq!(a.remote_events(Duration::from_secs(1)).len(), 2);
    assert_eq!(b.remote_events(Duration::ZERO).len(), 8);

    // While B is off, A changes two Profiles. Only those reach B.
    b.close();
    push(&mut a, "workspace", "bitbonsai", "BitBonsai", "[1]");
    push(&mut a, "settings", "work", "Work", "[2]");
    let (mut b, _) = Device::started(&dir_b.0, "x1", "linux");
    wait(&mut b, "workspace", "bitbonsai", "[1]");
    wait(&mut b, "settings", "work", "[2]");
    assert_eq!(b.remote_events(Duration::from_secs(1)).len(), 2);
}

#[test]
fn a_push_without_a_profile_uses_the_default_one() {
    let (dir_a, dir_b) = (TempDir::new(), TempDir::new());
    let (mut a, _) = Device::started(&dir_a.0, "A", "macos");
    let (mut b, _) = Device::started(&dir_b.0, "B", "linux");
    pair(&mut a, &mut b);
    a.ok(json!({"cmd": "push_workspace", "json": "[1]"}));
    a.ok(json!({"cmd": "push_settings", "json": "[2]"}));
    let workspace = wait(&mut b, "workspace", "default", "[1]");
    let settings = wait(&mut b, "settings", "default", "[2]");
    for event in [workspace, settings] {
        assert_eq!(event["profile_name"], "");
        assert_eq!(event["replace_epoch"], 0);
    }
}

#[test]
fn bad_profile_keys_are_refused() {
    let dir = TempDir::new();
    let (mut device, _) = Device::started(&dir.0, "A", "macos");
    let long = "a".repeat(65);
    for key in ["..", "../work", "a/b", "a.b", "Work", "a b", "é", &long] {
        for cmd in ["push_workspace", "push_settings"] {
            let error = device.refused(json!({"cmd": cmd, "profile_key": key, "json": "1"}));
            assert_eq!(error, "profile_key is not valid", "{key}");
        }
    }
    for key in ["", "__global__"] {
        let command = json!({"cmd": "push_workspace", "profile_key": key, "json": "1"});
        assert_eq!(device.refused(command), "profile_key is not valid");
    }
    let longest = "a".repeat(64);
    device.ok(json!({"cmd": "push_workspace", "profile_key": longest, "json": "1"}));
}

#[test]
fn echoes_stop_even_when_a_profile_is_spelled_differently() {
    let (dir_a, dir_b) = (TempDir::new(), TempDir::new());
    let (mut a, _) = Device::started(&dir_a.0, "A", "macos");
    let (mut b, _) = Device::started(&dir_b.0, "B", "linux");
    pair(&mut a, &mut b);
    let replace = |json: &str, epoch: u64| {
        json!({
            "cmd": "push_workspace",
            "profile_key": "bitbonsai",
            "profile_name": "BitBonsai",
            "json": json,
            "replace_epoch": epoch,
        })
    };
    a.ok(replace("[1]", 0));
    wait(&mut b, "workspace", "bitbonsai", "[1]");
    // The same content is news once it comes as a replacement.
    a.ok(replace("[1]", 5));
    b.wait("replacement", |event| {
        event["type"] == "remote_workspace" && event["replace_epoch"] == 5
    });
    push(&mut b, "workspace", "bitbonsai", "bitbonsai", "[1]");
    assert_eq!(a.remote_events(Duration::from_secs(3)), [] as [Value; 0]);
}
