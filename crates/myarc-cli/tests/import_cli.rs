//! `myarc import` end to end: the dry run writes nothing, `--apply` writes the
//! Profile's workspace file, a retry merges instead of duplicating, `--undo`
//! restores the state from before the first import, and the guardrails refuse
//! a running browser and a symlinked target.

use std::fs;
use std::path::{Path, PathBuf};
use std::process::Command;
use std::sync::atomic::{AtomicUsize, Ordering};

use myarc_workspace::json_codec::{
    FILE_NAME, WorkspaceLock, decode_workspace_json, pre_import_backup_path,
};
use myarc_workspace::{Placement, WorkspaceSnapshot};

const ARC_FIXTURE: &str = concat!(
    env!("CARGO_MANIFEST_DIR"),
    "/../../tests/fixtures/arc-sidebar/StorableSidebar.json"
);

const BOOKMARKS: &str = r#"<!DOCTYPE NETSCAPE-Bookmark-file-1>
<META HTTP-EQUIV="Content-Type" CONTENT="text/html; charset=UTF-8">
<TITLE>Bookmarks</TITLE>
<H1>Bookmarks</H1>
<DL><p>
    <DT><A HREF="https://example.test/top">Top</A>
    <DT><A HREF="https://example.test/write">Writer</A>
    <DT><A HREF="javascript:alert(document.title)">Bookmarklet</A>
    <DT><H3>Reading</H3>
    <DL><p>
        <DT><A HREF="https://example.test/read">Read</A>
    </DL><p>
</DL><p>
"#;

const DIA_BOOKMARKS: &str = r#"{
  "checksum": "0000000000000000",
  "version": 1,
  "roots": {
    "bookmark_bar": {
      "type": "folder",
      "name": "Bookmarks bar",
      "children": [
        {"type": "url", "name": "Example", "url": "https://example.test/one"},
        {"type": "url", "name": "Alert", "url": "javascript:alert(document.title)"},
        {"type": "folder", "name": "Reading", "children": [
          {"type": "url", "name": "Deep", "url": "https://example.test/deep"},
          {"type": "folder", "name": "Deeper", "children": [
            {"type": "url", "name": "Deeper page", "url": "https://example.test/deeper"}
          ]}
        ]}
      ]
    },
    "other": {
      "type": "folder",
      "name": "Other bookmarks",
      "children": [
        {"type": "url", "name": "Saved later", "url": "https://example.test/other"}
      ]
    },
    "synced": {"type": "folder", "name": "Mobile bookmarks", "children": []}
  }
}"#;

const DIA_PROFILE_BOOKMARKS: &str = r#"{
  "roots": {"bookmark_bar": {"children": [
    {"type": "url", "name": "Work page", "url": "https://example.test/work"}
  ]}}
}"#;

const DIA_LOCAL_STATE: &str = r#"{
  "profile": {
    "last_used": "Profile 1",
    "info_cache": {
      "Default": {"name": "Personal"},
      "Profile 1": {"name": "Work"}
    },
    "profiles_order": ["Default", "Profile 1"]
  }
}"#;

const BACKUP: &str = r#"{
  "format": "myarc-backup",
  "version": 1,
  "exported_at_unix_secs": 1764930000,
  "profiles": [
    {
      "name": "Personal",
      "workspace": {
        "version": 1,
        "profile_id": "1",
        "next_space_id": "3",
        "next_item_id": "4",
        "next_window_id": "2",
        "spaces": [
          {"id": "1", "profile_id": "1", "name": "Everyday"},
          {"id": "2", "profile_id": "1", "name": "Reading Room"}
        ],
        "items": [
          {"id": "1", "placement": 1, "owner_id": "2", "has_url": true, "canonical_url": "https://example.test/a", "title": "A"},
          {"id": "2", "placement": 1, "owner_id": "2", "has_url": true, "canonical_url": "https://example.test/b", "title": "B"},
          {"id": "3", "placement": 2, "owner_id": "1", "has_url": true, "canonical_url": "https://example.test/fav", "title": "Fav"}
        ],
        "windows": [{"id": "1", "space_id": "1", "selected_item_id": "0"}],
        "folders": [{"id": "1", "space_id": "2", "name": "Later", "open": true, "items": ["2"]}],
        "next_folder_id": "2"
      },
      "boosts": null,
      "feeds": null
    }
  ]
}
"#;

