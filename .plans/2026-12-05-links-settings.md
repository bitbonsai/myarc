# Links settings parity and Air Traffic Control

Date: 2026-12-05
Status: Planned

## Goal

Bring `Settings > Links` to full parity with Arc's Links panel and Air Traffic Control modal: separate Little Arc and Peek controls, modifier-click shortcuts for Peek and Little Arc, automatic Little Arc archiving, and URL-based link routing across Spaces and Profiles.

## Current state

- `LinksPage` in `browser/foundation/settings_window.cc` currently exposes two switches in one group:
  - `Links from other apps open in Little Arc` (`kLittleArcLinksPref`)
  - `Open a Peek window when clicking on links to other sites` (`kPeekEnabledPref`)
- `LittleArcHotKey` (`Option+Cmd+N` global hotkey) is already implemented in `browser/foundation/little_arc.cc`, but is gated on `kLittleArcLinksPref` instead of its own toggle.
- `SpacesIndex` (`browser/foundation/spaces_index.{h,cc}`) already mirrors every Profile's Spaces into Local State, so Settings and link routing can enumerate Spaces across Profiles without loading unloaded Profiles upfront.

## Layout note

`SettingsWindow` is fixed at `684 x 650` (`browser/foundation/settings_window.cc`). Wrap `LinksPage` in a `views::ScrollView` (matching the `AdvancedPage` plan) and split it into three clear blocks:
1. **Little Arc**: short description + 4-row card (3 switches + `Archive Little Arcs after` popup).
2. **Peek**: short description + 2-row card (2 switches).
3. **Air Traffic Control**: single-row card (`Choose where links open inside myArc.` + `Air Traffic Control…` button).

Skip Arc's decorative pink wavy header banner so the panel stays consistent with myArc's frosted-glass Settings design.

## Phases

### 1. Separate toggle for global Little Arc hotkey (`⌥⌘N` in any app)

Let users disable the global hotkey without disabling external-link routing to Little Arc.

- **Pref**: Local State boolean `myarc.little_arc.global_hotkey` (default `true`) in `browser/foundation/little_arc_prefs.{h,cc}`.
- **Wiring**: update `LittleArcHotKey` in `browser/foundation/little_arc.cc` to observe `kLittleArcHotkeyPref` instead of `kLittleArcLinksPref`.
- **UI**: add `Open Little Arc when I press ⌥⌘N in any app` (using `ShortcutLabel(u"⌥⌘N", u"Ctrl+Alt+N")`) to the Little Arc group in `LinksPage`.
- **Checks**: toggling off unregisters the global hotkey while links from other apps still open in Little Arc; toggling on re-registers it; persists across restart.

### 2. Shift+Click to open Peek

Allow Peeking any link from any tab (including Today tabs and same-site links), not only cross-site links from Pinned/Favorite tabs.

- **Pref**: Local State boolean `myarc.peek.shift_click` (default `true`) in `browser/foundation/little_arc_prefs.{h,cc}`.
- **Rust routing** (`crates/workspace/src/peek.rs` + `browser/foundation/bridge.rs`): add `ClickModifier::Shift` and `shift_click_enabled: bool` to `PeekSettings`. When `Shift` is held and `shift_click_enabled` is true, any `http`/`https` link routes to `Disposition::Peek` regardless of `SourceKind` or same-site status.
- **Chromium hook**: intercept user-gesture Shift+Click link navigations (which Chromium maps to `WindowOpenDisposition::kNewWindow` in `Browser::OpenURLFromTab` / `AddNewContents`) before creating a new browser window, and hand the URL and referrer to `PeekController::Open`. When the pref is off, fall through to Chromium's normal new-window behavior.
- **UI**: add `Open a Peek window when clicking on links with Shift held` above the existing Peek toggle in `LinksPage`.
- **Checks**: Rust unit tests for `ClickModifier::Shift` across Temporary/Pinned/Favorite and same-site/cross-site links; live check that Shift+Click opens Peek when on and opens a new window when off; `Cmd+Click` still opens a new tab.

### 3. Option+Cmd+Click to open Little Arc

Let users open any link directly into a throwaway Little Arc window from inside a page.

- **Pref**: Local State boolean `myarc.little_arc.modifier_click` (default `true`) in `browser/foundation/little_arc_prefs.{h,cc}`.
- **Chromium hook**: intercept user-gesture link clicks with `Alt+Cmd` held on macOS (`Alt+Ctrl` on Linux/Windows) on `http`/`https` URLs before Chromium runs its default save-link / background-tab action, and route to `OpenLittleArc(*browser->GetProfile(), url)`.
- **UI**: add `Open Little Arc when clicking on links with ⌥⌘ held` (via `ShortcutLabel(u"⌥⌘", u"Ctrl+Alt")`) to the Little Arc group in `LinksPage`.
- **Checks**: `⌥⌘`-clicking a web link opens a Little Arc window in the active Profile; toggling off restores default click behavior; non-web links are untouched.

### 4. Archive Little Arcs after inactivity

Prevent forgotten Little Arc windows from piling up while keeping their URLs recoverable in Archived Tabs.

