//! Welcome rules (docs/ONBOARDING.md, .plans/2026-11-19-welcome-tour.md).
//!
//! Pure: takes the saved welcome record and one event and returns the next record
//! plus the effect the browser should run. Holds no timers and calls nothing. The
//! caller saves the returned record before it runs the effect, so a choice made just
//! before a kill is there on relaunch.
//!
//! The record is untrusted text from a Local State pref. Anything that fails to decode
//! reads as `Complete`, so a damaged file never traps someone in the welcome.

use crate::{MAX_SPACES, SpaceId};

/// Record format version `encode` writes. A newer version reads as unreadable.
pub const TOUR_VERSION: u32 = 2;
/// The version that also saved the coach-mark tour's practice steps. `decode` still
/// reads it, so an import receipt survives, and a record caught mid-tour reads as
/// `Complete` with no card.
const LEGACY_VERSION: u32 = 1;
/// Largest record `decode` reads, in bytes. A full record is well under this.
pub const MAX_RECORD_BYTES: usize = 2048;
/// Longest import receipt hash, in lowercase hex characters.
pub const MAX_HASH_BYTES: usize = 128;

/// Where the welcome is.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum TourState {
    Welcome,
    /// The import dialog is open. Never resumed: the dialog closes with its window.
    Importing,
    Reveal,
    Complete,
}

/// What an import committed, saved before the reveal starts so resume never offers
/// the same export again.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct ImportReceipt {
    /// Lowercase hex hash of the export's content.
    pub content_hash: String,
    /// Spaces the commit created or merged into.
    pub space_ids: Vec<SpaceId>,
}

impl ImportReceipt {
    fn valid(&self) -> bool {
        !self.content_hash.is_empty()
            && self.content_hash.len() <= MAX_HASH_BYTES
            && self
                .content_hash
                .bytes()
                .all(|byte| byte.is_ascii_digit() || (b'a'..=b'f').contains(&byte))
            && self.space_ids.len() <= MAX_SPACES
            && self.space_ids.iter().all(|id| *id != 0)
    }
}

/// The saved welcome, one per install.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct TourRecord {
    pub state: TourState,
    pub receipt: Option<ImportReceipt>,
}

impl TourRecord {
    /// A welcome not yet shown, as a fresh workspace starts it.
    pub fn fresh() -> Self {
        Self::at(TourState::Welcome)
    }

    /// A finished welcome, as an existing workspace or an unreadable record gets.
    pub fn complete() -> Self {
        Self::at(TourState::Complete)
    }

    fn at(state: TourState) -> Self {
        Self {
            state,
            receipt: None,
        }
    }

    /// The welcome offers Import from Arc… only while nothing was imported. After a
    /// replay it shows as already imported instead.
    pub fn offers_import(&self) -> bool {
        self.receipt.is_none()
    }

    /// The Space whose theme the welcome's colour field crossfades to once an import
    /// commits: the first Space the commit reported. The window also switches to it
    /// before the reveal, so the reveal shows the imported rows rather than an empty
    /// default Space.
    pub fn theme_space(&self) -> Option<SpaceId> {
        self.receipt
            .as_ref()
            .and_then(|receipt| receipt.space_ids.first().copied())
    }

    /// True when an export with this hash was already imported through the welcome.
    pub fn imported(&self, content_hash: &str) -> bool {
        self.receipt
            .as_ref()
            .is_some_and(|receipt| receipt.content_hash == content_hash)
    }
}

/// Something that happened in the browser.
#[derive(Clone, Debug, PartialEq, Eq)]
pub enum TourEvent {
    StartBrowsing,
    ImportStarted,
    ImportCommitted(ImportReceipt),
    ImportCancelled,
    ImportFailed,
    /// The reveal finished, which ends the welcome.
    RevealDone,
    /// Esc on the welcome: it closes with no reveal.
    SkipTour,
    Replay,
    WindowClosed,
    Relaunched,
}

