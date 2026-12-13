# Custom Shortcuts and Settings > Shortcuts Panel

Date: 2026-12-05
Status: Settings > Shortcuts shipped in `v2026.12.05` with 84 commands. Per-shortcut website priority shipped in `v2026.12.07`.

## Goal

Provide a `Shortcuts` tab in `SettingsWindow` with an Arc-parity panel for browsing, searching, remapping, clearing, and resetting keyboard shortcuts, backed by a single command registry and persisted overrides across macOS and Linux.

## Scope

### Phase 1: Registry, persistence, remapping, and Arc-style Settings panel

Ship full custom remapping for ~55 real browser and myArc commands, plus 3 small missing commands that fit naturally:
- `Reset Tab to Original URL` (`IDC_MYARC_RESET_TAB`, unbound by default)
- `Collapse All Folders` (`IDC_MYARC_COLLAPSE_ALL_FOLDERS`, unbound by default)
- `Expand All Folders` (`IDC_MYARC_EXPAND_ALL_FOLDERS`, unbound by default)
- Bind `Save Page As` to `⇧⌘S` (since `⌘S` toggles the sidebar).

### Phase 2 (follow-up): Website vs. myArc priority and Esc full-screen

- Per-shortcut "Prefer myArc" vs. "Prefer Website" (repeat-press to trigger myArc) routed through `PreHandleKeyboardEvent`.
- Full-screen `Esc` behavior toggle (prefer website; double-press or hold to exit).

### Out of scope

- Features myArc does not have: ChatGPT (`⌥⌘G`), Easels (`⌃⇧E`), Notes (`⌃⇧N` / `⌃⌥N`), Join Meeting (`⌃⌘J`), Capture (`⇧⌘2`), Developer Mode toolbar (`⌃D`), Show/Hide Toolbar (`⇧⌘D`), 3/4-pane split focus (`⌃⇧3`/`4`), Cast, Share, Network Inspector.
- OS and text-editing boilerplate: Hide App (`⌘H`), Hide Others (`⌥⌘H`), Minimize (`⌘M`), Find and Replace, Jump to Selection, Use Selection to Find, Paste and Match Style.

## Command catalog (Phase 1)

Every entry has a stable string ID (for pref persistence), a Chromium/myArc `command_id`, display name, default macOS accelerator, and default Linux/Windows accelerator.

