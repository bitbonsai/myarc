use myarc_control::{
    Area, ControlService, EvalData, EvalResult, MAX_EVAL_RESULT_BYTES, MAX_EVAL_SCRIPT_BYTES,
    MAX_URL_LENGTH, Outcome, Request, Routed, SharedTab, TabAction, TabResult, TabState, check_url,
    eval_response, format_tab_handle, in_profile, parse_tab_handle, profile_tag, registry, route,
    route_with_shared, tab_handle, tab_response,
};
use myarc_workspace::{DEFAULT_PROFILE_ID, DEFAULT_SPACE_ID, DEFAULT_WINDOW_ID, Workspace};
use serde_json::{Value, json};

fn request(command: &str, params: Value) -> Request {
    Request {
        id: String::from("r1"),
        command: command.to_owned(),
        params,
    }
}

fn routed(workspace: &mut Workspace, command: &str, params: Value) -> Routed {
    route(workspace, DEFAULT_WINDOW_ID, &request(command, params))
}

fn action(workspace: &mut Workspace, command: &str, params: Value) -> TabAction {
    match routed(workspace, command, params) {
        Routed::Tab(action) | Routed::SharedTab { action, .. } => action,
        Routed::Answered(response) => panic!("{command} answered {response:?}"),
    }
}

fn refused(workspace: &mut Workspace, command: &str, params: Value) -> Outcome {
    match routed(workspace, command, params) {
        Routed::Answered(response) => response.outcome,
        Routed::Tab(action) | Routed::SharedTab { action, .. } => {
            panic!("{command} should be refused, got {action:?}")
        }
    }
}

/// A workspace with an agent Space holding one tab, and a tab in Everyday.
fn seeded() -> (Workspace, u64, u64) {
    let mut workspace = Workspace::default();
    let agent = workspace.ensure_agent_space(DEFAULT_PROFILE_ID).unwrap();
    let agent_tab = workspace.add_temporary_item(agent).unwrap();
    let user_tab = workspace.add_temporary_item(DEFAULT_SPACE_ID).unwrap();
    (workspace, agent_tab, user_tab)
}

fn selected_space(workspace: &Workspace) -> u64 {
    workspace
        .sidebar_snapshot(DEFAULT_WINDOW_ID)
        .unwrap()
        .current_space
        .id
}

#[test]
fn tab_commands_are_implemented_but_unsupported_without_a_browser() {
    let tabs: Vec<_> = registry()
        .iter()
        .filter(|spec| spec.area == Area::Tabs)
        .collect();
    assert_eq!(tabs.len(), 8);
    let mut service = ControlService::new();
    for spec in tabs {
        assert!(spec.implemented, "{}", spec.id);
        let response = service.handle(request(
            spec.id,
            json!({ "url": "https://example.test/", "tab": "t1" }),
        ));
        match response.outcome {
            Outcome::Unsupported { reason } => {
                assert!(reason.contains("running myArc browser"), "{reason}");
            }
            other => panic!("{} should be unsupported: {other:?}", spec.id),
        }
    }
    // Answered before it ran, so no agent Space appeared.
    let spaces = service.handle(request("space.list", Value::Null));
    let Outcome::Success { data } = spaces.outcome else {
        panic!("space.list failed");
    };
    assert_eq!(data["spaces"].as_array().unwrap().len(), 1);
}

#[test]
fn open_creates_the_agent_space_without_switching() {
    let mut workspace = Workspace::default();
    let opened = action(
        &mut workspace,
        "tab.open",
        json!({ "url": "http://127.0.0.1:8000/page1.html" }),
    );
    let agent = workspace.agent_space_of(DEFAULT_PROFILE_ID).expect("agent");
    assert_eq!(
        opened,
        TabAction::Open {
            space_id: agent,
            url: String::from("http://127.0.0.1:8000/page1.html"),
        }
    );
    assert_eq!(selected_space(&workspace), DEFAULT_SPACE_ID);
    // A second open reuses it.
    let again = action(
        &mut workspace,
        "tab.open",
        json!({ "url": "HTTPS://example.test/" }),
    );
    assert!(matches!(again, TabAction::Open { space_id, .. } if space_id == agent));
}

#[test]
fn only_http_and_https_urls_open() {
    let mut workspace = Workspace::default();
    for url in [
        "file:///etc/hosts",
        "chrome://settings",
        "javascript:alert(1)",
        "data:text/html,<p>hi</p>",
        "about:blank",
        "blob:https://example.test/1",
        "view-source:https://example.test/",
        "https://user:secret@example.test/",
        "http://user@example.test/",
    ] {
        match refused(&mut workspace, "tab.open", json!({ "url": url })) {
            Outcome::Denied { .. } => {}
            other => panic!("{url} should be denied: {other:?}"),
        }
    }
    for url in [
        "",
        "example.test",
        " javascript:alert(1)",
        "java\tscript:alert(1)",
        "https://example.test/\n",
    ] {
        match refused(&mut workspace, "tab.open", json!({ "url": url })) {
            Outcome::Invalid { .. } => {}
            other => panic!("{url:?} should be invalid: {other:?}"),
        }
    }
    let long = format!("https://example.test/{}", "a".repeat(MAX_URL_LENGTH));
    match refused(&mut workspace, "tab.open", json!({ "url": long })) {
        Outcome::Invalid { reason } => assert!(reason.contains("8192"), "{reason}"),
        other => panic!("long URL should be invalid: {other:?}"),
    }
    // Nothing was opened, so no agent Space was made either.
    assert_eq!(workspace.agent_space_of(DEFAULT_PROFILE_ID), None);
    assert!(check_url("https://example.test/a@b?c=d@e").is_ok());
    assert!(check_url(&format!("https://e.test/{}", "a".repeat(8000))).is_ok());
}

#[test]
fn handles_round_trip_and_reject_lookalikes() {
    assert_eq!(tab_handle(12), "t12");
    assert_eq!(parse_tab_handle("t12"), Some(12));
    for handle in [
        "", "t", "12", "t0", "t012", "T12", "t1x", "t-1", "t+1", " t1",
    ] {
        assert_eq!(parse_tab_handle(handle), None, "{handle:?}");
    }
    assert_eq!(parse_tab_handle("t99999999999999999999"), None);
}