/// What the browser runs after it saved the new record.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum TourEffect {
    /// Nothing changes on screen.
    None,
    /// Show the new state: the welcome sheet, the reveal, or nothing once complete.
    /// `animate` is false on resume, so a relaunch never replays the intro.
    Show { animate: bool },
    /// Run the existing Import from Arc… dialog.
    OpenImport,
    /// An import committed and its receipt is saved: crossfade the welcome's colour
    /// field to `TourRecord::theme_space`'s theme, then show the reveal.
    Imported,
    /// The welcome was skipped and is already saved complete; close it.
    Handoff,
}

#[derive(Clone, Debug, PartialEq, Eq)]
pub struct Transition {
    pub record: TourRecord,
    pub effect: TourEffect,
}

/// The welcome for a Profile whose workspace just loaded. `saved` is the pref's text,
/// or `None` when no record exists. `first_run` means the load found no workspace
/// file and no backup. Only a fresh workspace with no record starts the welcome; an
/// existing workspace with no record gets `Complete`.
pub fn on_load(saved: Option<&str>, first_run: bool) -> Transition {
    match saved {
        None if first_run => Transition {
            record: TourRecord::fresh(),
            effect: TourEffect::Show { animate: true },
        },
        None => Transition {
            record: TourRecord::complete(),
            effect: TourEffect::None,
        },
        Some(text) => apply(&decode(text), TourEvent::Relaunched),
    }
}

/// The next record and effect for `event`. An event that doesn't apply in the
/// current state returns the record unchanged with `TourEffect::None`.
pub fn apply(record: &TourRecord, event: TourEvent) -> Transition {
    use TourState::*;
    let mut next = record.clone();
    let shown = TourEffect::Show { animate: true };
    let effect = match (record.state, event) {
        (_, TourEvent::Replay) => {
            next.state = Welcome;
            shown
        }
        (Complete, _) => TourEffect::None,
        (_, TourEvent::SkipTour) => {
            next.state = Complete;
            TourEffect::Handoff
        }
        (Welcome, TourEvent::StartBrowsing) => {
            next.state = Reveal;
            shown
        }
        (Welcome, TourEvent::ImportStarted) if record.offers_import() => {
            next.state = Importing;
            TourEffect::OpenImport
        }
        (Importing, TourEvent::ImportCommitted(receipt)) => {
            if receipt.valid() {
                next.receipt = Some(receipt);
            }
            next.state = Reveal;
            TourEffect::Imported
        }
        (Importing, TourEvent::ImportCancelled | TourEvent::ImportFailed) => {
            next.state = Welcome;
            TourEffect::Show { animate: false }
        }
        // The dialog closes with its window, and its Cancel changes nothing.
        (Importing, TourEvent::WindowClosed) => {
            next.state = Welcome;
            TourEffect::None
        }
        (Importing, TourEvent::Relaunched) => {
            next.state = Welcome;
            TourEffect::Show { animate: false }
        }
        (Reveal, TourEvent::RevealDone) => {
            next.state = Complete;
            shown
        }
        // A reveal cut short ends the welcome; the rows are already in place.
        (Reveal, TourEvent::Relaunched) => {
            next.state = Complete;
            TourEffect::Show { animate: false }
        }
        (_, TourEvent::Relaunched) => TourEffect::Show { animate: false },
        _ => TourEffect::None,
    };
    Transition {
        record: next,
        effect,
    }
}

/// What the end of the welcome does about the quick start page (myarc.dev/welcome/).
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum QuickStart {
    /// The welcome didn't end here, or the page isn't pending: change nothing.
    Keep,
    /// Open the page as the first Today tab, then clear the pending flag.
    Open,
    /// The welcome ended after an import: clear the flag without opening the page.
    Drop,
}

/// The quick start rule, for one transition from `before` to `after`. `pending` is
/// the workspace's `quick_start_pending`, true only for a workspace created fresh.
/// The welcome folder and page open once, right as the user leaves Welcome by
/// Let's go or Esc; an import's receipt means the Arc setup is there, so it is
/// dropped instead.
pub fn quick_start(before: &TourRecord, after: &TourRecord, pending: bool) -> QuickStart {
    let left_welcome = matches!(before.state, TourState::Welcome | TourState::Importing)
        && !matches!(after.state, TourState::Welcome | TourState::Importing);
    if !pending || !left_welcome {
        QuickStart::Keep
    } else if after.receipt.is_some() {
        QuickStart::Drop
    } else {
        QuickStart::Open
    }
}

