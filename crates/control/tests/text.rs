//! `page.text` reads a page, or one node's subtree, from the accessibility
//! tree `page.snapshot` formats, without the outline's 200-character cut.

use myarc_control::snapshot::{
    AxNode, SnapshotPage, SnapshotResult, SnapshotStore, snapshot_response,
};
use myarc_control::text::{
    MAX_ESCAPED_BYTES, MAX_TEXT_BYTES, MAX_TEXT_OFFSET, TextQuery, TextTarget, text_response,
};
use myarc_control::{Outcome, Request, Routed, TabAction, TabState, route, tab_handle};
use myarc_workspace::{DEFAULT_PROFILE_ID, DEFAULT_WINDOW_ID, Workspace};
use serde_json::{Value, json};

fn request(command: &str, params: Value) -> Request {
    Request {
        id: String::from("r1"),
        command: command.to_owned(),
        params,
    }
}

fn node(id: i32, role: &str, name: &str) -> AxNode {
    AxNode {
        id,
        role: role.to_owned(),
        name: name.to_owned(),
        ..AxNode::default()
    }
}

/// A page whose `<pre>` holds `json`, one text run per line, as Chromium
/// reports a JSON response.
fn json_page(json_text: &str) -> Vec<AxNode> {
    let lines: Vec<&str> = json_text.lines().collect();
    let mut container = node(2, "genericContainer", "");
    container.children = (0..lines.len()).map(|index| 10 + index as i32).collect();
    let mut root = node(1, "rootWebArea", "Search results");
    root.children = vec![2];
    let mut nodes = vec![root, container];
    for (index, line) in lines.iter().enumerate() {
        nodes.push(node(10 + index as i32, "staticText", line));
    }
    nodes
}

fn page_with(nodes: Vec<AxNode>) -> SnapshotPage {
    SnapshotPage {
        tab: TabState {
            item: 12,
            url: String::from("https://jira.example.test/rest/api/3/search/jql"),
            title: String::from("Search results"),
            ..TabState::default()
        },
        document: 7,
        root: 1,
        focus: 0,
        source_truncated: false,
        nodes,
    }
}

/// A Jira search response, larger than 10 KiB, with one issue per line.
fn jira_json() -> String {
    let mut out = String::from("{\n  \"issues\": [\n");
    for index in 0..120 {
        out.push_str(&format!(
            "    {{\"id\": \"{index}\", \"key\": \"PLAT-{index}\", \"fields\": {{\"summary\": \"Broken login on the settings page, number {index}\", \"description\": \"The login form returns a 401 after the session expires while the account settings page is open, which users report every few days\", \"status\": {{\"name\": \"In Progress\"}}}}}}}},\n"
        ));
    }
    out.push_str("  ]\n}\n");
    out
}

/// Snapshots `page`, so `page.text` can resolve its references, and returns
/// the store, the revision and the outline.
fn recorded(page: &SnapshotPage) -> (SnapshotStore, String, String) {
    let mut store = SnapshotStore::new();
    let response = snapshot_response(
        &request("page.snapshot", json!({ "tab": "t12" })),
        SnapshotResult::Done(page.clone()),
        &mut store,
    );
    match response.outcome {
        Outcome::Success { data } => (
            store,
            data["revision"].as_str().unwrap_or_default().to_owned(),
            data["text"].as_str().unwrap_or_default().to_owned(),
        ),
        other => panic!("page.snapshot failed: {other:?}"),
    }
}

fn query(target: Option<TextTarget>, offset: usize, limit: usize) -> TextQuery {
    TextQuery {
        item: 12,
        target,
        offset,
        limit,
    }
}

fn read(query: &TextQuery, page: SnapshotPage, store: &SnapshotStore) -> Value {
    let response = text_response(
        &request("page.text", json!({ "tab": "t12" })),
        query,
        SnapshotResult::Done(page),
        store,
    );
    match response.outcome {
        Outcome::Success { data } => data,
        other => panic!("page.text failed: {other:?}"),
    }
}

fn failed(query: &TextQuery, page: SnapshotPage, store: &SnapshotStore) -> Outcome {
    text_response(
        &request("page.text", json!({ "tab": "t12" })),
        query,
        SnapshotResult::Done(page),
        store,
    )
    .outcome
}

