//! Safari's `Bookmarks.plist`, both XML plist and binary `bplist00`.
//!
//! Safari keeps BookmarksBar / Favorites apart from ordinary folders, and
//! keeps Reading List under `com.apple.ReadingList`. Direct links in the
//! Favorites bar become Profile Favorites; folders there and ordinary
//! bookmark folders become nested Pins folders in the Space, up to
//! [`myarc_workspace::MAX_FOLDER_DEPTH`]. Reading List becomes a pinned folder
//! named `Reading List`. Nothing is fetched and no other file is read.

use std::collections::BTreeMap;
use std::fmt;

use myarc_workspace::{
    MAX_FOLDER_DEPTH, MAX_FOLDER_NAME_BYTES, MAX_FOLDERS, MAX_ITEMS, MAX_SPACE_NAME_BYTES,
    MAX_TITLE_BYTES,
};

use crate::arc_markdown::{Entry, Group, GroupKind, Omission, Report, Space, Unrecognized, scheme};

/// Largest bookmarks plist accepted, in bytes.
pub const MAX_INPUT_BYTES: usize = 16 * 1024 * 1024;
/// Deepest plist container nesting followed.
pub const MAX_PLIST_DEPTH: usize = 64;
/// Most plist values read from one file.
pub const MAX_PLIST_VALUES: usize = 200_000;
/// Most string bytes retained from one plist.
pub const MAX_PLIST_TEXT_BYTES: usize = 8 * 1024 * 1024;
/// Deepest bookmark folder nesting followed. Deeper folders join their
/// deepest kept parent folder.
pub const MAX_DEPTH: usize = MAX_FOLDER_DEPTH;
/// Name used when the caller names no Space.
pub const DEFAULT_SPACE_NAME: &str = "Bookmarks";
/// Folder name Safari's Reading List maps to.
pub const READING_LIST_LABEL: &str = "Reading List";
/// Folder name for a folder with no usable title.
const UNNAMED_FOLDER: &str = "Untitled folder";

#[derive(Clone, Debug, PartialEq, Eq)]
pub enum SafariError {
    /// Input exceeds [`MAX_INPUT_BYTES`]. Nothing was parsed.
    TooLarge { len: usize, max: usize },
    /// Input is not one of Safari's plist formats or is damaged.
    Malformed(String),
    /// Plist nesting exceeds [`MAX_PLIST_DEPTH`].
    TooDeep { max: usize },
    /// Plist values exceed [`MAX_PLIST_VALUES`].
    TooManyValues { max: usize },
    /// Retained plist text exceeds [`MAX_PLIST_TEXT_BYTES`].
    TooMuchText { max: usize },
    /// A plist with no bookmark list.
    NoBookmarks,
}

impl fmt::Display for SafariError {
    fn fmt(&self, formatter: &mut fmt::Formatter<'_>) -> fmt::Result {
        match self {
            Self::TooLarge { len, max } => {
                write!(
                    formatter,
                    "Safari bookmarks file is {len} bytes; the limit is {max} bytes"
                )
            }
            Self::Malformed(error) => {
                write!(formatter, "Safari bookmarks plist is malformed: {error}")
            }
            Self::TooDeep { max } => write!(
                formatter,
                "Safari bookmarks plist nests deeper than {max} levels"
            ),
            Self::TooManyValues { max } => write!(
                formatter,
                "Safari bookmarks plist holds more than {max} values"
            ),
            Self::TooMuchText { max } => write!(
                formatter,
                "Safari bookmarks plist holds more than {max} bytes of text"
            ),
            Self::NoBookmarks => write!(formatter, "file has no Safari bookmark list"),
        }
    }
}

impl std::error::Error for SafariError {}