1. **Tabs & Sidebar**: New Tab (`⌘T`), Open Command Bar (`⌘L`), Command Bar Actions (`⇧⌘P`), Archive / Close Tab (`⌘W`), Restore Last Closed Tab (`⇧⌘T`), Pin/Unpin Tab (`⌘D`), Clear Today (`⇧⌘K`), Reset Tab to Original URL (`---`), Reset all tabs in this Space (`---`), Duplicate Tab (`---`), New Folder (`---`), Collapse All Folders (`---`), Expand All Folders (`---`), Reveal Tab in Sidebar (`---`), Show/Hide Sidebar (`⌘S`), Go to Sidebar Item 1..8 (`⌘1`..`⌘8`), Go to Last Sidebar Item (`⌘9`), Next Tab (`⌥⌘↓`, alt `⌘}`), Previous Tab (`⌥⌘↑`, alt `⌘{`), Tab Switcher Forward (`⌃⇥`), Tab Switcher Backward (`⌃⇧⇥`).
2. **Spaces & Windows**: Go to Space 1..8 (`⌃1`..`⌃8`), Go to Last Space (`⌃9`) — labeled dynamically with current Space names when shown, Next Space (`⌥⌘→`), Previous Space (`⌥⌘←`), New Space (`---`), Manage Spaces (`---`), New Window (`⌘N`), Blank Window (`⌃⌘N`), New Incognito Window (`⇧⌘N`), Close Window (`⇧⌘W`), New Little Arc Window (`⌥⌘N`), Open Little Arc or Peek in Space (`⌘O`), Show Little Arc "Open In" Menu (`⌥⌘O` — decide whether to align with Arc's `⇧⌘O`).
3. **Split View**: Add Split View (`⌃⇧=`), Close this Split Pane (`⌃⇧-`), Separate Page from Split View (`---`), Switch to Split View 1 (`⌃⇧1`), Switch to Split View 2 (`⌃⇧2`).
4. **Copy, Navigation & Page**: Copy URL (`⇧⌘C`), Copy URL as Markdown (`⌥⇧⌘C`), Copy URL as Quote (`⌃⇧⌘C`), Go Back (`⌘←`, alt `⌘[`), Go Forward (`⌘→`, alt `⌘]`), Refresh (`⌘R`), Force Refresh (`⇧⌘R`), Stop Loading (`⌘.`), Find (`⌘F`), Find Next (`⌘G`), Find Previous (`⇧⌘G`), Zoom In (`⌘+`), Zoom Out (`⌘-`), Zoom to Actual Size (`⌘0`), Print (`⌘P`), Save Page As (`⇧⌘S`), Enter/Exit Full Screen (`⌃⌘F`).
5. **Library, Boosts, Extensions & DevTools**: View Library (`⇧⌘L`), View History (`⌘Y`), View Downloads (`⌥⌘L` — decide whether to align with Arc's `⇧⌘J`), View Archive (`---`), Clear Archive (`---`), Open Extensions (`⌘E`), Ad Blocking for This Site (`---`), Edit Boost for This Site (`---`), Toggle Boosts (`---`), Developer Tools (`⌥⌘I`, alt `F12`), Inspect Elements (`⌥⌘C`), JavaScript Console (`⌥⌘J`), Clear Cache and Refresh (`---`), Clear Cookies and Refresh (`---`), Preferences (`⌘,`), Quit (`⌘Q`).

## Settings > Shortcuts panel design (Arc parity)

Lives in `browser/foundation/settings_window.cc` as `ShortcutsPage`, matching the existing `kWindowSize(684, 650)` frosted-glass window and visual tokens (`kCardFill`/`kCardGlassFill`, `kCardStroke`, `kAccent`, `kBannerFill`).

```
+-------------------------------------------------------------------+
|  [General]  [Profiles]  [Links]  [*Shortcuts*]  [Advanced]        |
|                                                                   |
|       ( Start with the basics  [ ⌘ Learn the Essential Shortcuts ] )
|                                                                   |
|  +-----------------------------+   +----+ +----+                  |
|  | Q Type a feature or shortcut|   | ⌘  | | :) |   (accent 3D     |
|  +-----------------------------+   +----+ +----+    keycap art)   |
|  | Custom Shortcuts (if any)   |                                  |
|  | Default Shortcuts           |   Custom Shortcuts               |
|  +-----------------------------+   Change shortcuts for your      |
|  | Add Split View      [ ⌃⇧= ] |   favorite actions, or clear     |
|  | Archive Tab         [ ⌘W  ] |   any you don't use.             |
|  | Blank Window        [ ⌃⌘N ] |                                  |
|  | ... (scrollable)            |   (When a row is selected:       |
|  | Clear Today         [ ⇧⌘K ] |    action name, keycap recorder, |
|  | Copy URL            [ ⇧⌘C ] |    conflict warning if any,      |
|  | ...                         |    Reset to Default / Clear)     |
|  |                             |                                  |
|  |                             |                                  |
|  |                             |        [ Reset All Shortcuts ]   |
|  +-----------------------------+                                  |
+-------------------------------------------------------------------+
```

### Key visual and interaction details

- **Top banner**: centered pill (`kBannerHeight = 40`, `kBannerRadius = 6`), `"Start with the basics"` label + inner pill button with command glyph and `"Learn the Essential Shortcuts"` opening `https://myarc.dev/docs/shortcuts/` (`IDC_MYARC_HELP_SHORTCUTS`).
- **Left column (~340 DIP wide, `Panel`)**:
  - Search `views::Textfield` at top with magnifying glass icon and clear button. Filters live by action title or keycap string (matching both symbols like `⌘` and words like `Command`, `Ctrl`, `Shift`, `Option`/`Alt`).
  - `views::ScrollView` of 40–42 DIP rows separated by 1px hairlines.
  - When overrides exist, show a `"Custom Shortcuts"` section header above `"Default Shortcuts"`.
  - Each row shows action label on the left, optional amber warning icon (`!`) on conflict, and a light rounded keycap pill (`#F4F4F6` fill, `#1E1E20` text, `6pt` radius, `26` DIP tall) on the right (`---` when unbound).
  - Clicking a row selects it; clicking its keycap pill enters capture mode (blue `kAccent` focus ring, captures the next modifier+key press; `Backspace`/`Delete` unbinds; `Esc` cancels without closing Settings).
  - While capturing, suppress `SettingsView`'s `Esc` and `⌘W` close accelerators so those keys can be canceled or bound cleanly.
- **Right column (~245 DIP wide)**:
  - Unselected state: two blue stylized keycap tiles (`⌘` and smiley/sparkle) painted in `OnPaint`, bold `"Custom Shortcuts"` heading, and 2-line description.
  - Selected state: action title, current binding recorder, conflict callout (naming the conflicting action with a `"Clear conflict"` or `"Jump"` action), `"Reset to Default"` (when modified), and `"Clear"`.
  - Bottom-right: `"Reset All Shortcuts"` pill button, disabled when no overrides are stored.
- **Accessibility**: list rows expose accessible name (`"<Action>, <shortcut>"`) and keyboard focus navigation; capture mode announces `"Press new shortcut, Escape to cancel"`.

## Architecture & wiring

1. **Shortcut catalog & prefs (`browser/foundation/shortcut_prefs.{h,cc}`)**:
   - Register a `local_state` dictionary pref `myarc.shortcuts.overrides` in `browser_ui_prefs.cc`: maps `action_id -> { "key": int, "modifiers": int }` or `null` (explicitly unbound).
   - Provide lookup helpers: `GetEffectiveAccelerator(int command_id)`, `GetCommandForAccelerator(const ui::Accelerator&)`, `SetShortcutOverride(...)`, `ResetShortcut(...)`, `ResetAllShortcuts()`, and a `base::RepeatingClosureList` observer for live updates.
   - Validation rules: require at least one primary modifier (`⌘`/`Ctrl`/`Alt`) unless it is an F-key (`F1`–`F12`), reject bare printable keys, and detect duplicates across the catalog (allow saving with a visible conflict badge, or offer swap/clear).
2. **Runtime routing**:
   - **macOS (`global_keyboard_shortcuts_mac.mm`, `accelerators_cocoa.mm`, `main_menu_mac.mm`)**: read effective accelerators from `shortcut_prefs` instead of hardcoded constants; subscribe to override changes to refresh `NSMenuItem` `keyEquivalent` and `keyEquivalentModifierMask` live across the main menu.
   - **Linux (`accelerator_table.cc`, `browser_view.cc`)**: overlay `shortcut_prefs` when building the accelerator table and refresh the browser window's `FocusManager` accelerators on change.
   - **Settings window (`settings_window.{h,cc}`)**: add `Section::kShortcuts`, enable the `Shortcuts` tab in `kSections`, wire `ShortcutsPage`, and pass a callback for `"Learn the Essential Shortcuts"` plus current Space names for dynamic `Go to "<Space>"` rows.
3. **New commands (`command_ids.h`, `browser_command_controller.cc`, `browser_workspace_adapter.{h,cc}`)**:
   - Add `IDC_MYARC_RESET_TAB`, `IDC_MYARC_COLLAPSE_ALL_FOLDERS`, `IDC_MYARC_EXPAND_ALL_FOLDERS` and wire them to `BrowserWorkspaceAdapter` / Rust workspace ops.

## Verification

- Unit tests for `shortcut_prefs`: default lookup, override, explicit unbind (`---`), conflict detection, invalid-combo rejection, reset single, reset all, and pref round-trip.
- Native build + capture of `Settings -> Shortcuts` (default state, search filter, selected row, active keycap capture, conflict badge) side-by-side against `SCR-20261205-jngg.png`.
- Live check: remap `Copy URL`, verify Edit menu key equivalent updates immediately and the new combo fires while the old one stops; reset and verify restoration.
- All standard repo gates (`check_docs.py`, `cargo fmt`, `rustfmt`, `cargo clippy`, `cargo test`, `export_patches.py --check`).
