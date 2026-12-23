//! Arc's built-in Markdown export (`Arc > Settings > Advanced > Export Data`).
//!
//! The reader accepts only the observed structure, documented in
//! `tests/fixtures/arc-markdown/README.md`:
//!
//! ```text
//! # Space label
//!
//! ## Group label
//! - https://example.test/page
//! ```
//!
//! A `# ` line starts a Space, a `## ` line starts a group inside the current Space,
//! and a `- ` line adds one URL to the current group. Blank lines separate groups.
//! Every other line becomes an [`Unrecognized`] record with its line number and a
//! reason, so nothing is dropped silently. Indented lines, deeper headings and other
//! list markers are reported rather than guessed at, because nesting has not been
//! observed in a real export yet.
//!
//! Labels and URLs are kept as written. A group labelled `Favorites` is marked
//! [`Group::favorites`], because Arc's export names a Space's Favorites section
//! that way. The format does not say whether those are Profile favorites or
//! Space pins, so this reader leaves [`Report::favorites`] and [`Space::pins`]
//! empty. Arc's sidebar file does say, and `arc_sidebar` fills them from it. The
//! export carries no Profile identity and no titles, so the report has neither.
//! URLs are never fetched or canonicalized; the reader only checks that an entry
//! looks like `scheme:rest` and classifies the scheme.

use std::collections::{BTreeMap, BTreeSet};
use std::fmt;

/// Largest input accepted, in bytes. Larger files are rejected before parsing.
pub const MAX_INPUT_BYTES: usize = 8 * 1024 * 1024;
/// Longest Space or group label kept, in bytes.
pub const MAX_LABEL_BYTES: usize = 1024;
/// Longest URL kept, in bytes. Matches the workspace model's URL bound.
pub const MAX_URL_BYTES: usize = 8192;
/// The label Arc's Markdown export gives a Space's Favorites section.
pub const FAVORITES_LABEL: &str = "Favorites";

/// Unrecognized lines keep at most this many bytes of their text.
pub const MAX_EXCERPT_BYTES: usize = 256;

const UTF8_BOM: &str = "\u{feff}";

/// Parsed export: Spaces in document order plus every line the reader skipped.
///
/// Entries are ordered [`Self::favorites`] first, then each Space's
/// [`Space::pins`] and its groups. That is the order of every per-entry list,
/// such as the canonical URLs an import is given.
#[derive(Clone, Debug, Default, PartialEq, Eq)]
pub struct Report {
    pub spaces: Vec<Space>,
    /// Profile Favorites, in order. Only Arc's sidebar file marks them.
    pub favorites: Vec<Entry>,
    pub unrecognized: Vec<Unrecognized>,
    /// Parts of the source left out on purpose, counted by kind. Only Arc's
    /// sidebar file has any.
    pub omitted: BTreeMap<Omission, usize>,
}

/// A first-level heading and the groups under it.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct Space {
    pub label: String,
    /// 1-based line of the heading, or 0 when the source has no lines.
    pub line: usize,
    /// Pins outside any folder, in order. Only Arc's sidebar file marks them.
    pub pins: Vec<Entry>,
    pub groups: Vec<Group>,
}

/// Something in Arc's sidebar file the import leaves out on purpose.
#[derive(Clone, Copy, Debug, PartialEq, Eq, PartialOrd, Ord)]
pub enum Omission {
    /// Unpinned tabs. Arc archives them, so they are not saved sites.
    TodayTab,
    /// Folders nested deeper than `MAX_FOLDER_DEPTH`. Their tabs join the
    /// deepest allowed parent folder.
    NestedFolder,
    /// Containers and sidebar items of a kind the reader doesn't know.
    UnknownContainer,
}

/// A folder/group heading and its URLs and nested child groups in order.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct Group {
    pub label: String,
    /// 1-based line of the heading.
    pub line: usize,
    /// Whether this is a Markdown export's `Favorites` section, which holds
    /// tiles rather than an ordinary folder. Arc's sidebar file never sets it.
    pub favorites: bool,
    pub entries: Vec<Entry>,
    pub children: Vec<Group>,
}

impl Group {
    /// Whether this is a Favorites section or an ordinary pinned folder.
    pub fn kind(&self) -> GroupKind {
        if self.favorites {
            GroupKind::Favorites
        } else {
            GroupKind::Pinned
        }
    }

    /// Total number of groups in this subtree (self plus all descendants).
    pub fn count_tree(&self) -> usize {
        1 + self.children.iter().map(Self::count_tree).sum::<usize>()
    }