/// The state's name as `encode` writes it.
pub fn state_name(state: TourState) -> &'static str {
    match state {
        TourState::Welcome => "welcome",
        TourState::Importing => "importing",
        TourState::Reveal => "reveal",
        TourState::Complete => "complete",
    }
}

/// The record as the compact JSON the pref stores.
pub fn encode(record: &TourRecord) -> String {
    let receipt = match &record.receipt {
        None => "null".to_owned(),
        Some(receipt) => format!(
            "{{\"hash\":\"{}\",\"spaces\":[{}]}}",
            receipt.content_hash,
            receipt
                .space_ids
                .iter()
                .map(u64::to_string)
                .collect::<Vec<_>>()
                .join(",")
        ),
    };
    format!(
        "{{\"v\":{TOUR_VERSION},\"state\":\"{}\",\"import\":{receipt}}}",
        state_name(record.state),
    )
}

/// Reads a record `encode` wrote, or one the coach-mark tour wrote. Anything else,
/// including a newer version, reads as `Complete`.
pub fn decode(text: &str) -> TourRecord {
    if text.len() > MAX_RECORD_BYTES {
        return TourRecord::complete();
    }
    // Only the canonical form is accepted, so a hand edit can't smuggle in a record
    // encode would never write.
    // A legacy record is only read, never written back as it was.
    match parse(text) {
        Some((record, legacy)) if legacy || encode(&record) == text => record,
        _ => TourRecord::complete(),
    }
}

struct Cursor<'a>(&'a str);

impl<'a> Cursor<'a> {
    fn eat(&mut self, literal: &str) -> Option<()> {
        self.0 = self.0.strip_prefix(literal)?;
        Some(())
    }

    fn take_while(&mut self, keep: impl Fn(char) -> bool) -> &'a str {
        let end = self.0.find(|c| !keep(c)).unwrap_or(self.0.len());
        let (head, tail) = self.0.split_at(end);
        self.0 = tail;
        head
    }

    fn number(&mut self) -> Option<u64> {
        let digits = self.take_while(|c| c.is_ascii_digit());
        if digits.is_empty() || digits.len() > 20 {
            return None;
        }
        digits.parse().ok()
    }

    fn numbers(&mut self, max: usize) -> Option<Vec<u64>> {
        self.eat("[")?;
        let mut out = Vec::new();
        if self.eat("]").is_some() {
            return Some(out);
        }
        loop {
            if out.len() >= max {
                return None;
            }
            out.push(self.number()?);
            if self.eat("]").is_some() {
                return Some(out);
            }
            self.eat(",")?;
        }
    }
}

/// The record, and whether the legacy version wrote it.
fn parse(text: &str) -> Option<(TourRecord, bool)> {
    let mut cursor = Cursor(text);
    cursor.eat("{\"v\":")?;
    let version = u32::try_from(cursor.number()?).ok()?;
    let legacy = version == LEGACY_VERSION;
    if version != TOUR_VERSION && !legacy {
        return None;
    }
    cursor.eat(",\"state\":\"")?;
    let state = match cursor.take_while(|c| c.is_ascii_lowercase()) {
        "welcome" => TourState::Welcome,
        "importing" => TourState::Importing,
        "reveal" => TourState::Reveal,
        "complete" => TourState::Complete,
        // The coach-mark tour's steps, which no longer exist.
        "practice" | "handoff" if legacy => TourState::Complete,
        _ => return None,
    };
    cursor.eat("\"")?;
    if legacy {
        // The practice step, and the steps done and skipped, are dropped.
        cursor.eat(",\"step\":")?;
        cursor.number()?;
        cursor.eat(",\"done\":")?;
        cursor.numbers(3)?;
        cursor.eat(",\"skipped\":")?;
        cursor.numbers(3)?;
    }
    cursor.eat(",\"import\":")?;
    let receipt = if cursor.eat("null").is_some() {
        None
    } else {
        cursor.eat("{\"hash\":\"")?;
        let content_hash = cursor.take_while(|c| c.is_ascii_alphanumeric()).to_owned();
        cursor.eat("\",\"spaces\":")?;
        let space_ids = cursor.numbers(MAX_SPACES)?;
        cursor.eat("}")?;
        let receipt = ImportReceipt {
            content_hash,
            space_ids,
        };
        if !receipt.valid() {
            return None;
        }
        Some(receipt)
    };
    cursor.eat("}")?;
    if !cursor.0.is_empty() {
        return None;
    }
    Some((TourRecord { state, receipt }, legacy))
}

