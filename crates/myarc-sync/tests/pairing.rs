//! Pairs real `myarc-sync` processes, by comparing codes and by typing one.
//!
//! Devices find each other over real multicast on a port of their own per test.
//! Codes go through a relay that runs inside the test, never the internet.
//! The exit deadline is checked in `sync.rs`; here processes may take longer.

mod common;

use std::net::{Ipv4Addr, UdpSocket};
use std::time::{Duration, Instant};

use serde_json::{Value, json};

use common::{DEAD_RELAY, Device, PATIENCE, Relay, TempDir};

/// A UDP port that nothing used a moment ago.
fn free_port() -> String {
    let socket = UdpSocket::bind((Ipv4Addr::UNSPECIFIED, 0)).unwrap();
    socket.local_addr().unwrap().port().to_string()
}

fn on_lan(dir: &TempDir, name: &str, os: &str, port: &str) -> (Device, String) {
    let args = ["--relay-url", DEAD_RELAY, "--lan-port", port];
    let mut device = Device::spawn_with(&dir.0, name, os, &args);
    let id = device.start();
    (device, id)
}

fn is_nearby(event: &Value, id: &str) -> bool {
    let nearby = event["nearby"].as_array();
    nearby.is_some_and(|nearby| nearby.iter().any(|peer| peer["node_id"] == id))
}

fn wait_nearby(device: &mut Device, id: &str) -> Value {
    device.wait_seen("nearby device", |event| {
        event["type"] == "status" && is_nearby(event, id)
    })
}

fn wait_content(device: &mut Device, kind: &str, payload: &str) {
    device.wait_seen(kind, |event| {
        event["type"] == kind && event["json"] == payload
    });
}

fn wait_type(device: &mut Device, kind: &str) -> Value {
    device.wait(kind, |event| event["type"] == kind)
}

fn respond(device: &mut Device, request: &Value, accept: bool) {
    device.ok(json!({
        "cmd": "pair_respond",
        "session_id": request["session_id"],
        "accept": accept,
    }));
}

/// Starts pairing and returns the requests both users see.
fn ask(a: &mut Device, b: &mut Device, id_a: &str, id_b: &str) -> (Value, Value) {
    let requests = ask_with(a, b, id_a, id_b, json!({}));
    // Without a choice, both merge.
    assert_eq!(requests.0["mode"], "merge");
    assert_eq!(requests.1["mode"], "merge");
    requests
}

/// The same with more fields in the command.
fn ask_with(
    a: &mut Device,
    b: &mut Device,
    id_a: &str,
    id_b: &str,
    mut command: Value,
) -> (Value, Value) {
    command["cmd"] = json!("pair_peer");
    command["node_id"] = json!(id_b);
    let reply = a.ok(command);
    let (at_a, at_b) = (wait_type(a, "pair_request"), wait_type(b, "pair_request"));
    assert_eq!(at_a["session_id"], reply["session_id"]);
    assert_eq!(at_a["direction"], "outgoing");
    assert_eq!(at_b["direction"], "incoming");
    assert_eq!(at_a["peer_node_id"], id_b);
    assert_eq!(at_b["peer_node_id"], id_a);
    assert_eq!(at_a["expires_ms"], 60_000);
    assert_eq!(at_a["code"], at_b["code"]);
    let code = at_a["code"].as_str().unwrap().as_bytes();
    assert_eq!((code.len(), code[3]), (7, b' '));
    assert_eq!(code.iter().filter(|byte| byte.is_ascii_digit()).count(), 6);
    (at_a, at_b)
}