/// Parses one Safari profile's `Bookmarks.plist` into a report with one Space,
/// named `space_name` when given and otherwise [`DEFAULT_SPACE_NAME`].
pub fn parse_bookmarks(input: &[u8], space_name: Option<&str>) -> Result<Report, SafariError> {
    if input.len() > MAX_INPUT_BYTES {
        return Err(SafariError::TooLarge {
            len: input.len(),
            max: MAX_INPUT_BYTES,
        });
    }
    let root = if input.starts_with(b"bplist00") {
        BinaryReader::new(input)?.parse()?
    } else {
        let text = std::str::from_utf8(input)
            .map_err(|_| SafariError::Malformed(String::from("XML plist is not UTF-8")))?;
        XmlReader::new(text).parse()?
    };
    let children = dict_get(&root, "Children")
        .and_then(as_array)
        .ok_or(SafariError::NoBookmarks)?;
    let mut reader = Reader::default();
    let mut pins = Vec::new();
    let mut groups = Vec::new();
    for item in children {
        if let Some(folder_children) = bookmark_children(item) {
            let kind = root_kind(item);
            let group_kind = if kind == RootKind::Favorites {
                GroupKind::Favorites
            } else {
                GroupKind::Pinned
            };
            match group_kind {
                GroupKind::Favorites => {
                    reader.read_favorites(folder_children, &mut pins, &mut groups);
                }
                GroupKind::Pinned => match kind {
                    RootKind::ReadingList => reader.open_group(
                        READING_LIST_LABEL,
                        folder_children,
                        0,
                        &mut pins,
                        &mut groups,
                    ),
                    RootKind::Other => {
                        reader.open_folder(item, folder_children, 0, &mut pins, &mut groups);
                    }
                    RootKind::Menu => {
                        reader.read_children(folder_children, 0, &mut pins, &mut groups);
                    }
                    RootKind::Favorites => unreachable!("classified as Favorites above"),
                },
            }
        } else {
            reader.read_leaf(item, &mut pins);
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
            if let Some(folder_children) = bookmark_children(child) {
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
            if let Some(folder_children) = bookmark_children(child) {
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
            item_title(item, MAX_FOLDER_NAME_BYTES).unwrap_or_else(|| UNNAMED_FOLDER.to_owned());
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
        let Some(url) = dict_get(item, "URLString")
            .or_else(|| dict_get(item, "URL"))
            .and_then(as_str)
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
            title: item_title(item, MAX_TITLE_BYTES).unwrap_or_default(),
        });
    }
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
enum RootKind {
    Favorites,
    ReadingList,
    Menu,
    Other,
}

fn root_kind(item: &Value) -> RootKind {
    let identifiers = ["WebBookmarkIdentifier", "Title"]
        .into_iter()
        .filter_map(|key| dict_get(item, key).and_then(as_str));
    for identifier in identifiers {
        if identifier.eq_ignore_ascii_case("BookmarksBar")
            || identifier.eq_ignore_ascii_case("Favorites")
            || identifier.eq_ignore_ascii_case("Bookmarks Bar")
        {
            return RootKind::Favorites;
        }
        if identifier.eq_ignore_ascii_case("com.apple.ReadingList") {
            return RootKind::ReadingList;
        }
        if identifier.eq_ignore_ascii_case("BookmarksMenu")
            || identifier.eq_ignore_ascii_case("Bookmarks Menu")
        {
            return RootKind::Menu;
        }
    }
    RootKind::Other
}

fn bookmark_children(item: &Value) -> Option<&[Value]> {
    let kind = dict_get(item, "WebBookmarkType").and_then(as_str);
    let children = dict_get(item, "Children").and_then(as_array);
    match (kind, children) {
        (Some("WebBookmarkTypeList"), Some(children)) => Some(children),
        (Some("WebBookmarkTypeList"), None) => Some(&[]),
        (None, Some(children)) => Some(children),
        _ => None,
    }
}

fn item_title(item: &Value, max: usize) -> Option<String> {
    let uri_title = dict_get(item, "URIDictionary")
        .and_then(|dictionary| dict_get(dictionary, "title"))
        .and_then(as_str);
    let title = uri_title.or_else(|| dict_get(item, "Title").and_then(as_str))?;
    clean(Some(title), max)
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

#[derive(Clone, Debug, PartialEq)]
enum Value {
    Null,
    Bool(bool),
    Integer(i64),
    Other,
    String(String),
    Array(Vec<Value>),
    Dict(Vec<(String, Value)>),
}

fn dict_get<'a>(value: &'a Value, key: &str) -> Option<&'a Value> {
    let Value::Dict(entries) = value else {
        return None;
    };
    entries
        .iter()
        .find(|(name, _)| name == key)
        .map(|(_, value)| value)
}

fn as_str(value: &Value) -> Option<&str> {
    match value {
        Value::String(text) => Some(text),
        _ => None,
    }
}

fn as_array(value: &Value) -> Option<&[Value]> {
    match value {
        Value::Array(values) => Some(values),
        _ => None,
    }
}

#[derive(Default)]
struct Budget {
    values: usize,
    text: usize,
}

impl Budget {
    fn value(&mut self) -> Result<(), SafariError> {
        if self.values >= MAX_PLIST_VALUES {
            return Err(SafariError::TooManyValues {
                max: MAX_PLIST_VALUES,
            });
        }
        self.values += 1;
        Ok(())
    }

    fn text(&mut self, len: usize) -> Result<(), SafariError> {
        self.text = self.text.saturating_add(len);
        if self.text > MAX_PLIST_TEXT_BYTES {
            return Err(SafariError::TooMuchText {
                max: MAX_PLIST_TEXT_BYTES,
            });
        }
        Ok(())
    }
}

// ---- XML plist reader ----------------------------------------------------

struct XmlReader<'a> {
    input: &'a str,
    pos: usize,
    budget: Budget,
}