#[test]
fn handles_name_their_profile() {
    assert_eq!(profile_tag("Default"), "");
    assert_eq!(profile_tag("Profile 1"), "p1");
    assert_eq!(profile_tag("Profile 12"), "p12");
    let odd = profile_tag("Profile 01");
    assert!(odd.starts_with('x') && odd.len() == 17, "{odd}");
    let custom = profile_tag("Work");
    assert!(custom.starts_with('x') && custom.len() == 17, "{custom}");
    assert_eq!(profile_tag("Work"), custom);
    assert_ne!(profile_tag("Work 2"), custom);

    assert_eq!(in_profile("p1", || tab_handle(12)), "t12-p1");
    assert_eq!(tab_handle(12), "t12", "the tag ends with in_profile");
    assert_eq!(parse_tab_handle("t12-p1"), Some(12));
    assert_eq!(parse_tab_handle(&format!("t12-{custom}")), Some(12));
    for handle in [
        "t12-",
        "t12-p",
        "t12-p01",
        "t12-q1",
        "t12-xABC",
        "t12-p1-p2",
        "t-p1",
    ] {
        assert_eq!(parse_tab_handle(handle), None, "{handle:?}");
    }
}

#[test]
fn a_handle_from_another_profile_is_denied() {
    let (mut workspace, agent_tab, _) = seeded();
    let default_handle = tab_handle(agent_tab);
    let p1_handle = in_profile("p1", || tab_handle(agent_tab));
    let p2_handle = in_profile("p2", || tab_handle(agent_tab));
    // Both Profiles number their items from 1, so only the tag tells them apart.
    for (profile, handle) in [
        ("p1", &default_handle),
        ("p1", &p2_handle),
        ("", &p1_handle),
    ] {
        for command in ["tab.close", "tab.navigate", "page.snapshot"] {
            let params = json!({ "tab": handle, "url": "https://example.test/" });
            let params = if command == "tab.navigate" {
                params
            } else {
                json!({ "tab": handle })
            };
            match in_profile(profile, || refused(&mut workspace, command, params)) {
                Outcome::Denied { reason } => {
                    assert!(reason.contains("another Profile"), "{reason}")
                }
                other => panic!("{command} {handle} in {profile:?} should be denied: {other:?}"),
            }
        }
    }
    assert_eq!(
        in_profile("p1", || action(
            &mut workspace,
            "tab.close",
            json!({ "tab": p1_handle })
        )),
        TabAction::Close { item: agent_tab }
    );
    let tab = TabState {
        item: agent_tab,
        ..TabState::default()
    };
    let response = in_profile("p1", || {
        tab_response(&request("tabs.list", json!({})), TabResult::Done(vec![tab]))
    });
    match response.outcome {
        Outcome::Success { data } => assert_eq!(data["tabs"][0]["handle"], p1_handle),
        other => panic!("tabs.list should succeed: {other:?}"),
    }
}

#[test]
fn tab_handles_are_scoped_to_the_agent_space() {
    let (mut workspace, agent_tab, user_tab) = seeded();
    let handle = tab_handle(agent_tab);
    assert_eq!(
        action(&mut workspace, "tab.reload", json!({ "tab": handle })),
        TabAction::Reload { item: agent_tab }
    );
    assert_eq!(
        action(
            &mut workspace,
            "tab.navigate",
            json!({ "tab": handle, "url": "https://example.test/2" }),
        ),
        TabAction::Navigate {
            item: agent_tab,
            url: String::from("https://example.test/2"),
        }
    );
    for command in [
        "tab.activate",
        "tab.close",
        "tab.back",
        "tab.forward",
        "tab.reload",
    ] {
        match refused(
            &mut workspace,
            command,
            json!({ "tab": tab_handle(user_tab) }),
        ) {
            Outcome::Denied { reason } => {
                assert!(reason.contains("outside the agent Space"), "{reason}")
            }
            other => panic!("{command} should be denied: {other:?}"),
        }
        match refused(&mut workspace, command, json!({ "tab": "t999" })) {
            Outcome::Stale { reason } => assert!(reason.contains("t999"), "{reason}"),
            other => panic!("{command} should be stale: {other:?}"),
        }
        assert!(matches!(
            refused(&mut workspace, command, json!({ "tab": "tab-1" })),
            Outcome::Invalid { .. }
        ));
    }
    // A closed tab's handle goes stale.
    workspace.live_tab_closed(agent_tab).unwrap();
    assert!(matches!(
        refused(&mut workspace, "tab.back", json!({ "tab": handle })),
        Outcome::Stale { .. }
    ));
    // A denied navigate never checks its URL first.
    assert!(matches!(
        refused(
            &mut workspace,
            "tab.navigate",
            json!({ "tab": tab_handle(user_tab), "url": "file:///etc/hosts" }),
        ),
        Outcome::Denied { .. }
    ));
}

#[test]
fn list_names_only_agent_space_items() {
    let mut empty = Workspace::default();
    empty.add_temporary_item(DEFAULT_SPACE_ID).unwrap();
    assert_eq!(
        action(&mut empty, "tabs.list", Value::Null),
        TabAction::List {
            items: vec![],
            shared: vec![],
        }
    );
    assert_eq!(empty.agent_space_of(DEFAULT_PROFILE_ID), None);

    let (mut workspace, agent_tab, _) = seeded();
    let agent = workspace.agent_space_of(DEFAULT_PROFILE_ID).unwrap();
    let second = workspace.add_temporary_item(agent).unwrap();
    assert_eq!(
        action(&mut workspace, "tabs.list", Value::Null),
        TabAction::List {
            items: vec![agent_tab, second],
            shared: vec![],
        }
    );
    assert!(matches!(
        refused(&mut workspace, "tabs.list", json!({ "tab": "t1" })),
        Outcome::Invalid { .. }
    ));
}

#[test]
fn space_commands_still_run_through_route() {
    let mut workspace = Workspace::default();
    match routed(&mut workspace, "space.create", json!({ "name": "Work" })) {
        Routed::Answered(response) => {
            assert!(matches!(response.outcome, Outcome::Success { .. }))
        }
        Routed::Tab(action) | Routed::SharedTab { action, .. } => {
            panic!("space.create became {action:?}")
        }
    }
    assert_eq!(workspace.snapshot().spaces.len(), 2);
}