- **Pref**: Local State integer `myarc.little_arc.archive_after_secs` (default `6 * 3600` = 6 hours). Popup choices: `6 hours (default)`, `12 hours`, `24 hours`, `7 days`, `30 days`.
- **Rust logic** (`crates/workspace/src/little_arc.rs`): pure helper deciding whether a Little Arc window is due for archiving given `last_active_ms`, `now_ms`, `archive_after_secs`, `is_focused`, and `is_audible` (never archive the focused window or one playing audio).
- **C++ runtime** (`browser/foundation/little_arc.cc`): track each Little Arc window's last-active timestamp on activation/navigation and run a periodic check timer (for example every 5 minutes). When a window expires, archive its active `http`/`https` page into the owning Profile's `WorkspaceService` Archived Tabs (skipping `about:blank`) and close the window.
- **UI**: add `Archive Little Arcs after:` row with a `PillButton` + `kChevronsUpDownIcon` + `MenuRunner` popup at the bottom of the Little Arc group, matching `ProfilesPage`'s `Archive tabs after` control.
- **Checks**: Rust unit tests for threshold, focused/audible exclusions, and clock skew; live check (with a short test threshold) confirming an idle Little Arc closes and lands in Library -> Archived Tabs.

### 5. Air Traffic Control

Route links opened from other apps to specific Spaces, Profiles, or Little Arc based on URL rules, with a configurable default destination.

- **Rust rule engine** (`crates/workspace/src/air_traffic_control.rs`, bridged via `browser/foundation/bridge.rs`):
  - `MatchKind`: `Contains` (default), `StartsWith`, `EndsWith`, `Equals`.
  - `RouteTarget`: `LittleArc`, `MostRecentSpace`, or `Space { profile_dir: String, space_id: u64 }`.
  - `RouteRule`: `id: u64`, `match_kind: MatchKind`, `pattern: String`, `target: RouteTarget`.
  - `evaluate_routes(url, scheme, rules, default_target)`: only routes `http`/`https`; skips empty patterns; matches ASCII case-insensitively in rule order (first match wins); falls back to `default_target`.
  - Bounds: cap rule count (128) and pattern length (512 bytes); treat persisted data as untrusted.
- **Persistence** (Local State):
  - Store rules and default target in `myarc.air_traffic_control` (versioned dictionary in Local State).
  - Keep `kLittleArcLinksPref` (`Links from other apps open in Little Arc`) synchronized with `default_target`: toggling it off switches `default_target` from `LittleArc` to `MostRecentSpace`; toggling it on sets `default_target` back to `LittleArc`; changing `Default` inside Air Traffic Control updates the toggle accordingly.
- **Execution** (`browser/foundation/little_arc.cc` `OpenLinkFromOtherApp`):
  - Evaluate Air Traffic Control rules via Rust FFI before falling back to `route_external_link`.
  - `LittleArc`: existing deduplicate-or-open Little Arc flow.
  - `MostRecentSpace`: open as a new tab in the most recently active normal window's current Space.
  - `Space { profile_dir, space_id }`: reject the Agent Profile/Space; verify the target still exists in `SpacesIndex` (falling back to `MostRecentSpace` if deleted); load the target Profile asynchronously if unloaded (reusing the `OpenLittleArcInLoadedProfile` pattern in `little_arc.cc`), switch to or open a window on `space_id`, and open the URL as a new tab there.
- **UI** (`browser/foundation/settings_window.cc`):
  - Bottom card on `LinksPage`: `Choose where links open inside myArc.` + info tooltip + `Air Traffic Control…` button.
  - Modal dialog/sheet over Settings (`AirTrafficControlModal`) using myArc's dark frosted glass:
    - Header: `Air Traffic Control`, `New Route` button, and `×` close button (`Esc` closes).
    - Scrollable route list: each row shows link icon + `URL` + matcher popup (`Contains`, `Starts with`, `Ends with`, `Equals`) + pattern `Textfield` + remove `⊖` button on line 1, and `↳ Open in` + target popup (`Most Recent Space`, `Little Arc`, divider, then every non-agent Space from `ReadSpacesIndex(local_state)` with Profile/Space labels) on line 2.
    - Footer divider + `Default` row with target popup (`Little Arc`, `Most Recent Space`, or any Space).
- **Checks**:
  - Rust unit tests for matcher kinds, rule priority, case-insensitivity, empty/invalid inputs, bounds, and deleted-Space fallback.
  - Live checks: external link matching a rule opens in the target Space (both same-Profile and cross-Profile); unmatched link follows `Default`; `Links from other apps open in Little Arc` stays in sync with `Default`; Settings modal capture matches the layout cleanly.

## Verification

Each phase runs the standard gates in `AGENTS.md` (`python3 tools/check_docs.py`, `cargo fmt --all -- --check`, `rustfmt --check --edition 2024 browser/foundation/bridge.rs`, `cargo clippy --workspace --all-targets --locked -- -D warnings`, `cargo test --workspace --locked`, `python3 tools/export_patches.py --check`) plus a native capture of `Settings > Links` (and the Air Traffic Control modal in Phase 5) and live checks of each new behavior.
