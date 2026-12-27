use std::collections::BTreeSet;

use myarc_control::{
    Area, ControlService, MAX_STRING_PARAM_BYTES, Outcome, PROTOCOL_VERSION, Request, Response,
    dispatch, registry,
};
use myarc_workspace::{AGENT_SPACE_NAME, DEFAULT_PROFILE_ID, DEFAULT_WINDOW_ID, Workspace};
use serde_json::{Value, json};

fn request(command: &str, params: Value) -> Request {
    Request {
        id: String::from("r1"),
        command: command.to_owned(),
        params,
    }
}

fn data(service: &mut ControlService, command: &str, params: Value) -> Value {
    match service.handle(request(command, params)).outcome {
        Outcome::Success { data } => data,
        other => panic!("{command} failed: {other:?}"),
    }
}

fn invalid_reason(service: &mut ControlService, command: &str, params: Value) -> String {
    match service.handle(request(command, params)).outcome {
        Outcome::Invalid { reason } => reason,
        other => panic!("{command} should be invalid: {other:?}"),
    }
}

/// Command IDs in the spec's "Required control surface" table.
fn spec_command_ids() -> BTreeSet<String> {
    let path = concat!(
        env!("CARGO_MANIFEST_DIR"),
        "/../../docs/CONTROL-PROTOCOL.md"
    );
    let doc = std::fs::read_to_string(path).expect("read CONTROL-PROTOCOL.md");
    let section = doc
        .split("## Required control surface")
        .nth(1)
        .and_then(|rest| rest.split("\n## ").next())
        .expect("Required control surface section");
    let mut ids = BTreeSet::new();
    for line in section.lines().filter(|line| line.starts_with('|')) {
        for (index, part) in line.split('`').enumerate() {
            if index % 2 == 1 && part.contains('.') {
                ids.insert(part.to_owned());
            }
        }
    }
    ids
}

#[test]
fn protocol_version_is_set() {
    assert_eq!(PROTOCOL_VERSION, "0.1.0");
}

#[test]
fn registry_ids_are_unique_and_match_the_spec_table() {
    let ids: Vec<&str> = registry().iter().map(|spec| spec.id).collect();
    let unique: BTreeSet<String> = ids.iter().map(|id| (*id).to_owned()).collect();
    assert_eq!(unique.len(), ids.len(), "duplicate IDs in {ids:?}");
    let spec = spec_command_ids();
    assert_eq!(spec.len(), 51);
    assert_eq!(unique, spec);
}

#[test]
fn registry_schemas_are_objects_and_only_tab_page_and_space_commands_are_implemented() {
    for spec in registry() {
        assert_eq!(spec.params["type"], "object", "{}", spec.id);
        assert_eq!(spec.params["additionalProperties"], false, "{}", spec.id);
        assert!(spec.params["required"].is_array(), "{}", spec.id);
        assert!(!spec.summary.is_empty(), "{}", spec.id);
    }
    let implemented: Vec<&str> = registry()
        .iter()
        .filter(|spec| spec.implemented)
        .map(|spec| spec.id)
        .collect();
    assert_eq!(
        implemented,
        [
            "tabs.list",
            "tab.open",
            "tab.activate",
            "tab.close",
            "tab.navigate",
            "tab.back",
            "tab.forward",
            "tab.reload",
            "page.snapshot",
            "page.screenshot",
            "page.text",
            "page.click",
            "page.dblclick",
            "page.hover",
            "page.focus",
            "page.scroll_into_view",
            "page.fill",
            "page.select",
            "page.press",
            "page.scroll",
            "page.upload",
            "page.dialog",
            "page.wait",
            "page.batch",
            "page.eval",
            "page.console",
            "page.network",
            "page.viewport",
            "space.list",
            "space.create",
            "space.select",
            "space.rename",
            "space.ensure_agent",
            "space.show_agent",
            "folder.list",
            "folder.create",
            "folder.add_items",
            "folder.remove_items",
            "folder.rename",
            "folder.delete",
            "node.move",
            "tab.pin",
            "tab.archive",
            "tab.restore",
            "workspace.export",
        ]
    );
    let area = |id: &str| {
        registry()
            .iter()
            .find(|spec| spec.id == id)
            .map(|spec| spec.area)
    };
    assert_eq!(area("session.status"), Some(Area::Session));
    assert_eq!(area("tabs.list"), Some(Area::Tabs));
    assert_eq!(area("page.snapshot"), Some(Area::Observation));
    assert_eq!(area("page.click"), Some(Area::Interaction));
    assert_eq!(area("tab.pin"), Some(Area::Workspace));
    assert_eq!(area("workspace.export"), Some(Area::Preservation));
    let eval_spec = registry()
        .iter()
        .find(|spec| spec.id == "page.eval")
        .expect("page.eval in registry");
    assert_eq!(eval_spec.area, Area::Interaction);
    assert!(eval_spec.implemented);
    assert_eq!(eval_spec.params["required"], json!(["tab", "script"]));
    assert_eq!(
        eval_spec.params["properties"]["script"]["maxLength"],
        json!(myarc_control::MAX_EVAL_SCRIPT_BYTES)
    );
}

