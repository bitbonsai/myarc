//! Reads a Netscape bookmarks file, the `<!DOCTYPE NETSCAPE-Bookmark-file-1>`
//! HTML every browser exports, as a one-Space [`Report`] that
//! [`crate::arc_workspace`] merges into a workspace.
//!
//! Each `<H3>` names a folder and the `<DL>` after it holds that folder's
//! links; a bookmark is `<DT><A HREF="url">title</A>`. Folders nest, and links
//! outside any folder become the Space's ungrouped Pins. The Space is named
//! after the caller's name, else the file's `<H1>` or `<TITLE>`, else
//! "Bookmarks". `<DD>` descriptions, `FOLDED`, icons and other tags are
//! ignored.
//!
//! Input is untrusted: bytes beyond [`MAX_INPUT_BYTES`] are refused, links and
//! folders are capped, nesting stops at [`MAX_FOLDER_DEPTH`], and names are
//! cut at the workspace's limits so nothing here allocates without bound. It
//! only reads bytes and never fetches a URL.

use std::fmt;

use crate::arc_markdown::{Entry, Group, Omission, Reason, Report, Space, Unrecognized, scheme};
use myarc_workspace::{
    MAX_FOLDER_DEPTH, MAX_FOLDERS, MAX_ITEMS, MAX_SPACE_NAME_BYTES, MAX_TITLE_BYTES, MAX_URL_BYTES,
};

/// Largest bookmarks file accepted, in bytes.
pub const MAX_INPUT_BYTES: usize = 32 * 1024 * 1024;

/// Space name used when neither the caller nor the file names one.
pub const DEFAULT_SPACE_NAME: &str = "Bookmarks";

/// Folder name used for a `<DL>` that no `<H3>` names.
const UNNAMED_FOLDER: &str = "Folder";

#[derive(Clone, Debug, PartialEq, Eq)]
pub enum NetscapeError {
    /// Input exceeds [`MAX_INPUT_BYTES`]. Nothing was parsed.
    TooLarge { len: usize, max: usize },
}

impl fmt::Display for NetscapeError {
    fn fmt(&self, formatter: &mut fmt::Formatter<'_>) -> fmt::Result {
        match self {
            Self::TooLarge { len, max } => {
                write!(
                    formatter,
                    "bookmarks file is {len} bytes; the limit is {max} bytes"
                )
            }
        }
    }
}

impl std::error::Error for NetscapeError {}

#[derive(Default)]
struct FolderBuilder {
    label: String,
    line: usize,
    entries: Vec<Entry>,
    children: Vec<FolderBuilder>,
}

impl FolderBuilder {
    fn into_group(self) -> Group {
        Group {
            label: self.label,
            line: self.line,
            favorites: false,
            entries: self.entries,
            children: self.children.into_iter().map(Self::into_group).collect(),
        }
    }
}

/// Parses `input` into a report with one Space. `space_name` names it when
/// given; otherwise the file's `<H1>` or `<TITLE>`, otherwise
/// [`DEFAULT_SPACE_NAME`].
pub fn parse(input: &[u8], space_name: Option<&str>) -> Result<Report, NetscapeError> {
    if input.len() > MAX_INPUT_BYTES {
        return Err(NetscapeError::TooLarge {
            len: input.len(),
            max: MAX_INPUT_BYTES,
        });
    }
    let text = String::from_utf8_lossy(input);
    let mut reader = Reader {
        text: text.as_ref(),
        pos: 0,
        line: 1,
        line_pos: 0,
        pending_folder: None,
        folders: Vec::new(),
        top: Vec::new(),
        root_seen: false,
        pins: Vec::new(),
        folder_count: 0,
        entry_count: 0,
        document_title: None,
        unrecognized: Vec::new(),
        omitted: std::collections::BTreeMap::new(),
        unclosed: Vec::new(),
    };
    reader.read();
    let label = space_name
        .map(str::to_owned)
        .or(reader.document_title)
        .unwrap_or_else(|| DEFAULT_SPACE_NAME.to_owned());
    let label = cut(&label, MAX_SPACE_NAME_BYTES);
    Ok(Report {
        spaces: vec![Space {
            label,
            line: 0,
            pins: reader.pins,
            groups: reader
                .top
                .into_iter()
                .map(FolderBuilder::into_group)
                .collect(),
        }],
        favorites: Vec::new(),
        unrecognized: reader.unrecognized,
        omitted: reader.omitted,
    })
}