impl<'a> XmlReader<'a> {
    fn new(input: &'a str) -> Self {
        let input = input.strip_prefix('\u{feff}').unwrap_or(input);
        Self {
            input,
            pos: 0,
            budget: Budget::default(),
        }
    }

    fn parse(mut self) -> Result<Value, SafariError> {
        self.skip_misc()?;
        let (name, self_closing) = self.open_tag()?;
        if name != "plist" || self_closing {
            return Err(SafariError::Malformed(String::from(
                "XML does not start with an open <plist>",
            )));
        }
        let value = self.parse_value(0)?;
        self.skip_misc()?;
        self.close_tag("plist")?;
        self.skip_misc()?;
        if self.pos != self.input.len() {
            return Err(SafariError::Malformed(String::from("text after </plist>")));
        }
        Ok(value)
    }

    fn rest(&self) -> &'a str {
        &self.input[self.pos..]
    }

    fn skip_ws(&mut self) {
        let trimmed = self.rest().trim_start_matches([' ', '\t', '\r', '\n']);
        self.pos = self.input.len() - trimmed.len();
    }

    fn skip_misc(&mut self) -> Result<(), SafariError> {
        loop {
            self.skip_ws();
            if self.rest().starts_with("<!--") {
                let Some(end) = self.rest().find("-->") else {
                    return Err(SafariError::Malformed(String::from(
                        "unterminated XML comment",
                    )));
                };
                self.pos += end + 3;
            } else if self.rest().starts_with("<?") {
                let Some(end) = self.rest().find("?>") else {
                    return Err(SafariError::Malformed(String::from(
                        "unterminated XML processing instruction",
                    )));
                };
                self.pos += end + 2;
            } else if self.rest().starts_with("<!") {
                let mut quote = None;
                let mut end = None;
                for (offset, byte) in self.rest().as_bytes().iter().enumerate() {
                    match (quote, *byte) {
                        (Some(q), b) if b == q => quote = None,
                        (None, b'"' | b'\'') => quote = Some(*byte),
                        (None, b'>') => {
                            end = Some(offset);
                            break;
                        }
                        _ => {}
                    }
                }
                let Some(end) = end else {
                    return Err(SafariError::Malformed(String::from(
                        "unterminated XML declaration",
                    )));
                };
                self.pos += end + 1;
            } else {
                return Ok(());
            }
        }
    }

    fn open_tag(&mut self) -> Result<(String, bool), SafariError> {
        let rest = self.rest();
        if !rest.starts_with('<') || rest.starts_with("</") {
            return Err(SafariError::Malformed(String::from(
                "expected an opening XML tag",
            )));
        }
        let mut quote = None;
        let mut end = None;
        for (offset, byte) in rest.as_bytes().iter().enumerate().skip(1) {
            match (quote, *byte) {
                (Some(q), b) if b == q => quote = None,
                (None, b'"' | b'\'') => quote = Some(*byte),
                (None, b'>') => {
                    end = Some(offset);
                    break;
                }
                _ => {}
            }
        }
        let Some(end) = end else {
            return Err(SafariError::Malformed(String::from(
                "unterminated XML opening tag",
            )));
        };
        let raw = rest[1..end].trim();
        self.pos += end + 1;
        let self_closing = raw.ends_with('/');
        let raw = raw.strip_suffix('/').unwrap_or(raw).trim_end();
        let name_end = raw
            .find(|character: char| character.is_whitespace())
            .unwrap_or(raw.len());
        let name = &raw[..name_end];
        if name.is_empty() || !valid_tag_name(name) {
            return Err(SafariError::Malformed(String::from("invalid XML tag name")));
        }
        Ok((name.to_owned(), self_closing))
    }

    fn close_tag(&mut self, expected: &str) -> Result<(), SafariError> {
        self.skip_ws();
        let rest = self.rest();
        let Some(after) = rest.strip_prefix("</") else {
            return Err(SafariError::Malformed(format!("expected </{expected}>")));
        };
        let Some(end) = after.find('>') else {
            return Err(SafariError::Malformed(format!(
                "unterminated </{expected}>"
            )));
        };
        let name = after[..end].trim();
        if name != expected {
            return Err(SafariError::Malformed(format!(
                "closing tag </{name}> does not match <{expected}>"
            )));
        }
        self.pos += 2 + end + 1;
        Ok(())
    }

    fn parse_value(&mut self, depth: usize) -> Result<Value, SafariError> {
        if depth >= MAX_PLIST_DEPTH {
            return Err(SafariError::TooDeep {
                max: MAX_PLIST_DEPTH,
            });
        }
        self.skip_misc()?;
        self.budget.value()?;
        let (name, self_closing) = self.open_tag()?;
        match name.as_str() {
            "dict" => {
                if self_closing {
                    return Ok(Value::Dict(Vec::new()));
                }
                let mut entries = Vec::new();
                loop {
                    self.skip_misc()?;
                    if self.rest().starts_with("</") {
                        self.close_tag("dict")?;
                        break;
                    }
                    let (key_tag, key_self_closing) = self.open_tag()?;
                    if key_tag != "key" {
                        return Err(SafariError::Malformed(format!(
                            "expected <key> in <dict>, got <{key_tag}>"
                        )));
                    }
                    let key = if key_self_closing {
                        String::new()
                    } else {
                        self.text_until("key")?
                    };
                    if key_self_closing && key.is_empty() {
                        // An empty self-closing key has no value after it only
                        // if malformed; continue to parse a value to fail cleanly.
                    }
                    let value = self.parse_value(depth + 1)?;
                    entries.push((key, value));
                }
                Ok(Value::Dict(entries))
            }
            "array" => {
                if self_closing {
                    return Ok(Value::Array(Vec::new()));
                }
                let mut values = Vec::new();
                loop {
                    self.skip_misc()?;
                    if self.rest().starts_with("</") {
                        self.close_tag("array")?;
                        break;
                    }
                    values.push(self.parse_value(depth + 1)?);
                }
                Ok(Value::Array(values))
            }
            "string" => {
                if self_closing {
                    return Ok(Value::String(String::new()));
                }
                Ok(Value::String(self.text_until("string")?))
            }
            "integer" => {
                if self_closing {
                    return Ok(Value::Integer(0));
                }
                let text = self.text_until("integer")?;
                let value = text
                    .trim()
                    .parse::<i64>()
                    .map_err(|_| SafariError::Malformed(String::from("invalid <integer>")))?;
                Ok(Value::Integer(value))
            }
            "true" => {
                if !self_closing {
                    self.text_until("true")?;
                }
                Ok(Value::Bool(true))
            }
            "false" => {
                if !self_closing {
                    self.text_until("false")?;
                }
                Ok(Value::Bool(false))
            }
            "real" | "date" | "data" => {
                if !self_closing {
                    self.text_until(&name)?;
                }
                Ok(Value::Other)
            }
            other => Err(SafariError::Malformed(format!(
                "unsupported plist element <{other}>"
            ))),
        }
    }

    fn text_until(&mut self, name: &str) -> Result<String, SafariError> {
        let start = self.pos;
        let closing = format!("</{name}");
        let Some(offset) = self.input[start..].find(&closing) else {
            return Err(SafariError::Malformed(format!(
                "unterminated <{name}> element"
            )));
        };
        let raw = &self.input[start..start + offset];
        let after = start + offset + closing.len();
        let Some(end) = self.input[after..].find('>') else {
            return Err(SafariError::Malformed(format!(
                "unterminated </{name}> element"
            )));
        };
        if !self.input[after..after + end].trim().is_empty() {
            return Err(SafariError::Malformed(format!(
                "attributes in closing </{name}>"
            )));
        }
        self.pos = after + end + 1;
        let decoded = decode_entities(raw)?;
        self.budget.text(decoded.len())?;
        Ok(decoded)
    }
}