#[cfg(test)]
mod tests {
    use super::*;
    use TourState::*;

    fn receipt() -> ImportReceipt {
        ImportReceipt {
            content_hash: "ab12".to_owned(),
            space_ids: vec![5, 6],
        }
    }

    fn run(record: &TourRecord, events: impl IntoIterator<Item = TourEvent>) -> TourRecord {
        events
            .into_iter()
            .fold(record.clone(), |record, event| apply(&record, event).record)
    }

    fn at(state: TourState) -> TourRecord {
        TourRecord::at(state)
    }

    // Saving encodes the record and a relaunch decodes it, as the pref does.
    fn relaunch(record: &TourRecord) -> Transition {
        on_load(Some(&encode(record)), false)
    }

    #[test]
    fn fresh_workspace_starts_at_welcome_with_the_intro() {
        let started = on_load(None, true);
        assert_eq!(started.record, TourRecord::fresh());
        assert_eq!(started.effect, TourEffect::Show { animate: true });
    }

    #[test]
    fn existing_workspace_without_a_record_skips_the_welcome() {
        let decided = on_load(None, false);
        assert_eq!(decided.record.state, Complete);
        assert_eq!(decided.effect, TourEffect::None);
    }

    #[test]
    fn saved_record_wins_over_first_run() {
        // A second Profile with a fresh workspace doesn't restart a finished welcome.
        let decided = on_load(Some(&encode(&TourRecord::complete())), true);
        assert_eq!(decided.record.state, Complete);
        assert_eq!(decided.effect, TourEffect::None);
    }

    #[test]
    fn the_reveal_ends_the_welcome() {
        let revealed = apply(&TourRecord::fresh(), TourEvent::StartBrowsing);
        assert_eq!(revealed.record.state, Reveal);
        assert_eq!(revealed.effect, TourEffect::Show { animate: true });
        let done = apply(&revealed.record, TourEvent::RevealDone);
        assert_eq!(done.record.state, Complete);
        assert_eq!(done.effect, TourEffect::Show { animate: true });
        assert_eq!(relaunch(&done.record).effect, TourEffect::None);
    }

    #[test]
    fn events_that_do_not_apply_change_nothing() {
        let cases = [
            (at(Welcome), TourEvent::RevealDone),
            (at(Reveal), TourEvent::StartBrowsing),
            (at(Reveal), TourEvent::ImportStarted),
            (at(Complete), TourEvent::StartBrowsing),
            (at(Complete), TourEvent::RevealDone),
            (at(Complete), TourEvent::SkipTour),
        ];
        for (record, event) in cases {
            let next = apply(&record, event.clone());
            assert_eq!(next.record, record, "{event:?}");
            assert_eq!(next.effect, TourEffect::None, "{event:?}");
        }
    }

    #[test]
    fn skip_saves_complete_from_any_state_and_relaunch_shows_nothing() {
        for state in [Welcome, Importing, Reveal] {
            let skipped = apply(&at(state), TourEvent::SkipTour);
            assert_eq!(skipped.record.state, Complete, "{state:?}");
            assert_eq!(skipped.effect, TourEffect::Handoff, "{state:?}");
            let resumed = relaunch(&skipped.record);
            assert_eq!(resumed.record.state, Complete);
            assert_eq!(resumed.effect, TourEffect::None);
        }
    }

    #[test]
    fn window_closed_mid_flow_keeps_the_state() {
        for state in [Welcome, Reveal] {
            let closed = apply(&at(state), TourEvent::WindowClosed);
            assert_eq!(closed.record.state, state);
            assert_eq!(closed.effect, TourEffect::None);
        }
    }