    /// Collects references to every group in this subtree in pre-order DFS.
    pub fn collect_groups<'a>(&'a self, out: &mut Vec<&'a Group>) {
        out.push(self);
        for child in &self.children {
            child.collect_groups(out);
        }
    }

    /// Collects references to every entry in this subtree in pre-order DFS
    /// (own entries first, then each child group recursively).
    pub fn collect_entries<'a>(&'a self, out: &mut Vec<&'a Entry>) {
        out.extend(self.entries.iter());
        for child in &self.children {
            child.collect_entries(out);
        }
    }
}

/// One list item. Repeated URLs stay as separate entries.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct Entry {
    /// The URL exactly as written.
    pub url: String,
    pub scheme: Scheme,
    /// 1-based line of the list item, or 0 when the source has no lines.
    pub line: usize,
    /// The name the user gave the tab, as Arc's Rename does. Empty when none;
    /// only Arc's sidebar file has names.
    pub name: String,
    /// The page title Arc saved with the tab. Empty when unknown; only Arc's
    /// sidebar file has titles.
    pub title: String,
}

/// How a browser bookmark container maps into a report.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum GroupKind {
    /// A Favorites bar or reading list section sits apart from ordinary folders.
    Favorites,
    /// An ordinary bookmark folder or pinned list.
    Pinned,
}

#[derive(Clone, Debug, PartialEq, Eq)]
pub enum Scheme {
    Http,
    Https,
    /// Any other syntactically valid scheme, lowercased (for example `file`).
    Other(String),
}

/// A line the reader did not turn into a Space, group or entry.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct Unrecognized {
    /// 1-based line number.
    pub line: usize,
    pub reason: Reason,
    /// The line's text, cut to [`MAX_EXCERPT_BYTES`] at a character boundary.
    pub excerpt: String,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq, PartialOrd, Ord)]
pub enum Reason {
    /// Starts with a space or tab. May be nesting, which is unobserved.
    Indented,
    /// `###` or deeper. May be a folder, which is unobserved.
    DeeperHeading,
    /// A heading with no label after the marker.
    EmptyLabel,
    /// A label longer than [`MAX_LABEL_BYTES`].
    LabelTooLong,
    /// A label containing control characters.
    ControlCharacter,
    /// A `## ` group before any Space.
    GroupOutsideSpace,
    /// A `- ` item before any group.
    EntryOutsideGroup,
    /// A `- ` item whose text is not a single `scheme:rest` token.
    NotUrl,
    /// A URL longer than [`MAX_URL_BYTES`].
    UrlTooLong,
    /// Any other text, including other Markdown syntax.
    Other,
}

impl Reason {
    /// A few plain words for the user, such as "indented".
    pub fn label(self) -> &'static str {
        match self {
            Self::Indented => "indented",
            Self::DeeperHeading => "nested heading",
            Self::EmptyLabel => "heading without a name",
            Self::LabelTooLong => "name too long",
            Self::ControlCharacter => "control character",
            Self::GroupOutsideSpace => "group before any Space",
            Self::EntryOutsideGroup => "link before any group",
            Self::NotUrl => "not a link",
            Self::UrlTooLong => "link too long",
            Self::Other => "unknown text",
        }
    }
}

#[derive(Clone, Debug, PartialEq, Eq)]
pub enum ParseError {
    /// Input exceeds [`MAX_INPUT_BYTES`]. Nothing was parsed.
    TooLarge { len: usize, max: usize },
    /// Input is not UTF-8. `line` is the 1-based line of the first bad byte.
    NotUtf8 { line: usize },
}

impl fmt::Display for ParseError {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        match self {
            Self::TooLarge { len, max } => {
                write!(f, "export is {len} bytes; the limit is {max} bytes")
            }
            Self::NotUtf8 { line } => write!(f, "export is not UTF-8 text (line {line})"),
        }
    }
}

impl std::error::Error for ParseError {}

impl Report {
    pub fn group_count(&self) -> usize {
        self.spaces
            .iter()
            .flat_map(|space| &space.groups)
            .map(Group::count_tree)
            .sum()
    }

    pub fn entry_count(&self) -> usize {
        self.entries().count()
    }

    /// Number of distinct URL strings, compared byte for byte.
    pub fn distinct_url_count(&self) -> usize {
        self.entries()
            .map(|entry| entry.url.as_str())
            .collect::<BTreeSet<_>>()
            .len()
    }

    /// Every entry in report order: Favorites, then each Space's pins and
    /// groups (recursively in pre-order DFS).
    pub fn entries(&self) -> impl Iterator<Item = &Entry> {
        let mut out = Vec::new();
        out.extend(self.favorites.iter());
        for space in &self.spaces {
            out.extend(space.pins.iter());
            for group in &space.groups {
                group.collect_entries(&mut out);
            }
        }
        out.into_iter()
    }
}