#[test]
fn page_text_returns_the_whole_json_response() {
    let json_text = jira_json();
    assert!(json_text.len() > 10 * 1024, "{}", json_text.len());
    // The text runs join with newlines, so the last line's newline is gone.
    let expected = json_text.trim_end_matches('\n');
    let page = page_with(json_page(&json_text));
    let (store, _, _) = recorded(&page);
    let data = read(&query(None, 0, MAX_TEXT_BYTES), page, &store);
    assert_eq!(data["text"].as_str().unwrap_or_default(), expected);
    assert_eq!(data["total_bytes"], expected.len());
    assert_eq!(data["returned_bytes"], expected.len());
    assert_eq!(data["offset"], 0);
    assert_eq!(data["truncated"], false);
    assert!(data.get("next_offset").is_none());
    assert_eq!(data["tab"], "t12");
    assert_eq!(data["title"], "Search results");
    let text = data["text"].as_str().unwrap_or_default();
    assert!(text.lines().any(|line| line.len() > 200));
    assert!(text.contains("PLAT-119"));
    assert!(text.ends_with("  ]\n}"));
}

#[test]
fn node_text_reads_one_subtree_and_rejects_stale_refs() {
    let mut target = node(2, "genericContainer", "");
    target.clickable = true;
    target.children = vec![3, 4];
    let mut root = node(1, "rootWebArea", "Page");
    root.children = vec![2, 5];
    let page = page_with(vec![
        root,
        target,
        node(3, "staticText", "alpha"),
        node(4, "staticText", "beta"),
        node(5, "staticText", "elsewhere"),
    ]);
    let (store, revision, outline) = recorded(&page);
    assert!(outline.contains("[ref=e1]"), "{outline}");

    let data = read(
        &query(
            Some(TextTarget {
                revision: revision.clone(),
                element: String::from("e1"),
            }),
            0,
            MAX_TEXT_BYTES,
        ),
        page.clone(),
        &store,
    );
    assert_eq!(data["text"].as_str().unwrap_or_default(), "alpha\nbeta");
    assert_eq!(data["total_bytes"], "alpha\nbeta".len());
    assert_eq!(data["ref"], "e1");

    // An older revision, or one this document never had, resolves nothing.
    match failed(
        &query(
            Some(TextTarget {
                revision: String::from("1.9"),
                element: String::from("e1"),
            }),
            0,
            MAX_TEXT_BYTES,
        ),
        page.clone(),
        &store,
    ) {
        Outcome::Stale { reason } => assert!(reason.contains("page.snapshot"), "{reason}"),
        other => panic!("an old revision should be stale: {other:?}"),
    }
    match failed(
        &query(
            Some(TextTarget {
                revision: revision.clone(),
                element: String::from("e9"),
            }),
            0,
            MAX_TEXT_BYTES,
        ),
        page.clone(),
        &store,
    ) {
        Outcome::Invalid { reason } => assert!(reason.contains("e9"), "{reason}"),
        other => panic!("an unknown ref should be invalid: {other:?}"),
    }
    // The reference still resolves, but its node left the page.
    let mut root = node(1, "rootWebArea", "Page");
    root.children = vec![5];
    let gone = page_with(vec![root, node(5, "staticText", "elsewhere")]);
    match failed(
        &query(
            Some(TextTarget {
                revision,
                element: String::from("e1"),
            }),
            0,
            MAX_TEXT_BYTES,
        ),
        gone,
        &store,
    ) {
        Outcome::Stale { reason } => assert!(reason.contains("no longer on the page"), "{reason}"),
        other => panic!("a node that left should be stale: {other:?}"),
    }
}

#[test]
fn offset_and_limit_read_the_text_in_chunks() {
    let json_text = jira_json();
    let expected = json_text.trim_end_matches('\n');
    let page = page_with(json_page(&json_text));
    let (store, _, _) = recorded(&page);
    let mut offset = 0;
    let mut out = String::new();
    loop {
        let data = read(&query(None, offset, 4096), page.clone(), &store);
        assert_eq!(data["total_bytes"], expected.len());
        let returned = data["returned_bytes"].as_u64().unwrap_or(0);
        assert!(returned <= 4096, "{returned}");
        let chunk = data["text"].as_str().unwrap_or_default();
        out.push_str(chunk);
        if data["truncated"] != true {
            assert!(data.get("next_offset").is_none());
            break;
        }
        let next = data["next_offset"].as_u64().unwrap_or(0) as usize;
        assert!(next > offset, "{next} after {offset}");
        assert_eq!(next, offset + chunk.len());
        offset = next;
    }
    assert_eq!(out, expected);
    assert_eq!(offset, expected.len() - expected.len() % 4096);
}

