//! `page.snapshot`: turns a page's accessibility tree into a compact outline
//! an agent can read and act on with few tokens.
//!
//! The browser collects the tree with Chromium's own accessibility snapshot
//! and passes it here as a flat list of [`AxNode`] values. [`outline`] walks
//! it and writes one line per meaningful node:
//!
//! ```text
//! heading "Agent page one" [level=1]
//! textbox "Email" [ref=e3] value=""
//! button "Send" [ref=e4]
//! link "Docs" [ref=e5] -> /docs
//! ```
//!
//! Interactive nodes get a reference such as `e4`. A node keeps its number
//! for the life of its document, and new nodes take the next unused number,
//! so `e4` always means the same node on one page. Generic containers fold
//! away, adjacent text joins into one line, and text that repeats the name
//! of the form control next to it is left out. Page
//! text is untrusted: every name, value and text sits inside double quotes
//! with quotes, backslashes, control and invisible format characters
//! escaped, and a link target is quoted the same way unless it is plain
//! visible ASCII without brackets, so a page can't end a quote, start a
//! line, reorder or hide text, or forge a reference. Output is bounded in
//! lines, bytes, name length and depth, and says what it cut.
//!
//! [`SnapshotStore`] keeps the numbering and the references of the latest
//! snapshot of each document, so later commands can resolve `e4` against
//! the revision they name and refuse an old one. A snapshot that shows the
//! same outline as the one before keeps its revision.

use std::collections::{HashMap, HashSet, VecDeque};
use std::hash::{DefaultHasher, Hash, Hasher};

use serde_json::{Value, json};

use crate::{Outcome, Request, Response, TabState, answer, tab_handle, truncate};
use myarc_workspace::MAX_TITLE_BYTES;

/// How long the browser waits for a snapshot before answering `timeout`.
/// Shorter than the host's 10 second reply timeout.
pub const SNAPSHOT_TIMEOUT_MS: u64 = 5_000;
/// Most accessibility nodes the browser asks each frame for.
pub const MAX_SNAPSHOT_NODES: usize = 5_000;
/// Most nodes [`outline`] reads; the rest are ignored and reported.
pub const MAX_INPUT_NODES: usize = 50_000;
/// Most lines in an outline.
pub const MAX_LINES: usize = 2_000;
/// Most bytes in an outline, 64 KiB.
pub const MAX_TEXT_BYTES: usize = 64 * 1024;
/// Longest name, value or text run, in characters, before it is cut.
pub const MAX_NAME_CHARS: usize = 200;
/// Longest link target shown, in characters.
pub const MAX_URL_CHARS: usize = 200;
/// Deepest indentation level; deeper nodes print at this level.
pub const MAX_INDENT: usize = 24;
/// Deepest tree level walked; deeper subtrees are left out and reported.
pub const MAX_TREE_DEPTH: usize = 256;
/// Documents whose latest references [`SnapshotStore`] keeps.
pub const MAX_STORED_DOCUMENTS: usize = 64;
/// Most nodes one document's numbering remembers. Past it the numbering
/// starts a new epoch: numbers go on from where they were, and references
/// from before turn stale.
pub const MAX_NUMBERED_NODES: usize = 50_000;
/// Largest reference number, the most a `[ref=eN]` can carry.
pub const MAX_REF_NUMBER: u32 = 999_999_999;

/// Check state of a node.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub enum Checked {
    #[default]
    No,
    Yes,
    Mixed,
}

/// One node of the accessibility tree as the browser collected it. `role` is
/// Chromium's role name, such as `textField` or `staticText`.
#[derive(Clone, Debug, Default, PartialEq, Eq)]
pub struct AxNode {
    pub id: i32,
    pub role: String,
    pub name: String,
    pub value: String,
    pub url: String,
    pub children: Vec<i32>,
    /// Heading level, or 0.
    pub level: u32,
    pub focusable: bool,
    pub clickable: bool,
    pub invisible: bool,
    pub ignored: bool,
    pub checked: Checked,
    /// `Some(true)` expanded, `Some(false)` collapsed, `None` neither.
    pub expanded: Option<bool>,
    pub disabled: bool,
    pub selected: bool,
    pub required: bool,
    /// A password field; its value is never shown.
    pub protected: bool,
    /// Text can be typed into it, as into a text field or an editable root.
    pub editable: bool,
    pub read_only: bool,
}

/// Bounds for one outline. [`Limits::default`] uses the constants above.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Limits {
    pub max_lines: usize,
    pub max_bytes: usize,
    pub max_name_chars: usize,
    pub max_indent: usize,
    pub max_depth: usize,
}

impl Default for Limits {
    fn default() -> Self {
        Self {
            max_lines: MAX_LINES,
            max_bytes: MAX_TEXT_BYTES,
            max_name_chars: MAX_NAME_CHARS,
            max_indent: MAX_INDENT,
            max_depth: MAX_TREE_DEPTH,
        }
    }
}

/// An outline and the node behind each reference, in output order: `refs`
/// holds the node IDs and `targets` what the interaction commands need to
/// know about each, including its number. `cut` says what was left out or
/// shortened, empty when nothing was.
#[derive(Clone, Debug, Default, PartialEq, Eq)]
pub struct Outline {
    pub text: String,
    pub refs: Vec<i32>,
    pub targets: Vec<RefTarget>,
    pub lines: usize,
    pub cut: Vec<String>,
}

