//! Dia's bookmarks file, `<Dia User Data>/<Profile>/Bookmarks`.
//!
//! Dia is a Chromium browser, so its bookmarks file is Chromium's: a JSON
//! object whose `roots` holds `bookmark_bar`, `other` and `synced`, each a
//! folder with a `children` list. A child is either
//!
//! ```text
//! {"type": "url", "name": "...", "url": "https://..."}
//! {"type": "folder", "name": "...", "children": [...]}
//! ```
//!
//! plus Chromium's `id`, `guid` and date fields, which are not read. The
//! `checksum` and `version` fields are not read either.
//!
//! The children of all three roots become one Space: loose bookmarks are its
//! Pins and folders become its groups, nested up to
//! [`myarc_workspace::MAX_FOLDER_DEPTH`]. The root names are Chromium's, not
//! the user's, so they name no folder. A bookmark's `name` becomes its page
//! title, which is what the bookmarks bar shows. Links whose scheme is not
//! http or https, such as `javascript:` bookmarklets, are kept as entries so
//! the caller's preview counts them as left out; [`crate::arc_workspace`] maps
//! them only when the caller accepts them. Malformed entries are counted in
//! [`Report::omitted`], and URLs that are not `scheme:rest` are listed in
//! [`Report::unrecognized`]. Nothing is fetched and no other file is read.
//!
//! Dia keeps Spaces and pinned tabs elsewhere, outside this file: its pinned
//! tabs are in `Secure Preferences` (`pinned_tabs`), archived tabs in
//! `<Application Support>/Dia/StorableAutoArchive.json` (`containers[].archivedTabs`,
//! each with `url`, `title`, `spaceID` and `archiveDate`), and the rest in a
//! key-value store. None of them mark a bookmark, and none are read here.
//!
//! One file holds one profile's bookmarks. A Dia `User Data` directory holds
//! several profiles, named by `Local State` under `profile.info_cache`, with
//! `profile.last_used` naming the one Dia used last. [`profile_directories`],
//! [`profile_names`] and [`last_used`] read that, so the caller can pick a
//! profile; this module never opens a directory itself. Credentials, cookies,
//! history and extensions are never read.

use std::collections::BTreeMap;
use std::fmt;

use myarc_workspace::{
    MAX_FOLDER_DEPTH, MAX_FOLDER_NAME_BYTES, MAX_FOLDERS, MAX_ITEMS, MAX_SPACE_NAME_BYTES,
    MAX_TITLE_BYTES,
};
use serde_json::Value;

use crate::arc_markdown::{Entry, Group, Omission, Report, Space, Unrecognized, scheme};
use crate::arc_sidebar::{ArcProfile, ProfileReport};

/// Largest `Bookmarks` file accepted, in bytes.
pub const MAX_INPUT_BYTES: usize = 16 * 1024 * 1024;
/// Largest `Local State` read for profile names, in bytes.
pub const MAX_LOCAL_STATE_BYTES: usize = 4 * 1024 * 1024;
/// Deepest folder nesting followed. Deeper folders' links join their deepest
/// kept parent folder.
pub const MAX_DEPTH: usize = MAX_FOLDER_DEPTH;
/// Most Dia profiles read from one `Local State`.
pub const MAX_PROFILES: usize = 16;
/// Longest Dia profile directory or profile name kept, in bytes.
pub const MAX_PROFILE_NAME_BYTES: usize = 64;
/// Space name used when the caller names none.
pub const DEFAULT_SPACE_NAME: &str = "Bookmarks";
/// The profile directory Dia uses when `Local State` names none.
pub const DEFAULT_PROFILE: &str = "Default";
/// Folder name used for a folder with no usable name.
const UNNAMED_FOLDER: &str = "Untitled folder";

#[derive(Clone, Debug, PartialEq, Eq)]
pub enum DiaError {
    /// Input exceeds [`MAX_INPUT_BYTES`]. Nothing was parsed.
    TooLarge { len: usize, max: usize },
    /// Input is not JSON, or nests deeper than the JSON reader allows.
    NotJson(String),
    /// JSON without a `roots` object holding a folder.
    NoBookmarks,
}