#[test]
fn text_responses_bound_what_they_return() {
    let page = page_with(json_page("hello"));
    let (store, _, _) = recorded(&page);
    match failed(&query(None, 100, MAX_TEXT_BYTES), page.clone(), &store) {
        Outcome::Invalid { reason } => {
            assert!(reason.contains("past the end"), "{reason}");
            assert!(reason.contains('5'), "{reason}");
        }
        other => panic!("an offset past the end should be invalid: {other:?}"),
    }
    match failed(&query(None, 0, 0), page, &store) {
        Outcome::Invalid { reason } => assert!(reason.contains("at least 1 byte"), "{reason}"),
        other => panic!("a zero limit should be invalid: {other:?}"),
    }

    // A window never splits a character: offset 1 lands inside the first
    // two-byte character, so the answer starts at 0 and holds one character.
    let wide = page_with(json_page(&"é".repeat(1000)));
    let (wide_store, _, _) = recorded(&wide);
    let data = read(&query(None, 1, 3), wide.clone(), &wide_store);
    assert_eq!(data["offset"], 0);
    assert_eq!(data["returned_bytes"], 2);
    assert_eq!(data["text"].as_str().unwrap_or_default(), "é");
    assert_eq!(data["truncated"], true);
    assert_eq!(data["next_offset"], 2);

    // A limit shorter than the next character still makes progress, so a
    // reader repeating next_offset always ends.
    let data = read(&query(None, 0, 1), wide, &wide_store);
    assert_eq!(data["returned_bytes"], 2);
    assert_eq!(data["next_offset"], 2);

    // Quotes double once escaped, so the escaped cap stops the answer before
    // the raw cap does, inside the reply frame.
    let quoted = page_with(json_page(&"\"".repeat(MAX_ESCAPED_BYTES)));
    let (quoted_store, _, _) = recorded(&quoted);
    let data = read(&query(None, 0, MAX_TEXT_BYTES), quoted, &quoted_store);
    assert_eq!(data["returned_bytes"], MAX_ESCAPED_BYTES / 2);
    assert_eq!(data["truncated"], true);
    assert_eq!(data["next_offset"], MAX_ESCAPED_BYTES / 2);
    assert_eq!(
        data["text"].as_str().unwrap_or_default().len(),
        MAX_ESCAPED_BYTES / 2
    );
}

#[test]
fn malformed_and_cyclic_trees_are_read_without_panicking() {
    let mut root = node(1, "rootWebArea", "Page");
    root.children = vec![2, 4, 5];
    let mut container = node(2, "genericContainer", "");
    // A self cycle, a duplicate id and an unknown child, all at once.
    container.children = vec![2, 3, 99];
    let page = page_with(vec![
        root,
        container,
        node(3, "staticText", "alpha"),
        node(3, "staticText", "duplicate"),
        node(4, "staticText", "beta"),
        node(5, "staticText", "gamma"),
    ]);
    let (store, _, _) = recorded(&page);
    let data = read(&query(None, 0, MAX_TEXT_BYTES), page, &store);
    assert_eq!(
        data["text"].as_str().unwrap_or_default(),
        "alpha\nbeta\ngamma"
    );
    assert_eq!(data["total_bytes"], "alpha\nbeta\ngamma".len());
    assert_eq!(data["truncated"], false);
}

#[test]
fn collection_stops_at_the_collection_limit() {
    let line = "a".repeat(1024 * 1024);
    let mut root = node(1, "rootWebArea", "Page");
    root.children = (0..5).map(|index| 10 + index).collect();
    let mut nodes = vec![root];
    for index in 0..5 {
        nodes.push(node(10 + index, "staticText", &line));
    }
    let page = page_with(nodes);
    let (store, _, _) = recorded(&page);
    let data = read(&query(None, 0, MAX_TEXT_BYTES), page, &store);
    let cut = data["cut"].as_str().unwrap_or_default();
    assert!(cut.contains("4096 KiB"), "{cut}");
    assert!(cut.contains("collection limit"), "{cut}");
    assert_eq!(data["truncated"], true);
    assert!(
        data["total_bytes"].as_u64().unwrap_or(0) as usize <= 4 * 1024 * 1024,
        "{data}"
    );
}