struct Reader<'a> {
    text: &'a str,
    pos: usize,
    line: usize,
    line_pos: usize,
    /// Name the last `<H3>` gave the folder the next `<DL>` opens.
    pending_folder: Option<(String, usize)>,
    /// One per open `<DL>` that names a folder. An empty stack is the
    /// document's top level.
    folders: Vec<FolderBuilder>,
    /// Top-level folders, in order.
    top: Vec<FolderBuilder>,
    /// The document's own `<DL>` is open, so it is not a folder.
    root_seen: bool,
    pins: Vec<Entry>,
    folder_count: usize,
    entry_count: usize,
    document_title: Option<String>,
    unrecognized: Vec<Unrecognized>,
    omitted: std::collections::BTreeMap<Omission, usize>,
    /// Elements with no end tag in the rest of the file. The reader only moves
    /// forward, so looking again would scan the same text for nothing.
    unclosed: Vec<&'static str>,
}

impl<'a> Reader<'a> {
    fn line_at(&mut self, pos: usize) -> usize {
        let from = self.line_pos;
        if pos >= from {
            self.line += self.text[from..pos].matches('\n').count();
            self.line_pos = pos;
        }
        self.line
    }

    fn read(&mut self) {
        let bytes = self.text.as_bytes();
        while let Some(offset) = bytes[self.pos..].iter().position(|byte| *byte == b'<') {
            let start = self.pos + offset;
            let Some(close) = bytes[start..].iter().position(|byte| *byte == b'>') else {
                break;
            };
            let end = start + close;
            let raw = &self.text[start + 1..end];
            self.pos = end + 1;
            let trimmed = raw.trim_start();
            let closing = trimmed.starts_with('/');
            let (name, rest) = split_tag(trimmed.strip_prefix('/').unwrap_or(trimmed));
            if closing {
                if name.eq_ignore_ascii_case("dl") {
                    self.close_folder();
                }
                continue;
            }
            match name.to_ascii_lowercase().as_str() {
                "h3" => {
                    let line = self.line_at(start);
                    let (text, next) = self.element_text("h3");
                    self.pos = next;
                    self.pending_folder = Some((clean_element(text), line));
                }
                "dl" => self.open_folder(),
                "a" => {
                    let (text, next) = self.element_text("a");
                    self.pos = next;
                    let line = self.line_at(start);
                    if let Some(url) = attribute(rest, "href") {
                        self.add_entry(&url, &clean_element(text), line);
                    }
                }
                "h1" => {
                    let (text, next) = self.element_text("h1");
                    self.pos = next;
                    self.document_title
                        .get_or_insert_with(|| clean_element(text));
                }
                "title" => {
                    let (text, next) = self.element_text("title");
                    self.pos = next;
                    let title = clean_element(text);
                    if self.document_title.is_none() && !title.is_empty() {
                        self.document_title = Some(title);
                    }
                }
                _ => {
                    let _ = self.line_at(start);
                }
            }
        }
        // A truncated file leaves folders open; keep them as they are.
        while !self.folders.is_empty() {
            self.close_folder();
        }
    }

    /// The text up to the matching end tag, and the position after it.
    fn element_text(&mut self, name: &'static str) -> (&'a str, usize) {
        if self.unclosed.contains(&name) {
            return ("", self.pos);
        }
        match find_ignore_ascii_case(&self.text[self.pos..], &format!("</{name}")) {
            Some(offset) => {
                let end = self.pos + offset;
                let text = &self.text[self.pos..end];
                let after = self.text[end..]
                    .find('>')
                    .map_or(self.text.len(), |close| end + close + 1);
                (text, after)
            }
            None => {
                self.unclosed.push(name);
                ("", self.pos)
            }
        }
    }