struct Dir(PathBuf);

impl Dir {
    fn new() -> Self {
        static NEXT: AtomicUsize = AtomicUsize::new(0);
        let dir = std::env::temp_dir().join(format!(
            "myarc-import-cli-{}-{}",
            std::process::id(),
            NEXT.fetch_add(1, Ordering::Relaxed)
        ));
        let _ = fs::remove_dir_all(&dir);
        fs::create_dir_all(dir.join("Default")).unwrap();
        Self(dir)
    }

    fn path(&self) -> &Path {
        &self.0
    }

    fn profile(&self) -> PathBuf {
        self.0.join("Default")
    }

    fn workspace(&self) -> PathBuf {
        self.profile().join(FILE_NAME)
    }

    fn write(&self, name: &str, contents: &str) -> PathBuf {
        let path = self.profile().join(name);
        fs::write(&path, contents).unwrap();
        path
    }

    fn write_at(&self, relative: &str, contents: &str) -> PathBuf {
        let path = self.0.join(relative);
        if let Some(parent) = path.parent() {
            fs::create_dir_all(parent).unwrap();
        }
        fs::write(&path, contents).unwrap();
        path
    }

    fn run(&self, args: &[&str]) -> (i32, String, String) {
        let output = Command::new(env!("CARGO_BIN_EXE_myarc"))
            .arg("import")
            .args(args)
            .arg("--user-data-dir")
            .arg(self.path())
            .output()
            .unwrap();
        (
            output.status.code().unwrap_or(-1),
            String::from_utf8_lossy(&output.stdout).into_owned(),
            String::from_utf8_lossy(&output.stderr).into_owned(),
        )
    }

    fn snapshot(&self) -> WorkspaceSnapshot {
        decode_workspace_json(&fs::read(self.workspace()).unwrap()).unwrap()
    }
}

impl Drop for Dir {
    fn drop(&mut self) {
        let _ = fs::remove_dir_all(&self.0);
    }
}

fn json(text: &str) -> serde_json::Value {
    serde_json::from_str(text).unwrap_or_else(|error| panic!("{error}: {text}"))
}

#[test]
fn arc_dry_run_writes_nothing_and_apply_then_a_retry_is_idempotent() {
    let dir = Dir::new();
    let source = ["--from", "arc", "--source", ARC_FIXTURE];

    let (code, stdout, stderr) = dir.run(&source);
    assert_eq!(code, 0, "{stderr}");
    assert!(
        stdout.contains("spaces: 2 new, 0 already present"),
        "{stdout}"
    );
    assert!(stdout.contains("omitted profiles: 1"), "{stdout}");
    assert!(stdout.contains("secrets: 0"), "{stdout}");
    assert!(stdout.contains("applied: no"), "{stdout}");
    assert_eq!(fs::read_dir(dir.profile()).unwrap().count(), 0);

    // Multi-profile Arc file requires explicit --source-profile before --apply.
    let (code, _, stderr) = dir.run(&[source.as_slice(), &["--apply"]].concat());
    assert_eq!(code, 1);
    assert!(stderr.contains("--source-profile"), "{stderr}");

    let selected = [
        "--from",
        "arc",
        "--source",
        ARC_FIXTURE,
        "--source-profile",
        "main",
    ];
    let (code, stdout, stderr) = dir.run(&[selected.as_slice(), &["--apply"]].concat());
    assert_eq!(code, 0, "{stderr}");
    assert!(stdout.contains("applied: workspace written"), "{stdout}");
    let first = dir.snapshot();
    assert_eq!(first.spaces.len(), 2);
    assert!(first.items.iter().any(|item| item.placement
        == (Placement::Favorite {
            profile_id: first.profile_id
        })));

    let (code, stdout, _) = dir.run(&[selected.as_slice(), &["--apply", "--json"]].concat());
    assert_eq!(code, 0);
    let retry = json(&stdout);
    assert_eq!(retry["applied"], true);
    assert_eq!(retry["counts"]["spaces"]["new"], 0);
    assert_eq!(retry["counts"]["pins"]["new"], 0);
    assert!(retry["counts"]["skipped_duplicates"].as_u64().unwrap() > 0);
    assert_eq!(dir.snapshot(), first);
    // An idempotent no-op retry does not create or clobber a pre-import backup.
    assert!(!pre_import_backup_path(&dir.workspace()).exists());
}

