//! Firefox and Zen bookmarks backups: plain JSON or `mozLz40\0` compressed
//! JSON (`.jsonlz4`).
//!
//! Firefox keeps the toolbar, menu and unfiled roots apart. Direct links in
//! `toolbarFolder` (or the modern `bookmarks-toolbar-root`) become Profile
//! Favorites; `menuFolder` and `unfiledFolder` links become Pins in one Space.
//! Every bookmark folder becomes a nested folder in that Space up to
//! [`myarc_workspace::MAX_FOLDER_DEPTH`]. The `mozLz40` container is
//! decompressed in Rust with a strict output bound and no new dependency.
//! Nothing is fetched and no other file is read.

use std::collections::BTreeMap;
use std::fmt;

use myarc_workspace::{
    MAX_FOLDER_DEPTH, MAX_FOLDER_NAME_BYTES, MAX_FOLDERS, MAX_ITEMS, MAX_SPACE_NAME_BYTES,
    MAX_TITLE_BYTES,
};
use serde_json::Value;

use crate::arc_markdown::{Entry, Group, GroupKind, Omission, Report, Space, Unrecognized, scheme};

/// Largest compressed or plain JSON backup accepted, in bytes.
pub const MAX_INPUT_BYTES: usize = 32 * 1024 * 1024;
/// Deepest bookmark folder nesting followed.
pub const MAX_DEPTH: usize = MAX_FOLDER_DEPTH;
/// Largest decompressed `mozLz40` payload accepted, in bytes.
pub const MAX_DECOMPRESSED_BYTES: usize = MAX_INPUT_BYTES;
/// Name used when the caller names no Space.
pub const DEFAULT_SPACE_NAME: &str = "Bookmarks";
const MAGIC: &[u8; 8] = b"mozLz40\0";
const UNNAMED_FOLDER: &str = "Untitled folder";

#[derive(Clone, Debug, PartialEq, Eq)]
pub enum FirefoxError {
    /// Input exceeds [`MAX_INPUT_BYTES`], or `mozLz40` declares more than
    /// [`MAX_DECOMPRESSED_BYTES`].
    TooLarge { len: usize, max: usize },
    /// Input is not JSON, or nests deeper than the JSON reader accepts.
    NotJson(String),
    /// A `mozLz40` payload is truncated or has an invalid LZ4 block.
    MalformedCompressed(String),
    /// JSON without a Firefox backup's root children list.
    NoBookmarks,
}

impl fmt::Display for FirefoxError {
    fn fmt(&self, formatter: &mut fmt::Formatter<'_>) -> fmt::Result {
        match self {
            Self::TooLarge { len, max } => {
                write!(
                    formatter,
                    "Firefox bookmarks backup is {len} bytes; the limit is {max} bytes"
                )
            }
            Self::NotJson(error) => {
                write!(formatter, "Firefox bookmarks backup is not JSON: {error}")
            }
            Self::MalformedCompressed(error) => {
                write!(formatter, "Firefox mozLz40 backup is malformed: {error}")
            }
            Self::NoBookmarks => write!(formatter, "file has no Firefox bookmarks backup"),
        }
    }
}

impl std::error::Error for FirefoxError {}