#[test]
fn tab_responses_carry_the_tab_state() {
    let tab = TabState {
        item: 7,
        url: String::from("http://127.0.0.1:8000/page1.html"),
        title: "t".repeat(5000),
        loading: false,
        can_go_back: true,
        can_go_forward: false,
        ..TabState::default()
    };
    let state = json!({
        "handle": "t7",
        "url": "http://127.0.0.1:8000/page1.html",
        "title": "t".repeat(1024),
        "loading": false,
        "can_go_back": true,
        "can_go_forward": false,
    });
    let shape = |command: &str, result: TabResult| {
        serde_json::to_value(tab_response(&request(command, Value::Null), result)).unwrap()
    };
    assert_eq!(
        shape("tab.back", TabResult::Done(vec![tab.clone()])),
        json!({ "id": "r1", "command": "tab.back", "status": "success", "data": { "tab": state } })
    );
    assert_eq!(
        shape("tabs.list", TabResult::Done(vec![tab.clone()]))["data"],
        json!({ "tabs": [state] })
    );
    assert_eq!(
        shape("tabs.list", TabResult::Done(vec![]))["data"],
        json!({ "tabs": [] })
    );
    assert_eq!(
        shape("tab.close", TabResult::Done(vec![tab.clone()]))["data"],
        json!({ "tab": state, "closed": true })
    );
    assert_eq!(
        shape(
            "tab.navigate",
            TabResult::Unknown {
                reason: String::from("no commit"),
                tabs: vec![tab],
            },
        ),
        json!({
            "id": "r1",
            "command": "tab.navigate",
            "status": "outcome_unknown",
            "reason": "no commit",
            "data": { "tab": state },
        })
    );
    assert_eq!(
        shape(
            "tab.reload",
            TabResult::Failed(Outcome::Stale {
                reason: String::from("gone"),
            }),
        ),
        json!({ "id": "r1", "command": "tab.reload", "status": "stale", "reason": "gone" })
    );
}

#[test]
fn snapshot_is_scoped_to_the_agent_space() {
    let (mut workspace, agent_tab, user_tab) = seeded();
    assert_eq!(
        action(
            &mut workspace,
            "page.snapshot",
            json!({ "tab": tab_handle(agent_tab) })
        ),
        TabAction::Snapshot { item: agent_tab }
    );
    match refused(
        &mut workspace,
        "page.snapshot",
        json!({ "tab": tab_handle(user_tab) }),
    ) {
        Outcome::Denied { reason } => assert!(reason.contains("outside the agent Space")),
        other => panic!("should be denied: {other:?}"),
    }
    assert!(matches!(
        refused(&mut workspace, "page.snapshot", json!({ "tab": "t999" })),
        Outcome::Stale { .. }
    ));
    assert!(matches!(
        refused(
            &mut workspace,
            "page.snapshot",
            json!({ "tab": tab_handle(agent_tab), "depth": 3 })
        ),
        Outcome::Invalid { .. }
    ));
    let mut service = ControlService::new();
    let response = service.handle(request("page.snapshot", json!({ "tab": "t1" })));
    assert!(matches!(response.outcome, Outcome::Unsupported { .. }));
}

#[test]
fn screenshot_is_scoped_and_bounded() {
    use myarc_control::{
        MAX_SCREENSHOT_BASE64_BYTES, ScreenshotData, ScreenshotResult, screenshot_response,
    };
    let (mut workspace, agent_tab, user_tab) = seeded();
    assert_eq!(
        action(
            &mut workspace,
            "page.screenshot",
            json!({ "tab": tab_handle(agent_tab) })
        ),
        TabAction::Screenshot { item: agent_tab }
    );
    assert!(matches!(
        refused(
            &mut workspace,
            "page.screenshot",
            json!({ "tab": tab_handle(user_tab) })
        ),
        Outcome::Denied { .. }
    ));
    assert!(matches!(
        refused(&mut workspace, "page.screenshot", json!({ "tab": "t999" })),
        Outcome::Stale { .. }
    ));
    let req = request("page.screenshot", json!({ "tab": tab_handle(agent_tab) }));
    let ok = screenshot_response(
        &req,
        ScreenshotResult::Done(ScreenshotData {
            item: agent_tab,
            url: String::from("https://example.test/page"),
            title: String::from("Example"),
            mime_type: String::from("image/png"),
            width: 800,
            height: 600,
            data_base64: String::from("iVBORw0KGgo="),
        }),
    );
    match ok.outcome {
        Outcome::Success { data } => {
            assert_eq!(data["tab"], tab_handle(agent_tab));
            assert_eq!(data["mime_type"], "image/png");
            assert_eq!(data["width"], 800);
            assert_eq!(data["height"], 600);
            assert_eq!(data["data_base64"], "iVBORw0KGgo=");
        }
        other => panic!("expected success: {other:?}"),
    }
    let too_big = screenshot_response(
        &req,
        ScreenshotResult::Done(ScreenshotData {
            item: agent_tab,
            url: String::from("https://example.test/page"),
            title: String::from("Example"),
            mime_type: String::from("image/png"),
            width: 800,
            height: 600,
            data_base64: "A".repeat(MAX_SCREENSHOT_BASE64_BYTES + 1),
        }),
    );
    assert!(matches!(too_big.outcome, Outcome::Invalid { .. }));
    let empty = screenshot_response(
        &req,
        ScreenshotResult::Done(ScreenshotData {
            item: agent_tab,
            url: String::from("https://example.test/page"),
            title: String::from("Example"),
            mime_type: String::from("image/png"),
            width: 0,
            height: 0,
            data_base64: String::new(),
        }),
    );
    assert!(matches!(empty.outcome, Outcome::OutcomeUnknown { .. }));
}