#[test]
fn bookmarks_import_into_the_named_space_and_skip_bookmarklets() {
    let dir = Dir::new();
    let file = dir.write("bookmarks.html", BOOKMARKS);
    let file = file.to_str().unwrap();

    let (code, stdout, stderr) =
        dir.run(&["--from", "bookmarks", file, "--space", "Research", "--json"]);
    assert_eq!(code, 0, "{stderr}");
    let plan = json(&stdout);
    assert_eq!(plan["counts"]["bookmarklets_skipped"], 1);
    assert!(plan["source"].as_str().unwrap().ends_with("bookmarks.html"));
    assert_eq!(plan["secrets"], 0);

    let (code, _, stderr) = dir.run(&[
        "--from",
        "bookmarks",
        file,
        "--space",
        "Research",
        "--apply",
    ]);
    assert_eq!(code, 0, "{stderr}");
    let snapshot = dir.snapshot();
    let space = snapshot
        .spaces
        .iter()
        .find(|space| space.name == "Research")
        .expect("named Space");
    let pins: Vec<_> = snapshot
        .items
        .iter()
        .filter(|item| item.placement == (Placement::Pin { space_id: space.id }))
        .collect();
    assert_eq!(pins.len(), 3);
    assert!(
        pins.iter()
            .all(|pin| pin.canonical_url.as_deref() != Some("javascript:alert(document.title)"))
    );
    assert_eq!(snapshot.folders.len(), 1);
    assert_eq!(snapshot.folders[0].name, "Reading");
    assert_eq!(snapshot.folders[0].items.len(), 1);
}

#[test]
fn a_bookmarklet_is_imported_only_with_the_flag() {
    let dir = Dir::new();
    let file = dir.write("bookmarks.html", BOOKMARKS);
    let file = file.to_str().unwrap();
    let args = [
        "--from",
        "bookmarks",
        file,
        "--space",
        "Research",
        "--apply",
        "--json",
    ];

    let (code, _, stderr) = dir.run(&args);
    assert_eq!(code, 0, "{stderr}");
    assert!(!dir.snapshot().items.iter().any(|item| {
        item.canonical_url
            .as_deref()
            .is_some_and(myarc_workspace::is_bookmarklet_url)
    }));

    let (code, stdout, stderr) = dir.run(&[args.as_slice(), &["--allow-bookmarklets"]].concat());
    assert_eq!(code, 0, "{stderr}");
    assert!(json(&stdout)["counts"]["bookmarklets_skipped"] == 0);
    assert!(dir.snapshot().items.iter().any(|item| {
        item.canonical_url
            .as_deref()
            .is_some_and(myarc_workspace::is_bookmarklet_url)
    }));
}

#[test]
fn a_backup_brings_spaces_folders_pins_and_favorites_in() {
    let dir = Dir::new();
    let file = dir.write("myArc Backup.json", BACKUP);
    let file = file.to_str().unwrap();

    let (code, stdout, stderr) = dir.run(&["--from", "backup", file, "--apply", "--json"]);
    assert_eq!(code, 0, "{stderr}");
    let result = json(&stdout);
    // The fresh Profile's default "Everyday" is reused by the backup's.
    assert_eq!(result["counts"]["spaces"]["new"], 1);
    assert_eq!(result["counts"]["favorites"]["new"], 1);

    let snapshot = dir.snapshot();
    assert!(
        snapshot
            .spaces
            .iter()
            .any(|space| space.name == "Reading Room")
    );
    assert_eq!(snapshot.folders.len(), 1);
    assert_eq!(snapshot.folders[0].name, "Later");
    assert!(snapshot.items.iter().any(|item| item.placement
        == (Placement::Favorite {
            profile_id: snapshot.profile_id
        })));
}