    #[test]
    fn window_closed_during_import_saves_welcome() {
        let closed = apply(&at(Importing), TourEvent::WindowClosed);
        assert_eq!(closed.record.state, Welcome);
        assert!(closed.record.offers_import());
    }

    #[test]
    fn relaunch_resumes_the_welcome_without_its_intro() {
        let resumed = relaunch(&TourRecord::fresh());
        assert_eq!(resumed.record.state, Welcome);
        assert_eq!(resumed.effect, TourEffect::Show { animate: false });
    }

    #[test]
    fn relaunch_during_reveal_ends_the_welcome() {
        let resumed = relaunch(&at(Reveal));
        assert_eq!(resumed.record.state, Complete);
        assert_eq!(resumed.effect, TourEffect::Show { animate: false });
    }

    #[test]
    fn relaunch_during_import_goes_back_to_welcome() {
        let resumed = relaunch(&at(Importing));
        assert_eq!(resumed.record.state, Welcome);
        assert_eq!(resumed.effect, TourEffect::Show { animate: false });
    }

    #[test]
    fn import_cancel_or_failure_returns_to_welcome_unchanged() {
        for event in [TourEvent::ImportCancelled, TourEvent::ImportFailed] {
            let record = run(&TourRecord::fresh(), [TourEvent::ImportStarted, event]);
            assert_eq!(record, TourRecord::fresh());
        }
    }

    #[test]
    fn import_saves_its_receipt_before_the_reveal() {
        let started = apply(&TourRecord::fresh(), TourEvent::ImportStarted);
        assert_eq!(started.effect, TourEffect::OpenImport);
        let committed = apply(&started.record, TourEvent::ImportCommitted(receipt()));
        assert_eq!(committed.record.state, Reveal);
        assert_eq!(committed.record.receipt, Some(receipt()));
        assert_eq!(committed.effect, TourEffect::Imported);
        // A kill right after the commit keeps the receipt and ends the welcome.
        let resumed = relaunch(&committed.record).record;
        assert_eq!(resumed.state, Complete);
        assert_eq!(resumed.receipt, Some(receipt()));
        assert!(resumed.imported("ab12"));
        assert!(!resumed.imported("cd34"));
    }

    #[test]
    fn no_duplicate_import_after_resume_or_replay() {
        let imported = run(
            &TourRecord::fresh(),
            [
                TourEvent::ImportStarted,
                TourEvent::ImportCommitted(receipt()),
            ],
        );
        for record in [
            relaunch(&imported).record,
            apply(&imported, TourEvent::Replay).record,
        ] {
            assert!(!record.offers_import());
            let start = apply(&record, TourEvent::ImportStarted);
            assert_ne!(start.effect, TourEffect::OpenImport);
            assert_ne!(start.record.state, Importing);
        }
    }

    #[test]
    fn import_without_a_valid_receipt_still_reveals() {
        let bad = ImportReceipt {
            content_hash: "NOT HEX".to_owned(),
            space_ids: vec![1],
        };
        let record = run(
            &TourRecord::fresh(),
            [TourEvent::ImportStarted, TourEvent::ImportCommitted(bad)],
        );
        assert_eq!(record.state, Reveal);
        assert_eq!(record.receipt, None);
    }

    #[test]
    fn every_choice_survives_a_restart() {
        // Each record a choice leads to decodes to itself after a relaunch, apart
        // from the transient states relaunch resolves.
        let records = [
            TourRecord::fresh(),
            run(
                &at(Importing),
                [TourEvent::ImportCommitted(receipt()), TourEvent::RevealDone],
            ),
            TourRecord::complete(),
        ];
        for record in records {
            assert_eq!(decode(&encode(&record)), record, "{}", encode(&record));
            assert_eq!(relaunch(&record).record, record);
        }
    }

    #[test]
    fn encodes_compact_json() {
        let mut record = at(Complete);
        record.receipt = Some(receipt());
        assert_eq!(
            encode(&record),
            r#"{"v":2,"state":"complete","import":{"hash":"ab12","spaces":[5,6]}}"#
        );
        assert_eq!(
            encode(&TourRecord::fresh()),
            r#"{"v":2,"state":"welcome","import":null}"#
        );
    }