impl fmt::Display for DiaError {
    fn fmt(&self, formatter: &mut fmt::Formatter<'_>) -> fmt::Result {
        match self {
            Self::TooLarge { len, max } => {
                write!(
                    formatter,
                    "bookmarks file is {len} bytes; the limit is {max} bytes"
                )
            }
            Self::NotJson(error) => write!(formatter, "bookmarks file is not JSON: {error}"),
            Self::NoBookmarks => write!(formatter, "file has no Dia or Chromium bookmarks"),
        }
    }
}

impl std::error::Error for DiaError {}

/// Returns true when `directory` is a single safe directory name (not empty,
/// not `.` or `..`, and containing no path separators or NUL bytes).
pub fn is_safe_directory(directory: &str) -> bool {
    !directory.is_empty()
        && directory != "."
        && directory != ".."
        && !directory.contains(['/', '\\', '\0'])
}

/// The profile directories `Local State` names, in Dia's own order, capped at
/// [`MAX_PROFILES`]. Ephemeral, omitted and unsafe directory names are skipped.
/// Empty when the file is too large, isn't JSON or has no `profile.info_cache`.
pub fn profile_directories(local_state: &[u8]) -> Vec<String> {
    let Some(cache) = info_cache(local_state) else {
        return Vec::new();
    };
    let is_regular = |directory: &str| {
        if !is_safe_directory(directory) {
            return false;
        }
        let Some(info) = cache.get(directory) else {
            return false;
        };
        let ephemeral = info
            .get("is_ephemeral")
            .and_then(Value::as_bool)
            .unwrap_or(false);
        let omitted = info
            .get("is_omitted_from_profile_list")
            .and_then(Value::as_bool)
            .unwrap_or(false);
        !ephemeral && !omitted
    };
    let mut directories = Vec::new();
    let mut add = |directory: &str| {
        if is_regular(directory)
            && !directories.iter().any(|kept| kept == directory)
            && directories.len() < MAX_PROFILES
        {
            directories.push(shorten(directory));
        }
    };
    for directory in local_state_root(local_state)
        .and_then(|root| root.pointer("/profile/profiles_order").cloned())
        .and_then(|order| order.as_array().cloned())
        .unwrap_or_default()
        .iter()
        .filter_map(Value::as_str)
    {
        add(directory);
    }
    for directory in cache.keys() {
        add(directory);
    }
    directories
}

/// The profile directory Dia used last, from `profile.last_used`.
pub fn last_used(local_state: &[u8]) -> Option<String> {
    let root = local_state_root(local_state)?;
    let name = root.pointer("/profile/last_used")?.as_str()?;
    info_cache(local_state)?;
    Some(shorten(name))
}

/// Dia profile names from `Local State`, by directory, such as "Profile 1" to
/// "Work". Entries without a usable name are left out.
pub fn profile_names(local_state: &[u8]) -> BTreeMap<String, String> {
    let mut names = BTreeMap::new();
    let Some(cache) = info_cache(local_state) else {
        return names;
    };
    for (directory, info) in cache {
        if let Some(name) = clean(
            info.get("name").and_then(Value::as_str),
            MAX_PROFILE_NAME_BYTES,
        ) {
            names.insert(shorten(&directory), shorten(&name));
        }
    }
    names
}

fn local_state_root(local_state: &[u8]) -> Option<Value> {
    if local_state.len() > MAX_LOCAL_STATE_BYTES {
        return None;
    }
    serde_json::from_slice(local_state).ok()
}

fn info_cache(local_state: &[u8]) -> Option<serde_json::Map<String, Value>> {
    local_state_root(local_state)?
        .pointer("/profile/info_cache")
        .and_then(Value::as_object)
        .cloned()
}