fn valid_tag_name(name: &str) -> bool {
    let mut characters = name.chars();
    let Some(first) = characters.next() else {
        return false;
    };
    (first.is_ascii_alphabetic() || first == '_')
        && characters.all(|c| c.is_ascii_alphanumeric() || matches!(c, '_' | '-' | '.' | ':'))
}

fn decode_entities(text: &str) -> Result<String, SafariError> {
    let mut out = String::with_capacity(text.len());
    let mut rest = text;
    while let Some(start) = rest.find('&') {
        out.push_str(&rest[..start]);
        let after = &rest[start + 1..];
        let Some(end) = after.find(';') else {
            return Err(SafariError::Malformed(String::from(
                "unterminated XML entity",
            )));
        };
        let entity = &after[..end];
        let ch = match entity {
            "amp" => '&',
            "lt" => '<',
            "gt" => '>',
            "quot" => '"',
            "apos" => '\'',
            _ if entity.starts_with("#x") || entity.starts_with("#X") => {
                u32::from_str_radix(&entity[2..], 16)
                    .ok()
                    .and_then(char::from_u32)
                    .ok_or_else(|| {
                        SafariError::Malformed(format!("invalid XML entity &{entity};"))
                    })?
            }
            _ if entity.starts_with('#') => entity[1..]
                .parse::<u32>()
                .ok()
                .and_then(char::from_u32)
                .ok_or_else(|| SafariError::Malformed(format!("invalid XML entity &{entity};")))?,
            _ => {
                return Err(SafariError::Malformed(format!(
                    "unknown XML entity &{entity};"
                )));
            }
        };
        out.push(ch);
        rest = &after[end + 1..];
    }
    out.push_str(rest);
    Ok(out)
}