#[test]
fn an_offset_at_the_end_returns_no_text() {
    let page = page_with(json_page("hello"));
    let (store, _, _) = recorded(&page);
    let total = "hello".len();
    let data = read(&query(None, total, MAX_TEXT_BYTES), page, &store);
    assert_eq!(data["text"].as_str().unwrap_or_default(), "");
    assert_eq!(data["total_bytes"], total);
    assert_eq!(data["offset"], total);
    assert_eq!(data["returned_bytes"], 0);
    assert_eq!(data["truncated"], false);
    assert!(data.get("next_offset").is_none());
    assert!(data.get("cut").is_none());
}

fn seeded() -> (Workspace, u64) {
    let mut workspace = Workspace::default();
    let agent = workspace.ensure_agent_space(DEFAULT_PROFILE_ID).unwrap();
    let tab = workspace.add_temporary_item(agent).unwrap();
    (workspace, tab)
}

fn routed(workspace: &mut Workspace, params: Value) -> Routed {
    route(workspace, DEFAULT_WINDOW_ID, &request("page.text", params))
}

fn text_action(workspace: &mut Workspace, params: Value) -> TextQuery {
    match routed(workspace, params) {
        Routed::Tab(TabAction::Text(query))
        | Routed::SharedTab {
            action: TabAction::Text(query),
            ..
        } => query,
        Routed::Tab(action) | Routed::SharedTab { action, .. } => {
            panic!("expected page.text, got {action:?}")
        }
        Routed::Answered(response) => panic!("page.text answered {response:?}"),
    }
}

fn refused(workspace: &mut Workspace, params: Value) -> Outcome {
    match routed(workspace, params) {
        Routed::Answered(response) => response.outcome,
        Routed::Tab(action) | Routed::SharedTab { action, .. } => {
            panic!("page.text should be refused, got {action:?}")
        }
    }
}

#[test]
fn page_text_parameters_are_checked() {
    let (mut workspace, tab) = seeded();
    let handle = tab_handle(tab);

    let query = text_action(&mut workspace, json!({ "tab": handle }));
    assert_eq!(query.target, None);
    assert_eq!(query.offset, 0);
    assert_eq!(query.limit, MAX_TEXT_BYTES);

    let query = text_action(
        &mut workspace,
        json!({ "tab": handle, "offset": 4096, "limit": 1024 }),
    );
    assert_eq!(query.offset, 4096);
    assert_eq!(query.limit, 1024);

    let query = text_action(
        &mut workspace,
        json!({ "tab": handle, "revision": "1.2", "ref": "e4" }),
    );
    assert_eq!(
        query.target,
        Some(TextTarget {
            revision: String::from("1.2"),
            element: String::from("e4"),
        })
    );

    for (params, expected) in [
        (
            json!({ "tab": handle, "revision": "1.2" }),
            "both revision and ref",
        ),
        (
            json!({ "tab": handle, "ref": "e4" }),
            "both revision and ref",
        ),
        (json!({ "tab": handle, "limit": 0 }), "at least 1 byte"),
        (
            json!({ "tab": handle, "limit": MAX_TEXT_BYTES + 1 }),
            "limit",
        ),
        (
            json!({ "tab": handle, "offset": MAX_TEXT_OFFSET + 1 }),
            "offset",
        ),
        (json!({ "tab": handle, "extra": 1 }), "extra"),
        (
            json!({ "tab": handle, "revision": "1.2", "ref": "4" }),
            "ref",
        ),
    ] {
        match refused(&mut workspace, params.clone()) {
            Outcome::Invalid { reason } => {
                assert!(reason.contains(expected), "{params}: {reason}")
            }
            other => panic!("{params} should be invalid: {other:?}"),
        }
    }

    // A tab outside the agent Space stays out of reach.
    let user_tab = workspace.add_temporary_item(1).unwrap();
    match refused(&mut workspace, json!({ "tab": tab_handle(user_tab) })) {
        Outcome::Denied { reason } => assert!(reason.contains("agent Space"), "{reason}"),
        other => panic!("a user tab should be denied: {other:?}"),
    }
}