#[test]
fn space_list_starts_with_one_selected_space() {
    let mut service = ControlService::new();
    let list = data(&mut service, "space.list", Value::Null);
    assert_eq!(
        list,
        json!({
            "spaces": [{ "id": 1, "name": "Everyday", "selected": true, "agent": false }],
            "selected_space_id": 1,
        })
    );
    assert_eq!(data(&mut service, "space.list", json!({})), list);
}

#[test]
fn space_create_adds_a_space() {
    let mut service = ControlService::new();
    let created = data(&mut service, "space.create", json!({ "name": "Work" }));
    assert_eq!(
        created,
        json!({ "space": { "id": 2, "name": "Work", "selected": false, "agent": false } })
    );
    let list = data(&mut service, "space.list", Value::Null);
    assert_eq!(list["spaces"][1]["name"], "Work");
    assert_eq!(list["selected_space_id"], 1);
}

#[test]
fn space_select_changes_the_selected_space() {
    let mut service = ControlService::new();
    data(&mut service, "space.create", json!({ "name": "Work" }));
    let selected = data(&mut service, "space.select", json!({ "space_id": 2 }));
    assert_eq!(selected["space"]["selected"], true);
    let list = data(&mut service, "space.list", Value::Null);
    assert_eq!(list["selected_space_id"], 2);
    assert_eq!(list["spaces"][0]["selected"], false);
}

#[test]
fn space_rename_changes_the_name() {
    let mut service = ControlService::new();
    let renamed = data(
        &mut service,
        "space.rename",
        json!({ "space_id": 1, "name": "Home" }),
    );
    assert_eq!(
        renamed,
        json!({ "space": { "id": 1, "name": "Home", "selected": true, "agent": false } })
    );
    assert_eq!(
        data(&mut service, "space.list", Value::Null)["spaces"][0]["name"],
        "Home"
    );
}

#[test]
fn workspace_errors_are_invalid_with_actionable_reasons() {
    let mut service = ControlService::new();
    let reason = invalid_reason(&mut service, "space.select", json!({ "space_id": 9 }));
    assert_eq!(
        reason,
        "Space 9 does not exist; run space.list to see Space IDs"
    );
    let reason = invalid_reason(
        &mut service,
        "space.rename",
        json!({ "space_id": 9, "name": "X" }),
    );
    assert!(reason.contains("run space.list"), "{reason}");
    assert_eq!(
        invalid_reason(&mut service, "space.create", json!({ "name": "" })),
        "Enter a Space name"
    );
    assert_eq!(
        invalid_reason(
            &mut service,
            "space.create",
            json!({ "name": "a".repeat(200) })
        ),
        "Space name exceeds 128 UTF-8 bytes"
    );
    // Nothing above changed the workspace.
    assert_eq!(
        data(&mut service, "space.list", Value::Null)["spaces"]
            .as_array()
            .map(Vec::len),
        Some(1)
    );
}