#[test]
fn undo_restores_the_workspace_from_before_the_last_import() {
    let dir = Dir::new();
    let before = WorkspaceSnapshot {
        version: 1,
        profile_id: 1,
        spaces: vec![myarc_workspace::Space {
            id: 1,
            profile_id: 1,
            name: String::from("Handmade"),
            icon: None,
            theme: None,
            theme_color_2: None,
            theme_grain: 0,
            theme_angle: None,
            agent: false,
        }],
        ..myarc_workspace::Workspace::default().snapshot()
    };
    fs::write(
        dir.workspace(),
        myarc_workspace::json_codec::encode_workspace_json(&before),
    )
    .unwrap();

    // Import A
    let (code, _, stderr) = dir.run(&[
        "--from",
        "arc",
        "--source",
        ARC_FIXTURE,
        "--source-profile",
        "main",
        "--apply",
    ]);
    assert_eq!(code, 0, "{stderr}");
    assert_ne!(dir.snapshot(), before);

    // Manual edit between imports
    let mut after_manual = dir.snapshot();
    after_manual.spaces[0].name = String::from("ManualEdit");
    fs::write(
        dir.workspace(),
        myarc_workspace::json_codec::encode_workspace_json(&after_manual),
    )
    .unwrap();

    // Import B
    let file = dir.write("b.html", BOOKMARKS);
    let (code, _, stderr) = dir.run(&[
        "--from",
        "bookmarks",
        file.to_str().unwrap(),
        "--space",
        "ImportB",
        "--apply",
    ]);
    assert_eq!(code, 0, "{stderr}");
    assert!(dir.snapshot().spaces.iter().any(|s| s.name == "ImportB"));

    // Undo restores state from before Import B (keeping Import A + ManualEdit).
    let (code, stdout, stderr) = dir.run(&["--undo", "--json"]);
    assert_eq!(code, 0, "{stderr}");
    assert_eq!(json(&stdout)["restored"], true);
    assert_eq!(dir.snapshot().spaces[0].name, "ManualEdit");
    assert!(!dir.snapshot().spaces.iter().any(|s| s.name == "ImportB"));

    // Backup is consumed so a second undo says nothing to undo.
    let (code, _, stderr) = dir.run(&["--undo"]);
    assert_eq!(code, 1);
    assert!(stderr.contains("nothing to undo"), "{stderr}");
}

#[test]
fn invalid_urls_are_omitted_before_preview_and_apply() {
    let dir = Dir::new();
    let html = r#"<!DOCTYPE NETSCAPE-Bookmark-file-1>
<DL><p>
    <DT><A HREF="https://example.test:99999/bad-port">BadPort</A>
    <DT><A HREF="https://example.test/good">Good</A>
</DL><p>
"#;
    let file = dir.write("bad.html", html);
    let (code, stdout, stderr) = dir.run(&[
        "--from",
        "bookmarks",
        file.to_str().unwrap(),
        "--space",
        "Check",
        "--apply",
        "--json",
    ]);
    assert_eq!(code, 0, "{stderr}");
    let out = json(&stdout);
    assert_eq!(out["counts"]["pins"]["new"], 1);
    assert_eq!(out["counts"]["invalid_urls_skipped"], 1);
    assert!(
        dir.snapshot()
            .items
            .iter()
            .all(|i| i.canonical_url.as_deref() != Some("https://example.test:99999/bad-port"))
    );
}

#[test]
fn malformed_backup_folders_are_sanitized_before_preview() {
    let dir = Dir::new();
    let malformed = r#"{
      "format": "myarc-backup",
      "version": 1,
      "exported_at_unix_secs": 1764930000,
      "profiles": [{
        "name": "Personal",
        "workspace": {
          "version": 1,
          "profile_id": "1",
          "next_space_id": "2",
          "next_item_id": "2",
          "next_window_id": "2",
          "spaces": [{"id": "1", "profile_id": "1", "name": "Everyday"}],
          "items": [{"id": "1", "placement": 1, "owner_id": "1", "has_url": true, "canonical_url": "https://example.test/a", "title": "A"}],
          "windows": [{"id": "1", "space_id": "1", "selected_item_id": "0"}],
          "folders": [
            {"id": "1", "space_id": "1", "name": "A", "items": ["1"]},
            {"id": "1", "space_id": "1", "parent_id": "1", "name": "DupCycle", "items": ["1"]},
            {"id": "2", "space_id": "1", "parent_id": "1", "name": "Child", "items": ["1"]}
          ]
        }
      }]
    }"#;
    let file = dir.write("malformed.json", malformed);
    let (code, stdout, stderr) = dir.run(&["--from", "backup", file.to_str().unwrap(), "--json"]);
    assert_eq!(code, 0, "{stderr}");
    let out = json(&stdout);
    // Duplicate folder ID 1 dropped, duplicate pin placement dropped -> 2 folders, 1 pin.
    assert_eq!(out["counts"]["folders"]["new"], 2);
    assert_eq!(out["counts"]["pins"]["new"], 1);
}