// ---- Binary plist reader -------------------------------------------------

struct BinaryReader<'a> {
    data: &'a [u8],
    offsets: Vec<usize>,
    ref_size: usize,
    object_end: usize,
    budget: Budget,
    stack: Vec<usize>,
}

impl<'a> BinaryReader<'a> {
    fn new(data: &'a [u8]) -> Result<Self, SafariError> {
        if data.len() < 8 + 32 || !data.starts_with(b"bplist00") {
            return Err(SafariError::Malformed(String::from(
                "binary plist header is incomplete",
            )));
        }
        let trailer = &data[data.len() - 32..];
        let offset_int_size = trailer[6] as usize;
        let ref_size = trailer[7] as usize;
        if !(1..=8).contains(&offset_int_size) || !(1..=8).contains(&ref_size) {
            return Err(SafariError::Malformed(String::from(
                "invalid binary plist trailer sizes",
            )));
        }
        let num_objects = be_u64(&trailer[8..16]);
        let top_object = be_u64(&trailer[16..24]);
        let offset_table = be_u64(&trailer[24..32]);
        if num_objects == 0 || num_objects > MAX_PLIST_VALUES as u64 {
            return Err(SafariError::Malformed(String::from(
                "invalid binary plist object count",
            )));
        }
        if top_object >= num_objects {
            return Err(SafariError::Malformed(String::from(
                "binary plist top object is out of range",
            )));
        }
        let num_objects = num_objects as usize;
        let offset_table = usize::try_from(offset_table)
            .map_err(|_| SafariError::Malformed(String::from("invalid offset table")))?;
        let object_end = data.len() - 32;
        if offset_table < 8 || offset_table > object_end {
            return Err(SafariError::Malformed(String::from(
                "binary plist offset table is out of range",
            )));
        }
        let table_len = num_objects
            .checked_mul(offset_int_size)
            .ok_or_else(|| SafariError::Malformed(String::from("offset table overflows")))?;
        if offset_table
            .checked_add(table_len)
            .is_none_or(|end| end > object_end)
        {
            return Err(SafariError::Malformed(String::from(
                "binary plist offset table extends past input",
            )));
        }
        let mut offsets = Vec::with_capacity(num_objects);
        for index in 0..num_objects {
            let start = offset_table + index * offset_int_size;
            let value = be_uint(&data[start..start + offset_int_size]) as usize;
            if value < 8 || value >= offset_table {
                return Err(SafariError::Malformed(String::from(
                    "binary plist object offset is out of range",
                )));
            }
            offsets.push(value);
        }
        Ok(Self {
            data,
            offsets,
            ref_size,
            object_end,
            budget: Budget::default(),
            stack: Vec::new(),
        })
    }

    fn parse(mut self) -> Result<Value, SafariError> {
        let trailer = &self.data[self.data.len() - 32..];
        let top = be_u64(&trailer[16..24]) as usize;
        self.object(top, 0)
    }

    fn object(&mut self, index: usize, depth: usize) -> Result<Value, SafariError> {
        if depth >= MAX_PLIST_DEPTH {
            return Err(SafariError::TooDeep {
                max: MAX_PLIST_DEPTH,
            });
        }
        let offset = *self
            .offsets
            .get(index)
            .ok_or_else(|| SafariError::Malformed(String::from("object reference out of range")))?;
        if self.stack.contains(&index) {
            return Err(SafariError::Malformed(String::from(
                "binary plist contains an object cycle",
            )));
        }
        self.budget.value()?;
        self.stack.push(index);
        let result = self.object_at(offset, depth);
        self.stack.pop();
        result
    }