#[test]
fn hover_dblclick_focus_and_scroll_into_view_are_scoped_and_need_a_ref() {
    use myarc_control::actions::{ActKind, PageAction};
    let (mut workspace, agent_tab, user_tab) = seeded();
    for (command, kind) in [
        ("page.hover", ActKind::Hover),
        ("page.dblclick", ActKind::DoubleClick),
        ("page.focus", ActKind::Focus),
        ("page.scroll_into_view", ActKind::ScrollIntoView),
    ] {
        assert_eq!(
            action(
                &mut workspace,
                command,
                json!({ "tab": tab_handle(agent_tab), "revision": "1.1", "ref": "e2" })
            ),
            TabAction::Act(PageAction {
                item: agent_tab,
                revision: String::from("1.1"),
                element: Some(String::from("e2")),
                kind,
                quiet: false,
            })
        );
        match refused(
            &mut workspace,
            command,
            json!({ "tab": tab_handle(user_tab), "revision": "1.1", "ref": "e2" }),
        ) {
            Outcome::Denied { reason } => {
                assert!(reason.contains("outside the agent Space"), "{reason}")
            }
            other => panic!("{command} should be denied: {other:?}"),
        }
        assert!(matches!(
            refused(
                &mut workspace,
                command,
                json!({ "tab": tab_handle(agent_tab), "revision": "1.1" })
            ),
            Outcome::Invalid { .. }
        ));
        assert!(matches!(
            refused(
                &mut workspace,
                command,
                json!({ "tab": tab_handle(agent_tab), "revision": "1.1", "ref": "nope" })
            ),
            Outcome::Invalid { .. }
        ));
    }
}

#[test]
fn scroll_and_wait_are_scoped_and_validated() {
    use myarc_control::actions::{ActKind, PageAction, ScrollDirection};
    let (mut workspace, agent_tab, user_tab) = seeded();
    assert_eq!(
        action(
            &mut workspace,
            "page.scroll",
            json!({ "tab": tab_handle(agent_tab), "revision": "1.1", "direction": "down" })
        ),
        TabAction::Act(PageAction {
            item: agent_tab,
            revision: String::from("1.1"),
            element: None,
            kind: ActKind::Scroll {
                direction: ScrollDirection::Down,
            },
            quiet: false,
        })
    );
    assert!(matches!(
        refused(
            &mut workspace,
            "page.scroll",
            json!({ "tab": tab_handle(agent_tab), "revision": "1.1", "direction": "sideways" })
        ),
        Outcome::Invalid { .. }
    ));
    assert_eq!(
        action(
            &mut workspace,
            "page.wait",
            json!({ "tab": tab_handle(agent_tab), "timeout_ms": 2500 })
        ),
        TabAction::Wait {
            item: agent_tab,
            timeout_ms: 2500
        }
    );
    assert_eq!(
        action(
            &mut workspace,
            "page.wait",
            json!({ "tab": tab_handle(agent_tab) })
        ),
        TabAction::Wait {
            item: agent_tab,
            timeout_ms: 10_000
        }
    );
    assert!(matches!(
        refused(
            &mut workspace,
            "page.wait",
            json!({ "tab": tab_handle(user_tab), "timeout_ms": 1000 })
        ),
        Outcome::Denied { .. }
    ));
    assert!(matches!(
        refused(
            &mut workspace,
            "page.wait",
            json!({ "tab": tab_handle(agent_tab), "timeout_ms": 99999 })
        ),
        Outcome::Invalid { .. }
    ));
}