/// Parses a Firefox/Zen backup, plain JSON or `.jsonlz4`, into one Space named
/// `space_name` when given and otherwise [`DEFAULT_SPACE_NAME`].
pub fn parse_bookmarks(input: &[u8], space_name: Option<&str>) -> Result<Report, FirefoxError> {
    if input.len() > MAX_INPUT_BYTES {
        return Err(FirefoxError::TooLarge {
            len: input.len(),
            max: MAX_INPUT_BYTES,
        });
    }
    let json = if input.starts_with(MAGIC) {
        decompress_mozlz40(input)?
    } else {
        input.to_vec()
    };
    let root: Value =
        serde_json::from_slice(&json).map_err(|error| FirefoxError::NotJson(error.to_string()))?;
    let children = root
        .get("children")
        .and_then(Value::as_array)
        .ok_or(FirefoxError::NoBookmarks)?;
    let mut reader = Reader::default();
    let mut pins = Vec::new();
    let mut groups = Vec::new();
    for child in children {
        if let Some(folder_children) = container_children(child) {
            let kind = root_kind(child);
            let group_kind = if kind == Some(RootKind::Toolbar) {
                GroupKind::Favorites
            } else {
                GroupKind::Pinned
            };
            match group_kind {
                GroupKind::Favorites => {
                    reader.read_favorites(folder_children, &mut pins, &mut groups);
                }
                GroupKind::Pinned => match kind {
                    Some(RootKind::Menu) | Some(RootKind::Unfiled) => {
                        reader.read_children(folder_children, 0, &mut pins, &mut groups);
                    }
                    Some(RootKind::Tags) => {
                        *reader
                            .omitted
                            .entry(Omission::UnknownContainer)
                            .or_default() += 1;
                    }
                    None => {
                        let label = clean_title(child, MAX_FOLDER_NAME_BYTES)
                            .unwrap_or_else(|| UNNAMED_FOLDER.to_owned());
                        reader.open_group(&label, folder_children, 0, &mut pins, &mut groups);
                    }
                    Some(RootKind::Toolbar) => {
                        unreachable!("classified as Favorites above")
                    }
                },
            }
        } else {
            reader.read_leaf(child, &mut pins);
        }
    }
    let label =
        clean(space_name, MAX_SPACE_NAME_BYTES).unwrap_or_else(|| DEFAULT_SPACE_NAME.to_owned());
    let spaces = if pins.is_empty() && groups.is_empty() {
        Vec::new()
    } else {
        vec![Space {
            label,
            line: 0,
            pins,
            groups,
        }]
    };
    Ok(Report {
        spaces,
        favorites: reader.favorites,
        unrecognized: reader.unrecognized,
        omitted: reader.omitted,
    })
}

/// Decompresses a complete `mozLz40\0` file. The declared output size is
/// checked against [`MAX_DECOMPRESSED_BYTES`] before allocating.
pub fn decompress_mozlz40(input: &[u8]) -> Result<Vec<u8>, FirefoxError> {
    if input.len() > MAX_INPUT_BYTES {
        return Err(FirefoxError::TooLarge {
            len: input.len(),
            max: MAX_INPUT_BYTES,
        });
    }
    if input.len() < MAGIC.len() + 4 || !input.starts_with(MAGIC) {
        return Err(FirefoxError::MalformedCompressed(String::from(
            "missing mozLz40 header",
        )));
    }
    let expected = u32::from_le_bytes([input[8], input[9], input[10], input[11]]) as usize;
    if expected > MAX_DECOMPRESSED_BYTES {
        return Err(FirefoxError::TooLarge {
            len: expected,
            max: MAX_DECOMPRESSED_BYTES,
        });
    }
    let block = &input[12..];
    let mut out = Vec::with_capacity(expected);
    let mut pos = 0;
    while pos < block.len() {
        let token = block[pos];
        pos += 1;
        let mut literal_len = (token >> 4) as usize;
        if literal_len == 15 {
            loop {
                let Some(&byte) = block.get(pos) else {
                    return Err(FirefoxError::MalformedCompressed(String::from(
                        "truncated literal length",
                    )));
                };
                pos += 1;
                literal_len = literal_len.checked_add(byte as usize).ok_or_else(|| {
                    FirefoxError::MalformedCompressed(String::from("literal length overflows"))
                })?;
                if byte != 255 {
                    break;
                }
            }
        }
        if out
            .len()
            .checked_add(literal_len)
            .is_none_or(|len| len > expected)
        {
            return Err(FirefoxError::MalformedCompressed(String::from(
                "literal exceeds declared output size",
            )));
        }
        let literal_end = pos.checked_add(literal_len).ok_or_else(|| {
            FirefoxError::MalformedCompressed(String::from("literal offset overflows"))
        })?;
        let Some(literals) = block.get(pos..literal_end) else {
            return Err(FirefoxError::MalformedCompressed(String::from(
                "truncated literal bytes",
            )));
        };
        out.extend_from_slice(literals);
        pos = literal_end;
        if pos == block.len() {
            break;
        }
        let Some(offset_bytes) = block.get(pos..pos + 2) else {
            return Err(FirefoxError::MalformedCompressed(String::from(
                "truncated match offset",
            )));
        };
        pos += 2;
        let offset = u16::from_le_bytes([offset_bytes[0], offset_bytes[1]]) as usize;
        if offset == 0 || offset > out.len() {
            return Err(FirefoxError::MalformedCompressed(String::from(
                "match offset is outside the output",
            )));
        }
        let mut match_len = (token & 0x0f) as usize + 4;
        if token & 0x0f == 15 {
            loop {
                let Some(&byte) = block.get(pos) else {
                    return Err(FirefoxError::MalformedCompressed(String::from(
                        "truncated match length",
                    )));
                };
                pos += 1;
                match_len = match_len.checked_add(byte as usize).ok_or_else(|| {
                    FirefoxError::MalformedCompressed(String::from("match length overflows"))
                })?;
                if byte != 255 {
                    break;
                }
            }
        }
        if out
            .len()
            .checked_add(match_len)
            .is_none_or(|len| len > expected)
        {
            return Err(FirefoxError::MalformedCompressed(String::from(
                "match exceeds declared output size",
            )));
        }
        for _ in 0..match_len {
            let byte = out[out.len() - offset];
            out.push(byte);
        }
    }
    if out.len() != expected {
        return Err(FirefoxError::MalformedCompressed(format!(
            "decompressed {} bytes; header declared {expected}",
            out.len()
        )));
    }
    Ok(out)
}