/// A referenced node as a snapshot showed it. `node` is its accessibility
/// ID, which is the page's DOM node ID when positive, and `number` its
/// reference, 4 for `e4`. `head` is its line up to the reference and `tail`
/// the rest. `name` is the printed name and `state` each part of the tail
/// by kind, such as `("value", "\"a\"")`, so changes can say what changed.
#[derive(Clone, Debug, Default, PartialEq, Eq, Hash)]
pub struct RefTarget {
    pub node: i32,
    pub number: u32,
    /// Chromium's role name, such as `textField`.
    pub role: String,
    pub head: String,
    pub tail: String,
    pub name: String,
    pub state: Vec<(&'static str, String)>,
    pub editable: bool,
    pub read_only: bool,
    pub disabled: bool,
    pub focused: bool,
}

impl RefTarget {
    /// The line as printed.
    pub fn line(&self) -> String {
        format!("{} [ref=e{}]{}", self.head, self.number, self.tail)
    }
}

/// Reference numbers of one document: each node keeps its number, and new
/// nodes take the next one. Numbers are never handed out twice, so a number
/// below `next` belongs to a node seen before. Remembers at most
/// [`MAX_NUMBERED_NODES`] nodes; see [`RefNumbers::make_room`].
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct RefNumbers {
    numbers: HashMap<i32, u32>,
    next: u32,
    /// The first number of the current epoch. Lower numbers are stale.
    epoch_start: u32,
}

impl Default for RefNumbers {
    fn default() -> Self {
        Self {
            numbers: HashMap::new(),
            next: 1,
            epoch_start: 1,
        }
    }
}

impl RefNumbers {
    /// The number `node` has, or would get next.
    fn peek(&self, node: i32) -> u32 {
        self.numbers.get(&node).copied().unwrap_or(self.next)
    }

    /// The number of `node`, giving it the next one when it has none.
    fn assign(&mut self, node: i32) -> u32 {
        let next = &mut self.next;
        *self.numbers.entry(node).or_insert_with(|| {
            let number = *next;
            *next = next.saturating_add(1);
            number
        })
    }

    /// Makes room for `count` new nodes. When the map would grow past
    /// [`MAX_NUMBERED_NODES`], starts a new epoch: nodes get new numbers
    /// above every earlier one, and earlier references turn stale. Only if
    /// the numbers themselves would run out does numbering restart at 1.
    pub fn make_room(&mut self, count: usize) {
        let count_u32 = u32::try_from(count).unwrap_or(u32::MAX);
        if self.next.saturating_add(count_u32) > MAX_REF_NUMBER {
            *self = Self::default();
        } else if self.numbers.len().saturating_add(count) > MAX_NUMBERED_NODES {
            self.numbers.clear();
            self.epoch_start = self.next;
        }
    }

    /// Whether `number` was handed out in this epoch.
    fn known(&self, number: u32) -> bool {
        number >= self.epoch_start && number < self.next
    }

    /// Whether `number` comes from an epoch before this one.
    fn old_epoch(&self, number: u32) -> bool {
        number < self.epoch_start
    }

    /// How many nodes the numbering remembers.
    pub fn len(&self) -> usize {
        self.numbers.len()
    }