/// Parses one profile's `Bookmarks` file into a report with one Space, named
/// `space_name` when given and otherwise [`DEFAULT_SPACE_NAME`].
pub fn parse_bookmarks(input: &[u8], space_name: Option<&str>) -> Result<Report, DiaError> {
    if input.len() > MAX_INPUT_BYTES {
        return Err(DiaError::TooLarge {
            len: input.len(),
            max: MAX_INPUT_BYTES,
        });
    }
    let root: Value =
        serde_json::from_slice(input).map_err(|error| DiaError::NotJson(error.to_string()))?;
    let roots = root
        .get("roots")
        .and_then(Value::as_object)
        .ok_or(DiaError::NoBookmarks)?;
    let mut reader = Reader::default();
    let mut pins = Vec::new();
    let mut groups = Vec::new();
    for name in ["bookmark_bar", "other", "synced"] {
        if let Some(folder) = roots.get(name) {
            reader.read_children(folder, 0, &mut pins, &mut groups);
        }
    }
    reader.pins = pins;
    reader.groups = groups;
    let label =
        clean(space_name, MAX_SPACE_NAME_BYTES).unwrap_or_else(|| DEFAULT_SPACE_NAME.to_owned());
    let spaces = if reader.pins.is_empty() && reader.groups.is_empty() {
        Vec::new()
    } else {
        vec![Space {
            label,
            line: 0,
            pins: reader.pins,
            groups: reader.groups,
        }]
    };
    Ok(Report {
        spaces,
        favorites: Vec::new(),
        unrecognized: reader.unrecognized,
        omitted: reader.omitted,
    })
}

/// Parses JSON from Dia's live AppleScript Automation response:
/// `{"profiles": [{"name": "Personal", "pinned": [{"url": "...", "title": "..."}]}]}`.
///
/// Each profile becomes a [`ProfileReport`] whose Space holds its pinned tabs
/// (Favorites and pinned tabs in Dia's order). Profiles with no pinned tabs
/// keep an empty `spaces` list so the preview still names them without adding
/// an empty Space.
pub fn parse_live_profiles(input: &[u8]) -> Result<Vec<ProfileReport>, DiaError> {
    if input.len() > MAX_INPUT_BYTES {
        return Err(DiaError::TooLarge {
            len: input.len(),
            max: MAX_INPUT_BYTES,
        });
    }
    let root: Value =
        serde_json::from_slice(input).map_err(|error| DiaError::NotJson(error.to_string()))?;
    let profiles = root
        .get("profiles")
        .and_then(Value::as_array)
        .ok_or(DiaError::NoBookmarks)?;
    let mut reports = Vec::new();
    for (index, item) in profiles.iter().take(MAX_PROFILES).enumerate() {
        let name = clean(
            item.get("name").and_then(Value::as_str),
            MAX_PROFILE_NAME_BYTES,
        );
        let profile = if index == 0 {
            ArcProfile::Main
        } else {
            ArcProfile::Custom(format!("Profile {}", index + 1))
        };
        let mut reader = Reader::default();
        let mut pins = Vec::new();
        if let Some(tabs) = item.get("pinned").and_then(Value::as_array) {
            for tab in tabs {
                reader.read_live_tab(tab, &mut pins);
            }
        }
        let space_label = clean(
            item.get("name").and_then(Value::as_str),
            MAX_SPACE_NAME_BYTES,
        )
        .unwrap_or_else(|| format!("Dia {}", index + 1));
        let spaces = if pins.is_empty() {
            Vec::new()
        } else {
            vec![Space {
                label: space_label,
                line: 0,
                pins,
                groups: Vec::new(),
            }]
        };
        reports.push(ProfileReport {
            profile,
            name,
            report: Report {
                spaces,
                favorites: Vec::new(),
                unrecognized: reader.unrecognized,
                omitted: reader.omitted,
            },
        });
    }
    Ok(reports)
}