/// Checks that content flows both ways between two paired devices.
fn check_sync(a: &mut Device, b: &mut Device) {
    a.ok(json!({"cmd": "push_workspace", "json": r#"{"from":"a"}"#}));
    wait_content(b, "remote_workspace", r#"{"from":"a"}"#);
    b.ok(json!({"cmd": "push_settings", "json": r#"{"from":"b"}"#}));
    wait_content(a, "remote_settings", r#"{"from":"b"}"#);
}

fn state(dir: &TempDir) -> Value {
    let state = std::fs::read(dir.0.join("state.json")).unwrap();
    serde_json::from_slice(&state).unwrap()
}

#[test]
fn nearby_devices_appear_and_drop_off() {
    let (dir_a, dir_b) = (TempDir::new(), TempDir::new());
    let port = free_port();
    let (mut a, id_a) = on_lan(&dir_a, "Studio", "macos", &port);
    let status = a.wait_status("idle", &[&id_a]);
    assert_eq!(status["nearby"], json!([]));

    let (mut b, id_b) = on_lan(&dir_b, "x1", "linux", &port);
    let started = Instant::now();
    let status = wait_nearby(&mut a, &id_b);
    assert_eq!(
        status["nearby"],
        json!([{"node_id": id_b, "name": "x1", "os": "linux"}])
    );
    let status = wait_nearby(&mut b, &id_a);
    assert_eq!(status["nearby"][0]["name"], "Studio");
    let took = started.elapsed();
    assert!(took < Duration::from_secs(2), "discovery took {took:?}");

    // Garbage from the network changes nothing.
    let noise = UdpSocket::bind((Ipv4Addr::LOCALHOST, 0)).unwrap();
    let port: u16 = port.parse().unwrap();
    for packet in [&b"\xff\xfe"[..], b"{}", b"", &[b'['; 1400]] {
        noise.send_to(packet, (Ipv4Addr::LOCALHOST, port)).unwrap();
    }

    assert_eq!(b.close_within(PATIENCE), "");
    let closed = Instant::now();
    let status = a.wait("status without the device", |event| {
        event["type"] == "status" && !is_nearby(event, &id_b)
    });
    assert_eq!(status["nearby"], json!([]));
    assert!(closed.elapsed() < Duration::from_secs(14));
    assert_eq!(a.close_within(PATIENCE), "");
}

#[test]
fn declining_on_either_side_shares_nothing() {
    let (dir_a, dir_b) = (TempDir::new(), TempDir::new());
    let port = free_port();
    let (mut a, id_a) = on_lan(&dir_a, "Studio", "macos", &port);
    let (mut b, id_b) = on_lan(&dir_b, "x1", "linux", &port);
    a.ok(json!({"cmd": "push_workspace", "json": r#""private""#}));
    let error = a.refused(json!({"cmd": "pair_peer", "node_id": id_a}));
    assert_eq!(error, "that device is not nearby");
    wait_nearby(&mut a, &id_b);
    let before = state(&dir_b)["namespace"].clone();

    // B declines after A accepted, then A declines after B accepted.
    for a_accepts in [true, false] {
        let (at_a, at_b) = ask(&mut a, &mut b, &id_a, &id_b);
        let error = a.refused(json!({"cmd": "pair_peer", "node_id": id_b}));
        assert_eq!(error, "another pairing is in progress");
        if a_accepts {
            respond(&mut a, &at_a, true);
            respond(&mut b, &at_b, false);
        } else {
            respond(&mut b, &at_b, true);
            respond(&mut a, &at_a, false);
        }
        for (device, request) in [(&mut a, &at_a), (&mut b, &at_b)] {
            let result = wait_type(device, "pair_result");
            assert_eq!(result["session_id"], request["session_id"]);
            assert_eq!(result["ok"], false);
            assert_eq!(result["error"], "Cancelled");
            let error = device.refused(json!({
                "cmd": "pair_respond",
                "session_id": request["session_id"],
                "accept": true,
            }));
            assert_eq!(error, "this pairing has ended");
        }
    }

    assert_eq!(b.remote_events(Duration::from_secs(2)), [] as [Value; 0]);
    let after = state(&dir_b);
    assert_eq!(after["namespace"], before);
    assert_eq!(after["peers"], json!([]));
    assert_eq!(
        (a.close_within(PATIENCE), b.close_within(PATIENCE)),
        (String::new(), String::new())
    );
}

#[test]
fn accepting_on_both_sides_pairs_and_syncs() {
    let (dir_a, dir_b) = (TempDir::new(), TempDir::new());
    let port = free_port();
    let (mut a, id_a) = on_lan(&dir_a, "Studio", "macos", &port);
    let (mut b, id_b) = on_lan(&dir_b, "x1", "linux", &port);
    a.ok(json!({"cmd": "push_workspace", "json": r#"{"spaces":[1]}"#}));
    wait_nearby(&mut a, &id_b);
    let (at_a, at_b) = ask(&mut a, &mut b, &id_a, &id_b);
    assert_eq!(at_a["peer_name"], "x1");
    assert_eq!(at_a["peer_os"], "linux");
    assert_eq!(at_b["peer_name"], "Studio");
    respond(&mut a, &at_a, true);
    // One yes is not enough.
    assert!(
        b.remote_events(Duration::from_secs(1)).is_empty()
            && b.seen.iter().all(|event| event["type"] != "pair_result")
    );
    respond(&mut b, &at_b, true);

    for (device, request, name) in [(&mut a, &at_a, "x1"), (&mut b, &at_b, "Studio")] {
        let result = wait_type(device, "pair_result");
        assert_eq!(result["session_id"], request["session_id"]);
        assert_eq!(
            (&result["ok"], &result["peer_name"]),
            (&json!(true), &json!(name))
        );
        assert_eq!(result["initial_sync"], "merge");
        assert_eq!(result["replace_epoch"], 0);
        wait_type(device, "status");
    }
    wait_content(&mut b, "remote_workspace", r#"{"spaces":[1]}"#);
    check_sync(&mut a, &mut b);
    for device in [&mut a, &mut b] {
        device.ok(json!({"cmd": "sync_now"}));
        // Paired devices are listed as devices, no longer as nearby ones.
        let status = device.wait_status("synced", &[&id_a, &id_b]);
        assert_eq!(status["nearby"], json!([]));
    }
    // The other device's address was saved, so a restart reconnects.
    b.close_within(PATIENCE);
    a.ok(json!({"cmd": "push_workspace", "json": "[2]"}));
    let (mut b, _) = Device::started(&dir_b.0, "x1", "linux");
    wait_content(&mut b, "remote_workspace", "[2]");
    assert_eq!(
        (a.close_within(PATIENCE), b.close_within(PATIENCE)),
        (String::new(), String::new())
    );
}

#[test]
fn both_users_can_ask_at_the_same_time() {
    let (dir_a, dir_b) = (TempDir::new(), TempDir::new());
    let port = free_port();
    let (mut a, id_a) = on_lan(&dir_a, "Studio", "macos", &port);
    let (mut b, id_b) = on_lan(&dir_b, "x1", "linux", &port);
    wait_nearby(&mut a, &id_b);
    wait_nearby(&mut b, &id_a);
    a.send_line(
        json!({"id": "p", "cmd": "pair_peer", "node_id": id_b})
            .to_string()
            .as_bytes(),
    );
    b.send_line(
        json!({"id": "p", "cmd": "pair_peer", "node_id": id_a})
            .to_string()
            .as_bytes(),
    );
    let (at_a, at_b) = (
        wait_type(&mut a, "pair_request"),
        wait_type(&mut b, "pair_request"),
    );
    assert_eq!(at_a["code"], at_b["code"]);
    assert_ne!(at_a["direction"], at_b["direction"]);
    respond(&mut a, &at_a, true);
    respond(&mut b, &at_b, true);
    for (device, request) in [(&mut a, &at_a), (&mut b, &at_b)] {
        device.wait("successful pairing", |event| {
            event["type"] == "pair_result"
                && event["session_id"] == request["session_id"]
                && event["ok"] == true
        });
    }
    check_sync(&mut a, &mut b);
}

const SEND: &str = "send_authoritative";
const RECEIVE: &str = "receive_authoritative";

fn now_ms() -> u64 {
    let now = std::time::SystemTime::now();
    let elapsed = now.duration_since(std::time::UNIX_EPOCH).unwrap();
    elapsed.as_millis() as u64
}

/// Checks that two pairing results complement each other, then syncs both ways
/// like browsers do: the main device replaces, and the other one edits later.
fn check_authority(a: (&mut Device, &Value), b: (&mut Device, &Value), a_is_main: bool) {
    let (a, at_a) = a;
    let (b, at_b) = b;
    let expected = if a_is_main {
        [SEND, RECEIVE]
    } else {
        [RECEIVE, SEND]
    };
    assert_eq!([&at_a["initial_sync"], &at_b["initial_sync"]], expected);
    let epoch = at_a["replace_epoch"].as_u64().unwrap();
    assert_eq!(at_b["replace_epoch"], epoch);
    assert!(now_ms().abs_diff(epoch) < 120_000, "{epoch}");

    let (main, other) = if a_is_main { (a, b) } else { (b, a) };
    for (cmd, key) in [
        ("push_workspace", "work"),
        ("push_settings", "work"),
        ("push_settings", "__global__"),
    ] {
        main.ok(json!({
            "cmd": cmd,
            "profile_key": key,
            "profile_name": "Work",
            "json": r#"{"from":"main"}"#,
            "replace_epoch": epoch,
        }));
        let kind = cmd.replace("push", "remote");
        other.wait_seen(&kind, |event| {
            event["type"] == kind.as_str()
                && event["profile_key"] == key
                && event["json"] == r#"{"from":"main"}"#
                && event["replace_epoch"] == epoch
        });
    }
    other.ok(json!({"cmd": "push_workspace", "profile_key": "work", "json": "[2]"}));
    main.wait_seen("later edit", |event| {
        event["json"] == "[2]" && event["replace_epoch"] == 0
    });
}

/// Waits until `device` lists every id and marks only `main` as the main one.
fn wait_main(device: &mut Device, ids: &[&str], main: &str) {
    device.wait_seen("main device", |event| {
        let Some(devices) = event["devices"].as_array() else {
            return false;
        };
        devices.len() == ids.len()
            && ids.iter().all(|id| {
                devices
                    .iter()
                    .any(|device| device["node_id"] == *id && device["is_main"] == (*id == main))
            })
    });
}

/// Leaves, and checks that the next document starts without a main device.
fn check_leaving(mut device: Device, dir: &TempDir, id: &str) {
    device.ok(json!({"cmd": "leave"}));
    assert_eq!(state(dir)["main_device_id"], Value::Null);
    device.start();
    let status = device.wait_status("idle", &[id]);
    assert_eq!(status["devices"].as_array().unwrap().len(), 1);
    assert_eq!(status["devices"][0]["is_main"], false);
    device.close_within(PATIENCE);
}

/// Asserts that no content of the other device came before the result.
fn check_order(device: &Device, is_result: impl Fn(&Value) -> bool) {
    let result = device.seen.iter().position(is_result).unwrap();
    let early = device.seen[..result]
        .iter()
        .filter(|event| event["type"].as_str().unwrap().starts_with("remote_"));
    assert_eq!(early.count(), 0, "content came before the result");
}

fn nearby_pairing_with_a_main_device(mode: &str, flipped: &str) {
    let (dir_a, dir_b) = (TempDir::new(), TempDir::new());
    let port = free_port();
    let (mut a, id_a) = on_lan(&dir_a, "Studio", "macos", &port);
    let (mut b, id_b) = on_lan(&dir_b, "x1", "linux", &port);
    // Each has content of its own before.
    a.ok(json!({"cmd": "push_workspace", "profile_key": "work", "json": "[1]"}));
    b.ok(json!({"cmd": "push_workspace", "profile_key": "work", "json": "[9]"}));
    wait_nearby(&mut a, &id_b);
    let bad = json!({"cmd": "pair_peer", "node_id": id_b, "mode": "replace"});
    assert_eq!(
        a.refused(bad),
        "mode must be merge, prefer_self or prefer_peer"
    );
    let (at_a, at_b) = ask_with(&mut a, &mut b, &id_a, &id_b, json!({"mode": mode}));
    assert_eq!(at_a["mode"], mode);
    assert_eq!(at_b["mode"], flipped);
    respond(&mut a, &at_a, true);
    respond(&mut b, &at_b, true);
    let is_result = |event: &Value| event["type"] == "pair_result";
    let result_a = a.wait("pair_result", is_result);
    let result_b = b.wait("pair_result", is_result);
    for (result, request, name) in [(&result_a, &at_a, "x1"), (&result_b, &at_b, "Studio")] {
        assert_eq!(result["session_id"], request["session_id"]);
        assert_eq!(result["ok"], true);
        assert_eq!(result["peer_name"], name);
    }
    check_authority(
        (&mut a, &result_a),
        (&mut b, &result_b),
        mode == "prefer_self",
    );
    check_order(&a, is_result);
    check_order(&b, is_result);

    let ids = [id_a.as_str(), &id_b];
    let main = if mode == "prefer_self" { &id_a } else { &id_b };
    wait_main(&mut a, &ids, main);
    wait_main(&mut b, &ids, main);
    a.close_within(PATIENCE);
    b.close_within(PATIENCE);
    let (mut a, _) = on_lan(&dir_a, "Studio", "macos", &port);
    let (mut b, _) = on_lan(&dir_b, "x1", "linux", &port);
    wait_main(&mut a, &ids, main);
    wait_main(&mut b, &ids, main);
    check_leaving(a, &dir_a, &id_a);
    check_leaving(b, &dir_b, &id_b);
}

#[test]
fn the_asking_device_can_be_the_main_one() {
    nearby_pairing_with_a_main_device("prefer_self", "prefer_peer");
}

#[test]
fn the_answering_device_can_be_the_main_one() {
    nearby_pairing_with_a_main_device("prefer_peer", "prefer_self");
}

fn code_pairing_with_a_main_device(mode: &str) {
    let relay = Relay::start();
    let dirs = [TempDir::new(), TempDir::new()];
    let (mut host, id_host) = relay.device(&dirs[0], "Studio", "120");
    let (mut guest, id_guest) = relay.device(&dirs[1], "x1", "120");
    host.ok(json!({"cmd": "push_workspace", "profile_key": "work", "json": "[1]"}));
    let code = offer(&mut host, 120);
    let bad = json!({"cmd": "join_code", "code": code, "mode": ""});
    assert_eq!(
        guest.refused(bad),
        "mode must be merge, prefer_self or prefer_peer"
    );
    let reply = guest.ok(json!({"cmd": "join_code", "code": code, "mode": mode}));
    assert_eq!(reply["peer_name"], "Studio");
    let is_result = |event: &Value| event["type"] == "pair_result";
    let result = host.wait("pair_result", is_result);
    assert!(result["session_id"].as_str().unwrap().starts_with("code-"));
    assert_eq!(result["ok"], true);
    assert_eq!(result["peer_name"], "x1");
    check_authority(
        (&mut guest, &reply),
        (&mut host, &result),
        mode == "prefer_self",
    );
    check_order(&host, is_result);
    check_order(&guest, |event| event["id"] == reply["id"]);
    // The guest has the reply and needs no second result.
    assert!(!guest.seen.iter().any(is_result));

    let main = if mode == "prefer_self" {
        &id_guest
    } else {
        &id_host
    };
    let ids = [id_host.as_str(), &id_guest];
    wait_main(&mut host, &ids, main);
    wait_main(&mut guest, &ids, main);
    // A device that merges later learns it from the document.
    let dir = TempDir::new();
    let (mut late, id_late) = relay.device(&dir, "Late", "120");
    late.ok(json!({"cmd": "join_ticket", "ticket": host.ticket()}));
    wait_main(&mut late, &[&id_host, &id_guest, &id_late], main);
}

#[test]
fn the_device_that_types_a_code_can_be_the_main_one() {
    code_pairing_with_a_main_device("prefer_self");
}

#[test]
fn the_device_that_shows_a_code_can_be_the_main_one() {
    code_pairing_with_a_main_device("prefer_peer");
}

/// Pairs over a relay with a device whose firewall drops what comes in directly.
fn check_firewalled_pairing(a: &mut Device, b: &mut Device, id_a: &str, id_b: &str) {
    let started = Instant::now();
    let (at_a, at_b) = ask(a, b, id_a, id_b);
    let took = started.elapsed();
    assert!(took < Duration::from_secs(10), "dialing took {took:?}");
    respond(a, &at_a, true);
    respond(b, &at_b, true);
    for device in [&mut *a, &mut *b] {
        assert_eq!(wait_type(device, "pair_result")["ok"], true);
    }
    check_sync(a, b);
}

#[test]
fn a_nearby_device_behind_a_firewall_pairs_over_its_relay() {
    let relay = Relay::start();
    let (dir_a, dir_b) = (TempDir::new(), TempDir::new());
    let port = free_port();
    let args = ["--relay-url", &relay.url, "--lan-port", &port];
    let mut a = Device::spawn_with(&dir_a.0, "Studio", "macos", &args);
    let id_a = a.start();
    let args = [&args[..], &["--relay-only"]].concat();
    let mut b = Device::spawn_with(&dir_b.0, "x1", "linux", &args);
    let id_b = b.start();
    wait_nearby(&mut b, &id_a);
    // The first announcement may come before the device has met its relay.
    std::thread::sleep(Duration::from_secs(4));
    wait_nearby(&mut a, &id_b);
    check_firewalled_pairing(&mut a, &mut b, &id_a, &id_b);
}

#[test]
fn an_unreachable_address_does_not_hold_up_the_relay() {
    let relay = Relay::start();
    let (dir_a, dir_b) = (TempDir::new(), TempDir::new());
    let port = free_port();
    let args = ["--relay-url", &relay.url, "--lan-port", &port];
    let mut a = Device::spawn_with(&dir_a.0, "Studio", "macos", &args);
    let id_a = a.start();
    let (mut b, id_b) = relay.firewalled(&dir_b, "x1");
    // Announced for B: a port that swallows packets, and the relay.
    let deaf = UdpSocket::bind((Ipv4Addr::LOCALHOST, 0)).unwrap();
    let packet = json!({
        "v": 1,
        "node_id": id_b,
        "name": "x1",
        "os": "linux",
        "addrs": [deaf.local_addr().unwrap()],
        "relay_url": relay.url,
    });
    let port: u16 = port.parse().unwrap();
    deaf.send_to(packet.to_string().as_bytes(), (Ipv4Addr::LOCALHOST, port))
        .unwrap();
    wait_nearby(&mut a, &id_b);
    check_firewalled_pairing(&mut a, &mut b, &id_a, &id_b);
}

fn offer(device: &mut Device, ttl: u64) -> String {
    let reply = device.ok(json!({"cmd": "start_code_pair"}));
    assert_eq!(reply["expires_in_secs"], ttl);
    reply["code"].as_str().unwrap().to_owned()
}

/// The same code with its last word replaced.
fn misspelled(code: &str) -> String {
    let mut chars: Vec<char> = code.chars().collect();
    let last = chars.last_mut().unwrap();
    *last = if *last == 'Z' { 'A' } else { 'Z' };
    chars.into_iter().collect()
}

const WRONG: &str = "the code is not correct";
const NOBODY: &str = "no device found for this code; it may have expired";

#[test]
fn a_typed_code_pairs_and_syncs_once() {
    let relay = Relay::start();
    let dirs = [TempDir::new(), TempDir::new()];
    let (mut a, id_a) = relay.device(&dirs[0], "A", "120");
    let (mut b, id_b) = relay.device(&dirs[1], "B", "120");
    a.ok(json!({"cmd": "push_workspace", "json": r#"{"spaces":[1]}"#}));
    for bad in ["", "A7K", "A7K9P0", "A7K9P2Z"] {
        let error = b.refused(json!({"cmd": "join_code", "code": bad}));
        assert_eq!(error, "that is not a pairing code");
    }
    let code = offer(&mut a, 120);
    let error = a.refused(json!({"cmd": "join_code", "code": code}));
    assert_eq!(error, "this device is showing that code");
    let error = b.refused(json!({"cmd": "join_code", "code": misspelled(&code)}));
    assert_eq!(error, WRONG);

    let typed = code.to_lowercase().replace(' ', "-");
    let reply = b.ok(json!({"cmd": "join_code", "code": typed}));
    let result = wait_type(&mut a, "pair_result");
    for (event, name) in [(&reply, "A"), (&result, "B")] {
        assert_eq!(event["ok"], true);
        assert_eq!(event["peer_name"], name);
        assert_eq!(event["initial_sync"], "merge");
        assert_eq!(event["replace_epoch"], 0);
    }
    wait_content(&mut b, "remote_workspace", r#"{"spaces":[1]}"#);
    check_sync(&mut a, &mut b);
    a.ok(json!({"cmd": "sync_now"}));
    a.wait_status("synced", &[&id_a, &id_b]);

    // The code worked once and is gone. A ticket fits the same field.
    let dir = TempDir::new();
    let (mut c, _) = relay.device(&dir, "C", "120");
    let error = c.refused(json!({"cmd": "join_code", "code": code}));
    assert_eq!(error, NOBODY);
    let ticket = a.ticket();
    let error = c.refused(json!({"cmd": "join_code", "code": ticket, "mode": "prefer_self"}));
    assert_eq!(error, "a ticket can only merge; use a pairing code");
    c.ok(json!({"cmd": "join_code", "code": ticket}));
    wait_content(&mut c, "remote_workspace", r#"{"from":"a"}"#);

    let secrets = [code.as_str(), &ticket[..60]];
    for device in [a, b, c] {
        for event in device.seen.iter().filter(|event| event["type"] != "reply") {
            let text = event.to_string();
            assert!(secrets.iter().all(|secret| !text.contains(secret)));
        }
        assert_eq!(device.close_within(PATIENCE), "");
    }
}

#[test]
fn replaced_and_guessed_codes_share_nothing() {
    let relay = Relay::start();
    let dirs = [TempDir::new(), TempDir::new()];
    let (mut a, _) = relay.device(&dirs[0], "A", "120");
    let (mut b, _) = relay.device(&dirs[1], "B", "120");
    a.ok(json!({"cmd": "push_workspace", "json": r#""private""#}));

    // Rotated: only the newest code works, and guesses are limited.
    let old = offer(&mut a, 120);
    let code = offer(&mut a, 120);
    assert_ne!(old, code);
    let error = b.refused(json!({"cmd": "join_code", "code": old}));
    assert!([WRONG, NOBODY].contains(&error.as_str()), "{error}");
    let fresh = offer(&mut a, 120);
    for _ in 0..3 {
        let error = b.refused(json!({"cmd": "join_code", "code": misspelled(&fresh)}));
        assert_eq!(error, WRONG);
    }
    let error = b.refused(json!({"cmd": "join_code", "code": fresh}));
    assert_eq!(error, NOBODY);

    assert_eq!(b.remote_events(Duration::ZERO), [] as [Value; 0]);
    assert_eq!(state(&dirs[1])["peers"], json!([]));
}

#[test]
fn a_cancelled_code_fails() {
    let relay = Relay::start();
    let dirs = [TempDir::new(), TempDir::new()];
    let (mut a, _) = relay.device(&dirs[0], "A", "120");
    let (mut b, _) = relay.device(&dirs[1], "B", "120");
    let code = offer(&mut a, 120);
    a.ok(json!({"cmd": "cancel_code_pair"}));
    a.ok(json!({"cmd": "cancel_code_pair"}));
    let error = b.refused(json!({"cmd": "join_code", "code": code}));
    assert_eq!(error, NOBODY);
    assert_eq!(state(&dirs[1])["peers"], json!([]));
}

#[test]
fn an_expired_code_fails() {
    let relay = Relay::start();
    let dirs = [TempDir::new(), TempDir::new()];
    let (mut a, _) = relay.device(&dirs[0], "A", "1");
    let (mut b, _) = relay.device(&dirs[1], "B", "120");
    let code = offer(&mut a, 1);
    std::thread::sleep(Duration::from_millis(1500));
    let error = b.refused(json!({"cmd": "join_code", "code": code}));
    assert_eq!(error, NOBODY);
    assert_eq!(state(&dirs[1])["peers"], json!([]));

    // Without a relay there is no code to show.
    let dir = TempDir::new();
    let (mut offline, _) = Device::started(&dir.0, "C", "macos");
    let error = offline.refused(json!({"cmd": "start_code_pair"}));
    assert_eq!(error, "cannot reach a relay; check the internet connection");
}