#[test]
fn undo_recovers_a_backup_an_import_was_killed_while_setting_aside() {
    let dir = Dir::new();
    let mut before = myarc_workspace::Workspace::default().snapshot();
    before.spaces[0].name = String::from("Handmade");
    let encoded = myarc_workspace::json_codec::encode_workspace_json(&before);
    // An import into a Profile whose workspace is gone died after moving the
    // old backup aside and before renaming the new workspace into place.
    let token = "0123456789abcdef-0123456789abcdef";
    let staged = dir.write(&format!("{FILE_NAME}.import-{token}.new"), "{}");
    let unpaired = dir.write(
        &format!("{FILE_NAME}.pre-import.unpaired-{token}.bak"),
        &encoded,
    );
    assert!(!dir.workspace().exists());
    assert!(!pre_import_backup_path(&dir.workspace()).exists());

    let (code, stdout, stderr) = dir.run(&["--undo", "--json"]);
    assert_eq!(code, 0, "{stderr}");
    assert_eq!(json(&stdout)["restored"], true);
    assert_eq!(dir.snapshot(), before);
    assert!(!staged.exists());
    assert!(!unpaired.exists());

    let (code, _, stderr) = dir.run(&["--undo"]);
    assert_eq!(code, 1);
    assert!(stderr.contains("nothing to undo"), "{stderr}");
}

#[test]
fn undo_without_a_workspace_or_profile_says_nothing_to_undo() {
    let dir = Dir::new();
    let (code, _, stderr) = dir.run(&["--undo"]);
    assert_eq!(code, 1);
    assert!(stderr.contains("nothing to undo"), "{stderr}");

    fs::remove_dir_all(dir.profile()).unwrap();
    let (code, _, stderr) = dir.run(&["--undo"]);
    assert_eq!(code, 1);
    assert!(stderr.contains("nothing to undo"), "{stderr}");
    assert!(!dir.profile().exists());
}

#[test]
fn another_import_holding_the_workspace_refuses_apply_and_undo() {
    let dir = Dir::new();
    let file = dir.write("b.html", BOOKMARKS);
    let source = ["--from", "bookmarks", file.to_str().unwrap()];
    let apply = [source.as_slice(), &["--apply"]].concat();
    let (code, _, stderr) = dir.run(&apply);
    assert_eq!(code, 0, "{stderr}");
    let before = dir.snapshot();

    let held = WorkspaceLock::acquire(&dir.workspace()).unwrap();
    for args in [&apply[..], &["--undo"]] {
        let (code, _, stderr) = dir.run(args);
        assert_eq!(code, 1, "{stderr}");
        assert!(stderr.contains("another myarc import"), "{stderr}");
    }
    assert_eq!(dir.snapshot(), before);
    // A dry run only reads, so it still answers.
    let (code, _, stderr) = dir.run(&source);
    assert_eq!(code, 0, "{stderr}");

    drop(held);
    let (code, _, stderr) = dir.run(&apply);
    assert_eq!(code, 0, "{stderr}");
}

#[cfg(unix)]
#[test]
fn a_running_browser_refuses_apply_and_undo_with_exit_3() {
    use std::os::unix::fs::symlink;
    let dir = Dir::new();
    symlink(
        format!("testhost-{}", std::process::id()),
        dir.path().join("SingletonLock"),
    )
    .unwrap();

    let (code, _, stderr) = dir.run(&[
        "--from",
        "arc",
        "--source",
        ARC_FIXTURE,
        "--source-profile",
        "main",
        "--apply",
    ]);
    assert_eq!(code, 3, "{stderr}");
    assert!(stderr.contains("running"), "{stderr}");
    assert!(!dir.workspace().exists());

    let (code, _, stderr) = dir.run(&["--undo"]);
    assert_eq!(code, 3, "{stderr}");
    assert!(stderr.contains("running"), "{stderr}");

    // A dry run still answers: it writes nothing.
    let (code, _, stderr) = dir.run(&["--from", "arc", "--source", ARC_FIXTURE]);
    assert_eq!(code, 0, "{stderr}");
}