    fn object_at(&mut self, offset: usize, depth: usize) -> Result<Value, SafariError> {
        let marker = *self
            .data
            .get(offset)
            .ok_or_else(|| SafariError::Malformed(String::from("missing object marker")))?;
        let kind = marker >> 4;
        let info = marker & 0x0f;
        let mut pos = offset + 1;
        match kind {
            0x0 => match info {
                0x0 => Ok(Value::Null),
                0x8 => Ok(Value::Bool(false)),
                0x9 => Ok(Value::Bool(true)),
                0xF => Ok(Value::Null),
                _ => Err(SafariError::Malformed(String::from(
                    "invalid binary plist null marker",
                ))),
            },
            0x1 => {
                if info > 4 {
                    return Err(SafariError::Malformed(String::from(
                        "binary plist integer is too wide",
                    )));
                }
                let size = 1usize << info;
                self.ensure(pos, size)?;
                let value = be_uint(&self.data[pos..pos + size]);
                if value > i64::MAX as u64 {
                    return Err(SafariError::Malformed(String::from(
                        "binary plist integer is out of range",
                    )));
                }
                Ok(Value::Integer(value as i64))
            }
            0x2 => {
                let size = match info {
                    2 => 4,
                    3 => 8,
                    _ => {
                        return Err(SafariError::Malformed(String::from(
                            "invalid binary plist real size",
                        )));
                    }
                };
                self.ensure(pos, size)?;
                Ok(Value::Other)
            }
            0x3 => {
                if info != 3 {
                    return Err(SafariError::Malformed(String::from(
                        "invalid binary plist date marker",
                    )));
                }
                self.ensure(pos, 8)?;
                Ok(Value::Other)
            }
            0x4 => {
                let count = self.count(&mut pos, info, depth)?;
                self.ensure(pos, count)?;
                Ok(Value::Other)
            }
            0x5 | 0x7 => {
                let count = self.count(&mut pos, info, depth)?;
                self.ensure(pos, count)?;
                let text = std::str::from_utf8(&self.data[pos..pos + count])
                    .map_err(|_| {
                        SafariError::Malformed(String::from("binary plist string is not UTF-8"))
                    })?
                    .to_owned();
                self.budget.text(text.len())?;
                Ok(Value::String(text))
            }
            0x6 => {
                let count = self.count(&mut pos, info, depth)?;
                let bytes = count.checked_mul(2).ok_or_else(|| {
                    SafariError::Malformed(String::from("UTF-16 string overflows"))
                })?;
                self.ensure(pos, bytes)?;
                let units = self.data[pos..pos + bytes]
                    .chunks_exact(2)
                    .map(|pair| u16::from_be_bytes([pair[0], pair[1]]));
                let text = char::decode_utf16(units)
                    .collect::<Result<String, _>>()
                    .map_err(|_| {
                        SafariError::Malformed(String::from(
                            "binary plist string has invalid UTF-16",
                        ))
                    })?;
                self.budget.text(text.len())?;
                Ok(Value::String(text))
            }
            0x8 => {
                if info > 7 {
                    return Err(SafariError::Malformed(String::from(
                        "binary plist UID is too wide",
                    )));
                }
                let size = info as usize + 1;
                self.ensure(pos, size)?;
                let value = be_uint(&self.data[pos..pos + size]);
                if value > i64::MAX as u64 {
                    return Err(SafariError::Malformed(String::from(
                        "binary plist UID is out of range",
                    )));
                }
                Ok(Value::Integer(value as i64))
            }
            0xA | 0xC => {
                let count = self.count(&mut pos, info, depth)?;
                let refs = self.ref_list(&mut pos, count)?;
                let mut values = Vec::with_capacity(count);
                for index in refs {
                    values.push(self.object(index, depth + 1)?);
                }
                Ok(Value::Array(values))
            }
            0xD => {
                let count = self.count(&mut pos, info, depth)?;
                let keys = self.ref_list(&mut pos, count)?;
                let values = self.ref_list(&mut pos, count)?;
                let mut entries = Vec::with_capacity(count);
                for (key_index, value_index) in keys.into_iter().zip(values) {
                    let key = self.object(key_index, depth + 1)?;
                    let Value::String(key) = key else {
                        return Err(SafariError::Malformed(String::from(
                            "binary plist dictionary key is not a string",
                        )));
                    };
                    let value = self.object(value_index, depth + 1)?;
                    entries.push((key, value));
                }
                Ok(Value::Dict(entries))
            }
            _ => Err(SafariError::Malformed(format!(
                "unsupported binary plist marker 0x{marker:02x}"
            ))),
        }
    }

    fn ensure(&self, pos: usize, len: usize) -> Result<(), SafariError> {
        let end = pos
            .checked_add(len)
            .ok_or_else(|| SafariError::Malformed(String::from("object length overflows")))?;
        if end > self.object_end {
            return Err(SafariError::Malformed(String::from(
                "binary plist object extends past object table",
            )));
        }
        Ok(())
    }

