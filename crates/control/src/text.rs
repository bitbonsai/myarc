//! `page.text`: the full text of a page, or of one node's subtree, read from
//! the same accessibility tree [`page.snapshot`](crate::snapshot) formats.
//!
//! The outline cuts every name, value and text run at
//! [`MAX_NAME_CHARS`](crate::snapshot::MAX_NAME_CHARS) characters, which is
//! right for picking a `[ref=eN]` and useless for reading a JSON response, an
//! article or a table. This command hands over the text itself: the text runs
//! of the tree in order, one per line, and the value of each text field, with
//! no JavaScript evaluation, no debugging port and no second traversal by the
//! page.
//!
//! With `revision` and `ref`, it reads the node behind a reference of the
//! latest snapshot. [`SnapshotStore`] checks both, so a reference from an old
//! snapshot answers `stale`, exactly as the interaction commands do.
//!
//! Text is page content and can be large, so an answer carries at most
//! [`MAX_TEXT_BYTES`] of it, and at most [`MAX_ESCAPED_BYTES`] once quotes,
//! newlines and control characters are escaped for JSON, which keeps the
//! reply inside one 1 MiB IPC frame. `offset` and `limit` choose the window
//! and the answer always says `total_bytes`, `truncated` and `next_offset`, so
//! a reader continues rather than guessing what was left out.

use std::collections::HashMap;

use serde_json::json;

use crate::snapshot::{
    AGAIN, AxNode, MAX_SNAPSHOT_NODES, SnapshotResult, SnapshotStore, needs_escape,
};
use crate::{Outcome, Request, Response, answer, bounded, tab_handle, truncate};
use myarc_workspace::{ItemId, MAX_TITLE_BYTES};

/// Most text one answer carries, 512 KiB.
pub const MAX_TEXT_BYTES: usize = 512 * 1024;
/// Most bytes the text may take once escaped for JSON. It bounds the reply
/// frame, which the IPC host limits to 1 MiB.
pub const MAX_ESCAPED_BYTES: usize = 512 * 1024;
/// Most text collected from one page before the browser stops reading, so a
/// hostile page can't make the answer work on unbounded text.
pub const MAX_COLLECT_BYTES: usize = 4 * 1024 * 1024;
/// Largest `offset` a request may name. Text past this is past the end of
/// what the browser collects.
pub const MAX_TEXT_OFFSET: usize = MAX_COLLECT_BYTES;

/// A `page.text` request that passed its checks. `target` is `Some` to read
/// one node's subtree, `None` to read the whole page.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct TextQuery {
    pub item: ItemId,
    pub target: Option<TextTarget>,
    /// Byte offset the window starts at.
    pub offset: usize,
    /// Most bytes of text the answer carries.
    pub limit: usize,
}

/// The node a `page.text` reads, named the way the interaction commands name
/// one: a reference from the latest snapshot of the tab's document.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct TextTarget {
    pub revision: String,
    pub element: String,
}

/// Roles whose value is content a reader wants, such as a text field's text.
fn shows_value(role: &str) -> bool {
    matches!(
        role,
        "textField"
            | "searchBox"
            | "comboBoxSelect"
            | "comboBoxMenuButton"
            | "textFieldWithComboBox"
    )
}

/// Appends `line` to `out` after a newline, unless it is empty.
fn push_line(out: &mut String, line: &str) {
    if line.is_empty() {
        return;
    }
    if !out.is_empty() && !out.ends_with('\n') {
        out.push('\n');
    }
    out.push_str(line);
}

/// The text of the tree under the node at `start`, in tree order: one line
/// per text run, plus the value of each text field. A hidden subtree is page
/// content the reader can't see and is left out; ignored nodes only wrap
/// content, so their children are read. The flag says the text stopped at
/// [`MAX_COLLECT_BYTES`]; never panics on malformed input, since unknown
/// children, repeated IDs and cycles are skipped.
pub fn collect(nodes: &[AxNode], start: usize) -> (String, bool) {
    let mut index = HashMap::with_capacity(nodes.len());
    for (position, node) in nodes.iter().enumerate() {
        index.entry(node.id).or_insert(position);
    }
    let mut out = String::new();
    let mut seen = vec![false; nodes.len()];
    let mut stack = vec![start];
    let mut cut = false;
    while let Some(position) = stack.pop() {
        let Some(node) = nodes.get(position) else {
            continue;
        };
        if std::mem::replace(&mut seen[position], true) {
            continue;
        }
        if node.invisible {
            continue;
        }
        let line = if node.role == "staticText" {
            node.name.as_str()
        } else if shows_value(&node.role) && !node.protected {
            node.value.as_str()
        } else {
            ""
        };
        if !line.is_empty() {
            if out.len() + line.len() + 1 > MAX_COLLECT_BYTES {
                cut = true;
                break;
            }
            push_line(&mut out, line);
            continue;
        }
        for child in node.children.iter().rev() {
            if let Some(&child) = index.get(child) {
                stack.push(child);
            }
        }
    }
    (out, cut)
}

