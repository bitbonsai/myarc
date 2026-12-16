//! Exercises every entry point through the C ABI, as Swift calls it.

use std::ffi::{CStr, CString, c_char};
use std::ptr;

use serde_json::{Value, json};

use super::*;

/// Reads and frees `result`.
fn take(result: MyArcResult) -> Result<String, String> {
    let read = |text: *mut c_char| {
        (!text.is_null()).then(|| unsafe { CStr::from_ptr(text) }.to_str().unwrap().to_owned())
    };
    let outcome = match (read(result.data), read(result.error)) {
        (Some(data), None) => Ok(data),
        (None, Some(error)) => Err(error),
        other => panic!("exactly one of data and error must be set: {other:?}"),
    };
    unsafe { myarc_result_free(result) };
    outcome
}

fn take_json(result: MyArcResult) -> Value {
    let data = take(result).expect("call succeeds");
    serde_json::from_str(&data).expect("data is JSON")
}

fn err(result: MyArcResult) -> String {
    take(result).expect_err("call fails")
}

fn c(text: &str) -> CString {
    CString::new(text).unwrap()
}

fn invalid_utf8() -> CString {
    CString::new(vec![0xff, 0xfe, b'{']).unwrap()
}

fn dispatch(handle: *mut MyArcWorkspaceHandle, command: Value) -> Result<Value, String> {
    let command = c(&command.to_string());
    take(unsafe { myarc_workspace_dispatch(handle, command.as_ptr()) })
        .map(|data| serde_json::from_str(&data).unwrap())
}

fn ok(handle: *mut MyArcWorkspaceHandle, command: Value) -> Value {
    dispatch(handle, command.clone()).unwrap_or_else(|error| panic!("{command}: {error}"))
}

fn encode(handle: *const MyArcWorkspaceHandle) -> String {
    take(unsafe { myarc_workspace_encode_json(handle) }).unwrap()
}

const FIXTURE_PATH: &str = concat!(
    env!("CARGO_MANIFEST_DIR"),
    "/../../tests/fixtures/arc-sidebar/StorableSidebar.json"
);

const RSS: &str = r#"<?xml version="1.0"?>
<rss version="2.0"><channel>
<title>Example News</title><link>https://example.com/</link>
<item><title>First</title><link>https://example.com/1</link><guid>one</guid></item>
<item><title>Second</title><link>https://example.com/2</link><guid>two</guid></item>
</channel></rss>"#;

const FEED_URL: &str = "https://example.com/feed.xml";

// ---------------------------------------------------------------------------
// Guard, memory and argument checks

#[test]
fn guard_turns_panics_into_errors() {
    let result = ffi_guard(|| panic!("boom"));
    assert_eq!(take(result), Err(String::from(PANIC_MESSAGE)));
    assert_eq!(guard_value(7, || panic!("boom")), 7);
}

#[test]
fn errors_never_carry_interior_nul() {
    let result = ffi_guard(|| Err(String::from("bad\0value")));
    assert_eq!(take(result), Err(String::from("bad\u{FFFD}value")));
}

#[test]
fn freeing_null_is_a_no_op() {
    unsafe {
        myarc_result_free(MyArcResult {
            data: ptr::null_mut(),
            error: ptr::null_mut(),
        });
        myarc_string_free(ptr::null_mut());
        myarc_workspace_free(ptr::null_mut());
        myarc_feeds_free(ptr::null_mut());
        myarc_boosts_free(ptr::null_mut());
    }
}