    fn open_folder(&mut self) {
        // The file's first `<DL>` holds the top-level links, not a folder.
        if !self.root_seen && self.folders.is_empty() && self.pending_folder.is_none() {
            self.root_seen = true;
            return;
        }
        let (label, line) = self
            .pending_folder
            .take()
            .unwrap_or_else(|| (UNNAMED_FOLDER.to_owned(), 0));
        if self.folders.len() >= MAX_FOLDER_DEPTH || self.folder_count >= MAX_FOLDERS {
            // Deeper or more folders than a Space can hold: their links join
            // the nearest folder this build keeps.
            *self.omitted.entry(Omission::NestedFolder).or_default() += 1;
            return;
        }
        self.folder_count += 1;
        self.folders.push(FolderBuilder {
            label: cut(&label, MAX_SPACE_NAME_BYTES),
            line,
            entries: Vec::new(),
            children: Vec::new(),
        });
    }

    fn close_folder(&mut self) {
        let Some(folder) = self.folders.pop() else {
            return;
        };
        match self.folders.last_mut() {
            Some(parent) => parent.children.push(folder),
            None => self.top.push(folder),
        }
    }

    fn add_entry(&mut self, url: &str, title: &str, line: usize) {
        let url = url.trim();
        if url.is_empty() || url.len() > MAX_URL_BYTES {
            self.unrecognized.push(Unrecognized {
                line,
                reason: Reason::UrlTooLong,
                excerpt: cut(url, 120),
            });
            return;
        }
        let scheme = match scheme(url) {
            Ok(scheme) => scheme,
            Err(reason) => {
                self.unrecognized.push(Unrecognized {
                    line,
                    reason,
                    excerpt: cut(url, 120),
                });
                return;
            }
        };
        if self.entry_count >= MAX_ITEMS {
            *self.omitted.entry(Omission::UnknownContainer).or_default() += 1;
            return;
        }
        self.entry_count += 1;
        let entry = Entry {
            url: url.to_owned(),
            scheme,
            line,
            name: String::new(),
            title: cut(title, MAX_TITLE_BYTES),
        };
        match self.folders.last_mut() {
            Some(folder) => folder.entries.push(entry),
            None => self.pins.push(entry),
        }
    }
}

/// Byte offset of the first `needle`, which must be ASCII, in `text`, whatever
/// the case of its letters. A match is ASCII too, so both of its ends are
/// character boundaries.
fn find_ignore_ascii_case(text: &str, needle: &str) -> Option<usize> {
    debug_assert!(needle.is_ascii() && !needle.is_empty());
    text.as_bytes()
        .windows(needle.len())
        .position(|window| window.eq_ignore_ascii_case(needle.as_bytes()))
}

/// Splits `<tag attrs>` content into its name and the rest.
fn split_tag(raw: &str) -> (&str, &str) {
    let end = raw
        .find(|ch: char| ch.is_whitespace() || ch == '/')
        .unwrap_or(raw.len());
    (&raw[..end], &raw[end..])
}

/// The value of `name` in a tag's attributes, unquoted or in quotes.
fn attribute(rest: &str, name: &str) -> Option<String> {
    let mut from = 0;
    while let Some(offset) = find_ignore_ascii_case(&rest[from..], name) {
        let start = from + offset + name.len();
        let after = rest[start..].trim_start();
        if !after.starts_with('=') {
            from = start;
            continue;
        }
        let value = after[1..].trim_start();
        if let Some(value) = value.strip_prefix('"') {
            return value.find('"').map(|end| decode_entities(&value[..end]));
        }
        if let Some(value) = value.strip_prefix('\'') {
            return value.find('\'').map(|end| decode_entities(&value[..end]));
        }
        let end = value
            .find(|ch: char| ch.is_whitespace() || ch == '>')
            .unwrap_or(value.len());
        return Some(decode_entities(&value[..end]));
    }
    None
}