#[cfg(unix)]
#[test]
fn a_symlinked_workspace_file_is_refused() {
    use std::os::unix::fs::symlink;
    let dir = Dir::new();
    let real = dir.path().join("real.json");
    fs::write(&real, "{}").unwrap();
    symlink(&real, dir.workspace()).unwrap();

    let (code, _, stderr) = dir.run(&[
        "--from",
        "arc",
        "--source",
        ARC_FIXTURE,
        "--source-profile",
        "main",
        "--apply",
    ]);
    assert_ne!(code, 0);
    assert!(stderr.contains("symbolic link"), "{stderr}");
    assert_eq!(fs::read(&real).unwrap(), b"{}");
}

#[test]
fn dia_dry_run_writes_nothing_and_apply_then_a_retry_is_idempotent() {
    let dir = Dir::new();
    let file = dir.write_at("dia/Bookmarks", DIA_BOOKMARKS);
    let file = file.to_str().unwrap();
    let source = ["--from", "dia", "--source", file];

    let (code, stdout, stderr) = dir.run(&source);
    assert_eq!(code, 0, "{stderr}");
    assert!(
        stdout.contains("spaces: 1 new, 0 already present"),
        "{stdout}"
    );
    assert!(
        stdout.contains("folders: 2 new, 0 already present"),
        "{stdout}"
    );
    assert!(
        stdout.contains("pins: 4 new, 0 already present"),
        "{stdout}"
    );
    assert!(stdout.contains("bookmarklets skipped: 1"), "{stdout}");
    assert!(stdout.contains("secrets: 0"), "{stdout}");
    assert!(stdout.contains("applied: no"), "{stdout}");
    assert_eq!(fs::read_dir(dir.profile()).unwrap().count(), 0);

    let (code, stdout, stderr) = dir.run(&[source.as_slice(), &["--apply", "--json"]].concat());
    assert_eq!(code, 0, "{stderr}");
    let plan = json(&stdout);
    assert_eq!(plan["applied"], true);
    assert_eq!(plan["counts"]["bookmarklets_skipped"], 1);
    let first = dir.snapshot();
    let space = first
        .spaces
        .iter()
        .find(|space| space.name == "Bookmarks")
        .expect("Bookmarks Space");
    assert_eq!(
        first
            .items
            .iter()
            .filter(|item| item.placement == (Placement::Pin { space_id: space.id }))
            .count(),
        4
    );
    assert!(!first.items.iter().any(|item| {
        item.canonical_url
            .as_deref()
            .is_some_and(myarc_workspace::is_bookmarklet_url)
    }));
    assert_eq!(first.folders.len(), 2);

    let (code, stdout, _) = dir.run(&[source.as_slice(), &["--apply", "--json"]].concat());
    assert_eq!(code, 0);
    let retry = json(&stdout);
    assert_eq!(retry["counts"]["spaces"]["new"], 0);
    assert_eq!(retry["counts"]["folders"]["new"], 0);
    assert_eq!(retry["counts"]["pins"]["new"], 0);
    assert_eq!(dir.snapshot(), first);
}

#[test]
fn dia_bookmarklets_are_imported_only_with_the_flag() {
    let dir = Dir::new();
    let file = dir.write_at("dia/Bookmarks", DIA_BOOKMARKS);
    let file = file.to_str().unwrap();
    let args = ["--from", "dia", "--source", file, "--apply", "--json"];

    let (code, stdout, stderr) = dir.run(&[args.as_slice(), &["--allow-bookmarklets"]].concat());
    assert_eq!(code, 0, "{stderr}");
    assert_eq!(json(&stdout)["counts"]["bookmarklets_skipped"], 0);
    assert!(dir.snapshot().items.iter().any(|item| {
        item.canonical_url
            .as_deref()
            .is_some_and(myarc_workspace::is_bookmarklet_url)
    }));
}