    pub fn is_empty(&self) -> bool {
        self.numbers.is_empty()
    }
}

/// Roles whose label text an outline drops when it repeats their name.
fn is_form_control(name: &str) -> bool {
    matches!(
        name,
        "textbox"
            | "searchbox"
            | "combobox"
            | "checkbox"
            | "radio"
            | "switch"
            | "slider"
            | "spinbutton"
            | "listbox"
    )
}

/// Whether a text line repeats the label of the form control printed right
/// before or after it, or around it, such as `text "Search"` next to
/// `searchbox "Search"` when `<label>Search <input></label>` wraps the
/// field. `control` is the control's printed role and name.
pub fn repeats_label(text: &str, control: Option<(&str, &str)>) -> bool {
    control.is_some_and(|(role, name)| is_form_control(role) && !name.is_empty() && text == name)
}

impl Outline {
    pub fn truncated(&self) -> bool {
        !self.cut.is_empty()
    }
}

/// How a role prints.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
enum Kind {
    /// Left out with its subtree, such as inline text boxes and list markers.
    Skip,
    /// Folds away; text on either side may join.
    Inline,
    /// Folds away, but text does not join across it, such as a paragraph.
    Block,
    Text,
    Break,
    /// A label element: folds away, and its text is dropped when a control
    /// already carries it as its name.
    Label,
    /// Prints under this name. When the name comes from its content, text
    /// inside it that repeats the name is dropped.
    Node(&'static str),
    /// Prints under this name only when it has one, else folds as a block.
    Named(&'static str),
}

fn kind_of(role: &str) -> Kind {
    use Kind::*;
    match role {
        "staticText" => Text,
        "lineBreak" => Break,
        "inlineTextBox" | "listMarker" | "caret" | "scrollBar" | "titleBar" | "imeCandidate"
        | "menuItemSeparator" | "splitter" => Skip,
        "none" | "abbr" | "emphasis" | "strong" | "mark" | "code" | "subscript" | "superscript"
        | "time" | "ruby" | "rubyAnnotation" | "contentDeletion" | "contentInsertion" | "term"
        | "definition" | "keyboard" | "legend" | "menuListPopup" | "rowGroup"
        | "layoutTableRow" | "layoutTableCell" => Inline,
        "labelText" => Label,
        "heading" => Node("heading"),
        "link" | "docBackLink" | "docBiblioRef" | "docGlossref" | "docNoteRef" => Node("link"),
        "button"
        | "toggleButton"
        | "popUpButton"
        | "disclosureTriangle"
        | "disclosureTriangleGrouped"
        | "colorWell"
        | "pdfActionableHighlight" => Node("button"),
        "checkBox" => Node("checkbox"),
        "radioButton" => Node("radio"),
        "switch" => Node("switch"),
        "textField" | "date" | "dateTime" | "inputTime" => Node("textbox"),
        "searchBox" => Node("searchbox"),
        "comboBoxSelect" | "comboBoxMenuButton" | "textFieldWithComboBox" => Node("combobox"),
        "listBox" => Node("listbox"),
        "listBoxOption" | "menuListOption" => Node("option"),
        "slider" => Node("slider"),
        "spinButton" => Node("spinbutton"),
        "meter" => Node("meter"),
        "progressIndicator" => Node("progressbar"),
        "menu" => Node("menu"),
        "menuBar" => Node("menubar"),
        "menuItem" => Node("menuitem"),
        "menuItemCheckBox" => Node("menuitemcheckbox"),
        "menuItemRadio" => Node("menuitemradio"),
        "tab" => Node("tab"),
        "tabList" => Node("tablist"),
        "tabPanel" => Node("tabpanel"),
        "tree" | "treeGrid" => Node("tree"),
        "treeItem" => Node("treeitem"),
        "toolbar" => Node("toolbar"),
        "radioGroup" => Node("radiogroup"),
        "table" | "grid" | "listGrid" => Node("table"),
        "row" => Node("row"),
        "cell" | "gridCell" => Node("cell"),
        "columnHeader" => Node("columnheader"),
        "rowHeader" => Node("rowheader"),
        "main" => Node("main"),
        "navigation" => Node("navigation"),
        "banner" => Node("banner"),
        "contentInfo" => Node("contentinfo"),
        "complementary" => Node("complementary"),
        "search" => Node("search"),
        "form" => Node("form"),
        "dialog" => Node("dialog"),
        "alertDialog" => Node("alertdialog"),
        "alert" => Node("alert"),
        "status" => Node("status"),
        "iframe" | "iframePresentational" => Node("iframe"),
        "math" | "mathMLMath" => Node("math"),
        "image" | "svgRoot" | "graphicsDocument" | "graphicsObject" | "graphicsSymbol"
        | "canvas" => Named("img"),
        "region" => Named("region"),
        "group" | "figure" => Named("group"),
        _ => Block,
    }
}

/// Roles that always get a reference, even when the page made them
/// unfocusable, such as a disabled button.
fn is_control(name: &str) -> bool {
    matches!(
        name,
        "link"
            | "button"
            | "checkbox"
            | "radio"
            | "switch"
            | "textbox"
            | "searchbox"
            | "combobox"
            | "slider"
            | "spinbutton"
            | "option"
            | "menuitem"
            | "menuitemcheckbox"
            | "menuitemradio"
            | "tab"
            | "treeitem"
    )
}

/// Roles whose name usually comes from the text inside them, so that text
/// would repeat the name. Containers such as a dialog keep their text.
fn named_by_content(name: &str) -> bool {
    is_control(name)
        || matches!(
            name,
            "heading" | "cell" | "columnheader" | "rowheader" | "img" | "row" | "tooltip"
        )
}

/// Roles that show their value.
fn shows_value(name: &str) -> bool {
    matches!(
        name,
        "textbox" | "searchbox" | "combobox" | "slider" | "spinbutton"
    )
}

fn is_root(role: &str) -> bool {
    matches!(role, "rootWebArea" | "webView" | "pdfRoot")
}

/// The role as printed for a node that has no role of its own here, such as
/// a clickable `div`. Unexpected characters fall back to `generic`.
fn fallback_role(role: &str) -> String {
    if role == "genericContainer" || role.is_empty() || role.len() > 32 {
        return String::from("generic");
    }
    if !role.bytes().all(|byte| byte.is_ascii_alphabetic()) {
        return String::from("generic");
    }
    role.to_ascii_lowercase()
}

/// Joins whitespace runs into single spaces, trims both ends and keeps at
/// most `max` characters. The flag is set when it cut.
pub fn collapse(text: &str, max: usize) -> (String, bool) {
    let mut out = String::new();
    let mut count = 0;
    let mut space = false;
    for c in text.chars() {
        if c.is_whitespace() {
            space = !out.is_empty();
            continue;
        }
        let needed = if space { 2 } else { 1 };
        if count + needed > max {
            return (out, true);
        }
        if space {
            out.push(' ');
            count += 1;
            space = false;
        }
        out.push(c);
        count += 1;
    }
    (out, false)
}

/// Writes `text` inside double quotes. Quotes and backslashes get a
/// backslash, and control, line separator and invisible format characters
/// become `\n`, `\t` or `\u{…}`, so nothing a page writes can end the quote,
/// start a new line, reorder what a reader sees or hide text from them.
pub fn quote(text: &str, cut: bool) -> String {
    let mut out = String::with_capacity(text.len() + 2);
    out.push('"');
    for c in text.chars() {
        match c {
            '"' => out.push_str("\\\""),
            '\\' => out.push_str("\\\\"),
            '\n' => out.push_str("\\n"),
            '\r' => out.push_str("\\r"),
            '\t' => out.push_str("\\t"),
            c if needs_escape(c) => out.push_str(&format!("\\u{{{:x}}}", c as u32)),
            c => out.push(c),
        }
    }
    if cut {
        out.push('…');
    }
    out.push('"');
    out
}

/// Control characters, line and paragraph separators, and every format
/// (Cf) character in Unicode 16: bidirectional marks, embeddings, overrides
/// and isolates, zero-width spaces and joiners, invisible operators and the
/// tag characters that can carry hidden ASCII.
pub(crate) fn needs_escape(c: char) -> bool {
    c.is_control()
        || matches!(
            c,
            '\u{ad}'
                | '\u{600}'..='\u{605}'
                | '\u{61c}'
                | '\u{6dd}'
                | '\u{70f}'
                | '\u{890}'..='\u{891}'
                | '\u{8e2}'
                | '\u{180e}'
                | '\u{200b}'..='\u{200f}'
                | '\u{2028}'..='\u{202e}'
                | '\u{2060}'..='\u{2064}'
                | '\u{2066}'..='\u{206f}'
                | '\u{feff}'
                | '\u{fff9}'..='\u{fffb}'
                | '\u{110bd}'
                | '\u{110cd}'
                | '\u{13430}'..='\u{1343f}'
                | '\u{1bca0}'..='\u{1bca3}'
                | '\u{1d173}'..='\u{1d17a}'
                | '\u{e0001}'
                | '\u{e0020}'..='\u{e007f}'
        )
}

/// `scheme://host[:port]` of an absolute URL, or `None`.
fn origin_of(url: &str) -> Option<&str> {
    let start = url.find("://")? + 3;
    let end = url[start..]
        .find(['/', '?', '#'])
        .map_or(url.len(), |end| start + end);
    (end > start).then(|| &url[..end])
}

/// A link target as printed: a path when it shares the page's origin, bare
/// when it is plain visible ASCII without brackets, quoted otherwise. A
/// quoted target goes through [`quote`] like page text, so a target such as
/// `/x?[ref=e1]` can't pass for a reference. The flag is set when it was cut.
fn link_target(url: &str, page_url: &str) -> (String, bool) {
    let mut shown = url;
    if let (Some(page), Some(link)) = (origin_of(page_url), origin_of(url))
        && page == link
    {
        shown = &url[link.len()..];
        if shown.is_empty() {
            shown = "/";
        }
    }
    let (shown, cut) = match shown.char_indices().nth(MAX_URL_CHARS) {
        Some((end, _)) => (&shown[..end], true),
        None => (shown, false),
    };
    let plain = !shown.is_empty()
        && shown
            .bytes()
            .all(|byte| byte.is_ascii_graphic() && !matches!(byte, b'"' | b'\\' | b'[' | b']'));
    if plain && !cut {
        (shown.to_owned(), false)
    } else {
        (quote(shown, cut), cut)
    }
}

struct Walk<'a> {
    nodes: &'a [AxNode],
    index: HashMap<i32, usize>,
    seen: Vec<bool>,
    focus: i32,
    page_url: &'a str,
    limits: Limits,
    /// Names of the controls, to drop label text that repeats one.
    control_names: HashSet<String>,
    text: String,
    lines: usize,
    refs: Vec<i32>,
    targets: Vec<RefTarget>,
    numbers: &'a mut RefNumbers,
    /// Text waiting to print, with its depth, so neighbors can join it.
    pending: Option<(usize, String, bool)>,
    /// Role and name of the last line, when it was a control.
    last_control: Option<(String, String)>,
    full: bool,
    hidden: usize,
    names_cut: usize,
    too_deep: usize,
}

impl Walk<'_> {
    fn node(&self, id: i32) -> Option<usize> {
        self.index.get(&id).copied()
    }