fn clean_element(text: &str) -> String {
    let decoded = decode_entities(text);
    let collapsed = decoded.split_whitespace().collect::<Vec<_>>().join(" ");
    collapsed.trim().to_owned()
}

/// Furthest a `;` may be from its `&`. Longer names are not decoded.
const MAX_ENTITY_BYTES: usize = 10;

fn decode_entities(text: &str) -> String {
    let mut out = String::with_capacity(text.len());
    let mut rest = text;
    while let Some(start) = rest.find('&') {
        out.push_str(&rest[..start]);
        let after = &rest[start..];
        let end = after
            .bytes()
            .take(MAX_ENTITY_BYTES + 1)
            .position(|byte| byte == b';');
        let Some(end) = end else {
            out.push('&');
            rest = &after[1..];
            continue;
        };
        let entity = &after[1..end];
        let ch = match entity {
            "amp" => Some('&'),
            "lt" => Some('<'),
            "gt" => Some('>'),
            "quot" => Some('"'),
            "apos" => Some('\''),
            "nbsp" => Some(' '),
            _ => entity
                .strip_prefix("#x")
                .or_else(|| entity.strip_prefix("#X"))
                .and_then(|hex| u32::from_str_radix(hex, 16).ok())
                .or_else(|| {
                    entity
                        .strip_prefix('#')
                        .and_then(|digits| digits.parse::<u32>().ok())
                })
                .and_then(char::from_u32),
        };
        match ch {
            Some(ch) => {
                out.push(ch);
                rest = &after[end + 1..];
            }
            None => {
                out.push('&');
                rest = &after[1..];
            }
        }
    }
    out.push_str(rest);
    out
}

/// `text` cut to at most `max` bytes at a character boundary.
fn cut(text: &str, max: usize) -> String {
    if text.len() <= max {
        return text.to_owned();
    }
    let mut end = max;
    while end > 0 && !text.is_char_boundary(end) {
        end -= 1;
    }
    text[..end].to_owned()
}

#[cfg(test)]
mod tests {
    use super::*;

    const FIXTURE: &str = r#"<!DOCTYPE NETSCAPE-Bookmark-file-1>
<META HTTP-EQUIV="Content-Type" CONTENT="text/html; charset=UTF-8">
<TITLE>Bookmarks</TITLE>
<H1>Bookmarks</H1>
<DL><p>
    <DT><H3 ADD_DATE="1" FOLDED>Reading &amp; Notes</H3>
    <DL><p>
        <DT><A HREF="https://example.test/one" ADD_DATE="2">One &amp; only</A>
        <DT><H3>Deeper</H3>
        <DL><p>
            <DT><A HREF='https://example.test/two'>Two</A>
        </DL><p>
    </DL><p>
    <DT><A HREF="https://example.test/top">Top</A>
    <DT><A HREF="javascript:alert(1)">Bookmarklet</A>
    <DT><A HREF="not a url">Broken</A>
</DL><p>"#;

    #[test]
    fn reads_folders_nested_links_and_loose_pins() {
        let report = parse(FIXTURE.as_bytes(), None).unwrap();
        assert_eq!(report.spaces.len(), 1);
        let space = &report.spaces[0];
        assert_eq!(space.label, "Bookmarks");
        assert_eq!(space.pins.len(), 2);
        assert_eq!(space.pins[0].url, "https://example.test/top");
        assert_eq!(space.pins[0].title, "Top");
        assert_eq!(space.pins[1].scheme, scheme("javascript:alert(1)").unwrap());
        assert_eq!(space.groups.len(), 1);
        let reading = &space.groups[0];
        assert_eq!(reading.label, "Reading & Notes");
        assert_eq!(reading.entries.len(), 1);
        assert_eq!(reading.entries[0].title, "One & only");
        assert_eq!(reading.children.len(), 1);
        assert_eq!(
            reading.children[0].entries[0].url,
            "https://example.test/two"
        );
        assert_eq!(
            reading.children[0].entries[0].scheme,
            crate::arc_markdown::Scheme::Https
        );
        assert_eq!(report.unrecognized.len(), 1);
    }