#[derive(Default)]
struct Reader {
    favorites: Vec<Entry>,
    unrecognized: Vec<Unrecognized>,
    omitted: BTreeMap<Omission, usize>,
    folders: usize,
    entries: usize,
}

impl Reader {
    fn read_favorites(
        &mut self,
        children: &[Value],
        pins: &mut Vec<Entry>,
        groups: &mut Vec<Group>,
    ) {
        for child in children {
            if let Some(folder_children) = container_children(child) {
                self.open_folder(child, folder_children, 0, pins, groups);
            } else {
                let mut favorites = std::mem::take(&mut self.favorites);
                self.read_leaf(child, &mut favorites);
                self.favorites = favorites;
            }
        }
    }

    fn read_children(
        &mut self,
        children: &[Value],
        depth: usize,
        entries: &mut Vec<Entry>,
        groups: &mut Vec<Group>,
    ) {
        for child in children {
            if let Some(folder_children) = container_children(child) {
                self.open_folder(child, folder_children, depth, entries, groups);
            } else {
                self.read_leaf(child, entries);
            }
        }
    }

    fn open_folder(
        &mut self,
        item: &Value,
        children: &[Value],
        depth: usize,
        entries: &mut Vec<Entry>,
        groups: &mut Vec<Group>,
    ) {
        let label =
            clean_title(item, MAX_FOLDER_NAME_BYTES).unwrap_or_else(|| UNNAMED_FOLDER.to_owned());
        self.open_group(&label, children, depth, entries, groups);
    }

    fn open_group(
        &mut self,
        label: &str,
        children: &[Value],
        depth: usize,
        entries: &mut Vec<Entry>,
        groups: &mut Vec<Group>,
    ) {
        if depth >= MAX_DEPTH || self.folders >= MAX_FOLDERS {
            *self.omitted.entry(Omission::NestedFolder).or_default() += 1;
            self.read_children(children, depth, entries, groups);
            return;
        }
        self.folders += 1;
        let mut group = Group {
            label: clean(Some(label), MAX_SPACE_NAME_BYTES)
                .unwrap_or_else(|| UNNAMED_FOLDER.to_owned()),
            line: 0,
            favorites: false,
            entries: Vec::new(),
            children: Vec::new(),
        };
        self.read_children(children, depth + 1, &mut group.entries, &mut group.children);
        groups.push(group);
    }