#[test]
fn bad_params_are_invalid() {
    let mut service = ControlService::new();
    let cases = [
        ("space.create", json!({}), "Missing required parameter name"),
        (
            "space.create",
            json!({ "name": 5 }),
            "Parameter name must be a string",
        ),
        (
            "space.create",
            json!("Work"),
            "Params must be a JSON object or null",
        ),
        (
            "space.create",
            json!([]),
            "Params must be a JSON object or null",
        ),
        (
            "space.create",
            json!({ "name": "Work", "color": "red" }),
            "Unknown parameter \"color\"; expected name",
        ),
        (
            "space.list",
            json!({ "x": 1 }),
            "Unknown parameter \"x\"; this command takes no parameters",
        ),
        (
            "space.select",
            json!({ "space_id": "1" }),
            "Parameter space_id must be a positive integer ID",
        ),
        (
            "space.select",
            json!({ "space_id": -1 }),
            "Parameter space_id must be a positive integer ID",
        ),
        (
            "space.select",
            json!({ "space_id": 0 }),
            "Parameter space_id must be a positive integer ID",
        ),
        (
            "space.select",
            json!({ "space_id": 1.5 }),
            "Parameter space_id must be a positive integer ID",
        ),
        (
            "space.rename",
            json!({ "space_id": 1 }),
            "Missing required parameter name",
        ),
    ];
    for (command, params, expected) in cases {
        assert_eq!(
            invalid_reason(&mut service, command, params.clone()),
            expected,
            "{command} {params}"
        );
    }
    let long = "x".repeat(MAX_STRING_PARAM_BYTES + 1);
    assert_eq!(
        invalid_reason(&mut service, "space.create", json!({ "name": long })),
        format!("Parameter name exceeds {MAX_STRING_PARAM_BYTES} bytes")
    );
    let long_key = "k".repeat(10_000);
    let reason = invalid_reason(&mut service, "space.list", json!({ long_key: 1 }));
    assert!(reason.len() < 200, "{reason}");
}

#[test]
fn unimplemented_commands_are_unsupported() {
    let mut service = ControlService::new();
    for spec in registry().iter().filter(|spec| !spec.implemented) {
        let response = service.handle(request(spec.id, json!({ "tab": "t1" })));
        assert_eq!(response.id, "r1");
        assert_eq!(response.command, spec.id);
        match response.outcome {
            Outcome::Unsupported { reason } => {
                assert!(reason.contains("MA-011"), "{reason}");
            }
            other => panic!("{} should be unsupported: {other:?}", spec.id),
        }
    }
}

#[test]
fn unknown_commands_are_invalid() {
    let mut service = ControlService::new();
    let reason = invalid_reason(&mut service, "tab.teleport", Value::Null);
    assert!(
        reason.starts_with("Unknown command \"tab.teleport\""),
        "{reason}"
    );
    let response = service.handle(request(&"z".repeat(10_000), Value::Null));
    assert_eq!(response.command, "");
    assert!(matches!(response.outcome, Outcome::Invalid { .. }));
    let response = service.handle(Request {
        id: "i".repeat(10_000),
        command: String::from("space.list"),
        params: Value::Null,
    });
    assert_eq!(response.id, "");
    assert!(matches!(response.outcome, Outcome::Invalid { .. }));
}

#[test]
fn response_json_has_a_status_tag_and_flattened_fields() {
    let mut service = ControlService::new();
    let success = service.handle(request("space.create", json!({ "name": "Work" })));
    assert_eq!(
        serde_json::to_value(&success).expect("serialize"),
        json!({
            "id": "r1",
            "command": "space.create",
            "status": "success",
            "data": { "space": { "id": 2, "name": "Work", "selected": false, "agent": false } },
        })
    );
    let unsupported = service.handle(request("tabs.list", Value::Null));
    let value = serde_json::to_value(&unsupported).expect("serialize");
    assert_eq!(value["status"], "unsupported");
    assert_eq!(value["command"], "tabs.list");
    assert!(value["reason"].is_string());

    let shapes = [
        (
            Outcome::Cancelled,
            json!({ "id": "a", "command": "c", "status": "cancelled" }),
        ),
        (
            Outcome::Timeout,
            json!({ "id": "a", "command": "c", "status": "timeout" }),
        ),
        (
            Outcome::OutcomeUnknown {
                reason: String::from("r"),
                data: None,
            },
            json!({ "id": "a", "command": "c", "status": "outcome_unknown", "reason": "r" }),
        ),
        (
            Outcome::Invalid {
                reason: String::from("r"),
            },
            json!({ "id": "a", "command": "c", "status": "invalid", "reason": "r" }),
        ),
    ];
    for (outcome, expected) in shapes {
        let response = Response {
            id: String::from("a"),
            command: String::from("c"),
            outcome,
        };
        let value = serde_json::to_value(&response).expect("serialize");
        assert_eq!(value, expected);
        let back: Response = serde_json::from_value(value).expect("deserialize");
        assert_eq!(back, response);
    }
}