#[derive(Default)]
struct Reader {
    pins: Vec<Entry>,
    groups: Vec<Group>,
    unrecognized: Vec<Unrecognized>,
    omitted: BTreeMap<Omission, usize>,
    /// Folders and entries kept so far, against the workspace's limits.
    folders: usize,
    entries: usize,
}

impl Reader {
    /// Reads `folder`'s children at nesting `depth` (0 = the roots' level).
    /// Folders at `depth` become groups, except where the depth or folder cap
    /// stops them: their links and subfolders then join `entries` and
    /// `groups` at this level.
    fn read_children(
        &mut self,
        folder: &Value,
        depth: usize,
        entries: &mut Vec<Entry>,
        groups: &mut Vec<Group>,
    ) {
        let children = folder.get("children").and_then(Value::as_array);
        for child in children.into_iter().flatten() {
            let is_folder = child.get("type").and_then(Value::as_str) == Some("folder")
                || (child.get("type").is_none() && child.get("children").is_some());
            if !is_folder {
                self.read_link(child, entries);
                continue;
            }
            if depth >= MAX_DEPTH || self.folders >= MAX_FOLDERS {
                // Its links join this level; read it as a folder at the same
                // depth so nothing below it is lost either.
                *self.omitted.entry(Omission::NestedFolder).or_default() += 1;
                self.read_children(child, depth, entries, groups);
                continue;
            }
            self.folders += 1;
            let label = clean(
                child.get("name").and_then(Value::as_str),
                MAX_FOLDER_NAME_BYTES,
            )
            .unwrap_or_else(|| UNNAMED_FOLDER.to_owned());
            let mut group = Group {
                label,
                line: 0,
                favorites: false,
                entries: Vec::new(),
                children: Vec::new(),
            };
            self.read_children(child, depth + 1, &mut group.entries, &mut group.children);
            groups.push(group);
        }
    }

    fn read_live_tab(&mut self, child: &Value, entries: &mut Vec<Entry>) {
        let Some(url) = child.get("url").and_then(Value::as_str) else {
            *self.omitted.entry(Omission::UnknownContainer).or_default() += 1;
            return;
        };
        match scheme(url) {
            Ok(scheme) => {
                if self.entries >= MAX_ITEMS {
                    *self.omitted.entry(Omission::UnknownContainer).or_default() += 1;
                    return;
                }
                self.entries += 1;
                let title = clean(child.get("title").and_then(Value::as_str), MAX_TITLE_BYTES)
                    .unwrap_or_default();
                entries.push(Entry {
                    url: url.to_owned(),
                    scheme,
                    line: 0,
                    name: String::new(),
                    title,
                });
            }
            Err(reason) => {
                let excerpt = keep(url, crate::arc_markdown::MAX_EXCERPT_BYTES).to_owned();
                self.unrecognized.push(Unrecognized {
                    line: 0,
                    reason,
                    excerpt,
                });
            }
        }
    }

    fn read_link(&mut self, child: &Value, entries: &mut Vec<Entry>) {
        let Some(url) = child.get("url").and_then(Value::as_str) else {
            *self.omitted.entry(Omission::UnknownContainer).or_default() += 1;
            return;
        };
        match scheme(url) {
            Ok(scheme) => {
                if self.entries >= MAX_ITEMS {
                    *self.omitted.entry(Omission::UnknownContainer).or_default() += 1;
                    return;
                }
                self.entries += 1;
                let title = clean(child.get("name").and_then(Value::as_str), MAX_TITLE_BYTES)
                    .unwrap_or_default();
                entries.push(Entry {
                    url: url.to_owned(),
                    scheme,
                    line: 0,
                    name: String::new(),
                    title,
                });
            }
            Err(reason) => {
                let excerpt = keep(url, crate::arc_markdown::MAX_EXCERPT_BYTES).to_owned();
                self.unrecognized.push(Unrecognized {
                    line: 0,
                    reason,
                    excerpt,
                });
            }
        }
    }
}