#[test]
fn null_handles_and_strings_are_rejected() {
    let json = c("{}");
    unsafe {
        assert!(err(myarc_workspace_encode_json(ptr::null())).contains("NULL"));
        assert!(err(myarc_workspace_sidebar_snapshot(ptr::null(), 1)).contains("NULL"));
        assert!(err(myarc_workspace_dispatch(ptr::null_mut(), json.as_ptr())).contains("NULL"));
        assert!(
            err(myarc_workspace_merge_json(
                ptr::null(),
                ptr::null(),
                json.as_ptr()
            ))
            .contains("NULL")
        );
        assert!(err(myarc_parse_title_badge(ptr::null())).contains("NULL"));
        assert!(err(myarc_peek_route(ptr::null())).contains("NULL"));
        assert!(err(myarc_command_bar_actions(ptr::null())).contains("NULL"));
        assert!(err(myarc_clear_unpinned(ptr::null())).contains("NULL"));
        assert!(err(myarc_feeds_encode_json(ptr::null())).contains("NULL"));
        assert!(err(myarc_feeds_dispatch(ptr::null_mut(), json.as_ptr())).contains("NULL"));
        assert!(
            err(myarc_feeds_merge_json(
                ptr::null(),
                json.as_ptr(),
                ptr::null()
            ))
            .contains("NULL")
        );
        assert!(err(myarc_feeds_looks_like_feed(ptr::null(), ptr::null(), 4)).contains("NULL"));
        assert!(
            err(myarc_feeds_parse_and_render(
                ptr::null_mut(),
                ptr::null(),
                0,
                ptr::null(),
                ptr::null(),
                0
            ))
            .contains("NULL")
        );
        assert!(err(myarc_feeds_discover_html(ptr::null(), 0, ptr::null())).contains("NULL"));
        assert!(err(myarc_feeds_parse_opml(ptr::null(), 3)).contains("NULL"));
        assert!(err(myarc_feeds_export_opml(ptr::null())).contains("NULL"));
        assert!(err(myarc_boosts_encode_json(ptr::null())).contains("NULL"));
        assert!(err(myarc_boosts_dispatch(ptr::null_mut(), json.as_ptr())).contains("NULL"));
        assert!(err(myarc_import_arc_preview(ptr::null(), ptr::null(), 0)).contains("NULL"));
        assert!(
            err(myarc_import_arc_apply(
                ptr::null_mut(),
                ptr::null(),
                0,
                false
            ))
            .contains("NULL")
        );

        let workspace = myarc_workspace_new();
        assert!(err(myarc_workspace_dispatch(workspace, ptr::null())).contains("NULL"));
        assert!(err(myarc_import_arc_preview(workspace, ptr::null(), 10)).contains("NULL"));
        myarc_workspace_free(workspace);

        // NULL out_error is allowed; the handle is just NULL.
        assert!(myarc_workspace_from_json(ptr::null(), ptr::null_mut()).is_null());
        let mut error: *mut c_char = ptr::null_mut();
        assert!(myarc_feeds_from_json(ptr::null(), &mut error).is_null());
        assert!(CStr::from_ptr(error).to_str().unwrap().contains("NULL"));
        myarc_string_free(error);
    }
}

#[test]
fn invalid_utf8_is_rejected() {
    let bad = invalid_utf8();
    unsafe {
        assert!(err(myarc_parse_title_badge(bad.as_ptr())).contains("UTF-8"));
        assert!(err(myarc_peek_route(bad.as_ptr())).contains("UTF-8"));
        assert!(err(myarc_command_bar_actions(bad.as_ptr())).contains("UTF-8"));
        assert!(err(myarc_clear_unpinned(bad.as_ptr())).contains("UTF-8"));
        assert!(
            err(myarc_workspace_merge_json(
                bad.as_ptr(),
                bad.as_ptr(),
                bad.as_ptr()
            ))
            .contains("UTF-8")
        );
        assert!(
            err(myarc_feeds_merge_json(
                ptr::null(),
                bad.as_ptr(),
                bad.as_ptr()
            ))
            .contains("UTF-8")
        );
        assert!(err(myarc_feeds_looks_like_feed(bad.as_ptr(), ptr::null(), 0)).contains("UTF-8"));
        assert!(err(myarc_feeds_discover_html(ptr::null(), 0, bad.as_ptr())).contains("UTF-8"));

        let workspace = myarc_workspace_new();
        assert!(err(myarc_workspace_dispatch(workspace, bad.as_ptr())).contains("UTF-8"));
        myarc_workspace_free(workspace);
        let feeds = myarc_feeds_new();
        assert!(err(myarc_feeds_dispatch(feeds, bad.as_ptr())).contains("UTF-8"));
        let url = c(FEED_URL);
        assert!(
            err(myarc_feeds_parse_and_render(
                feeds,
                RSS.as_ptr(),
                RSS.len(),
                url.as_ptr(),
                bad.as_ptr(),
                0
            ))
            .contains("UTF-8")
        );
        myarc_feeds_free(feeds);
        let boosts = myarc_boosts_new();
        assert!(err(myarc_boosts_dispatch(boosts, bad.as_ptr())).contains("UTF-8"));
        myarc_boosts_free(boosts);

        for from_json in [
            |json, error| myarc_workspace_from_json(json, error).cast::<()>(),
            |json, error| myarc_feeds_from_json(json, error).cast::<()>(),
            |json, error| myarc_boosts_from_json(json, error).cast::<()>(),
        ] as [unsafe fn(*const c_char, *mut *mut c_char) -> *mut (); 3]
        {
            let mut error: *mut c_char = ptr::null_mut();
            assert!(from_json(bad.as_ptr(), &mut error).is_null());
            assert!(CStr::from_ptr(error).to_str().unwrap().contains("UTF-8"));
            myarc_string_free(error);
        }
    }
}

