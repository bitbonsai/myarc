//! `page.dialog`: answer the `alert`, `confirm` or `prompt` a page has open.
//!
//! A page's script stops at `confirm()` and `prompt()` until someone answers,
//! and so does everything that needs the page. The browser reports the open
//! dialog with each [`TabState`](crate::TabState), so every answer about the
//! tab can carry it as `dialog`. A `blocking` dialog holds the page's script:
//! `page.snapshot` then answers with the dialog alone, and commands that need
//! the page answer [`blocked`] at once instead of running into a timeout.
//!
//! The message is page text: untrusted, bounded and quoted in reasons.

use serde_json::{Value, json};

use crate::snapshot::quote;
use crate::{Outcome, truncate};

/// Longest dialog message and default text in an answer.
pub const MAX_DIALOG_MESSAGE_BYTES: usize = 8 * 1024;
/// Longest text `page.dialog` types into a prompt.
pub const MAX_DIALOG_TEXT_BYTES: usize = 4 * 1024;
/// Most of the message a [`blocked`] reason quotes.
const MAX_REASON_MESSAGE_BYTES: usize = 200;

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum DialogKind {
    Alert,
    Confirm,
    Prompt,
}

impl DialogKind {
    pub fn as_str(self) -> &'static str {
        match self {
            Self::Alert => "alert",
            Self::Confirm => "confirm",
            Self::Prompt => "prompt",
        }
    }
}

/// The JavaScript dialog a tab has open.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct PageDialog {
    pub kind: DialogKind,
    pub message: String,
    /// The text a prompt starts with; empty for the other kinds.
    pub default_text: String,
    /// The page's script waits for the answer. False for an alert the
    /// browser let the page run past because its tab is in the background.
    pub blocking: bool,
}

/// `{type, message, blocking}`, plus `default_text` for a prompt.
pub fn dialog_json(dialog: &PageDialog) -> Value {
    let mut data = json!({
        "type": dialog.kind.as_str(),
        "message": truncate(&dialog.message, MAX_DIALOG_MESSAGE_BYTES),
        "blocking": dialog.blocking,
    });
    if dialog.kind == DialogKind::Prompt {
        data["default_text"] = json!(truncate(&dialog.default_text, MAX_DIALOG_MESSAGE_BYTES));
    }
    data
}

/// The answer to a command that needs a page `dialog` is holding.
pub fn blocked(dialog: &PageDialog) -> Outcome {
    let shown = truncate(&dialog.message, MAX_REASON_MESSAGE_BYTES);
    Outcome::Invalid {
        reason: format!(
            "The page is waiting on {} dialog {}; answer it with page.dialog first",
            match dialog.kind {
                DialogKind::Alert => "an alert",
                DialogKind::Confirm => "a confirm",
                DialogKind::Prompt => "a prompt",
            },
            quote(shown, shown.len() < dialog.message.len())
        ),
    }
}

/// Checks the text for a prompt: bounded, on one line, as its field is.
pub fn check_dialog_text(text: &str) -> Result<(), String> {
    if text.chars().any(char::is_control) {
        return Err(String::from(
            "Parameter text contains control characters; a prompt takes one line of text",
        ));
    }
    Ok(())
}