    #[test]
    fn the_caller_names_the_space_first() {
        let report = parse(FIXTURE.as_bytes(), Some("Imported")).unwrap();
        assert_eq!(report.spaces[0].label, "Imported");
        let titled = br#"<TITLE>Work</TITLE><DL><p></DL><p>"#;
        assert_eq!(parse(titled, None).unwrap().spaces[0].label, "Work");
        assert_eq!(
            parse(b"<DL><p></DL><p>", None).unwrap().spaces[0].label,
            DEFAULT_SPACE_NAME
        );
    }

    #[test]
    fn oversized_input_is_refused() {
        assert!(matches!(
            parse(&vec![b'a'; MAX_INPUT_BYTES + 1], None),
            Err(NetscapeError::TooLarge { .. })
        ));
    }

    #[test]
    fn entities_and_numeric_references_are_decoded() {
        assert_eq!(decode_entities("a &amp; b &#39;c&#x27;"), "a & b 'c'");
        assert_eq!(decode_entities("bare & ampersand"), "bare & ampersand");
        // The longest reference that decodes, then one byte more.
        assert_eq!(decode_entities("&#00000065;"), "A");
        assert_eq!(decode_entities("&#000000065;"), "&#000000065;");
        assert_eq!(decode_entities("&ééééé;&amp;"), "&ééééé;&");
    }

    #[test]
    fn tags_match_in_any_case_next_to_non_ascii_text() {
        let html = "<Dl><dT><h3>É İ</H3><DL><a hReF=\"https://example.test/é\">Ünï</A></dl></DL>";
        let report = parse(html.as_bytes(), None).unwrap();
        let group = &report.spaces[0].groups[0];
        assert_eq!(group.label, "É İ");
        assert_eq!(group.entries[0].url, "https://example.test/é");
        assert_eq!(group.entries[0].title, "Ünï");
    }

    #[test]
    fn a_file_cut_off_inside_a_tag_keeps_its_open_folders() {
        let html = "<DL><H3>Kept</H3><DL><A HREF=\"https://example.test/\">A</A><DT";
        let report = parse(html.as_bytes(), None).unwrap();
        assert_eq!(report.spaces[0].groups[0].label, "Kept");
        assert_eq!(report.spaces[0].groups[0].entries.len(), 1);
    }

    /// Each input took a scan of everything after it per tag or `&`. At these
    /// sizes that is 10^11 bytes or more, far past the limit, while one pass
    /// takes well under a second.
    #[test]
    fn hostile_files_parse_in_linear_time() {
        let link = "<A HREF=\"https://example.test/\">x</A>";
        for (shape, input) in [
            ("links", link.repeat(100_000)),
            ("unclosed links", "<a href=x>".repeat(400_000)),
            ("unclosed names", "<h3><h1><title>".repeat(250_000)),
            (
                "bare ampersands",
                format!("<a href=x>{}</a>", "&".repeat(4_000_000)),
            ),
            (
                "attributes",
                format!("<a {}>x</a>", "href ".repeat(800_000)),
            ),
        ] {
            let started = std::time::Instant::now();
            parse(input.as_bytes(), None).unwrap();
            let elapsed = started.elapsed();
            assert!(elapsed.as_secs() < 10, "{shape} took {elapsed:?}");
        }
    }

    #[test]
    fn nesting_stops_at_the_folder_depth_limit() {
        let mut html = String::from("<DL><p>");
        for depth in 0..MAX_FOLDER_DEPTH + 3 {
            html.push_str(&format!("<DT><H3>F{depth}</H3><DL><p>"));
        }
        html.push_str("<DT><A HREF=\"https://example.test/x\">X</A>");
        let report = parse(html.as_bytes(), None).unwrap();
        fn depth(group: &Group) -> usize {
            1 + group.children.first().map_or(0, depth)
        }
        assert_eq!(depth(&report.spaces[0].groups[0]), MAX_FOLDER_DEPTH);
        assert!(report.omitted.contains_key(&Omission::NestedFolder));
    }
}