/// A name with control characters turned into spaces and trimmed, cut to
/// `max` bytes, or `None` when nothing is left.
fn clean(text: Option<&str>, max: usize) -> Option<String> {
    let text = text?.trim();
    let mut cleaned = String::new();
    for c in text.chars() {
        let c = if c.is_control() { ' ' } else { c };
        if cleaned.len() + c.len_utf8() > max {
            break;
        }
        cleaned.push(c);
    }
    let cleaned = cleaned.trim();
    (!cleaned.is_empty()).then(|| cleaned.to_owned())
}

/// `text` cut to `max` bytes on a character boundary.
fn keep(text: &str, max: usize) -> &str {
    let mut end = text.len().min(max);
    while !text.is_char_boundary(end) {
        end -= 1;
    }
    &text[..end]
}

/// `name` cut to [`MAX_PROFILE_NAME_BYTES`] on a character boundary.
fn shorten(name: &str) -> String {
    keep(name.trim(), MAX_PROFILE_NAME_BYTES)
        .trim_end()
        .to_owned()
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::arc_markdown::{Reason, Scheme};
    use crate::arc_workspace;

    const BOOKMARKS: &str = r#"{
      "checksum": "0000",
      "version": 1,
      "roots": {
        "bookmark_bar": {
          "type": "folder",
          "name": "Bookmarks bar",
          "children": [
            {"type": "url", "name": "Example", "url": "https://example.test/one"},
            {"type": "url", "name": "Reader", "url": "https://example.test/two"},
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
        "synced": {
          "type": "folder",
          "name": "Mobile bookmarks",
          "children": []
        }
      }
    }"#;

    fn urls(report: &Report) -> Vec<&str> {
        report.entries().map(|entry| entry.url.as_str()).collect()
    }

    #[test]
    fn reads_all_three_roots_into_one_space() {
        let report = parse_bookmarks(BOOKMARKS.as_bytes(), None).unwrap();
        assert_eq!(report.spaces.len(), 1);
        let space = &report.spaces[0];
        assert_eq!(space.label, DEFAULT_SPACE_NAME);
        let pins: Vec<&str> = space.pins.iter().map(|entry| entry.url.as_str()).collect();
        assert_eq!(
            pins,
            [
                "https://example.test/one",
                "https://example.test/two",
                "https://example.test/other"
            ]
        );
        assert_eq!(space.pins[0].title, "Example");
        assert_eq!(space.pins[0].name, "");
        assert_eq!(space.groups.len(), 1);
        let reading = &space.groups[0];
        assert_eq!(reading.label, "Reading");
        assert_eq!(reading.entries[0].url, "https://example.test/deep");
        assert_eq!(reading.children[0].label, "Deeper");
        assert_eq!(reading.children[0].entries[0].title, "Deeper page");
        assert!(report.unrecognized.is_empty());
        assert!(report.omitted.is_empty());
    }

    #[test]
    fn the_caller_names_the_space() {
        let report = parse_bookmarks(BOOKMARKS.as_bytes(), Some("Dia")).unwrap();
        assert_eq!(report.spaces[0].label, "Dia");
    }

    #[test]
    fn bookmarklets_and_other_schemes_are_kept_for_the_preview_to_count() {
        let input = r#"{"roots": {"bookmark_bar": {"children": [
          {"type": "url", "name": "Alert", "url": "javascript:alert(1)"},
          {"type": "url", "name": "Local", "url": "file:///tmp/x"},
          {"type": "url", "name": "Broken", "url": "not a url"}
        ]}}}"#;
        let report = parse_bookmarks(input.as_bytes(), None).unwrap();
        let schemes: Vec<&Scheme> = report.entries().map(|entry| &entry.scheme).collect();
        assert_eq!(schemes[0], &Scheme::Other(String::from("javascript")));
        assert_eq!(schemes[1], &Scheme::Other(String::from("file")));
        assert_eq!(report.unrecognized.len(), 1);
        assert_eq!(report.unrecognized[0].reason, Reason::NotUrl);
        let canonical = arc_workspace::as_written(&report);
        assert!(canonical.iter().all(Option::is_none));
    }

    #[test]
    fn nesting_stops_at_the_folder_depth_limit() {
        let mut children =
            String::from(r#"{"type": "url", "name": "Leaf", "url": "https://example.test/leaf"}"#);
        for depth in 0..MAX_DEPTH + 3 {
            children =
                format!(r#"{{"type": "folder", "name": "F{depth}", "children": [{children}]}}"#);
        }
        let input = format!(r#"{{"roots": {{"bookmark_bar": {{"children": [{children}]}}}}}}"#);
        let report = parse_bookmarks(input.as_bytes(), None).unwrap();
        fn depth(group: &Group) -> usize {
            1 + group.children.first().map_or(0, depth)
        }
        assert_eq!(depth(&report.spaces[0].groups[0]), MAX_DEPTH);
        assert!(report.omitted.contains_key(&Omission::NestedFolder));
        assert_eq!(urls(&report), ["https://example.test/leaf"]);
    }

    #[test]
    fn more_folders_than_a_space_holds_keep_their_links() {
        let folders: Vec<String> = (0..MAX_FOLDERS + 5)
            .map(|n| {
                format!(
                    r#"{{"type": "folder", "name": "F{n}", "children": [
                      {{"type": "url", "name": "L{n}", "url": "https://example.test/{n}"}}]}}"#
                )
            })
            .collect();
        let input = format!(
            r#"{{"roots": {{"bookmark_bar": {{"children": [{}]}}}}}}"#,
            folders.join(",")
        );
        let report = parse_bookmarks(input.as_bytes(), None).unwrap();
        assert_eq!(report.spaces[0].groups.len(), MAX_FOLDERS);
        assert_eq!(report.entries().count(), MAX_FOLDERS + 5);
        assert_eq!(
            report.omitted.get(&Omission::NestedFolder).copied(),
            Some(5)
        );
    }

    #[test]
    fn more_links_than_a_space_holds_are_counted() {
        let links: Vec<String> = (0..MAX_ITEMS + 3)
            .map(|n| {
                format!(r#"{{"type": "url", "name": "L{n}", "url": "https://example.test/{n}"}}"#)
            })
            .collect();
        let input = format!(
            r#"{{"roots": {{"bookmark_bar": {{"children": [{}]}}}}}}"#,
            links.join(",")
        );
        let report = parse_bookmarks(input.as_bytes(), None).unwrap();
        assert_eq!(report.entries().count(), MAX_ITEMS);
        assert_eq!(
            report.omitted.get(&Omission::UnknownContainer).copied(),
            Some(3)
        );
    }

    #[test]
    fn oversized_and_malformed_input_is_refused() {
        assert!(matches!(
            parse_bookmarks(&vec![b'a'; MAX_INPUT_BYTES + 1], None),
            Err(DiaError::TooLarge { .. })
        ));
        assert!(matches!(
            parse_bookmarks(b"{not json", None),
            Err(DiaError::NotJson(_))
        ));
        assert!(matches!(
            parse_bookmarks(b"{\"roots\": []}", None),
            Err(DiaError::NoBookmarks)
        ));
        assert!(matches!(
            parse_bookmarks(b"{}", None),
            Err(DiaError::NoBookmarks)
        ));
    }

    #[test]
    fn local_state_names_profiles_and_the_last_used_one() {
        let local_state = br#"{"profile": {
          "last_used": "Profile 1",
          "info_cache": {
            "Default": {"name": "Personal"},
            "Profile 1": {"name": "Work"},
            "Profile 3": {}
          },
          "profiles_order": ["Profile 1", "Default", "Profile 3"]
        }}"#;
        assert_eq!(
            profile_directories(local_state),
            ["Profile 1", "Default", "Profile 3"]
        );
        assert_eq!(last_used(local_state).as_deref(), Some("Profile 1"));
        let names = profile_names(local_state);
        assert_eq!(names.get("Default").map(String::as_str), Some("Personal"));
        assert_eq!(names.get("Profile 1").map(String::as_str), Some("Work"));
        assert!(!names.contains_key("Profile 3"));
        assert!(profile_directories(b"not json").is_empty());
        assert!(last_used(b"{}").is_none());
    }

    #[test]
    fn empty_bookmarks_produce_no_empty_space() {
        let input = r#"{"roots": {"bookmark_bar": {"children": []}, "other": {"children": []}}}"#;
        let report = parse_bookmarks(input.as_bytes(), Some("Dia Bookmarks")).unwrap();
        assert!(report.spaces.is_empty());
        assert!(report.unrecognized.is_empty());
    }

    #[test]
    fn ephemeral_omitted_and_unsafe_profiles_are_skipped() {
        let local_state = br#"{"profile": {
          "info_cache": {
            "Default": {"name": "Personal"},
            "Profile 1": {"name": "Work"},
            "Guest Profile": {"name": "Guest", "is_ephemeral": true},
            "System Profile": {"name": "System", "is_omitted_from_profile_list": true},
            "../outside": {"name": "Traversal"}
          },
          "profiles_order": ["../outside", "Guest Profile", "Default", "Profile 1"]
        }}"#;
        assert_eq!(profile_directories(local_state), ["Default", "Profile 1"]);
    }

    #[test]
    fn live_profiles_parse_spaces_and_pinned_tabs_in_order() {
        let input = br#"{
          "status": "ok",
          "profiles": [
            {
              "name": "Personal",
              "pinned": [
                {"url": "https://example.test/one", "title": "One"},
                {"url": "javascript:alert(1)", "title": "Script"}
              ]
            },
            {
              "name": "Work",
              "pinned": [
                {"url": "https://example.test/work", "title": "Work Home"}
              ]
            },
            {
              "name": "Empty",
              "pinned": []
            }
          ]
        }"#;
        let profiles = parse_live_profiles(input).unwrap();
        assert_eq!(profiles.len(), 3);
        assert_eq!(profiles[0].profile, ArcProfile::Main);
        assert_eq!(profiles[0].name.as_deref(), Some("Personal"));
        assert_eq!(profiles[0].report.spaces.len(), 1);
        assert_eq!(profiles[0].report.spaces[0].label, "Personal");
        assert_eq!(profiles[0].report.spaces[0].pins.len(), 2);
        assert_eq!(profiles[0].report.spaces[0].pins[0].title, "One");
        assert_eq!(
            profiles[0].report.spaces[0].pins[1].scheme,
            Scheme::Other(String::from("javascript"))
        );
        assert_eq!(profiles[1].profile, ArcProfile::Custom("Profile 2".into()));
        assert_eq!(profiles[1].name.as_deref(), Some("Work"));
        assert_eq!(profiles[1].report.spaces[0].label, "Work");
        assert!(profiles[2].report.spaces.is_empty());
        assert_eq!(profiles[2].name.as_deref(), Some("Empty"));
    }

    #[test]
    fn re_importing_the_same_file_adds_nothing() {
        let report = parse_bookmarks(BOOKMARKS.as_bytes(), None).unwrap();
        let canonical = arc_workspace::as_written(&report);
        let mut workspace = myarc_workspace::Workspace::default();
        let first = arc_workspace::apply(&report, &canonical, &mut workspace).unwrap();
        assert_eq!(first.new_pin_count(), 5);
        assert_eq!(first.new_folder_count(), 2);

        let retry = arc_workspace::apply(&report, &canonical, &mut workspace).unwrap();
        assert!(retry.is_noop());
        assert_eq!(retry.kept_pin_count(), 5);
        assert_eq!(retry.kept_folder_count(), 2);
        assert_eq!(
            arc_workspace::preview(&report, &canonical, &workspace)
                .unwrap()
                .new_pin_count(),
            0
        );
    }
}