    fn emit(&mut self, depth: usize, line: &str) -> bool {
        if self.full {
            self.hidden += 1;
            return false;
        }
        let indent = depth.min(self.limits.max_indent) * 2;
        if self.lines + 1 > self.limits.max_lines
            || self.text.len() + indent + line.len() + 1 > self.limits.max_bytes
        {
            self.full = true;
            self.hidden += 1;
            return false;
        }
        self.text.extend(std::iter::repeat_n(' ', indent));
        self.text.push_str(line);
        self.text.push('\n');
        self.lines += 1;
        self.last_control = None;
        true
    }

    fn flush(&mut self) {
        self.flush_before(None);
    }

    /// Prints the waiting text, unless it repeats the label of the control
    /// printed just before or of `next`, the control about to print.
    fn flush_before(&mut self, next: Option<(&str, &str)>) {
        if let Some((depth, text, cut)) = self.pending.take() {
            let before = self
                .last_control
                .as_ref()
                .map(|(role, name)| (role.as_str(), name.as_str()));
            if !cut && (repeats_label(&text, before) || repeats_label(&text, next)) {
                return;
            }
            if cut {
                self.names_cut += 1;
            }
            let line = format!("text {}", quote(&text, cut));
            self.emit(depth, &line);
        }
    }

    fn add_text(&mut self, depth: usize, text: &str) {
        if let Some((pending_depth, pending, cut)) = &mut self.pending
            && *pending_depth == depth
        {
            if *cut {
                return;
            }
            let (joined, now_cut) =
                collapse(&format!("{pending} {text}"), self.limits.max_name_chars);
            *pending = joined;
            *cut = now_cut;
            return;
        }
        self.flush();
        let (text, cut) = collapse(text, self.limits.max_name_chars);
        self.pending = Some((depth, text, cut));
    }