#[test]
fn dia_user_data_imports_the_profile_dia_used_last() {
    let dir = Dir::new();
    let user_data = dir.0.join("dia/User Data");
    fs::create_dir_all(user_data.join("Default")).unwrap();
    fs::create_dir_all(user_data.join("Profile 1")).unwrap();
    fs::write(user_data.join("Local State"), DIA_LOCAL_STATE).unwrap();
    fs::write(
        user_data.join("Default/Bookmarks"),
        r#"{"roots": {"bookmark_bar": {"children": [
          {"type": "url", "name": "Personal page", "url": "https://example.test/personal"}
        ]}}}"#,
    )
    .unwrap();
    fs::write(user_data.join("Profile 1/Bookmarks"), DIA_PROFILE_BOOKMARKS).unwrap();
    let user_data = user_data.to_str().unwrap();

    let (code, stdout, stderr) = dir.run(&["--from", "dia", "--source", user_data, "--json"]);
    assert_eq!(code, 0, "{stderr}");
    let plan = json(&stdout);
    assert!(
        plan["source"]
            .as_str()
            .unwrap()
            .contains("profile Profile 1 of 2 Dia profiles"),
        "{stdout}"
    );

    let (code, _, stderr) = dir.run(&["--from", "dia", "--source", user_data, "--apply"]);
    assert_eq!(code, 0, "{stderr}");
    let snapshot = dir.snapshot();
    let space = snapshot
        .spaces
        .iter()
        .find(|space| space.name == "Dia Profile 1")
        .expect("a Space named after the profile directory");
    let urls: Vec<&str> = snapshot
        .items
        .iter()
        .filter(|item| item.placement == (Placement::Pin { space_id: space.id }))
        .filter_map(|item| item.canonical_url.as_deref())
        .collect();
    assert_eq!(urls, ["https://example.test/work"]);

    // A single profile directory works as a source too, with --space naming it.
    let profile = dir.0.join("dia/User Data/Default");
    let (code, stdout, stderr) = dir.run(&[
        "--from",
        "dia",
        "--source",
        profile.to_str().unwrap(),
        "--space",
        "Personal",
        "--json",
    ]);
    assert_eq!(code, 0, "{stderr}");
    assert_eq!(json(&stdout)["counts"]["spaces"]["new"], 1);
}

#[test]
fn dia_undo_restores_the_workspace_from_before_the_import() {
    let dir = Dir::new();
    let before = WorkspaceSnapshot {
        version: 1,
        profile_id: 1,
        spaces: vec![myarc_workspace::Space {
            id: 1,
            profile_id: 1,
            name: String::from("Handmade"),
            icon: None,
            theme: None,
            theme_color_2: None,
            theme_grain: 0,
            theme_angle: None,
            agent: false,
        }],
        ..myarc_workspace::Workspace::default().snapshot()
    };
    fs::write(
        dir.workspace(),
        myarc_workspace::json_codec::encode_workspace_json(&before),
    )
    .unwrap();
    let file = dir.write_at("dia/Bookmarks", DIA_BOOKMARKS);

    let (code, _, stderr) = dir.run(&[
        "--from",
        "dia",
        "--source",
        file.to_str().unwrap(),
        "--apply",
    ]);
    assert_eq!(code, 0, "{stderr}");
    assert_ne!(dir.snapshot(), before);

    let (code, stdout, stderr) = dir.run(&["--undo", "--json"]);
    assert_eq!(code, 0, "{stderr}");
    assert_eq!(json(&stdout)["restored"], true);
    assert_eq!(dir.snapshot(), before);
}

#[cfg(unix)]
#[test]
fn dia_refuses_a_symlinked_source() {
    use std::os::unix::fs::symlink;
    let dir = Dir::new();
    let real = dir.write_at("dia/real Bookmark", DIA_BOOKMARKS);
    let link = dir.0.join("dia/Bookmarks");
    symlink(&real, &link).unwrap();

    let (code, _, stderr) = dir.run(&["--from", "dia", "--source", link.to_str().unwrap()]);
    assert_ne!(code, 0);
    assert!(stderr.contains("symbolic link"), "{stderr}");
}

#[test]
fn usage_errors_are_clear() {
    let dir = Dir::new();
    let (code, _, stderr) = dir.run(&[]);
    assert_eq!(code, 2);
    assert!(stderr.contains("--from"), "{stderr}");
    let (code, _, stderr) = dir.run(&["--from", "nope"]);
    assert_eq!(code, 2);
    assert!(stderr.contains("arc, bookmarks, dia or backup"), "{stderr}");
    let (code, _, stderr) = dir.run(&["--from", "arc", "--source", "/nonexistent/sidebar.json"]);
    assert_eq!(code, 1);
    assert!(stderr.contains("not found"), "{stderr}");
    assert!(stderr.contains("--source"), "{stderr}");
}