#[test]
fn requests_parse_from_json_without_params() {
    let request: Request =
        serde_json::from_str(r#"{"id":"7","command":"space.list"}"#).expect("parse");
    assert_eq!(request.params, Value::Null);
    let response = ControlService::new().handle(request);
    assert!(matches!(response.outcome, Outcome::Success { .. }));
}

#[test]
fn space_ensure_agent_creates_the_agent_space_once_without_selecting_it() {
    let mut service = ControlService::new();
    let created = data(&mut service, "space.ensure_agent", Value::Null);
    assert_eq!(
        created,
        json!({ "space": { "id": 2, "name": AGENT_SPACE_NAME, "selected": false, "agent": true } })
    );
    assert_eq!(data(&mut service, "space.ensure_agent", json!({})), created);
    let list = data(&mut service, "space.list", Value::Null);
    assert_eq!(list["selected_space_id"], 1);
    assert_eq!(list["spaces"].as_array().map(Vec::len), Some(2));
    assert_eq!(list["spaces"][0]["agent"], false);
    assert_eq!(list["spaces"][1]["agent"], true);
    let reason = invalid_reason(&mut service, "space.ensure_agent", json!({ "name": "x" }));
    assert!(reason.contains("takes no parameters"), "{reason}");
}

#[test]
fn renaming_the_agent_space_keeps_it_the_agent_space() {
    let mut service = ControlService::new();
    data(&mut service, "space.ensure_agent", Value::Null);
    let renamed = data(
        &mut service,
        "space.rename",
        json!({ "space_id": 2, "name": "Bots" }),
    );
    assert_eq!(renamed["space"]["agent"], true);
    assert_eq!(
        data(&mut service, "space.ensure_agent", Value::Null)["space"]["name"],
        "Bots"
    );
}

#[test]
fn space_show_agent_creates_the_agent_space_and_selects_it_in_the_window() {
    let mut workspace = Workspace::default();
    let work = workspace
        .create_space(DEFAULT_PROFILE_ID, "Work")
        .expect("create Work");
    workspace
        .select_space(DEFAULT_WINDOW_ID, work)
        .expect("show Work");
    let shown = dispatch(
        &mut workspace,
        DEFAULT_WINDOW_ID,
        request("space.show_agent", Value::Null),
    );
    let Outcome::Success { data } = shown.outcome else {
        panic!("space.show_agent failed: {shown:?}");
    };
    let agent = workspace
        .agent_space_of(DEFAULT_PROFILE_ID)
        .expect("agent Space");
    assert_eq!(
        data,
        json!({ "space": { "id": agent, "name": AGENT_SPACE_NAME, "selected": true, "agent": true } })
    );
    assert_eq!(
        workspace
            .sidebar_snapshot(DEFAULT_WINDOW_ID)
            .expect("window")
            .current_space
            .id,
        agent
    );
    // A second call reuses the agent Space and leaves the other Spaces alone.
    let again = dispatch(
        &mut workspace,
        DEFAULT_WINDOW_ID,
        request("space.show_agent", json!({})),
    );
    let Outcome::Success { data: second } = again.outcome else {
        panic!("second space.show_agent failed: {again:?}");
    };
    assert_eq!(second, data);
    let names: Vec<String> = workspace
        .snapshot()
        .spaces
        .into_iter()
        .map(|space| space.name)
        .collect();
    assert_eq!(names, ["Everyday", "Work", AGENT_SPACE_NAME]);

    // The command takes no parameters.
    let mut service = ControlService::new();
    let reason = invalid_reason(&mut service, "space.show_agent", json!({ "space_id": 1 }));
    assert!(reason.contains("takes no parameters"), "{reason}");
}

#[test]
fn dispatch_changes_the_callers_workspace() {
    let mut workspace = Workspace::default();
    let created = dispatch(
        &mut workspace,
        DEFAULT_WINDOW_ID,
        request("space.create", json!({ "name": "CLI" })),
    );
    assert!(
        matches!(created.outcome, Outcome::Success { .. }),
        "{created:?}"
    );
    let agent = dispatch(
        &mut workspace,
        DEFAULT_WINDOW_ID,
        request("space.ensure_agent", Value::Null),
    );
    assert!(
        matches!(agent.outcome, Outcome::Success { .. }),
        "{agent:?}"
    );
    let names: Vec<String> = workspace
        .snapshot()
        .spaces
        .into_iter()
        .map(|space| space.name)
        .collect();
    assert_eq!(names, ["Everyday", "CLI", AGENT_SPACE_NAME]);
    assert_eq!(workspace.agent_space_of(DEFAULT_PROFILE_ID), Some(3));
}

#[test]
fn dispatch_selects_in_the_given_window() {
    let mut workspace = Workspace::default();
    let work = workspace
        .create_space(DEFAULT_PROFILE_ID, "Work")
        .expect("create Work");
    let second = workspace.create_window(1).expect("second window");
    let response = dispatch(
        &mut workspace,
        second,
        request("space.select", json!({ "space_id": work })),
    );
    assert!(
        matches!(response.outcome, Outcome::Success { .. }),
        "{response:?}"
    );
    let in_second = dispatch(&mut workspace, second, request("space.list", Value::Null));
    let in_first = dispatch(
        &mut workspace,
        DEFAULT_WINDOW_ID,
        request("space.list", Value::Null),
    );
    let selected = |response: Response| match response.outcome {
        Outcome::Success { data } => data["selected_space_id"].clone(),
        other => panic!("space.list failed: {other:?}"),
    };
    assert_eq!(selected(in_second), json!(work));
    assert_eq!(selected(in_first), json!(1));
}

#[test]
fn folder_commands_create_file_remove_rename_and_delete() {
    let mut workspace = Workspace::default();
    let space_id = 1;
    let tab1 = workspace.add_temporary_item(space_id).expect("tab1");
    let tab2 = workspace.add_temporary_item(space_id).expect("tab2");

    let run = |ws: &mut Workspace, cmd: &str, params: Value| -> Value {
        let resp = dispatch(ws, DEFAULT_WINDOW_ID, request(cmd, params));
        match resp.outcome {
            Outcome::Success { data } => data,
            other => panic!("{cmd} failed: {other:?}"),
        }
    };

    let empty = run(&mut workspace, "folder.list", Value::Null);
    assert_eq!(empty["space_id"], json!(space_id));
    assert_eq!(empty["folders"], json!([]));

    let created = run(
        &mut workspace,
        "folder.create",
        json!({
            "name": "Reading",
            "items": [{ "item_id": tab1, "url": "https://example.test/1" }],
        }),
    );
    let folder_id = created["folder"]["id"].as_u64().expect("folder id");
    assert_eq!(created["folder"]["name"], "Reading");
    assert_eq!(created["folder"]["items"], json!([tab1]));

    let nested = run(
        &mut workspace,
        "folder.create",
        json!({ "name": "Later", "parent_id": folder_id }),
    );
    let child_id = nested["folder"]["id"].as_u64().expect("child id");
    assert_eq!(nested["folder"]["parent_id"], json!(folder_id));

    workspace.set_folder_open(child_id, false).expect("close");
    let added = run(
        &mut workspace,
        "folder.add_items",
        json!({
            "folder_id": child_id,
            "items": [{ "item_id": tab2, "url": "https://example.test/2" }],
        }),
    );
    assert_eq!(added["folder"]["open"], json!(true));
    assert_eq!(added["folder"]["items"], json!([tab2]));

    let listed = run(
        &mut workspace,
        "folder.list",
        json!({ "space_id": space_id }),
    );
    assert_eq!(listed["folders"].as_array().unwrap().len(), 2);

    let removed = run(
        &mut workspace,
        "folder.remove_items",
        json!({ "items": [tab2] }),
    );
    assert_eq!(removed["removed"], json!([tab2]));

    let renamed = run(
        &mut workspace,
        "folder.rename",
        json!({ "folder_id": folder_id, "name": "Articles" }),
    );
    assert_eq!(renamed["folder"]["name"], "Articles");

    let deleted = run(
        &mut workspace,
        "folder.delete",
        json!({ "folder_id": folder_id }),
    );
    assert_eq!(deleted["removed_folders"], json!([folder_id, child_id]));
    assert_eq!(deleted["removed_items"], json!([tab1]));
    assert_eq!(
        run(&mut workspace, "folder.list", Value::Null)["folders"],
        json!([])
    );
}

#[test]
fn folder_commands_reject_bad_params_and_unknown_ids() {
    let mut service = ControlService::new();
    assert!(
        invalid_reason(&mut service, "folder.list", json!({ "space_id": 99 }))
            .contains("run space.list")
    );
    assert!(
        invalid_reason(
            &mut service,
            "folder.rename",
            json!({ "folder_id": 99, "name": "X" })
        )
        .contains("run folder.list")
    );
    assert_eq!(
        invalid_reason(
            &mut service,
            "folder.add_items",
            json!({ "folder_id": 1, "items": [] })
        ),
        "Parameter items must contain at least one item"
    );
    assert_eq!(
        invalid_reason(&mut service, "folder.remove_items", json!({ "items": [] })),
        "Parameter items must contain at least one item"
    );
}

fn item_ids(workspace: &Workspace) -> Vec<u64> {
    workspace.items().iter().map(|item| item.id).collect()
}

#[test]
fn node_move_reorders_within_a_section_and_rejects_other_items() {
    let mut workspace = Workspace::default();
    let a = workspace.add_temporary_item(1).unwrap();
    let b = workspace.add_temporary_item(1).unwrap();
    let c = workspace.add_temporary_item(1).unwrap();
    let pin = workspace
        .add_pin_url(
            1,
            myarc_workspace::DropTarget::Pins { before: None },
            "https://example.test/pin",
            "Pin",
        )
        .unwrap();
    let moved = dispatch(
        &mut workspace,
        DEFAULT_WINDOW_ID,
        request("node.move", json!({ "node_id": c, "before_id": a })),
    );
    let Outcome::Success { data } = moved.outcome else {
        panic!("node.move failed: {moved:?}");
    };
    assert_eq!(data["item"]["id"], c);
    assert_eq!(data["item"]["placement"], "temporary");
    assert_eq!(data["before_id"], a);
    assert_eq!(item_ids(&workspace), [c, a, b, pin]);

    // Omitting before_id moves to the end of the same section.
    let moved = dispatch(
        &mut workspace,
        DEFAULT_WINDOW_ID,
        request("node.move", json!({ "node_id": a })),
    );
    assert!(
        matches!(moved.outcome, Outcome::Success { .. }),
        "{moved:?}"
    );
    assert_eq!(item_ids(&workspace), [c, b, a, pin]);

    // Moving before oneself is a no-op success.
    let same = dispatch(
        &mut workspace,
        DEFAULT_WINDOW_ID,
        request("node.move", json!({ "node_id": b, "before_id": b })),
    );
    assert!(matches!(same.outcome, Outcome::Success { .. }), "{same:?}");
    assert_eq!(item_ids(&workspace), [c, b, a, pin]);

    let before = workspace.snapshot();
    for (params, expected) in [
        (
            json!({ "node_id": pin, "before_id": c }),
            "belongs to a different placement",
        ),
        (json!({ "node_id": 99 }), "Item 99 does not exist"),
        (
            json!({ "node_id": c, "before_id": 99 }),
            "Item 99 does not exist",
        ),
        (json!({ "node_id": 0 }), "positive integer ID"),
        (
            json!({ "node_id": c, "before_id": 0 }),
            "positive integer ID",
        ),
        (json!({ "node_id": c, "extra": true }), "Unknown parameter"),
        (json!({}), "Missing required parameter node_id"),
    ] {
        let response = dispatch(
            &mut workspace,
            DEFAULT_WINDOW_ID,
            request("node.move", params),
        );
        match response.outcome {
            Outcome::Invalid { reason } => assert!(reason.contains(expected), "{reason}"),
            other => panic!("node.move should be invalid: {other:?}"),
        }
    }
    assert_eq!(
        workspace.snapshot(),
        before,
        "errors leave the workspace alone"
    );
}

#[test]
fn tab_restore_reopens_an_archived_tab_in_its_space() {
    let mut workspace = Workspace::default();
    let agent = workspace.ensure_agent_space(DEFAULT_PROFILE_ID).unwrap();
    let old = workspace.add_temporary_item(agent).unwrap();
    workspace
        .set_temporary_page(old, "https://example.test/archived", "Archived")
        .unwrap();
    workspace
        .archive_closed_tab(old, "https://example.test/archived", "Archived", 100)
        .unwrap();
    assert_eq!(workspace.snapshot().archived.len(), 1);

    let restored = dispatch(
        &mut workspace,
        DEFAULT_WINDOW_ID,
        request("tab.restore", json!({ "archived_id": old })),
    );
    let Outcome::Success { data } = restored.outcome else {
        panic!("tab.restore failed: {restored:?}");
    };
    let new_id = data["tab"]["id"].as_u64().unwrap();
    assert_ne!(new_id, old, "IDs are never reused");
    assert_eq!(data["tab"]["placement"], "temporary");
    assert_eq!(data["tab"]["space_id"], agent);
    assert_eq!(data["tab"]["url"], "https://example.test/archived");
    assert_eq!(data["tab"]["title"], "Archived");
    assert_eq!(data["archived_id"], old);
    assert!(workspace.snapshot().archived.is_empty());
    assert_eq!(
        workspace
            .sidebar_snapshot(DEFAULT_WINDOW_ID)
            .unwrap()
            .current_space
            .id,
        agent
    );
    assert_eq!(
        workspace
            .sidebar_snapshot(DEFAULT_WINDOW_ID)
            .unwrap()
            .selected_item_id,
        Some(new_id)
    );

    // A deleted Space falls back to the window's current Space.
    assert!(
        workspace
            .archive_standalone_url(999, "https://example.test/orphan", "Orphan", 100)
            .unwrap()
    );
    let orphan = workspace.snapshot().archived.last().unwrap().id;
    workspace.select_space(DEFAULT_WINDOW_ID, 1).unwrap();
    let restored = dispatch(
        &mut workspace,
        DEFAULT_WINDOW_ID,
        request("tab.restore", json!({ "archived_id": orphan })),
    );
    let Outcome::Success { data } = restored.outcome else {
        panic!("orphan restore failed: {restored:?}");
    };
    assert_eq!(data["tab"]["space_id"], 1);
    assert_eq!(data["tab"]["title"], "Orphan");

    let before = workspace.snapshot();
    for (params, expected) in [
        (json!({ "archived_id": 9999 }), "does not exist"),
        (json!({ "archived_id": 0 }), "positive integer ID"),
        (json!({ "archived_id": "1" }), "positive integer ID"),
        (json!({ "archived_id": 1, "x": 1 }), "Unknown parameter"),
        (json!({}), "Missing required parameter archived_id"),
    ] {
        let response = dispatch(
            &mut workspace,
            DEFAULT_WINDOW_ID,
            request("tab.restore", params),
        );
        match response.outcome {
            Outcome::Invalid { reason } => assert!(reason.contains(expected), "{reason}"),
            other => panic!("tab.restore should be invalid: {other:?}"),
        }
    }
    assert_eq!(workspace.snapshot(), before);
}

#[test]
fn workspace_export_writes_the_workspace_and_rejects_bad_paths() {
    use myarc_workspace::json_codec::decode_workspace_json;

    let dir = std::env::temp_dir().join(format!("myarc-control-export-{}", std::process::id()));
    let _ = std::fs::remove_dir_all(&dir);
    std::fs::create_dir_all(&dir).unwrap();
    let mut workspace = Workspace::default();
    dispatch(
        &mut workspace,
        DEFAULT_WINDOW_ID,
        request("space.create", json!({ "name": "Exported" })),
    );
    let before = workspace.snapshot();
    let destination = dir.join("out.json");
    let exported = dispatch(
        &mut workspace,
        DEFAULT_WINDOW_ID,
        request(
            "workspace.export",
            json!({ "destination": destination.to_str().unwrap() }),
        ),
    );
    let Outcome::Success { data } = exported.outcome else {
        panic!("workspace.export failed: {exported:?}");
    };
    assert_eq!(data["destination"], destination.to_str().unwrap());
    assert_eq!(data["bytes"], std::fs::read(&destination).unwrap().len());
    assert_eq!(
        decode_workspace_json(&std::fs::read(&destination).unwrap()).unwrap(),
        before
    );
    assert_eq!(workspace.snapshot(), before, "export is read-only");

    let too_long = format!("{}/{}", dir.display(), "a".repeat(5000));
    for (params, expected) in [
        (json!({}), "Missing required parameter destination"),
        (json!({ "destination": "" }), "must not be empty"),
        (json!({ "destination": "a\u{0}b" }), "NUL"),
        (json!({ "destination": too_long }), "exceeds"),
        (
            json!({ "destination": format!("{}/", dir.display()) }),
            "directory",
        ),
        (
            json!({ "destination": dir.display().to_string() }),
            "directory",
        ),
        (
            json!({
                "destination": dir.join("missing").join("out.json").display().to_string()
            }),
            "does not exist",
        ),
        (json!({ "destination": 5 }), "must be a string"),
        (
            json!({ "destination": destination.to_str().unwrap(), "force": true }),
            "Unknown parameter",
        ),
    ] {
        let response = dispatch(
            &mut workspace,
            DEFAULT_WINDOW_ID,
            request("workspace.export", params),
        );
        match response.outcome {
            Outcome::Invalid { reason } => assert!(reason.contains(expected), "{reason}"),
            other => panic!("workspace.export should be invalid: {other:?}"),
        }
    }
    let _ = std::fs::remove_dir_all(&dir);
}

#[test]
fn page_console_and_network_route_validate_and_format_responses() {
    use myarc_control::{
        ConsoleData, ConsoleEntry, ConsoleResult, MAX_CONSOLE_TEXT_BYTES, MAX_DIAGNOSTIC_ENTRIES,
        NetworkData, NetworkEntry, NetworkResult, Routed, TabAction, console_response,
        network_response, route,
    };

    let mut workspace = Workspace::default();
    let agent_space = workspace.ensure_agent_space(1).expect("agent space");
    let item = workspace
        .add_temporary_item(agent_space)
        .expect("agent tab");
    let handle = format!("t{item}");

    // Valid console route with defaults
    let req = request("page.console", json!({ "tab": handle }));
    match route(&mut workspace, DEFAULT_WINDOW_ID, &req) {
        Routed::Tab(TabAction::Console {
            item: got_item,
            level,
            limit,
            clear,
            keep,
        }) => {
            assert_eq!(got_item, item);
            assert_eq!(level, "all");
            assert_eq!(limit, MAX_DIAGNOSTIC_ENTRIES);
            assert!(!clear);
            assert!(!keep);
        }
        other => panic!("expected TabAction::Console, got {other:?}"),
    }

    // Invalid console params
    for bad in [
        json!({ "tab": handle, "level": "trace" }),
        json!({ "tab": handle, "limit": 0 }),
        json!({ "tab": handle, "limit": 201 }),
    ] {
        let req = request("page.console", bad);
        match route(&mut workspace, DEFAULT_WINDOW_ID, &req) {
            Routed::Answered(response) => {
                assert!(matches!(response.outcome, Outcome::Invalid { .. }));
            }
            other => panic!("expected Invalid, got {other:?}"),
        }
    }

    // Valid network route with options
    let net_req = request(
        "page.network",
        json!({ "tab": handle, "errors_only": true, "limit": 50, "clear": true }),
    );
    match route(&mut workspace, DEFAULT_WINDOW_ID, &net_req) {
        Routed::Tab(TabAction::Network {
            item: got_item,
            errors_only,
            limit,
            clear,
        }) => {
            assert_eq!(got_item, item);
            assert!(errors_only);
            assert_eq!(limit, 50);
            assert!(clear);
        }
        other => panic!("expected TabAction::Network, got {other:?}"),
    }

    // Console response truncates long text cleanly
    let long_msg = "x".repeat(MAX_CONSOLE_TEXT_BYTES + 500);
    let resp = console_response(
        &req,
        ConsoleResult::Done(ConsoleData {
            item,
            url: String::from("http://127.0.0.1:8080/"),
            title: String::from("Test"),
            entries: vec![ConsoleEntry {
                level: String::from("error"),
                text: long_msg,
                source: String::from("http://127.0.0.1:8080/app.js"),
                line: 42,
                timestamp_ms: 1_700_000_000_000,
            }],
            dropped: 3,
            cleared: true,
        }),
    );
    let Outcome::Success { data } = resp.outcome else {
        panic!("expected console success");
    };
    assert_eq!(data["total"], 1);
    assert_eq!(data["dropped"], 3);
    assert_eq!(data["cleared"], true);
    assert_eq!(
        data["entries"][0]["text"].as_str().unwrap().len(),
        MAX_CONSOLE_TEXT_BYTES
    );

    // Network response formats metadata without leaking bodies/headers
    let resp = network_response(
        &net_req,
        NetworkResult::Done(NetworkData {
            item,
            url: String::from("http://127.0.0.1:8080/"),
            title: String::from("Test"),
            entries: vec![NetworkEntry {
                method: String::from("GET"),
                url: String::from("http://127.0.0.1:8080/api/500"),
                status: 500,
                net_error: 0,
                error_text: String::new(),
                resource_type: String::from("fetch"),
                duration_ms: 12,
                timestamp_ms: 1_700_000_000_001,
            }],
            dropped: 0,
            cleared: false,
        }),
    );
    let Outcome::Success { data } = resp.outcome else {
        panic!("expected network success");
    };
    assert_eq!(data["total"], 1);
    assert_eq!(data["entries"][0]["status"], 500);
    assert_eq!(data["entries"][0]["resource_type"], "fetch");
}