    /// Text of a subtree, joined and collapsed, up to the name limit.
    fn text_of(&self, index: usize, out: &mut String, budget: &mut usize) {
        if *budget == 0 {
            return;
        }
        *budget -= 1;
        let node = &self.nodes[index];
        if node.role == "staticText" {
            out.push(' ');
            out.push_str(&node.name);
            return;
        }
        for child in &node.children {
            if out.len() > self.limits.max_name_chars * 4 {
                return;
            }
            if let Some(child) = self.node(*child) {
                self.text_of(child, out, budget);
            }
        }
    }

    fn visit(&mut self, index: usize, depth: usize, level: usize, repeats: &[String]) {
        if self.seen[index] {
            return;
        }
        self.seen[index] = true;
        if level > self.limits.max_depth {
            self.too_deep += 1;
            return;
        }
        let node = &self.nodes[index];
        let kind = kind_of(&node.role);
        if kind == Kind::Skip {
            return;
        }
        // Chromium marks the options of a closed native select invisible,
        // but an agent needs them to choose one.
        let invisible = node.invisible && node.role != "menuListOption";
        if node.ignored || invisible || is_root(&node.role) {
            self.children(index, depth, level, repeats);
            return;
        }
        let (name, name_cut) = collapse(&node.name, self.limits.max_name_chars);
        let printed = match kind {
            Kind::Text => {
                if !name.is_empty() && !repeats.iter().any(|seen| seen.contains(&name)) {
                    self.add_text(depth, &name);
                }
                return;
            }
            Kind::Break => {
                if let Some((pending_depth, _, _)) = &self.pending
                    && *pending_depth == depth
                {
                    self.flush();
                }
                return;
            }
            Kind::Node(printed) => Some(printed),
            Kind::Named(printed) if !name.is_empty() => Some(printed),
            _ => None,
        };
        // Options of a native select are chosen through the select itself,
        // and a label passes clicks to its control.
        let interactive = kind != Kind::Label
            && node.role != "menuListOption"
            && (printed.is_some_and(is_control) || node.focusable || node.clickable);
        if printed.is_none() && !interactive {
            if kind == Kind::Label {
                let mut text = String::new();
                let mut budget = 64;
                self.text_of(index, &mut text, &mut budget);
                let (text, _) = collapse(&text, self.limits.max_name_chars);
                if !text.is_empty() && self.control_names.contains(&text) {
                    let mut repeats = repeats.to_vec();
                    repeats.push(text);
                    self.children(index, depth, level, &repeats);
                    return;
                }
            }
            if kind != Kind::Inline {
                self.flush();
            }
            self.children(index, depth, level, repeats);
            if kind != Kind::Inline {
                self.flush();
            }
            return;
        }
        let role = match printed {
            Some(printed) => printed.to_owned(),
            None => fallback_role(&node.role),
        };
        self.flush_before(Some((&role, &name)));
        let mut head = role.clone();
        // A row's name repeats its cells.
        let (name, name_cut) = if role == "row" {
            (String::new(), false)
        } else {
            (name, name_cut)
        };
        if !name.is_empty() {
            head.push(' ');
            head.push_str(&quote(&name, name_cut));
        }
        let reference = interactive.then(|| self.numbers.peek(node.id));
        let mut state: Vec<(&'static str, String)> = Vec::new();
        if role == "heading" && node.level > 0 {
            state.push(("level", format!(" [level={}]", node.level.min(9))));
        }
        match node.checked {
            Checked::Yes => state.push(("checked", String::from(" [checked]"))),
            Checked::Mixed => state.push(("checked", String::from(" [checked=mixed]"))),
            Checked::No => {}
        }
        match node.expanded {
            Some(true) => state.push(("expanded", String::from(" [expanded]"))),
            Some(false) => state.push(("expanded", String::from(" [collapsed]"))),
            None => {}
        }
        for (on, kind) in [
            (node.selected, "selected"),
            (node.required, "required"),
            (node.disabled, "disabled"),
            (node.id == self.focus, "focused"),
        ] {
            if on {
                state.push((kind, format!(" [{kind}]")));
            }
        }
        let mut value_cut = false;
        if shows_value(&role) && !node.protected {
            let (value, cut) = collapse(&node.value, self.limits.max_name_chars);
            if !value.is_empty() || role == "textbox" || role == "searchbox" {
                state.push(("value", format!(" value={}", quote(&value, cut))));
                value_cut = cut;
            }
        }
        let mut url_cut = false;
        if role == "link" && !node.url.is_empty() {
            let (target, cut) = link_target(&node.url, self.page_url);
            state.push(("href", format!(" -> {target}")));
            url_cut = cut;
        }
        let tail: String = state.iter().map(|(_, part)| part.as_str()).collect();
        let line = match reference {
            Some(number) => format!("{head} [ref=e{number}]{tail}"),
            None => format!("{head}{tail}"),
        };
        if self.emit(depth, &line) {
            if reference.is_some() {
                let number = self.numbers.assign(node.id);
                self.refs.push(node.id);
                self.targets.push(RefTarget {
                    node: node.id,
                    number,
                    role: node.role.clone(),
                    head,
                    tail,
                    name: name.clone(),
                    state,
                    editable: node.editable,
                    read_only: node.read_only,
                    disabled: node.disabled,
                    focused: node.id == self.focus,
                });
            }
            if is_form_control(&role) {
                self.last_control = Some((role.clone(), name.clone()));
            }
            self.names_cut += usize::from(name_cut) + usize::from(value_cut) + usize::from(url_cut);
        }
        let mut repeats = repeats.to_vec();
        if !name.is_empty() && named_by_content(&role) {
            repeats.push(name);
        }
        if shows_value(&role) && !node.value.is_empty() {
            repeats.push(collapse(&node.value, self.limits.max_name_chars).0);
        }
        self.children(index, depth + 1, level, &repeats);
        self.flush();
    }

    fn children(&mut self, index: usize, depth: usize, level: usize, repeats: &[String]) {
        let children = &self.nodes[index].children;
        for child in children {
            if let Some(child) = self.node(*child) {
                self.visit(child, depth, level + 1, repeats);
            }
        }
    }
}

/// Writes the outline of the tree under `root`, numbering references from
/// e1 in output order. `focus` is the focused node, and `page_url` turns
/// same-origin link targets into paths. Never panics on malformed input:
/// unknown children, repeated IDs and cycles are skipped.
pub fn outline(
    nodes: &[AxNode],
    root: i32,
    focus: i32,
    page_url: &str,
    limits: &Limits,
) -> Outline {
    outline_numbered(
        nodes,
        root,
        focus,
        page_url,
        limits,
        &mut RefNumbers::default(),
    )
}

/// Like [`outline`], with reference numbers from `numbers`, the numbering
/// of the page's document, which learns the nodes that are new.
pub fn outline_numbered(
    nodes: &[AxNode],
    root: i32,
    focus: i32,
    page_url: &str,
    limits: &Limits,
    numbers: &mut RefNumbers,
) -> Outline {
    numbers.make_room(limits.max_lines);
    let ignored = nodes.len().saturating_sub(MAX_INPUT_NODES);
    let nodes = &nodes[..nodes.len().min(MAX_INPUT_NODES)];
    let mut index = HashMap::with_capacity(nodes.len());
    for (position, node) in nodes.iter().enumerate() {
        index.entry(node.id).or_insert(position);
    }
    let control_names = nodes
        .iter()
        .filter(|node| matches!(kind_of(&node.role), Kind::Node(role) if is_control(role)))
        .map(|node| collapse(&node.name, limits.max_name_chars).0)
        .filter(|name| !name.is_empty())
        .collect();
    let mut walk = Walk {
        nodes,
        index,
        seen: vec![false; nodes.len()],
        focus,
        page_url,
        limits: *limits,
        control_names,
        text: String::new(),
        lines: 0,
        refs: Vec::new(),
        targets: Vec::new(),
        numbers,
        pending: None,
        last_control: None,
        full: false,
        hidden: 0,
        names_cut: 0,
        too_deep: 0,
    };
    if let Some(root) = walk.node(root) {
        walk.visit(root, 0, 0, &[]);
        walk.flush();
    }
    let mut cut = Vec::new();
    if walk.full {
        cut.push(format!(
            "stopped at {} lines or {} KiB; {} more nodes not shown",
            limits.max_lines,
            limits.max_bytes / 1024,
            walk.hidden
        ));
    }
    if walk.names_cut > 0 {
        cut.push(format!(
            "{} names, values, texts or links cut to {} characters",
            walk.names_cut, limits.max_name_chars
        ));
    }
    if walk.too_deep > 0 {
        cut.push(format!(
            "{} subtrees deeper than {} levels left out",
            walk.too_deep, limits.max_depth
        ));
    }
    if ignored > 0 {
        cut.push(format!(
            "{ignored} nodes past the first {MAX_INPUT_NODES} ignored"
        ));
    }
    Outline {
        text: walk.text,
        refs: walk.refs,
        targets: walk.targets,
        lines: walk.lines,
        cut,
    }
}

/// The revision string of the `count`th distinct snapshot of `document`.
fn revision(document: u64, count: u64) -> String {
    format!("{document}.{count}")
}

#[derive(Clone, Debug, PartialEq, Eq)]
struct Stored {
    document: u64,
    count: u64,
    /// Hash of what the latest snapshot showed; an equal one keeps `count`.
    hash: u64,
    /// An action took the references, so the revision is stale until the
    /// next snapshot or [`SnapshotStore::put_back`].
    taken: bool,
    refs: Vec<RefTarget>,
    numbers: RefNumbers,
}

/// The numbering and the references of the latest snapshot of each recent
/// document. The browser numbers each main document it snapshots, so a
/// navigation starts a new entry, its references start again at e1 and the
/// old revision can't resolve on the new page. Keeps
/// [`MAX_STORED_DOCUMENTS`], dropping the oldest.
#[derive(Clone, Debug, Default, PartialEq, Eq)]
pub struct SnapshotStore {
    entries: VecDeque<Stored>,
}

/// The references an action took from the store, so its answer can compare
/// them with the next snapshot, or [`SnapshotStore::put_back`] can restore
/// them when the action never ran.
#[derive(Clone, Debug, Default, PartialEq, Eq)]
pub struct Taken {
    pub document: u64,
    count: u64,
    pub refs: Vec<RefTarget>,
}

fn hash_of(value: &impl Hash) -> u64 {
    let mut hasher = DefaultHasher::new();
    value.hash(&mut hasher);
    hasher.finish()
}

impl SnapshotStore {
    pub const fn new() -> Self {
        Self {
            entries: VecDeque::new(),
        }
    }