#[test]
fn invalid_json_is_rejected() {
    let garbage = c("{not json");
    unsafe {
        for from_json in [
            |json, error| myarc_workspace_from_json(json, error).cast::<()>(),
            |json, error| myarc_feeds_from_json(json, error).cast::<()>(),
            |json, error| myarc_boosts_from_json(json, error).cast::<()>(),
        ] as [unsafe fn(*const c_char, *mut *mut c_char) -> *mut (); 3]
        {
            let mut error: *mut c_char = ptr::null_mut();
            assert!(from_json(garbage.as_ptr(), &mut error).is_null());
            assert!(!CStr::from_ptr(error).to_str().unwrap().is_empty());
            myarc_string_free(error);
        }
        assert!(err(myarc_peek_route(garbage.as_ptr())).contains("invalid command JSON"));
        assert!(err(myarc_command_bar_actions(garbage.as_ptr())).contains("invalid command JSON"));
        assert!(err(myarc_clear_unpinned(garbage.as_ptr())).contains("invalid command JSON"));
        assert!(
            !err(myarc_workspace_merge_json(
                ptr::null(),
                garbage.as_ptr(),
                garbage.as_ptr()
            ))
            .is_empty()
        );
        assert!(
            !err(myarc_feeds_merge_json(
                ptr::null(),
                garbage.as_ptr(),
                garbage.as_ptr()
            ))
            .is_empty()
        );

        let workspace = myarc_workspace_new();
        assert!(
            err(myarc_workspace_dispatch(workspace, garbage.as_ptr()))
                .contains("invalid command JSON")
        );
        let unknown = c(r#"{"op":"launchRockets"}"#);
        assert!(
            err(myarc_workspace_dispatch(workspace, unknown.as_ptr()))
                .contains("invalid command JSON")
        );
        assert!(
            !err(myarc_import_arc_preview(
                workspace,
                garbage.as_bytes().as_ptr(),
                garbage.as_bytes().len()
            ))
            .is_empty()
        );
        myarc_workspace_free(workspace);

        let feeds = myarc_feeds_new();
        assert!(
            err(myarc_feeds_dispatch(feeds, garbage.as_ptr())).contains("invalid command JSON")
        );
        let url = c(FEED_URL);
        assert!(
            err(myarc_feeds_parse_and_render(
                feeds,
                RSS.as_ptr(),
                RSS.len(),
                url.as_ptr(),
                garbage.as_ptr(),
                0
            ))
            .contains("invalid command JSON")
        );
        let not_feed = b"hello";
        assert!(
            !err(myarc_feeds_parse_and_render(
                feeds,
                not_feed.as_ptr(),
                not_feed.len(),
                ptr::null(),
                ptr::null(),
                0
            ))
            .is_empty()
        );
        assert!(!err(myarc_feeds_parse_opml(not_feed.as_ptr(), not_feed.len())).is_empty());
        myarc_feeds_free(feeds);

        let boosts = myarc_boosts_new();
        assert!(
            err(myarc_boosts_dispatch(boosts, garbage.as_ptr())).contains("invalid command JSON")
        );
        myarc_boosts_free(boosts);
    }
}

#[test]
fn oversized_commands_are_rejected() {
    let huge = c(&format!(
        r#"{{"query":"{}"}}"#,
        "a".repeat(crate::MAX_COMMAND_BYTES)
    ));
    assert!(err(unsafe { myarc_command_bar_actions(huge.as_ptr()) }).contains("limit"));
}

// ---------------------------------------------------------------------------
// Workspace

#[test]
fn workspace_mutations_and_snapshot_round_trip() {
    let ws = myarc_workspace_new();
    assert!(!ws.is_null());

    let space = ok(ws, json!({"op":"createSpace","name":"Work","icon":{"kind":"named","value":"star"},"theme":{"color":0x3366ff,"opacity":40}}))["spaceId"].as_u64().unwrap();
    ok(
        ws,
        json!({"op":"renameSpace","spaceId":space,"name":"Deep Work"}),
    );
    assert_eq!(
        ok(
            ws,
            json!({"op":"setSpaceIcon","spaceId":space,"icon":{"kind":"emoji","value":"🚀"}})
        )["changed"],
        true
    );
    assert_eq!(
        ok(
            ws,
            json!({"op":"setSpaceTheme","spaceId":space,"color":0x112233,"opacity":50,"color2":0x445566,"grain":10,"angle":90})
        )["changed"],
        true
    );
    ok(
        ws,
        json!({"op":"moveSpaceBefore","spaceId":space,"beforeSpaceId":1}),
    );

    ok(ws, json!({"op":"selectSpace","windowId":1,"spaceId":space}));
    let window = ok(ws, json!({"op":"createWindow","spaceId":1}))["windowId"]
        .as_u64()
        .unwrap();
    ok(ws, json!({"op":"closeWindow","windowId":window}));

    let pin = ok(ws, json!({"op":"addPinUrl","spaceId":space,"url":"https://example.com/","title":"Example","name":"Home"}))["itemId"].as_u64().unwrap();
    assert!(
        dispatch(
            ws,
            json!({"op":"addPinUrl","spaceId":space,"url":"not a url","title":"x"})
        )
        .is_err()
    );
    let today = ok(ws, json!({"op":"addTemporaryItem","spaceId":space}))["itemId"]
        .as_u64()
        .unwrap();
    let other = ok(ws, json!({"op":"addTemporaryItem","spaceId":space}))["itemId"]
        .as_u64()
        .unwrap();
    ok(
        ws,
        json!({"op":"setTemporaryPage","itemId":today,"url":"https://example.org/a","title":"A"}),
    );
    ok(
        ws,
        json!({"op":"setTemporaryPage","itemId":other,"url":"https://example.org/b","title":"B"}),
    );
    ok(ws, json!({"op":"selectItem","windowId":1,"itemId":today}));
    assert!(dispatch(ws, json!({"op":"selectItem","windowId":1})).is_err());
    ok(
        ws,
        json!({"op":"selectItemInItsSpace","windowId":1,"itemId":pin}),
    );
    ok(
        ws,
        json!({"op":"setPinsCollapsed","windowId":1,"collapsed":true}),
    );
    ok(
        ws,
        json!({"op":"setPinsCollapsed","windowId":1,"collapsed":false}),
    );

    assert_eq!(
        ok(
            ws,
            json!({"op":"setTitle","itemId":pin,"title":"Example Domain"})
        )["changed"],
        true
    );
    assert_eq!(
        ok(ws, json!({"op":"renameItem","itemId":pin,"name":"Start"}))["changed"],
        true
    );
    ok(
        ws,
        json!({"op":"setCanonicalUrl","itemId":pin,"url":"https://example.com/start"}),
    );
    assert_eq!(
        ok(
            ws,
            json!({"op":"setUnreadBadgeMode","itemId":pin,"mode":"dot"})
        )["changed"],
        true
    );
    ok(
        ws,
        json!({"op":"moveItemBefore","itemId":other,"beforeItemId":today}),
    );

    let folder = ok(
        ws,
        json!({"op":"createFolder","spaceId":space,"name":"Reading"}),
    )["folderId"]
        .as_u64()
        .unwrap();
    let child = ok(
        ws,
        json!({"op":"createFolder","spaceId":space,"parentId":folder,"name":"Later"}),
    )["folderId"]
        .as_u64()
        .unwrap();
    ok(
        ws,
        json!({"op":"renameFolder","folderId":child,"name":"Someday"}),
    );
    ok(
        ws,
        json!({"op":"setFolderOpen","folderId":folder,"open":true}),
    );
    ok(ws, json!({"op":"moveFolder","folderId":child}));
    ok(
        ws,
        json!({"op":"movePinToFolder","itemId":pin,"folderId":folder}),
    );
    ok(
        ws,
        json!({"op":"dropItem","windowId":1,"itemId":pin,"target":{"kind":"pins"}}),
    );

    let created = ok(
        ws,
        json!({"op":"createSplit","leftItemId":today,"rightItemId":other}),
    );
    assert_eq!(created["created"], true);
    assert_eq!(
        ok(ws, json!({"op":"swapSplit","itemId":today}))["split"]["left"],
        other
    );
    assert!(ok(ws, json!({"op":"separateSplit","itemId":today}))["split"].is_object());
    ok(
        ws,
        json!({"op":"reopenSplit","leftItemId":today,"rightItemId":other,"side":"left"}),
    );

    let sidebar = take_json(unsafe { myarc_workspace_sidebar_snapshot(ws, 1) });
    assert_eq!(sidebar["currentSpace"]["name"], "Deep Work");
    assert_eq!(
        sidebar["currentSpace"]["icon"],
        json!({"kind":"emoji","value":"🚀"})
    );
    assert_eq!(sidebar["pins"][0]["name"], "Start");
    assert_eq!(sidebar["pins"][0]["unreadBadgeMode"], "dot");
    assert_eq!(
        sidebar["pins"][0]["placement"],
        json!({"kind":"pin","spaceId":space})
    );
    assert_eq!(sidebar["temporary"].as_array().unwrap().len(), 2);
    assert_eq!(sidebar["folders"].as_array().unwrap().len(), 2);
    assert!(err(unsafe { myarc_workspace_sidebar_snapshot(ws, 99) }).contains("Window 99"));

    // Round trip through the native file shape.
    let saved = encode(ws);
    let saved_c = c(&saved);
    let mut error: *mut c_char = ptr::null_mut();
    let restored = unsafe { myarc_workspace_from_json(saved_c.as_ptr(), &mut error) };
    assert!(!restored.is_null(), "restore failed");
    assert!(error.is_null());
    assert_eq!(encode(restored), saved);
    unsafe { myarc_workspace_free(restored) };

    // Saving, unsaving and removing.
    let fav = ok(ws, json!({"op":"addTemporaryItem","spaceId":space}))["itemId"]
        .as_u64()
        .unwrap();
    ok(
        ws,
        json!({"op":"setPlacement","itemId":fav,"placement":{"kind":"favorite","profileId":1},"canonicalUrl":"https://example.net/"}),
    );
    ok(
        ws,
        json!({"op":"unsaveItem","itemId":fav,"keepLiveTab":true}),
    );
    ok(ws, json!({"op":"liveTabClosed","itemId":fav}));
    let pin2 = ok(
        ws,
        json!({"op":"addPinUrl","spaceId":space,"url":"https://example.com/2","title":"Two"}),
    )["itemId"]
        .as_u64()
        .unwrap();
    ok(
        ws,
        json!({"op":"unsaveItem","itemId":pin2,"keepLiveTab":false}),
    );
    let pin3 = ok(
        ws,
        json!({"op":"addPinUrl","spaceId":space,"url":"https://example.com/3","title":"Three"}),
    )["itemId"]
        .as_u64()
        .unwrap();
    ok(ws, json!({"op":"removeSavedItem","itemId":pin3}));
    ok(
        ws,
        json!({"op":"moveItemsToSpace","itemIds":[pin],"targetSpaceId":1}),
    );

    let deleted = ok(
        ws,
        json!({"op":"deleteFolder","folderId":folder,"archiveAtSecs":1000}),
    );
    assert!(
        deleted["removedFolders"]
            .as_array()
            .unwrap()
            .contains(&json!(folder))
    );
    let doomed = ok(ws, json!({"op":"createSpace","name":"Scratch"}))["spaceId"]
        .as_u64()
        .unwrap();
    let deletion = ok(ws, json!({"op":"deleteSpace","spaceId":doomed}));
    assert!(deletion["fallbackSpace"].is_u64());

    unsafe { myarc_workspace_free(ws) };
}

#[test]
fn workspace_archive_commands() {
    let ws = myarc_workspace_new();
    ok(ws, json!({"op":"setArchiveInterval","seconds":86400}));
    assert!(
        dispatch(ws, json!({"op":"setArchiveInterval","seconds":5}))
            .unwrap_err()
            .contains("unsupported")
    );

    let tab = ok(ws, json!({"op":"addTemporaryItem","spaceId":1}))["itemId"]
        .as_u64()
        .unwrap();
    assert_eq!(
        ok(
            ws,
            json!({"op":"archiveClosedTab","itemId":tab,"url":"https://example.com/x","title":"X","nowSecs":100})
        )["archived"],
        true
    );
    assert_eq!(
        ok(
            ws,
            json!({"op":"archiveClosedTab","itemId":9999,"spaceId":1,"url":"https://example.com/y","title":"Y","nowSecs":101})
        )["archived"],
        true
    );
    let tabs = ok(ws, json!({"op":"archivedTabs","nowSecs":200}))["tabs"].clone();
    assert_eq!(tabs.as_array().unwrap().len(), 2);
    assert_eq!(
        ok(ws, json!({"op":"removeArchivedTab","itemId":tab}))["url"],
        "https://example.com/x"
    );
    assert!(dispatch(ws, json!({"op":"removeArchivedTab","itemId":tab})).is_err());
    assert_eq!(ok(ws, json!({"op":"clearArchivedTabs"}))["removed"], 1);

    // Auto Archive: a dormant Today tab falls due after the interval of
    // browser-open time; the selected one stays.
    let stale = ok(ws, json!({"op":"addTemporaryItem","spaceId":1}))["itemId"]
        .as_u64()
        .unwrap();
    ok(
        ws,
        json!({"op":"setTemporaryPage","itemId":stale,"url":"https://example.com/stale","title":"Stale"}),
    );
    let kept = ok(ws, json!({"op":"addTemporaryItem","spaceId":1}))["itemId"]
        .as_u64()
        .unwrap();
    ok(ws, json!({"op":"selectItem","windowId":1,"itemId":kept}));
    let first = ok(
        ws,
        json!({"op":"autoArchive","elapsedSecs":0,"nowSecs":1000,"selectedIds":[kept],"mediaPlayingIds":[]}),
    );
    assert_eq!(first["archivedIds"], json!([]));
    assert_eq!(first["nextWakeSecs"], 86400);
    let mut archived = Vec::new();
    for _ in 0..(86400 / 600 + 1) {
        let pass = ok(
            ws,
            json!({"op":"autoArchive","elapsedSecs":600,"nowSecs":2000,"selectedIds":[kept]}),
        );
        archived.extend(pass["archivedIds"].as_array().unwrap().iter().cloned());
    }
    assert_eq!(archived, vec![json!(stale)]);
    let tabs = ok(ws, json!({"op":"archivedTabs","nowSecs":2000}))["tabs"].clone();
    assert_eq!(tabs[0]["url"], "https://example.com/stale");
    unsafe { myarc_workspace_free(ws) };
}

#[test]
fn workspace_three_way_merge() {
    let base_ws = myarc_workspace_new();
    let base = encode(base_ws);

    let local_ws = unsafe { myarc_workspace_from_json(c(&base).as_ptr(), ptr::null_mut()) };
    ok(local_ws, json!({"op":"createSpace","name":"Local"}));
    let local = encode(local_ws);
    let remote_ws = unsafe { myarc_workspace_from_json(c(&base).as_ptr(), ptr::null_mut()) };
    ok(remote_ws, json!({"op":"createSpace","name":"Remote"}));
    let remote = encode(remote_ws);

    let merged = take_json(unsafe {
        myarc_workspace_merge_json(c(&base).as_ptr(), c(&local).as_ptr(), c(&remote).as_ptr())
    });
    let snapshot = merged["snapshot_json"].as_str().unwrap();
    assert!(snapshot.contains("Local") && snapshot.contains("Remote"));
    assert_eq!(merged["report"]["remapped_spaces"], 1);
    assert!(merged["report"]["conflicts_resolved"].is_u64());

    // Two-way merge without a base works too, and the result loads.
    let union = take_json(unsafe {
        myarc_workspace_merge_json(ptr::null(), c(&local).as_ptr(), c(&remote).as_ptr())
    });
    let loaded = unsafe {
        myarc_workspace_from_json(
            c(union["snapshot_json"].as_str().unwrap()).as_ptr(),
            ptr::null_mut(),
        )
    };
    assert!(!loaded.is_null());

    unsafe {
        myarc_workspace_free(loaded);
        myarc_workspace_free(base_ws);
        myarc_workspace_free(local_ws);
        myarc_workspace_free(remote_ws);
    }
}

#[test]
fn stateless_helpers() {
    let badge = take_json(unsafe { myarc_parse_title_badge(c("(12) Inbox").as_ptr()) });
    assert_eq!(badge, json!({"kind":"count","count":12,"formatted":"12"}));
    let none = take_json(unsafe { myarc_parse_title_badge(c("Inbox").as_ptr()) });
    assert_eq!(none["kind"], "none");

    let peek = |request: Value| {
        take_json(unsafe { myarc_peek_route(c(&request.to_string()).as_ptr()) })["disposition"]
            .clone()
    };
    let from = json!({"scheme":"https","site":"example.com"});
    let to = json!({"scheme":"https","site":"other.org"});
    assert_eq!(peek(json!({"source":"pinned","from":from,"to":to})), "peek");
    assert_eq!(
        peek(json!({"source":"temporary","from":from,"to":to})),
        "currentTab"
    );
    assert_eq!(
        peek(json!({"source":"pinned","from":from,"to":to,"modifier":"newTab"})),
        "newTab"
    );
    assert_eq!(
        peek(json!({"source":"pinned","from":from,"to":to,"settings":{"peekEnabled":false}})),
        "newTab"
    );

    let query = json!({
        "query":"/",
        "context":{"selected":"today","hasPage":true},
        "spaces":[{"id":1,"name":"Everyday"},{"id":2,"name":"Work"}],
        "currentSpaceId":1
    });
    let actions = take_json(unsafe { myarc_command_bar_actions(c(&query.to_string()).as_ptr()) });
    let actions = actions["actions"].as_array().unwrap();
    assert!(actions.iter().any(|offer| offer["action"] == "pinTab"));
    assert!(
        actions
            .iter()
            .any(|offer| offer["action"] == "switchSpace" && offer["spaceId"] == 2)
    );
    assert!(
        actions
            .iter()
            .any(|offer| offer["action"] == "run" && offer["command"].is_string())
    );

    let clear = json!({"spaceId":1,"items":[
        {"id":1,"placement":{"kind":"temporary","spaceId":1}},
        {"id":2,"placement":{"kind":"temporary","spaceId":1},"selected":true},
        {"id":3,"placement":{"kind":"pin","spaceId":1}},
        {"id":4,"placement":{"kind":"temporary","spaceId":1},"mediaPlaying":true}
    ]});
    let decision = take_json(unsafe { myarc_clear_unpinned(c(&clear.to_string()).as_ptr()) });
    assert_eq!(decision, json!({"close":[1,2]}));

    assert_eq!(myarc_split_expand_ratio(0.5, 0), 0.8);
    assert_eq!(myarc_split_expand_ratio(0.8, 0), 0.5);
    assert!((myarc_split_expand_ratio(f64::NAN, 1) - 0.2).abs() < 1e-9);
    let on = myarc_blocker_level_for(true, 2);
    assert_eq!(myarc_blocker_switch_state(on), 2);
    assert_eq!(
        myarc_blocker_switch_state(myarc_blocker_level_for(false, 2)),
        1
    );
}

// ---------------------------------------------------------------------------
// Feeds

fn feeds_dispatch(handle: *mut MyArcFeedsHandle, command: Value) -> Value {
    take_json(unsafe { myarc_feeds_dispatch(handle, c(&command.to_string()).as_ptr()) })
}

#[test]
fn feeds_commands_parse_render_and_round_trip() {
    let feeds = myarc_feeds_new();
    let id = feeds_dispatch(
        feeds,
        json!({"op":"subscribe","feedUrl":FEED_URL,"title":"Example","spaceId":1,"nowSecs":10}),
    );
    assert!(id["subscriptionId"].is_u64());

    let url = c(FEED_URL);
    let options = c(r#"{"showSubscribeSlot":true,"commandToken":"t0k"}"#);
    let rendered = take_json(unsafe {
        myarc_feeds_parse_and_render(
            feeds,
            RSS.as_ptr(),
            RSS.len(),
            url.as_ptr(),
            options.as_ptr(),
            20,
        )
    });
    assert_eq!(rendered["feed"]["kind"], "rss");
    assert_eq!(rendered["feed"]["title"], "Example News");
    assert_eq!(rendered["feed"]["items"].as_array().unwrap().len(), 2);
    assert_eq!(rendered["unreadCount"], 2);
    assert!(rendered["html"].as_str().unwrap().contains("<html"));

    assert_eq!(
        feeds_dispatch(
            feeds,
            json!({"op":"markItemRead","feedUrl":FEED_URL,"itemId":"one"})
        )["changed"],
        true
    );
    assert_eq!(
        feeds_dispatch(feeds, json!({"op":"unreadCountByUrl","feedUrl":FEED_URL}))["unreadCount"],
        1
    );
    assert_eq!(
        feeds_dispatch(
            feeds,
            json!({"op":"markItemUnread","feedUrl":FEED_URL,"itemId":"one"})
        )["changed"],
        true
    );
    assert_eq!(
        feeds_dispatch(
            feeds,
            json!({"op":"setUnreadOnlyByUrl","feedUrl":FEED_URL,"unreadOnly":true})
        )["changed"],
        true
    );
    assert_eq!(
        feeds_dispatch(feeds, json!({"op":"markAllReadByUrl","feedUrl":FEED_URL}))["changed"],
        true
    );
    let list = feeds_dispatch(feeds, json!({"op":"listSubscriptions","spaceId":1}));
    assert_eq!(list["subscriptions"][0]["unreadOnly"], true);
    assert_eq!(list["subscriptions"][0]["unreadCount"], 0);

    // Unsubscribed feeds render without an unread count.
    let other = take_json(unsafe {
        myarc_feeds_parse_and_render(feeds, RSS.as_ptr(), RSS.len(), ptr::null(), ptr::null(), 20)
    });
    assert!(other["unreadCount"].is_null());

    let opml = take(unsafe { myarc_feeds_export_opml(feeds) }).unwrap();
    assert!(opml.contains(FEED_URL));
    let entries = take_json(unsafe { myarc_feeds_parse_opml(opml.as_ptr(), opml.len()) });
    assert_eq!(entries["entries"][0]["feedUrl"], FEED_URL);

    let saved = take(unsafe { myarc_feeds_encode_json(feeds) }).unwrap();
    let restored = unsafe { myarc_feeds_from_json(c(&saved).as_ptr(), ptr::null_mut()) };
    assert!(!restored.is_null());
    assert_eq!(
        take(unsafe { myarc_feeds_encode_json(restored) }).unwrap(),
        saved
    );

    // 3-way merge: remote unsubscribes, local is unchanged.
    let remote = feeds_dispatch(
        restored,
        json!({"op":"unsubscribeByUrl","feedUrl":FEED_URL}),
    );
    assert_eq!(remote["removed"], true);
    let remote = take(unsafe { myarc_feeds_encode_json(restored) }).unwrap();
    let merged = take_json(unsafe {
        myarc_feeds_merge_json(c(&saved).as_ptr(), c(&saved).as_ptr(), c(&remote).as_ptr())
    });
    assert_eq!(merged["report"]["subscriptions_removed"], 1);
    assert!(!merged["snapshot_json"].as_str().unwrap().contains(FEED_URL));

    unsafe {
        myarc_feeds_free(restored);
        myarc_feeds_free(feeds);
    }
}

#[test]
fn feeds_sniffing_and_discovery() {
    let kind = |content_type: &str, prefix: &[u8]| {
        take_json(unsafe {
            myarc_feeds_looks_like_feed(c(content_type).as_ptr(), prefix.as_ptr(), prefix.len())
        })["kind"]
            .clone()
    };
    assert_eq!(kind("application/rss+xml", RSS.as_bytes()), "rss");
    assert_eq!(kind("text/html", b"<!doctype html><html>"), Value::Null);
    let none = take_json(unsafe { myarc_feeds_looks_like_feed(ptr::null(), ptr::null(), 0) });
    assert!(none["kind"].is_null());

    let html = br#"<html><head><link rel="alternate" type="application/atom+xml" title="Atom" href="/atom.xml"></head></html>"#;
    let found = take_json(unsafe {
        myarc_feeds_discover_html(
            html.as_ptr(),
            html.len(),
            c("https://example.com/blog/").as_ptr(),
        )
    });
    assert_eq!(found["feeds"][0]["url"], "https://example.com/atom.xml");
    assert_eq!(found["feeds"][0]["kind"], "atom");
}

// ---------------------------------------------------------------------------
// Boosts

fn boosts_dispatch(handle: *mut MyArcBoostsHandle, command: Value) -> Result<Value, String> {
    take(unsafe { myarc_boosts_dispatch(handle, c(&command.to_string()).as_ptr()) })
        .map(|data| serde_json::from_str(&data).unwrap())
}

#[test]
fn boosts_commands_compile_and_round_trip() {
    let boosts = myarc_boosts_new();
    let id = boosts_dispatch(
        boosts,
        json!({"op":"create","name":"Calm","origins":["https://example.com"],"nowSecs":1}),
    )
    .unwrap()["boostId"]
        .as_u64()
        .unwrap();
    let updated = boosts_dispatch(
        boosts,
        json!({
            "op":"update","boostId":id,"nowSecs":2,
            "hiddenSelectors":[".ad"],
            "customCss":"body { color: red; }",
            "appearance":{"colorMode":"invert","font":"system_serif","textScalePct":120}
        }),
    )
    .unwrap();
    assert_eq!(updated["changed"], true);

    // A rejected field leaves the Boost as it was.
    let rejected = boosts_dispatch(
        boosts,
        json!({"op":"update","boostId":id,"name":"Renamed","customCss":"@import url(https://evil.test/x.css);"}),
    );
    assert!(rejected.is_err());
    let list = boosts_dispatch(boosts, json!({"op":"list"})).unwrap();
    assert_eq!(list["boosts"].as_array().unwrap().len(), 1);
    assert!(list.to_string().contains("Calm"));

    let css = boosts_dispatch(
        boosts,
        json!({"op":"compileForOrigin","origin":"https://example.com"}),
    )
    .unwrap();
    let css = css["css"].as_str().unwrap();
    assert!(css.contains(".ad") && css.contains("color: red"), "{css}");
    let matching = boosts_dispatch(
        boosts,
        json!({"op":"listForOrigin","origin":"https://example.com"}),
    )
    .unwrap();
    assert_eq!(matching["boosts"].as_array().unwrap().len(), 1);
    let elsewhere = boosts_dispatch(
        boosts,
        json!({"op":"listForOrigin","origin":"https://other.org"}),
    )
    .unwrap();
    assert!(elsewhere["boosts"].as_array().unwrap().is_empty());

    assert_eq!(
        boosts_dispatch(
            boosts,
            json!({"op":"setEnabled","boostId":id,"enabled":false})
        )
        .unwrap()["changed"],
        true
    );
    let off = boosts_dispatch(
        boosts,
        json!({"op":"compileForOrigin","origin":"https://example.com"}),
    )
    .unwrap();
    assert!(!off["css"].as_str().unwrap().contains(".ad"));
    assert_eq!(
        boosts_dispatch(boosts, json!({"op":"setGlobalEnabled","enabled":false})).unwrap()["changed"],
        true
    );

    let sanitized = boosts_dispatch(
        boosts,
        json!({"op":"sanitizeCss","css":"@import url(https://evil.test/x.css);\nbody{}"}),
    )
    .unwrap();
    assert_eq!(sanitized["findings"][0]["reason"], "atImport");
    assert!(!sanitized["sanitized"].as_str().unwrap().contains("@import"));

    let saved = take(unsafe { myarc_boosts_encode_json(boosts) }).unwrap();
    let restored = unsafe { myarc_boosts_from_json(c(&saved).as_ptr(), ptr::null_mut()) };
    assert!(!restored.is_null());
    assert_eq!(
        take(unsafe { myarc_boosts_encode_json(restored) }).unwrap(),
        saved
    );

    boosts_dispatch(boosts, json!({"op":"delete","boostId":id})).unwrap();
    assert!(boosts_dispatch(boosts, json!({"op":"delete","boostId":id})).is_err());

    unsafe {
        myarc_boosts_free(restored);
        myarc_boosts_free(boosts);
    }
}

// ---------------------------------------------------------------------------
// Arc import

#[test]
fn arc_sidebar_preview_and_apply() {
    let sidebar = std::fs::read(FIXTURE_PATH).expect("fixture exists");
    let ws = myarc_workspace_new();
    let before = encode(ws);

    let preview =
        take_json(unsafe { myarc_import_arc_preview(ws, sidebar.as_ptr(), sidebar.len()) });
    assert_eq!(preview["isNoop"], false);
    assert!(preview["newSpaceCount"].as_u64().unwrap() > 0);
    assert!(!preview["summary"].as_array().unwrap().is_empty());
    assert_eq!(encode(ws), before, "preview changes nothing");

    let applied =
        take_json(unsafe { myarc_import_arc_apply(ws, sidebar.as_ptr(), sidebar.len(), true) });
    assert_eq!(applied["newSpaceCount"], preview["newSpaceCount"]);
    assert_ne!(encode(ws), before);

    // Importing again is a no-op.
    let again =
        take_json(unsafe { myarc_import_arc_apply(ws, sidebar.as_ptr(), sidebar.len(), false) });
    assert_eq!(again["isNoop"], true);

    let not_arc = b"{\"hello\":1}";
    assert!(
        err(unsafe { myarc_import_arc_preview(ws, not_arc.as_ptr(), not_arc.len()) })
            .contains("sidebar")
    );
    unsafe { myarc_workspace_free(ws) };
}