    fn count(&mut self, pos: &mut usize, info: u8, _depth: usize) -> Result<usize, SafariError> {
        if info != 0x0f {
            return Ok(info as usize);
        }
        let marker = *self
            .data
            .get(*pos)
            .ok_or_else(|| SafariError::Malformed(String::from("missing extended count")))?;
        *pos += 1;
        if marker >> 4 != 1 || (marker & 0x0f) > 3 {
            return Err(SafariError::Malformed(String::from(
                "invalid binary plist extended count",
            )));
        }
        let size = 1usize << (marker & 0x0f);
        self.ensure(*pos, size)?;
        let value = be_uint(&self.data[*pos..*pos + size]);
        *pos += size;
        let value = usize::try_from(value)
            .map_err(|_| SafariError::Malformed(String::from("count is out of range")))?;
        if value > MAX_PLIST_VALUES {
            return Err(SafariError::Malformed(String::from(
                "binary plist count is too large",
            )));
        }
        Ok(value)
    }

    fn ref_list(&mut self, pos: &mut usize, count: usize) -> Result<Vec<usize>, SafariError> {
        let bytes = count
            .checked_mul(self.ref_size)
            .ok_or_else(|| SafariError::Malformed(String::from("reference list overflows")))?;
        self.ensure(*pos, bytes)?;
        let mut refs = Vec::with_capacity(count);
        for _ in 0..count {
            let value = be_uint(&self.data[*pos..*pos + self.ref_size]) as usize;
            *pos += self.ref_size;
            if value >= self.offsets.len() {
                return Err(SafariError::Malformed(String::from(
                    "binary plist reference is out of range",
                )));
            }
            refs.push(value);
        }
        Ok(refs)
    }
}

fn be_uint(bytes: &[u8]) -> u64 {
    bytes
        .iter()
        .fold(0u64, |value, byte| (value << 8) | u64::from(*byte))
}