    /// Numbers the nodes `refs` in that order with the numbering of
    /// `document`, keeps them as its latest snapshot and returns the
    /// revision. Each target carries only its node ID and number.
    pub fn record(&mut self, document: u64, refs: Vec<i32>) -> String {
        let mut numbers = self.numbers(document);
        numbers.make_room(refs.len());
        let targets: Vec<RefTarget> = refs
            .into_iter()
            .map(|node| RefTarget {
                node,
                number: numbers.assign(node),
                ..RefTarget::default()
            })
            .collect();
        let hash = hash_of(&targets);
        self.record_numbered(document, numbers, targets, hash)
    }

    /// The numbering of `document` so far, taken out of the store until
    /// [`SnapshotStore::record_numbered`] puts it back. A new document
    /// starts at e1.
    pub fn numbers(&mut self, document: u64) -> RefNumbers {
        self.entries
            .iter_mut()
            .find(|e| e.document == document)
            .map(|entry| std::mem::take(&mut entry.numbers))
            .unwrap_or_default()
    }

    /// Keeps `refs`, numbered by `numbers`, as the latest snapshot of
    /// `document` and returns its revision. The revision stays the same
    /// when `hash`, a hash of what the snapshot shows, equals the latest
    /// one's and no action took its references since; else it moves on by
    /// one.
    pub fn record_numbered(
        &mut self,
        document: u64,
        numbers: RefNumbers,
        refs: Vec<RefTarget>,
        hash: u64,
    ) -> String {
        let count = match self.entries.iter().position(|e| e.document == document) {
            Some(position) => self.entries.remove(position).map_or(1, |old| {
                if old.taken || old.hash != hash {
                    old.count.saturating_add(1)
                } else {
                    old.count
                }
            }),
            None => 1,
        };
        self.entries.push_back(Stored {
            document,
            count,
            hash,
            taken: false,
            refs,
            numbers,
        });
        while self.entries.len() > MAX_STORED_DOCUMENTS {
            self.entries.pop_front();
        }
        revision(document, count)
    }