    #[test]
    fn a_record_caught_mid_tour_starts_cleanly() {
        // The coach-mark tour's records: its steps read as a finished welcome that
        // keeps the receipt, so no card shows and the import isn't offered again.
        let legacy = [
            r#"{"v":1,"state":"practice","step":2,"done":[1],"skipped":[],"import":{"hash":"ab12","spaces":[5,6]}}"#,
            r#"{"v":1,"state":"handoff","step":0,"done":[1,2,3],"skipped":[],"import":{"hash":"ab12","spaces":[5,6]}}"#,
        ];
        for text in legacy {
            let resumed = on_load(Some(text), false);
            assert_eq!(resumed.record.state, Complete, "{text}");
            assert_eq!(resumed.record.receipt, Some(receipt()), "{text}");
            assert_eq!(resumed.effect, TourEffect::None, "{text}");
        }
        // A legacy welcome still shows, and a legacy reveal ends on relaunch.
        let welcome = r#"{"v":1,"state":"welcome","step":0,"done":[],"skipped":[],"import":null}"#;
        assert_eq!(decode(welcome), TourRecord::fresh());
        let reveal = r#"{"v":1,"state":"reveal","step":0,"done":[],"skipped":[],"import":null}"#;
        assert_eq!(on_load(Some(reveal), false).record.state, Complete);
        // Its relaunch saves the record in the new format.
        assert_eq!(
            encode(&on_load(Some(welcome), false).record),
            encode(&TourRecord::fresh())
        );
    }