fn be_u64(bytes: &[u8]) -> u64 {
    be_uint(bytes)
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::arc_markdown::{Reason, Scheme};

    const XML: &[u8] = include_bytes!(concat!(
        env!("CARGO_MANIFEST_DIR"),
        "/../../tests/fixtures/safari/Bookmarks.xml"
    ));
    const BINARY: &[u8] = include_bytes!(concat!(
        env!("CARGO_MANIFEST_DIR"),
        "/../../tests/fixtures/safari/Bookmarks.bplist"
    ));

    fn urls(report: &Report) -> Vec<&str> {
        report.entries().map(|entry| entry.url.as_str()).collect()
    }

    #[test]
    fn reads_xml_and_binary_plists_the_same() {
        let xml = parse_bookmarks(XML, None).unwrap();
        let binary = parse_bookmarks(BINARY, None).unwrap();
        assert_eq!(xml, binary);
        assert_eq!(
            urls(&xml),
            [
                "https://example.test/one",
                "https://example.test/menu",
                "https://example.test/deep",
                "https://example.test/deeper",
                "https://example.test/read-later"
            ]
        );
        assert_eq!(xml.favorites.len(), 1);
        assert_eq!(xml.favorites[0].url, "https://example.test/one");
        assert_eq!(xml.favorites[0].title, "One & Only");
        assert_eq!(xml.spaces.len(), 1);
        let space = &xml.spaces[0];
        assert_eq!(space.label, DEFAULT_SPACE_NAME);
        assert_eq!(space.pins.len(), 1);
        assert_eq!(space.pins[0].url, "https://example.test/menu");
        assert_eq!(space.pins[0].title, "Menu Leaf");
        assert_eq!(space.groups.len(), 2);
        let reading = &space.groups[0];
        assert_eq!(reading.label, "Reading");
        assert_eq!(reading.entries[0].url, "https://example.test/deep");
        assert_eq!(reading.children[0].label, "Deeper");
        assert_eq!(
            reading.children[0].entries[0].url,
            "https://example.test/deeper"
        );
        let reading_list = &space.groups[1];
        assert_eq!(reading_list.label, READING_LIST_LABEL);
        assert_eq!(
            reading_list.entries[0].url,
            "https://example.test/read-later"
        );
        assert_eq!(reading_list.entries[0].scheme, Scheme::Https);
        assert_eq!(xml.unrecognized.len(), 1);
        assert_eq!(xml.unrecognized[0].reason, Reason::NotUrl);
        assert_eq!(xml.unrecognized[0].excerpt, "not a url");
        assert_eq!(
            xml.omitted.get(&Omission::UnknownContainer).copied(),
            Some(1)
        );
    }

    #[test]
    fn caller_names_space_and_favorites_alone_need_no_space() {
        let named = parse_bookmarks(XML, Some("Safari Work")).unwrap();
        assert_eq!(named.spaces[0].label, "Safari Work");
        let only_favorites = br#"<plist><dict><key>Children</key><array>
          <dict><key>Title</key><string>Favorites</string><key>Children</key><array>
            <dict><key>URLString</key><string>https://example.test/f</string>
              <key>URIDictionary</key><dict><key>title</key><string>F</string></dict></dict>
          </array></dict>
        </array></dict></plist>"#;
        let report = parse_bookmarks(only_favorites, None).unwrap();
        assert_eq!(report.favorites.len(), 1);
        assert!(report.spaces.is_empty());
    }

    #[test]
    fn top_level_other_folder_keeps_its_name_and_nested_children() {
        let plist = br#"<plist><dict><key>Children</key><array>
          <dict>
            <key>Title</key><string>Imported Backlog</string>
            <key>WebBookmarkType</key><string>WebBookmarkTypeList</string>
            <key>Children</key><array>
              <dict>
                <key>URLString</key><string>https://example.test/top</string>
                <key>URIDictionary</key><dict><key>title</key><string>Top</string></dict>
              </dict>
              <dict>
                <key>Title</key><string>Nested</string>
                <key>WebBookmarkType</key><string>WebBookmarkTypeList</string>
                <key>Children</key><array>
                  <dict>
                    <key>URLString</key><string>https://example.test/nested</string>
                    <key>URIDictionary</key><dict><key>title</key><string>Nested</string></dict>
                  </dict>
                </array>
              </dict>
            </array>
          </dict>
        </array></dict></plist>"#;
        let report = parse_bookmarks(plist, None).unwrap();
        assert_eq!(report.spaces.len(), 1);
        let space = &report.spaces[0];
        assert!(space.pins.is_empty());
        assert_eq!(space.groups.len(), 1);
        let backlog = &space.groups[0];
        assert_eq!(backlog.label, "Imported Backlog");
        assert_eq!(backlog.entries[0].url, "https://example.test/top");
        assert_eq!(backlog.children.len(), 1);
        assert_eq!(backlog.children[0].label, "Nested");
        assert_eq!(
            backlog.children[0].entries[0].url,
            "https://example.test/nested"
        );
    }

    #[test]
    fn oversized_and_malformed_inputs_are_refused() {
        assert!(matches!(
            parse_bookmarks(&vec![b'a'; MAX_INPUT_BYTES + 1], None),
            Err(SafariError::TooLarge { .. })
        ));
        assert!(matches!(
            parse_bookmarks(b"not a plist", None),
            Err(SafariError::Malformed(_))
        ));
        assert!(matches!(
            parse_bookmarks(b"<plist><dict><key>Children</key>", None),
            Err(SafariError::Malformed(_) | SafariError::NoBookmarks)
        ));
        assert!(matches!(
            parse_bookmarks(b"bplist00short", None),
            Err(SafariError::Malformed(_))
        ));
        assert!(matches!(
            parse_bookmarks(b"<plist><array><string>x</string></array></plist>", None),
            Err(SafariError::NoBookmarks)
        ));
    }

    #[test]
    fn plist_nesting_is_bounded() {
        let mut xml = String::from("<plist>");
        for _ in 0..MAX_PLIST_DEPTH + 3 {
            xml.push_str("<array>");
        }
        xml.push_str("<string>x</string>");
        for _ in 0..MAX_PLIST_DEPTH + 3 {
            xml.push_str("</array>");
        }
        xml.push_str("</plist>");
        assert!(matches!(
            parse_bookmarks(xml.as_bytes(), None),
            Err(SafariError::TooDeep { .. })
        ));
    }

    #[test]
    fn bookmark_folders_stop_at_the_workspace_depth_limit() {
        let mut item = String::from(
            "<dict><key>WebBookmarkType</key><string>WebBookmarkTypeLeaf</string>\
             <key>URLString</key><string>https://example.test/leaf</string></dict>",
        );
        for depth in (0..MAX_DEPTH + 3).rev() {
            item = format!(
                "<dict><key>WebBookmarkType</key><string>WebBookmarkTypeList</string>\
                 <key>Title</key><string>F{depth}</string>\
                 <key>Children</key><array>{item}</array></dict>"
            );
        }
        let xml = format!("<plist><dict><key>Children</key><array>{item}</array></dict></plist>");
        let report = parse_bookmarks(xml.as_bytes(), None).unwrap();
        fn depth(group: &Group) -> usize {
            1 + group.children.first().map_or(0, depth)
        }
        assert_eq!(depth(&report.spaces[0].groups[0]), MAX_DEPTH);
        assert!(report.omitted.contains_key(&Omission::NestedFolder));
        assert_eq!(urls(&report), ["https://example.test/leaf"]);
    }
}