    /// The latest snapshot of `document`, or `stale` when `revision_text`
    /// is not its revision or an action took its references.
    fn latest(&self, document: u64, revision_text: &str) -> Result<&Stored, Outcome> {
        let Some(entry) = self.entries.iter().find(|e| e.document == document) else {
            return Err(Outcome::Stale {
                reason: format!("The page changed since that snapshot; {AGAIN}"),
            });
        };
        if entry.taken || revision(entry.document, entry.count) != revision_text {
            return Err(Outcome::Stale {
                reason: format!(
                    "Revision {:?} is not the latest snapshot of this page; {AGAIN}",
                    crate::bounded(revision_text)
                ),
            });
        }
        Ok(entry)
    }

    /// The node behind `element`, such as `e4`, in the latest snapshot of
    /// `document`. `stale` when `revision` is not that snapshot's, for
    /// example after a navigation or a newer snapshot, and when the node
    /// behind `element` left the page.
    pub fn resolve(
        &self,
        document: u64,
        revision_text: &str,
        element: &str,
    ) -> Result<i32, Outcome> {
        self.target(document, revision_text, element)
            .map(|target| target.node)
    }

    /// Like [`SnapshotStore::resolve`], with what the snapshot showed.
    pub fn target(
        &self,
        document: u64,
        revision_text: &str,
        element: &str,
    ) -> Result<&RefTarget, Outcome> {
        let entry = self.latest(document, revision_text)?;
        let number = parse_ref(element).and_then(|number| u32::try_from(number).ok());
        if let Some(target) =
            number.and_then(|number| entry.refs.iter().find(|target| target.number == number))
        {
            return Ok(target);
        }
        let element = crate::bounded(element);
        match number {
            Some(number) if entry.numbers.known(number) => Err(Outcome::Stale {
                reason: format!("Element {element} is no longer on the page; {AGAIN}"),
            }),
            Some(number) if entry.numbers.old_epoch(number) => Err(Outcome::Stale {
                reason: format!(
                    "Reference {element:?} is from before this page renumbered its elements; {AGAIN}"
                ),
            }),
            _ => Err(Outcome::Invalid {
                reason: format!(
                    "Reference {element:?} is not in snapshot {}; use a [ref=eN] from it",
                    crate::bounded(revision_text)
                ),
            }),
        }
    }