#[test]
fn eval_is_scoped_bounded_and_answers_cleanly() {
    let (mut workspace, agent_tab, user_tab) = seeded();
    let handle = tab_handle(agent_tab);

    // Valid eval on an Agent Space tab routes to TabAction::Eval.
    assert_eq!(
        action(
            &mut workspace,
            "page.eval",
            json!({ "tab": handle, "script": "document.title" })
        ),
        TabAction::Eval {
            item: agent_tab,
            script: String::from("document.title"),
        }
    );

    // Exact 64 KiB boundary is accepted.
    let exact = "a".repeat(MAX_EVAL_SCRIPT_BYTES);
    assert_eq!(
        action(
            &mut workspace,
            "page.eval",
            json!({ "tab": handle, "script": exact })
        ),
        TabAction::Eval {
            item: agent_tab,
            script: exact,
        }
    );

    // Non-Agent Space tab is denied.
    match refused(
        &mut workspace,
        "page.eval",
        json!({ "tab": tab_handle(user_tab), "script": "1 + 1" }),
    ) {
        Outcome::Denied { reason } => {
            assert!(reason.contains("outside the agent Space"), "{reason}");
        }
        other => panic!("user tab eval should be denied: {other:?}"),
    }

    // Tab handle from another Profile is denied.
    let other_profile = in_profile("p1", || tab_handle(agent_tab));
    assert!(matches!(
        refused(
            &mut workspace,
            "page.eval",
            json!({ "tab": other_profile, "script": "1 + 1" })
        ),
        Outcome::Denied { .. }
    ));

    // Closed/unknown tab is stale.
    assert!(matches!(
        refused(
            &mut workspace,
            "page.eval",
            json!({ "tab": "t9999", "script": "1 + 1" })
        ),
        Outcome::Stale { .. }
    ));

    // Oversized, empty, NUL-containing, missing, or unknown params are invalid.
    for bad in [
        json!({ "tab": handle }),
        json!({ "tab": handle, "script": 42 }),
        json!({ "tab": handle, "script": "   " }),
        json!({ "tab": handle, "script": "a\0b" }),
        json!({ "tab": handle, "script": "1+1", "extra": true }),
        json!({ "tab": handle, "script": "a".repeat(MAX_EVAL_SCRIPT_BYTES + 1) }),
    ] {
        assert!(
            matches!(
                refused(&mut workspace, "page.eval", bad.clone()),
                Outcome::Invalid { .. }
            ),
            "expected invalid for {bad}"
        );
    }

    // Without a running browser (--local), page.eval is unsupported.
    let mut service = ControlService::new();
    let local = service.handle(request(
        "page.eval",
        json!({ "tab": "t1", "script": "1 + 1" }),
    ));
    assert!(matches!(local.outcome, Outcome::Unsupported { .. }));

    // Response formatting: ok JSON value, undefined/empty -> null, JS error, oversized value, disabled error.
    let req = request("page.eval", json!({ "tab": handle, "script": "1 + 1" }));
    let ok_resp = eval_response(
        &req,
        EvalResult::Done(EvalData {
            item: agent_tab,
            url: String::from("https://example.test/"),
            title: String::from("Example"),
            ok: true,
            value_json: String::from(r#"{"sum":2}"#),
            error: String::new(),
        }),
    );
    match ok_resp.outcome {
        Outcome::Success { data } => {
            assert_eq!(data["tab"], handle);
            assert_eq!(data["ok"], true);
            assert_eq!(data["value"], json!({ "sum": 2 }));
        }
        other => panic!("expected success: {other:?}"),
    }

    let null_resp = eval_response(
        &req,
        EvalResult::Done(EvalData {
            item: agent_tab,
            url: String::from("https://example.test/"),
            title: String::from("Example"),
            ok: true,
            value_json: String::new(),
            error: String::new(),
        }),
    );
    assert!(matches!(
        null_resp.outcome,
        Outcome::Success { data } if data["ok"] == true && data["value"].is_null()
    ));

    let js_err_resp = eval_response(
        &req,
        EvalResult::Done(EvalData {
            item: agent_tab,
            url: String::from("https://example.test/"),
            title: String::from("Example"),
            ok: false,
            value_json: String::new(),
            error: String::from("ReferenceError: x is not defined"),
        }),
    );
    assert!(matches!(
        js_err_resp.outcome,
        Outcome::Success { data }
            if data["ok"] == false && data["error"] == "ReferenceError: x is not defined"
    ));

    let too_big = eval_response(
        &req,
        EvalResult::Done(EvalData {
            item: agent_tab,
            url: String::from("https://example.test/"),
            title: String::from("Example"),
            ok: true,
            value_json: format!("\"{}\"", "x".repeat(MAX_EVAL_RESULT_BYTES)),
            error: String::new(),
        }),
    );
    assert!(matches!(too_big.outcome, Outcome::Invalid { .. }));

    let disabled = eval_response(
        &req,
        EvalResult::Failed(Outcome::Denied {
            reason: String::from(
                "JavaScript evaluation is disabled. Enable it in Settings > Advanced > Agent Control, or launch myArc with --myarc-allow-control-eval.",
            ),
        }),
    );
    assert!(matches!(
        disabled.outcome,
        Outcome::Denied { reason } if reason.contains("--myarc-allow-control-eval")
    ));
}

#[test]
fn shared_tab_appears_in_tabs_list_while_unshared_sibling_stays_hidden() {
    let (mut workspace, agent_tab, shared_tab) = seeded();
    let unshared_sibling = workspace.add_temporary_item(DEFAULT_SPACE_ID).unwrap();
    let shared = vec![SharedTab {
        item: shared_tab,
        profile_tag: String::new(),
        space: String::new(),
    }];

    match route_with_shared(
        &mut workspace,
        DEFAULT_WINDOW_ID,
        &request("tabs.list", Value::Null),
        &shared,
    ) {
        Routed::Tab(TabAction::List {
            items,
            shared: listed,
        }) => {
            assert_eq!(items, vec![agent_tab]);
            assert_eq!(listed.len(), 1);
            assert_eq!(listed[0].item, shared_tab);
            assert_eq!(listed[0].space, "Everyday");
            assert!(!listed.iter().any(|entry| entry.item == unshared_sibling));
        }
        other => panic!("expected TabAction::List, got {other:?}"),
    }

    // Response JSON includes "shared": true and "space" on shared tabs, and
    // omits them on normal agent Space tabs.
    let agent_tag = profile_tag("Agent Profile");
    let response = in_profile(&agent_tag, || {
        tab_response(
            &request("tabs.list", Value::Null),
            TabResult::Done(vec![
                TabState {
                    item: agent_tab,
                    url: String::from("https://agent.example/"),
                    title: String::from("Agent Tab"),
                    ..TabState::default()
                },
                TabState {
                    item: shared_tab,
                    url: String::from("https://personal.example/"),
                    title: String::from("Shared Tab"),
                    shared: true,
                    space: String::from("Personal"),
                    profile_tag: Some(String::new()),
                    ..TabState::default()
                },
            ]),
        )
    });
    match response.outcome {
        Outcome::Success { data } => {
            let tabs = data["tabs"].as_array().unwrap();
            assert_eq!(tabs.len(), 2);
            assert_eq!(tabs[0]["handle"], format_tab_handle(agent_tab, &agent_tag));
            assert!(tabs[0].get("shared").is_none());
            assert_eq!(tabs[1]["handle"], format_tab_handle(shared_tab, ""));
            assert_eq!(tabs[1]["shared"], true);
            assert_eq!(tabs[1]["space"], "Personal");
        }
        other => panic!("expected success: {other:?}"),
    }
}

#[test]
fn shared_tab_allows_page_commands_and_denies_unshared_sibling() {
    let (mut workspace, _agent_tab, shared_tab) = seeded();
    let unshared_sibling = workspace.add_temporary_item(DEFAULT_SPACE_ID).unwrap();
    let shared_handle = tab_handle(shared_tab);
    let unshared_handle = tab_handle(unshared_sibling);
    let shared = vec![SharedTab {
        item: shared_tab,
        profile_tag: String::new(),
        space: String::from("Everyday"),
    }];

    // Allowed observation and interaction commands succeed on the shared tab.
    let allowed_cases = [
        ("page.snapshot", json!({ "tab": shared_handle })),
        ("page.text", json!({ "tab": shared_handle })),
        ("page.screenshot", json!({ "tab": shared_handle })),
        (
            "page.wait",
            json!({ "tab": shared_handle, "timeout_ms": 1000 }),
        ),
        (
            "page.click",
            json!({ "tab": shared_handle, "revision": "1.1", "ref": "e1" }),
        ),
        (
            "page.fill",
            json!({ "tab": shared_handle, "revision": "1.1", "ref": "e2", "text": "hello" }),
        ),
        (
            "page.batch",
            json!({
                "tab": shared_handle,
                "revision": "1.1",
                "actions": [{ "action": "click", "ref": "e1" }],
            }),
        ),
        (
            "page.eval",
            json!({ "tab": shared_handle, "script": "document.title" }),
        ),
        (
            "page.upload",
            json!({ "tab": shared_handle, "revision": "1.1", "ref": "e2", "paths": ["/tmp/a"] }),
        ),
        (
            "page.dialog",
            json!({ "tab": shared_handle, "action": "accept" }),
        ),
    ];
    for (command, params) in allowed_cases {
        match route_with_shared(
            &mut workspace,
            DEFAULT_WINDOW_ID,
            &request(command, params),
            &shared,
        ) {
            Routed::SharedTab {
                profile_tag: tag,
                action,
            } => {
                assert_eq!(tag, "");
                let target_item = match action {
                    TabAction::Snapshot { item }
                    | TabAction::Screenshot { item }
                    | TabAction::Wait { item, .. }
                    | TabAction::Batch { item, .. }
                    | TabAction::Dialog { item, .. }
                    | TabAction::Eval { item, .. } => item,
                    TabAction::Text(query) => query.item,
                    TabAction::Act(act) => act.item,
                    other => panic!("unexpected action for {command}: {other:?}"),
                };
                assert_eq!(target_item, shared_tab);
            }
            other => panic!("{command} should route to shared tab, got {other:?}"),
        }
    }

    // The exact same commands fail on an unshared tab in the same Space.
    for (command, params) in [
        ("page.snapshot", json!({ "tab": unshared_handle })),
        ("page.text", json!({ "tab": unshared_handle })),
        (
            "page.click",
            json!({ "tab": unshared_handle, "revision": "1.1", "ref": "e1" }),
        ),
        (
            "page.eval",
            json!({ "tab": unshared_handle, "script": "1 + 1" }),
        ),
    ] {
        match route_with_shared(
            &mut workspace,
            DEFAULT_WINDOW_ID,
            &request(command, params),
            &shared,
        ) {
            Routed::Answered(resp) => match resp.outcome {
                Outcome::Denied { reason } => {
                    assert!(reason.contains("outside the agent Space"), "{reason}");
                }
                other => panic!("{command} on unshared tab should be denied, got {other:?}"),
            },
            other => panic!("{command} on unshared tab should be refused, got {other:?}"),
        }
    }

    // Cross-profile case: Agent Profile routing accepts a shared Default tab
    // handle ("t5") and denies an unshared Default tab handle ("t6").
    let agent_tag = profile_tag("Agent Profile");
    let cross_shared = vec![SharedTab {
        item: 5,
        profile_tag: String::new(),
        space: String::from("Personal"),
    }];
    in_profile(&agent_tag, || {
        match route_with_shared(
            &mut workspace,
            DEFAULT_WINDOW_ID,
            &request("page.snapshot", json!({ "tab": "t5" })),
            &cross_shared,
        ) {
            Routed::SharedTab {
                profile_tag: tag,
                action: TabAction::Snapshot { item: 5 },
            } => assert_eq!(tag, ""),
            other => panic!("expected cross-profile shared snapshot, got {other:?}"),
        }
        match route_with_shared(
            &mut workspace,
            DEFAULT_WINDOW_ID,
            &request("page.snapshot", json!({ "tab": "t6" })),
            &cross_shared,
        ) {
            Routed::Answered(resp) => assert!(matches!(resp.outcome, Outcome::Denied { .. })),
            other => panic!("unshared cross-profile tab must be denied, got {other:?}"),
        }
    });
}

#[test]
fn shared_tab_refuses_close_pin_archive_and_reorganize_commands() {
    let (mut workspace, _agent_tab, shared_tab) = seeded();
    let handle = tab_handle(shared_tab);
    let shared = vec![SharedTab {
        item: shared_tab,
        profile_tag: String::new(),
        space: String::from("Everyday"),
    }];

    for (command, params) in [
        ("tab.close", json!({ "tab": handle })),
        ("tab.archive", json!({ "tab": handle })),
        ("tab.pin", json!({ "tab": handle })),
        ("tab.unpin", json!({ "tab": handle })),
        ("tab.move", json!({ "tab": handle })),
        ("tab.rename", json!({ "tab": handle })),
        ("tab.favorite", json!({ "tab": handle })),
        ("tab.activate", json!({ "tab": handle })),
        (
            "tab.navigate",
            json!({ "tab": handle, "url": "https://example.test/" }),
        ),
        ("tab.back", json!({ "tab": handle })),
        ("tab.forward", json!({ "tab": handle })),
    ] {
        match route_with_shared(
            &mut workspace,
            DEFAULT_WINDOW_ID,
            &request(command, params),
            &shared,
        ) {
            Routed::Answered(resp) => match resp.outcome {
                Outcome::Denied { reason } => {
                    assert!(
                        reason.contains("Shared tabs cannot be closed or modified by agents"),
                        "{command}: {reason}"
                    );
                }
                other => panic!("{command} on shared tab should be denied, got {other:?}"),
            },
            other => panic!("{command} on shared tab should be refused, got {other:?}"),
        }
    }
}

#[test]
fn shared_tab_routes_reload_for_the_browser_to_check_a_crash() {
    let (mut workspace, _agent_tab, shared_tab) = seeded();
    let agent_tag = profile_tag("Agent Profile");
    let shared = vec![SharedTab {
        item: shared_tab,
        profile_tag: String::new(),
        space: String::from("Everyday"),
    }];
    in_profile(&agent_tag, || {
        match route_with_shared(
            &mut workspace,
            DEFAULT_WINDOW_ID,
            &request(
                "tab.reload",
                json!({ "tab": format_tab_handle(shared_tab, "") }),
            ),
            &shared,
        ) {
            Routed::SharedTab {
                profile_tag: tag,
                action: TabAction::Reload { item },
            } => {
                assert_eq!(tag, "");
                assert_eq!(item, shared_tab);
            }
            other => panic!("tab.reload on a shared tab should reach the browser, got {other:?}"),
        }
    });
}

#[test]
fn unshared_tab_of_another_profile_says_sharing_ended() {
    let (mut workspace, _agent_tab, shared_tab) = seeded();
    let agent_tag = profile_tag("Agent Profile");
    // After a restart nothing is shared, so a remembered handle such as the
    // CLI's current tab names a tab the agent can no longer reach.
    let handle = format_tab_handle(shared_tab, "");
    in_profile(&agent_tag, || {
        match route_with_shared(
            &mut workspace,
            DEFAULT_WINDOW_ID,
            &request("page.snapshot", json!({ "tab": handle })),
            &[],
        ) {
            Routed::Answered(resp) => match resp.outcome {
                Outcome::Denied { reason } => {
                    assert!(reason.contains("not shared with agents"), "{reason}");
                    assert!(reason.contains("share it again"), "{reason}");
                }
                other => panic!("expected denied, got {other:?}"),
            },
            other => panic!("expected an answer, got {other:?}"),
        }
    });
}

#[test]
fn revoking_shared_tab_immediately_denies_subsequent_commands() {
    let (mut workspace, _agent_tab, shared_tab) = seeded();
    let handle = tab_handle(shared_tab);
    let shared = vec![SharedTab {
        item: shared_tab,
        profile_tag: String::new(),
        space: String::from("Everyday"),
    }];

    // While shared, page.snapshot succeeds.
    assert!(matches!(
        route_with_shared(
            &mut workspace,
            DEFAULT_WINDOW_ID,
            &request("page.snapshot", json!({ "tab": handle })),
            &shared,
        ),
        Routed::SharedTab {
            action: TabAction::Snapshot { item },
            ..
        } if item == shared_tab
    ));

    // After revoking (empty shared list), subsequent page commands are denied immediately.
    for (command, params) in [
        ("page.snapshot", json!({ "tab": handle })),
        ("page.text", json!({ "tab": handle })),
        (
            "page.click",
            json!({ "tab": handle, "revision": "1.1", "ref": "e1" }),
        ),
        ("page.eval", json!({ "tab": handle, "script": "1 + 1" })),
    ] {
        match route_with_shared(
            &mut workspace,
            DEFAULT_WINDOW_ID,
            &request(command, params),
            &[],
        ) {
            Routed::Answered(resp) => assert!(
                matches!(resp.outcome, Outcome::Denied { .. }),
                "{command} should be denied after revoke, got {:?}",
                resp.outcome
            ),
            other => panic!("{command} should be refused after revoke, got {other:?}"),
        }
    }
}

fn answered(workspace: &mut Workspace, command: &str, params: Value) -> Value {
    match routed(workspace, command, params) {
        Routed::Answered(response) => match response.outcome {
            Outcome::Success { data } => data,
            other => panic!("{command} failed: {other:?}"),
        },
        Routed::Tab(action) | Routed::SharedTab { action, .. } => {
            panic!("{command} should be answered directly, got {action:?}")
        }
    }
}

#[test]
fn tab_pin_and_archive_only_touch_agent_space_tabs() {
    let (mut workspace, agent_tab, user_tab) = seeded();
    workspace
        .set_temporary_page(agent_tab, "https://example.test/agent", "Agent")
        .unwrap();
    workspace
        .set_temporary_page(user_tab, "https://example.test/user", "User")
        .unwrap();

    let pinned = answered(
        &mut workspace,
        "tab.pin",
        json!({ "tab": tab_handle(agent_tab) }),
    );
    assert_eq!(pinned["item"]["id"], agent_tab);
    assert_eq!(pinned["item"]["placement"], "pin");
    assert_eq!(pinned["item"]["url"], "https://example.test/agent");
    assert_eq!(pinned["item"]["title"], "Agent");
    let agent = workspace.agent_space_of(DEFAULT_PROFILE_ID).unwrap();
    assert_eq!(
        workspace
            .items()
            .iter()
            .find(|item| item.id == agent_tab)
            .unwrap()
            .placement,
        myarc_workspace::Placement::Pin { space_id: agent }
    );
    // Pinning an already pinned tab is a no-op success.
    assert_eq!(
        answered(
            &mut workspace,
            "tab.pin",
            json!({ "tab": tab_handle(agent_tab) })
        ),
        pinned
    );

    // A pinned tab is not a Today tab, so it cannot go to Archived Tabs.
    assert!(matches!(
        refused(
            &mut workspace,
            "tab.archive",
            json!({ "tab": tab_handle(agent_tab) })
        ),
        Outcome::Invalid { .. }
    ));
    assert!(matches!(
        refused(
            &mut workspace,
            "tab.pin",
            json!({ "tab": tab_handle(user_tab) })
        ),
        Outcome::Denied { .. }
    ));
    assert!(matches!(
        refused(
            &mut workspace,
            "tab.archive",
            json!({ "tab": tab_handle(user_tab) })
        ),
        Outcome::Denied { .. }
    ));
    for command in ["tab.pin", "tab.archive"] {
        assert!(matches!(
            refused(&mut workspace, command, json!({ "tab": "t999" })),
            Outcome::Stale { .. }
        ));
        assert!(matches!(
            refused(&mut workspace, command, json!({ "tab": "bad" })),
            Outcome::Invalid { .. }
        ));
        assert!(matches!(
            refused(&mut workspace, command, json!({})),
            Outcome::Invalid { .. }
        ));

        let other_profile = in_profile("p1", || tab_handle(agent_tab));
        assert!(matches!(
            refused(&mut workspace, command, json!({ "tab": other_profile })),
            Outcome::Denied { .. }
        ));
        match in_profile("p1", || {
            refused(&mut workspace, command, json!({ "tab": "t1" }))
        }) {
            Outcome::Denied { reason } => assert!(reason.contains("another Profile"), "{reason}"),
            other => panic!("{command} cross-profile should be denied: {other:?}"),
        }
    }

    let archive_tab = workspace.add_temporary_item(agent).unwrap();
    workspace
        .set_temporary_page(archive_tab, "https://example.test/archive", "Archive")
        .unwrap();
    let archived = answered(
        &mut workspace,
        "tab.archive",
        json!({ "tab": tab_handle(archive_tab) }),
    );
    assert_eq!(archived["closed"], true);
    assert_eq!(archived["archived"], true);
    assert_eq!(archived["tab"]["id"], archive_tab);
    assert_eq!(archived["archived_tab"]["id"], archive_tab);
    assert_eq!(archived["archived_tab"]["space_id"], agent);
    assert_eq!(
        archived["archived_tab"]["url"],
        "https://example.test/archive"
    );
    assert_eq!(archived["archived_tab"]["title"], "Archive");
    assert!(
        workspace.items().iter().all(|item| item.id != archive_tab),
        "archived tab leaves the sidebar"
    );
    assert!(matches!(
        refused(
            &mut workspace,
            "tab.archive",
            json!({ "tab": tab_handle(archive_tab) })
        ),
        Outcome::Stale { .. }
    ));

    let unremembered = workspace.add_temporary_item(agent).unwrap();
    match refused(
        &mut workspace,
        "tab.archive",
        json!({ "tab": tab_handle(unremembered) }),
    ) {
        Outcome::Invalid { reason } => assert!(reason.contains("remembered page URL"), "{reason}"),
        other => panic!("unremembered tab should not archive silently: {other:?}"),
    }
    assert!(
        workspace.items().iter().any(|item| item.id == unremembered),
        "refused archive keeps the tab"
    );

    let blank = workspace.add_temporary_item(agent).unwrap();
    workspace
        .set_temporary_page(blank, "about:blank", "Blank")
        .unwrap();
    let archived = answered(
        &mut workspace,
        "tab.archive",
        json!({ "tab": tab_handle(blank) }),
    );
    assert_eq!(archived["closed"], true);
    assert_eq!(archived["archived"], false);
    assert_eq!(archived["archived_tab"], Value::Null);
    assert!(
        workspace.items().iter().all(|item| item.id != blank),
        "blank tab still closes"
    );
}

#[test]
fn tab_pin_requires_a_remembered_url() {
    let (mut workspace, agent_tab, _) = seeded();
    match refused(
        &mut workspace,
        "tab.pin",
        json!({ "tab": tab_handle(agent_tab) }),
    ) {
        Outcome::Invalid { reason } => assert!(reason.contains("canonical URL"), "{reason}"),
        other => panic!("pin without a page should be invalid: {other:?}"),
    }
    assert_eq!(
        workspace
            .items()
            .iter()
            .find(|item| item.id == agent_tab)
            .unwrap()
            .placement,
        myarc_workspace::Placement::Temporary {
            space_id: workspace.agent_space_of(DEFAULT_PROFILE_ID).unwrap()
        }
    );
}

#[test]
fn upload_and_dialog_are_scoped_and_validated() {
    use myarc_control::actions::{ActKind, MAX_UPLOAD_FILES, PageAction};
    use myarc_control::dialog::MAX_DIALOG_TEXT_BYTES;
    let (mut workspace, agent_tab, user_tab) = seeded();
    let upload = |tab: u64, paths: Value| json!({ "tab": tab_handle(tab), "revision": "1.1", "ref": "e2", "paths": paths });
    assert_eq!(
        action(
            &mut workspace,
            "page.upload",
            upload(agent_tab, json!(["/tmp/a", "/tmp/b"]))
        ),
        TabAction::Act(PageAction {
            item: agent_tab,
            revision: String::from("1.1"),
            element: Some(String::from("e2")),
            kind: ActKind::Upload {
                paths: vec![String::from("/tmp/a"), String::from("/tmp/b")],
            },
            quiet: false,
        })
    );
    assert!(matches!(
        refused(
            &mut workspace,
            "page.upload",
            upload(user_tab, json!(["/tmp/a"]))
        ),
        Outcome::Denied { .. }
    ));
    for paths in [
        json!([]),
        json!("/tmp/a"),
        json!([1]),
        json!([""]),
        json!(["relative.txt"]),
        json!(["/tmp/a\u{0}b"]),
        json!([format!("/{}", "a".repeat(5000))]),
        json!(vec!["/tmp/a"; MAX_UPLOAD_FILES + 1]),
    ] {
        match refused(
            &mut workspace,
            "page.upload",
            upload(agent_tab, paths.clone()),
        ) {
            Outcome::Invalid { .. } => {}
            other => panic!("{paths} should be invalid: {other:?}"),
        }
    }

    let dialog = |tab: u64, extra: Value| {
        let mut params = json!({ "tab": tab_handle(tab) });
        for (key, value) in extra.as_object().unwrap() {
            params[key] = value.clone();
        }
        params
    };
    assert_eq!(
        action(
            &mut workspace,
            "page.dialog",
            dialog(agent_tab, json!({ "action": "accept", "text": "Ada" }))
        ),
        TabAction::Dialog {
            item: agent_tab,
            accept: true,
            text: Some(String::from("Ada")),
        }
    );
    assert_eq!(
        action(
            &mut workspace,
            "page.dialog",
            dialog(agent_tab, json!({ "action": "dismiss" }))
        ),
        TabAction::Dialog {
            item: agent_tab,
            accept: false,
            text: None,
        }
    );
    assert!(matches!(
        refused(
            &mut workspace,
            "page.dialog",
            dialog(user_tab, json!({ "action": "accept" }))
        ),
        Outcome::Denied { .. }
    ));
    for extra in [
        json!({}),
        json!({ "action": "ok" }),
        json!({ "action": "dismiss", "text": "Ada" }),
        json!({ "action": "accept", "text": "two\nlines" }),
        json!({ "action": "accept", "text": "a".repeat(MAX_DIALOG_TEXT_BYTES + 1) }),
    ] {
        match refused(
            &mut workspace,
            "page.dialog",
            dialog(agent_tab, extra.clone()),
        ) {
            Outcome::Invalid { .. } => {}
            other => panic!("{extra} should be invalid: {other:?}"),
        }
    }
}

#[test]
fn an_open_dialog_travels_with_the_tab_state() {
    use myarc_control::dialog::{DialogKind, PageDialog};
    let state = TabState {
        item: 4,
        dialog: Some(PageDialog {
            kind: DialogKind::Confirm,
            message: String::from("Delete it?"),
            default_text: String::new(),
            blocking: true,
        }),
        ..TabState::default()
    };
    let expected = json!({ "type": "confirm", "message": "Delete it?", "blocking": true });
    let answer = |command: &str| {
        let response = tab_response(
            &request(command, json!({ "tab": "t4", "action": "accept" })),
            TabResult::Done(vec![state.clone()]),
        );
        serde_json::to_value(response).unwrap()["data"].clone()
    };
    assert_eq!(answer("tabs.list")["tabs"][0]["dialog"], expected);
    assert_eq!(answer("page.wait")["tab"]["dialog"], expected);
    let answered = answer("page.dialog");
    assert_eq!(answered["tab"], "t4");
    assert_eq!(answered["action"], "accept");
    assert_eq!(answered["dialog"], expected);
}