/// The text of the node at `start`. A node that carries its own text, such
/// as an image or a button whose children the tree folds away, falls back to
/// its name once its subtree has none.
fn collect_node(nodes: &[AxNode], start: usize) -> (String, bool) {
    let (text, cut) = collect(nodes, start);
    if text.is_empty()
        && let Some(node) = nodes.get(start)
    {
        return (node.name.clone(), cut);
    }
    (text, cut)
}

/// Bytes `c` takes once [`quote`](crate::snapshot::quote) escapes it.
fn escaped_len(c: char) -> usize {
    match c {
        '"' | '\\' | '\n' | '\r' | '\t' => 2,
        c if needs_escape(c) => {
            let digits = (u32::BITS - (c as u32).leading_zeros()).div_ceil(4).max(1) as usize;
            "\\u{".len() + digits + "}".len()
        }
        c => c.len_utf8(),
    }
}

/// The window of `text` at byte `offset`: at most `limit` bytes, at most
/// [`MAX_ESCAPED_BYTES`] once escaped for JSON, and cut on a character
/// boundary so a reader can paste it back. Returns the text, the offset it
/// started at, which is lower than `offset` when that fell inside a
/// character, and the bytes it holds.
fn window(text: &str, offset: usize, limit: usize) -> (String, usize, usize) {
    let mut start = offset.min(text.len());
    while !text.is_char_boundary(start) {
        start -= 1;
    }
    let mut end = start;
    let mut escaped = 0;
    for c in text[start..].chars() {
        let width = c.len_utf8();
        if end - start + width > limit {
            break;
        }
        escaped += escaped_len(c);
        if escaped > MAX_ESCAPED_BYTES {
            break;
        }
        end += width;
    }
    // A reader always moves forward: when the limit is shorter than the next
    // character, the window holds that character, one to three bytes more.
    if end == start
        && let Some(c) = text[start..].chars().next()
    {
        end += c.len_utf8();
    }
    (text[start..end].to_owned(), start, end - start)
}

/// How the browser finished a `page.text`: the tree it would format for
/// `page.snapshot`, or why it could not.
pub fn text_response(
    req: &Request,
    query: &TextQuery,
    result: SnapshotResult,
    store: &SnapshotStore,
) -> Response {
    let page = match result {
        SnapshotResult::Done(page) => page,
        SnapshotResult::Failed(outcome) => return answer(req, outcome),
    };
    let mut cut = Vec::new();
    if page.source_truncated {
        cut.push(format!(
            "the page has more than {MAX_SNAPSHOT_NODES} accessibility nodes; Chromium stopped there"
        ));
    }
    let (text, collected_cut) = match &query.target {
        None => {
            let root = page
                .nodes
                .iter()
                .position(|node| node.id == page.root)
                .unwrap_or(0);
            collect(&page.nodes, root)
        }
        Some(target) => {
            let node = match store.resolve(page.document, &target.revision, &target.element) {
                Ok(node) => node,
                Err(outcome) => return answer(req, outcome),
            };
            let Some(position) = page.nodes.iter().position(|shown| shown.id == node) else {
                return answer(
                    req,
                    Outcome::Stale {
                        reason: format!(
                            "The node behind {:?} is no longer on the page; {AGAIN}",
                            bounded(&target.element)
                        ),
                    },
                );
            };
            collect_node(&page.nodes, position)
        }
    };
    if collected_cut {
        cut.push(format!(
            "text stopped after {} KiB, the collection limit",
            MAX_COLLECT_BYTES / 1024
        ));
    }
    let total = text.len();
    if query.offset > total {
        return answer(
            req,
            Outcome::Invalid {
                reason: format!(
                    "offset {} is past the end of the text ({total} bytes); omit offset or use one at most {total}",
                    query.offset
                ),
            },
        );
    }
    if query.limit == 0 {
        return answer(
            req,
            Outcome::Invalid {
                reason: String::from(
                    "limit must be at least 1 byte; omit it to read up to 512 KiB",
                ),
            },
        );
    }
    let (slice, offset, returned) = window(&text, query.offset, query.limit);
    let truncated = offset + returned < total;
    let mut data = json!({
        "tab": tab_handle(page.tab.item),
        "url": truncate(&page.tab.url, crate::MAX_URL_LENGTH),
        "title": truncate(&page.tab.title, MAX_TITLE_BYTES),
        "text": slice,
        "total_bytes": total,
        "offset": offset,
        "returned_bytes": returned,
        "truncated": truncated,
    });
    if truncated {
        data["next_offset"] = json!(offset + returned);
    }
    if let Some(target) = &query.target {
        data["ref"] = json!(bounded(&target.element));
    }
    if !cut.is_empty() {
        data["cut"] = json!(cut.join("; "));
    }
    answer(req, Outcome::Success { data })
}