    /// Takes the references of `revision_text`, the latest snapshot of
    /// `document`, so that revision turns stale: once an action starts, the
    /// page may differ from what it showed. The numbering stays.
    pub fn take(&mut self, document: u64, revision_text: &str) -> Result<Taken, Outcome> {
        self.latest(document, revision_text)?;
        let entry = self
            .entries
            .iter_mut()
            .find(|e| e.document == document)
            .ok_or_else(|| Outcome::Stale {
                reason: format!("The page changed since that snapshot; {AGAIN}"),
            })?;
        entry.taken = true;
        Ok(Taken {
            document,
            count: entry.count,
            refs: std::mem::take(&mut entry.refs),
        })
    }

    /// Restores references taken by an action that never ran, unless a
    /// newer snapshot of the document came in since.
    pub fn put_back(&mut self, taken: Taken) {
        if let Some(entry) = self
            .entries
            .iter_mut()
            .find(|e| e.document == taken.document)
            && entry.taken
            && entry.count == taken.count
        {
            entry.taken = false;
            entry.refs = taken.refs;
        }
    }
}

/// How stale snapshot reasons end, so clients can swap in their own wording.
pub const AGAIN: &str = "run page.snapshot again and use its references";

/// The number in a reference such as `e4`.
pub(crate) fn parse_ref(element: &str) -> Option<usize> {
    element
        .strip_prefix('e')
        .filter(|digits| {
            !digits.is_empty()
                && digits.len() <= 9
                && !digits.starts_with('0')
                && digits.bytes().all(|byte| byte.is_ascii_digit())
        })
        .and_then(|digits| digits.parse::<usize>().ok())
}

/// A page the browser snapshotted. `document` numbers its main document;
/// `source_truncated` says Chromium stopped at [`MAX_SNAPSHOT_NODES`].
#[derive(Clone, Debug, Default, PartialEq, Eq)]
pub struct SnapshotPage {
    pub tab: TabState,
    pub document: u64,
    pub root: i32,
    pub focus: i32,
    pub source_truncated: bool,
    pub nodes: Vec<AxNode>,
}

/// How the browser finished a `page.snapshot`.
#[derive(Clone, Debug, PartialEq)]
pub enum SnapshotResult {
    Done(SnapshotPage),
    Failed(Outcome),
}

/// The answer to `page.snapshot`: `{tab, url, title, revision, loading,
/// truncated, text}`, plus `cut` naming what was left out when `truncated`.
/// Records the references in `store`; the revision moves on only when the
/// outline changed. An open dialog adds `dialog`; one that holds the page
/// leaves `text` empty and `revision` out, since no outline can be read.
pub fn snapshot_response(
    req: &Request,
    result: SnapshotResult,
    store: &mut SnapshotStore,
) -> Response {
    let page = match result {
        SnapshotResult::Done(page) => page,
        SnapshotResult::Failed(outcome) => return answer(req, outcome),
    };
    if page.tab.dialog.as_ref().is_some_and(|open| open.blocking) {
        let mut data = json!({
            "tab": tab_handle(page.tab.item),
            "url": truncate(&page.tab.url, crate::MAX_URL_LENGTH),
            "title": truncate(&page.tab.title, MAX_TITLE_BYTES),
            "loading": page.tab.loading,
            "truncated": false,
            "text": "",
        });
        crate::actions::add_dialog(&mut data, &page.tab);
        return answer(req, Outcome::Success { data });
    }
    let (mut data, _) = record_page(&page, store);
    crate::actions::add_dialog(&mut data, &page.tab);
    answer(req, Outcome::Success { data })
}

/// Formats `page` with its document's numbering, records its references in
/// `store` and returns the `page.snapshot` data with the new references.
pub(crate) fn record_page(
    page: &SnapshotPage,
    store: &mut SnapshotStore,
) -> (Value, Vec<RefTarget>) {
    let mut numbers = store.numbers(page.document);
    let outline = outline_numbered(
        &page.nodes,
        page.root,
        page.focus,
        &page.tab.url,
        &Limits::default(),
        &mut numbers,
    );
    let mut cut = outline.cut;
    if page.source_truncated {
        cut.insert(
            0,
            format!(
                "the page has more than {MAX_SNAPSHOT_NODES} accessibility nodes; Chromium stopped there"
            ),
        );
    }
    let targets = outline.targets;
    let url = truncate(&page.tab.url, crate::MAX_URL_LENGTH);
    let title = truncate(&page.tab.title, MAX_TITLE_BYTES);
    let hash = hash_of(&(&outline.text, &targets, &cut, &url, &title));
    let revision = store.record_numbered(page.document, numbers, targets.clone(), hash);
    let mut data = json!({
        "tab": tab_handle(page.tab.item),
        "url": url,
        "title": title,
        "revision": revision,
        "loading": page.tab.loading,
        "truncated": !cut.is_empty(),
        "text": outline.text,
    });
    if !cut.is_empty() {
        data["cut"] = json!(cut.join("; "));
    }
    (data, targets)
}