    fn read_leaf(&mut self, item: &Value, entries: &mut Vec<Entry>) {
        let Some(url) = item
            .get("uri")
            .or_else(|| item.get("url"))
            .and_then(Value::as_str)
        else {
            *self.omitted.entry(Omission::UnknownContainer).or_default() += 1;
            return;
        };
        let entry_scheme = match scheme(url) {
            Ok(scheme) => scheme,
            Err(reason) => {
                self.unrecognized.push(Unrecognized {
                    line: 0,
                    reason,
                    excerpt: keep(url, crate::arc_markdown::MAX_EXCERPT_BYTES).to_owned(),
                });
                return;
            }
        };
        if self.entries >= MAX_ITEMS {
            *self.omitted.entry(Omission::UnknownContainer).or_default() += 1;
            return;
        }
        self.entries += 1;
        entries.push(Entry {
            url: url.to_owned(),
            scheme: entry_scheme,
            line: 0,
            name: String::new(),
            title: item
                .get("title")
                .and_then(Value::as_str)
                .and_then(|title| clean(Some(title), MAX_TITLE_BYTES))
                .unwrap_or_default(),
        });
    }
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
enum RootKind {
    Toolbar,
    Menu,
    Unfiled,
    Tags,
}

fn root_kind(item: &Value) -> Option<RootKind> {
    let markers = ["root", "guid", "title"]
        .into_iter()
        .filter_map(|key| item.get(key).and_then(Value::as_str));
    for marker in markers {
        let marker = marker.trim().to_ascii_lowercase().replace([' ', '_'], "-");
        match marker.as_str() {
            "toolbarfolder"
            | "bookmarkstoolbarroot"
            | "bookmarkstoolbarfolder"
            | "bookmarks-toolbar-root"
            | "toolbar"
            | "toolbar-----"
            | "bookmarks-toolbar"
            | "bookmarks-toolbar-folder" => return Some(RootKind::Toolbar),
            "menufolder"
            | "bookmarksmenufolder"
            | "bookmarksmenuroot"
            | "bookmarks-menu-root"
            | "menu"
            | "menu--------"
            | "bookmarks-menu"
            | "bookmarks-menu-folder" => return Some(RootKind::Menu),
            "unfiledfolder"
            | "unfiledbookmarksfolder"
            | "bookmarksunfiledroot"
            | "bookmarks-unfiled-root"
            | "unfiled"
            | "unfiled-----"
            | "other-bookmarks" => return Some(RootKind::Unfiled),
            "tagsfolder"
            | "bookmarkstagsroot"
            | "bookmarks-tags-root"
            | "tags"
            | "tags--------" => return Some(RootKind::Tags),
            _ => {}
        }
    }
    None
}

fn container_children(item: &Value) -> Option<&[Value]> {
    item.get("children")
        .and_then(Value::as_array)
        .map(Vec::as_slice)
}

fn clean_title(item: &Value, max: usize) -> Option<String> {
    item.get("title")
        .and_then(Value::as_str)
        .and_then(|title| clean(Some(title), max))
}

fn clean(text: Option<&str>, max: usize) -> Option<String> {
    let text = text?.trim();
    let mut cleaned = String::new();
    for character in text.chars() {
        let character = if character.is_control() {
            ' '
        } else {
            character
        };
        if cleaned.len() + character.len_utf8() > max {
            break;
        }
        cleaned.push(character);
    }
    let cleaned = cleaned.trim();
    (!cleaned.is_empty()).then(|| cleaned.to_owned())
}

fn keep(text: &str, max: usize) -> &str {
    let mut end = text.len().min(max);
    while !text.is_char_boundary(end) {
        end -= 1;
    }
    &text[..end]
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::arc_markdown::Reason;

    const JSON: &[u8] = include_bytes!(concat!(
        env!("CARGO_MANIFEST_DIR"),
        "/../../tests/fixtures/firefox/bookmarks.json"
    ));
    const JSONLZ4: &[u8] = include_bytes!(concat!(
        env!("CARGO_MANIFEST_DIR"),
        "/../../tests/fixtures/firefox/bookmarks.jsonlz4"
    ));

    fn urls(report: &Report) -> Vec<&str> {
        report.entries().map(|entry| entry.url.as_str()).collect()
    }

    #[test]
    fn reads_plain_and_mozlz40_backups_the_same() {
        let plain = parse_bookmarks(JSON, None).unwrap();
        let compressed = parse_bookmarks(JSONLZ4, None).unwrap();
        assert_eq!(plain, compressed);
        assert_eq!(
            urls(&plain),
            [
                "https://example.test/toolbar",
                "https://example.test/menu",
                "https://example.test/unfiled",
                "https://example.test/nested"
            ]
        );
        assert_eq!(plain.favorites.len(), 1);
        assert_eq!(plain.favorites[0].url, "https://example.test/toolbar");
        assert_eq!(plain.favorites[0].title, "Toolbar One");
        assert_eq!(plain.spaces.len(), 1);
        let space = &plain.spaces[0];
        assert_eq!(space.label, DEFAULT_SPACE_NAME);
        let pins: Vec<&str> = space.pins.iter().map(|entry| entry.url.as_str()).collect();
        assert_eq!(
            pins,
            ["https://example.test/menu", "https://example.test/unfiled"]
        );
        assert_eq!(space.groups.len(), 1);
        assert_eq!(space.groups[0].label, "Toolbar Folder");
        assert_eq!(
            space.groups[0].entries[0].url,
            "https://example.test/nested"
        );
        assert_eq!(plain.unrecognized.len(), 1);
        assert_eq!(plain.unrecognized[0].reason, Reason::NotUrl);
        assert_eq!(
            plain.omitted.get(&Omission::UnknownContainer).copied(),
            Some(2)
        );
    }

    #[test]
    fn lz4_matches_copy_overlapping_history() {
        // Literal "abc", then a match of length 6 at offset 3 -> "abcabcabc".
        let mut input = Vec::from(*b"mozLz40\0");
        input.extend_from_slice(&9u32.to_le_bytes());
        input.extend_from_slice(&[0x32, b'a', b'b', b'c', 3, 0]);
        assert_eq!(decompress_mozlz40(&input).unwrap(), b"abcabcabc");
    }

    #[test]
    fn caller_names_space() {
        let report = parse_bookmarks(JSON, Some("Zen Work")).unwrap();
        assert_eq!(report.spaces[0].label, "Zen Work");
    }

    #[test]
    fn malformed_and_oversized_compressed_inputs_are_refused() {
        assert!(matches!(
            parse_bookmarks(&vec![b'a'; MAX_INPUT_BYTES + 1], None),
            Err(FirefoxError::TooLarge { .. })
        ));
        assert!(matches!(
            parse_bookmarks(b"mozLz40\0", None),
            Err(FirefoxError::MalformedCompressed(_))
        ));
        let mut too_large = Vec::from(*b"mozLz40\0");
        too_large.extend_from_slice(&(MAX_DECOMPRESSED_BYTES as u32 + 1).to_le_bytes());
        assert!(matches!(
            decompress_mozlz40(&too_large),
            Err(FirefoxError::TooLarge { .. })
        ));
        let mut bad_offset = Vec::from(*b"mozLz40\0");
        bad_offset.extend_from_slice(&8u32.to_le_bytes());
        bad_offset.extend_from_slice(&[0x10, b'a', 0x00, 0, 0]);
        assert!(matches!(
            decompress_mozlz40(&bad_offset),
            Err(FirefoxError::MalformedCompressed(_))
        ));
        assert!(matches!(
            parse_bookmarks(b"{not json", None),
            Err(FirefoxError::NotJson(_))
        ));
        assert!(matches!(
            parse_bookmarks(b"{}", None),
            Err(FirefoxError::NoBookmarks)
        ));
    }

    #[test]
    fn deeply_nested_json_is_refused_without_overflow() {
        let mut deep = String::new();
        for _ in 0..300 {
            deep.push('[');
        }
        for _ in 0..300 {
            deep.push(']');
        }
        assert!(matches!(
            parse_bookmarks(deep.as_bytes(), None),
            Err(FirefoxError::NotJson(_))
        ));
    }

    #[test]
    fn bookmark_folders_stop_at_the_workspace_depth_limit() {
        let mut item = String::from(r#"{"title":"Leaf","uri":"https://example.test/leaf"}"#);
        for depth in (0..MAX_DEPTH + 3).rev() {
            item = format!(r#"{{"title":"F{depth}","children":[{item}]}}"#);
        }
        let json = format!(
            r#"{{"root":"placesRoot","children":[{{"root":"menuFolder","children":[{item}]}}]}}"#
        );
        let report = parse_bookmarks(json.as_bytes(), None).unwrap();
        fn depth(group: &Group) -> usize {
            1 + group.children.first().map_or(0, depth)
        }
        assert_eq!(depth(&report.spaces[0].groups[0]), MAX_DEPTH);
        assert!(report.omitted.contains_key(&Omission::NestedFolder));
        assert_eq!(urls(&report), ["https://example.test/leaf"]);
    }

    #[test]
    fn item_count_is_bounded() {
        let mut leaves = Vec::new();
        for index in 0..MAX_ITEMS + 3 {
            leaves.push(format!(
                r#"{{"title":"L{index}","uri":"https://example.test/{index}"}}"#
            ));
        }
        let json = format!(
            r#"{{"root":"placesRoot","children":[{{"root":"menuFolder","children":[{}]}}]}}"#,
            leaves.join(",")
        );
        let report = parse_bookmarks(json.as_bytes(), None).unwrap();
        assert_eq!(report.entries().count(), MAX_ITEMS);
        assert_eq!(
            report.omitted.get(&Omission::UnknownContainer).copied(),
            Some(3)
        );
    }
}