/// Parses an export. Fails only on oversized or non-UTF-8 input; any other content
/// yields a report, with lines it could not place listed in `unrecognized`.
pub fn parse(input: &[u8]) -> Result<Report, ParseError> {
    if input.len() > MAX_INPUT_BYTES {
        return Err(ParseError::TooLarge {
            len: input.len(),
            max: MAX_INPUT_BYTES,
        });
    }
    let text = std::str::from_utf8(input).map_err(|error| ParseError::NotUtf8 {
        line: line_of(input, error.valid_up_to()),
    })?;
    let text = text.strip_prefix(UTF8_BOM).unwrap_or(text);

    let mut report = Report::default();
    for (index, raw) in text.split('\n').enumerate() {
        let line = index + 1;
        let content = raw.trim_end_matches([' ', '\t', '\r']);
        if content.is_empty() {
            continue;
        }
        if let Err(reason) = place(&mut report, content, line) {
            report.unrecognized.push(Unrecognized {
                line,
                reason,
                excerpt: excerpt(content),
            });
        }
    }
    Ok(report)
}

fn place(report: &mut Report, content: &str, line: usize) -> Result<(), Reason> {
    if content.starts_with([' ', '\t']) {
        return Err(Reason::Indented);
    }
    if content.starts_with("###") {
        return Err(Reason::DeeperHeading);
    }
    if let Some(rest) = heading(content, "##") {
        let label = label(rest)?;
        let space = report.spaces.last_mut().ok_or(Reason::GroupOutsideSpace)?;
        let favorites = label.trim() == FAVORITES_LABEL;
        space.groups.push(Group {
            label,
            line,
            favorites,
            entries: Vec::new(),
            children: Vec::new(),
        });
        return Ok(());
    }
    if let Some(rest) = heading(content, "#") {
        let label = label(rest)?;
        report.spaces.push(Space {
            label,
            line,
            pins: Vec::new(),
            groups: Vec::new(),
        });
        return Ok(());
    }
    if let Some(rest) = content.strip_prefix("- ") {
        let url = rest.trim_matches([' ', '\t']);
        let scheme = scheme(url)?;
        let group = report
            .spaces
            .last_mut()
            .and_then(|space| space.groups.last_mut())
            .ok_or(Reason::EntryOutsideGroup)?;
        group.entries.push(Entry {
            url: url.to_owned(),
            scheme,
            line,
            name: String::new(),
            title: String::new(),
        });
        return Ok(());
    }
    if content == "-" {
        return Err(Reason::NotUrl);
    }
    Err(Reason::Other)
}

/// Returns the text after `marker` when the line is exactly that heading level.
/// `#` alone (trailing whitespace already trimmed) is a heading with an empty label.
fn heading<'a>(content: &'a str, marker: &str) -> Option<&'a str> {
    let rest = content.strip_prefix(marker)?;
    if rest.is_empty() {
        return Some(rest);
    }
    rest.strip_prefix([' ', '\t'])
}

pub(crate) fn label(rest: &str) -> Result<String, Reason> {
    let label = rest.trim_matches([' ', '\t']);
    if label.is_empty() {
        return Err(Reason::EmptyLabel);
    }
    if label.len() > MAX_LABEL_BYTES {
        return Err(Reason::LabelTooLong);
    }
    if label.chars().any(char::is_control) {
        return Err(Reason::ControlCharacter);
    }
    Ok(label.to_owned())
}

/// Accepts one token shaped `scheme:rest` (RFC 3986 scheme syntax, non-empty rest,
/// no whitespace or control characters). Says nothing about host validity.
pub(crate) fn scheme(url: &str) -> Result<Scheme, Reason> {
    if url.len() > MAX_URL_BYTES {
        return Err(Reason::UrlTooLong);
    }
    if url.chars().any(|c| c.is_whitespace() || c.is_control()) {
        return Err(Reason::NotUrl);
    }
    let (scheme, rest) = url.split_once(':').ok_or(Reason::NotUrl)?;
    let mut chars = scheme.chars();
    let starts_alpha = chars.next().is_some_and(|c| c.is_ascii_alphabetic());
    let valid = chars.all(|c| c.is_ascii_alphanumeric() || matches!(c, '+' | '-' | '.'));
    if !starts_alpha || !valid || rest.is_empty() {
        return Err(Reason::NotUrl);
    }
    let scheme = scheme.to_ascii_lowercase();
    Ok(match scheme.as_str() {
        "http" => Scheme::Http,
        "https" => Scheme::Https,
        _ => Scheme::Other(scheme),
    })
}

fn line_of(input: &[u8], offset: usize) -> usize {
    let end = offset.min(input.len());
    input[..end].iter().filter(|&&byte| byte == b'\n').count() + 1
}

fn excerpt(content: &str) -> String {
    if content.len() <= MAX_EXCERPT_BYTES {
        return content.to_owned();
    }
    let mut end = MAX_EXCERPT_BYTES;
    while !content.is_char_boundary(end) {
        end -= 1;
    }
    content[..end].to_owned()
}