    #[test]
    fn unreadable_record_reads_as_complete() {
        let good = encode(&TourRecord::fresh());
        let cases = [
            String::new(),
            "garbage".to_owned(),
            "{}".to_owned(),
            good.replace("\"v\":2", "\"v\":3"),
            good.replace("welcome", "lost"),
            good.replace("welcome", "practice"),
            good.replace("null", r#"{"hash":"","spaces":[]}"#),
            good.replace("null", r#"{"hash":"ab","spaces":[0]}"#),
            good.replace("null", r#"{"hash":"AB","spaces":[1]}"#),
            good.replace(
                "null",
                r#"{"hash":"ab","spaces":[99999999999999999999999]}"#,
            ),
            r#"{"v":1,"state":"welcome","import":null}"#.to_owned(),
            r#"{"v":1,"state":"practice","step":1,"done":[1,1,1,1],"skipped":[],"import":null}"#
                .to_owned(),
            format!("{good} "),
            format!(" {good}"),
            good.replace(',', ", "),
            "x".repeat(MAX_RECORD_BYTES + 1),
        ];
        for text in cases {
            assert_eq!(decode(&text), TourRecord::complete(), "{text}");
            assert_eq!(on_load(Some(&text), true).record.state, Complete);
        }
    }

    #[test]
    fn receipt_is_bounded() {
        let mut big = receipt();
        big.space_ids = (1..=MAX_SPACES as u64 + 1).collect();
        assert!(!big.valid());
        big.space_ids.pop();
        assert!(big.valid());
        let mut record = at(Reveal);
        record.receipt = Some(big);
        assert_eq!(decode(&encode(&record)), record);
        let long = ImportReceipt {
            content_hash: "a".repeat(MAX_HASH_BYTES + 1),
            space_ids: vec![],
        };
        assert!(!long.valid());
    }

    #[test]
    fn import_crossfades_to_the_first_imported_space() {
        let committed = apply(&at(Importing), TourEvent::ImportCommitted(receipt()));
        assert_eq!(committed.effect, TourEffect::Imported);
        assert_eq!(committed.record.theme_space(), Some(5));
        // A commit that reported no Space crossfades to the default theme.
        let empty = ImportReceipt {
            content_hash: "ab12".to_owned(),
            space_ids: vec![],
        };
        let committed = apply(&at(Importing), TourEvent::ImportCommitted(empty));
        assert_eq!(committed.effect, TourEffect::Imported);
        assert_eq!(committed.record.theme_space(), None);
        assert_eq!(TourRecord::fresh().theme_space(), None);
    }

    #[test]
    fn a_second_commit_never_replaces_the_receipt() {
        let committed = apply(&at(Importing), TourEvent::ImportCommitted(receipt())).record;
        let other = ImportReceipt {
            content_hash: "cd34".to_owned(),
            space_ids: vec![9],
        };
        for record in [committed.clone(), relaunch(&committed).record] {
            let next = apply(&record, TourEvent::ImportCommitted(other.clone()));
            assert_eq!(next.record, record);
            assert_eq!(next.effect, TourEffect::None);
        }
    }

    #[test]
    fn replay_from_any_state_never_imports_or_drops_the_receipt() {
        for state in [Welcome, Importing, Reveal, Complete] {
            let mut record = at(state);
            record.receipt = Some(receipt());
            let replayed = apply(&record, TourEvent::Replay);
            assert_eq!(replayed.record.state, Welcome, "{state:?}");
            assert_eq!(replayed.effect, TourEffect::Show { animate: true });
            assert_eq!(replayed.record.receipt, Some(receipt()), "{state:?}");
            assert!(!replayed.record.offers_import(), "{state:?}");
            // The welcome's import offer stays off, so nothing opens the dialog.
            let pressed = apply(&replayed.record, TourEvent::ImportStarted);
            assert_eq!(pressed.record, replayed.record, "{state:?}");
            assert_eq!(pressed.effect, TourEffect::None, "{state:?}");
        }
        // With no receipt, the replayed welcome offers import again.
        let replayed = apply(&TourRecord::complete(), TourEvent::Replay).record;
        assert!(replayed.offers_import() && replayed.receipt.is_none());
    }

    // The quick start rule, fed each transition the way the browser feeds it.
    fn quick_starts(
        record: &TourRecord,
        events: impl IntoIterator<Item = TourEvent>,
        mut pending: bool,
    ) -> Vec<QuickStart> {
        let mut record = record.clone();
        let mut seen = Vec::new();
        for event in events {
            let next = apply(&record, event).record;
            let decided = quick_start(&record, &next, pending);
            if decided != QuickStart::Keep {
                pending = false;
                seen.push(decided);
            }
            record = next;
        }
        seen
    }

    const START_FRESH: [TourEvent; 2] = [TourEvent::StartBrowsing, TourEvent::RevealDone];

    #[test]
    fn start_fresh_opens_the_quick_start_page_as_the_welcome_closes() {
        assert_eq!(
            quick_starts(&TourRecord::fresh(), START_FRESH, true),
            [QuickStart::Open]
        );
        // Let's go opens the welcome folder and page right away, before the reveal ends.
        let after_start = apply(&TourRecord::fresh(), TourEvent::StartBrowsing).record;
        assert_eq!(
            quick_start(&TourRecord::fresh(), &after_start, true),
            QuickStart::Open
        );
        let done = apply(&after_start, TourEvent::RevealDone).record;
        assert_eq!(quick_start(&after_start, &done, true), QuickStart::Keep);
    }

    #[test]
    fn skipping_the_welcome_opens_it() {
        assert_eq!(
            quick_starts(&TourRecord::fresh(), [TourEvent::SkipTour], true),
            [QuickStart::Open]
        );
    }

    #[test]
    fn a_welcome_after_an_import_drops_the_page() {
        let import = [
            TourEvent::ImportStarted,
            TourEvent::ImportCommitted(receipt()),
            TourEvent::RevealDone,
        ];
        assert_eq!(
            quick_starts(&TourRecord::fresh(), import.clone(), true),
            [QuickStart::Drop]
        );
        // A cancelled import leaves no receipt, so Let's go still opens it.
        let cancelled = [TourEvent::ImportStarted, TourEvent::ImportCancelled]
            .into_iter()
            .chain(START_FRESH);
        assert_eq!(
            quick_starts(&TourRecord::fresh(), cancelled, true),
            [QuickStart::Open]
        );
    }

    #[test]
    fn the_page_opens_once_and_never_after_a_replay() {
        // The end clears the flag, so a replay that ends again keeps it shut.
        let events = START_FRESH
            .into_iter()
            .chain([TourEvent::Replay, TourEvent::SkipTour]);
        assert_eq!(
            quick_starts(&TourRecord::fresh(), events, true),
            [QuickStart::Open]
        );
        // A workspace that isn't new never opens it.
        assert!(quick_starts(&TourRecord::fresh(), [TourEvent::SkipTour], false).is_empty());
        let replayed = apply(&TourRecord::complete(), TourEvent::Replay).record;
        assert!(quick_starts(&replayed, [TourEvent::SkipTour], false).is_empty());
    }

    #[test]
    fn closing_the_window_or_a_relaunch_at_the_welcome_keeps_it_pending() {
        for event in [TourEvent::WindowClosed, TourEvent::Relaunched] {
            let next = apply(&at(Welcome), event).record;
            assert_eq!(quick_start(&at(Welcome), &next, true), QuickStart::Keep);
        }
    }

    #[test]
    fn only_a_fresh_workspace_starts_with_the_page_pending() {
        let mut fresh = crate::Workspace::default();
        assert!(fresh.quick_start_pending());
        // Saved and restored, it stays pending until the tour ends.
        let restored = crate::Workspace::from_snapshot(fresh.snapshot()).unwrap();
        assert!(restored.quick_start_pending());
        fresh.clear_quick_start();
        let restored = crate::Workspace::from_snapshot(fresh.snapshot()).unwrap();
        assert!(!restored.quick_start_pending());
    }

    #[test]
    fn seed_quick_start_basics_creates_open_folder_once_and_clears_pending() {
        let mut fresh = crate::Workspace::default();
        let space_id = fresh.snapshot().spaces[0].id;
        assert_eq!(fresh.seed_quick_start_basics(space_id), Ok(true));
        assert!(!fresh.quick_start_pending());
        assert_eq!(fresh.folders().len(), 1);
        let folder = &fresh.folders()[0];
        assert_eq!(folder.name, crate::BASICS_FOLDER_NAME);
        assert_eq!(folder.space_id, space_id);
        assert!(folder.open);
        assert_eq!(folder.items.len(), crate::BASICS_ITEMS.len());

        let snapshot = fresh.snapshot();
        for (&item_id, &(title, url)) in folder.items.iter().zip(crate::BASICS_ITEMS.iter()) {
            let item = snapshot.items.iter().find(|it| it.id == item_id).unwrap();
            assert_eq!(item.placement, crate::Placement::Pin { space_id });
            assert_eq!(item.canonical_url.as_deref(), Some(url));
            assert_eq!(item.title, title);
            assert_eq!(item.name, title);
        }

        // Calling again (e.g. after replay or relaunch) is a no-op.
        assert_eq!(fresh.seed_quick_start_basics(space_id), Ok(false));
        assert_eq!(fresh.folders().len(), 1);

        // Snapshot round-trip preserves the folder and cleared pending flag.
        let mut restored = crate::Workspace::from_snapshot(fresh.snapshot()).unwrap();
        assert!(!restored.quick_start_pending());
        assert_eq!(restored.folders().len(), 1);
        assert_eq!(restored.seed_quick_start_basics(space_id), Ok(false));

        // The folder behaves like a normal user folder and can be deleted.
        let folder_id = restored.folders()[0].id;
        let deletion = restored.delete_folder(folder_id, None).unwrap();
        assert_eq!(deletion.removed_items.len(), crate::BASICS_ITEMS.len());
        assert!(restored.folders().is_empty());
    }

    #[test]
    fn seed_quick_start_basics_falls_back_to_first_space_and_skips_after_clear() {
        let mut fresh = crate::Workspace::default();
        let first_space = fresh.snapshot().spaces[0].id;
        assert_eq!(fresh.seed_quick_start_basics(0), Ok(true));
        assert_eq!(fresh.folders()[0].space_id, first_space);

        // An import path calls clear_quick_start; seeding afterwards is a no-op.
        let mut imported = crate::Workspace::default();
        imported.clear_quick_start();
        assert_eq!(imported.seed_quick_start_basics(0), Ok(false));
        assert!(imported.folders().is_empty());
    }
}
