# Advanced settings parity and better Export Data

Date: 2026-12-05
Status: In progress (Phases 1-2 implemented)

## Goal

Bring myArc's `Settings > Advanced` to practical parity with Arc by upgrading `Export Data` into a full local-first backup and shipping the six Advanced toggles that fit myArc, while skipping Arc-specific clutter.

## Out of scope (explicitly skipped)

- **Play Arc sound effects**: myArc has no UI sound effects; the welcome track already follows macOS "Play user interface sound effects" and Reduce Motion.
- **Enable Shared Quotes when highlighting text**: proprietary Arc popup; Chromium already has "Copy link to highlight".
- **Allow websites to get your theme data**: `--arc-palette-*` CSS variables had tiny adoption and add a fingerprinting surface.
- **Reset Translated-site Prompts**: already reachable via `Chromium Settings` (`chrome://settings/languages`).

## Layout note

`SettingsWindow` is fixed at `684 x 650` (`browser/foundation/settings_window.cc`). Wrap `AdvancedPage` content in a `views::ScrollView` so all sections (Data, Browsing, Browser control, More) stay reachable without resizing the window. Only show a toggle in `AdvancedPage` once its backing feature ships.

## Phases

### 1. Enable Boosts on websites you visit

Expose the existing per-Profile kill switch in `AdvancedPage`.

- **Backing logic**: `BoostsService::GlobalEnabled()` and `SetGlobalEnabled(bool)` already exist in `browser/foundation/boosts_service.{h,cc}`.
- **Wiring**: pass `Profile*` into `AdvancedPage`, bind to `BoostsService::ForProfile(*profile)`, and observe `BoostsService::Observer::OnBoostsChanged()` so changes in the Site Control Center or Boost Editor stay in sync with Settings.
- **Checks**: toggling off disables active CSS Boosts across tabs in that Profile; toggling back on re-applies them; state persists across restart.

### 2. Better Export Data

Replace `Export Pins and Favorites` with `Export Data`, offering both a full portable myArc backup and standard browser bookmarks HTML.

- **Formats** (chosen via save-dialog file type, as `ExportSpaceBookmarks` already does):
  - **myArc Backup (`.json`)**: exports every regular Profile's `myarc-workspace-v1.json` (Spaces, folders, pins, Favorites, themes, icons, archived tabs), `myarc-boosts-v1.json` (CSS Boosts), and `myarc-feeds-v1.json` (RSS subscriptions) with an explicit schema version and timestamp. Never includes cookies, passwords, history, or tokens.
  - **Bookmarks HTML (`.html`)**: keeps the existing Netscape bookmarks export of Pins and Favorites for migrating to other browsers.
- **Ownership**: Rust (`crates/import/src/backup_export.rs`, bridged through `browser/foundation/bridge.rs`) owns schema versioning, bounds, and serialization; C++ (`browser/foundation/bookmarks_export.{h,cc}`) enumerates regular Profiles, reads unloaded Profile files off-thread, and runs the save panel.
- **Follow-up**: add matching `Import myArc Backup` support so exported archives round-trip cleanly.
- **Checks**: Rust unit tests for multi-Profile backup serialization and size bounds; verify unloaded Profiles are read without mutating their files and no credentials/secrets appear in output.

### 3. When opening myArc, restore windows from previous session

Let users opt into a clean window on launch without risking pinned workspace data.

- **Pref**: Local State boolean `myarc.restore_windows_on_startup` (default `true`).
- **Behavior**: when off, skip restoring unpinned Today tabs and extra windows from the previous session and open one clean window on the last active Space. Spaces, Favorites, pinned tabs, and folders stay intact in `myarc-workspace-v1.json`. Crash recovery (`kMyarcCrashedLaunches`) still applies after a crash.
- **Where to look**: `browser/patches/chromium/chrome/browser/prefs/session_startup_pref.cc.patch`, `browser/patches/chromium/chrome/browser/sessions/session_restore.cc.patch`, `browser/foundation/browser_workspace_adapter.cc`.
- **Checks**: toggle off, quit with unpinned tabs and two windows open, relaunch -> single window with no unpinned tabs, all pins/Favorites/Spaces intact.

### 4. Haptic feedback when reordering tabs (macOS)

- **Pref**: Local State boolean `myarc.haptics_tab_reorder` (default `true`); row hidden on Linux/Windows.
- **Implementation**: add a small Obj-C++ helper (`browser/foundation/haptics_mac.{h,mm}`) calling `NSHapticFeedbackManager` (`NSHapticFeedbackPatternAlignment`). Trigger from `browser/foundation/sidebar_view.cc` only when the active drag's target slot changes, not on every pointer move.
- **Checks**: dragging a tab across rows triggers one alignment tick per slot change when on, and stays silent when off.

### 5. Allow window dragging from the top of webpages

- **Pref**: Local State boolean `myarc.drag_from_page_top` (default `true`).
- **Implementation**: in `browser/patches/chromium/chrome/browser/ui/views/frame/browser_view.cc.patch`, allow dragging the window from a thin top strip of the page card when no top toolbar or split header sits above it, using a drag threshold so normal clicks still reach fixed web headers (`ft.com`, `iana.org`, Google Docs).
- **Checks**: dragging the top edge moves the window when on; clicking links/buttons in fixed headers still works; turning the toggle off disables top-of-page dragging completely.

### 6. Top Toolbar (`Cmd+Shift+D`) + Show full URL when Toolbar is enabled

- **Prerequisite**: implement Arc's toggleable top toolbar (`Cmd+Shift+D`) above the page card showing navigation controls, URL bar, and pinned extensions (`.plans/2026-10-26-arc-clone-backlog.md`).
- **Pref**: Local State boolean `myarc.toolbar_show_full_url` (default `false`: origin/host only when off, full URL when on).
- **Where to look**: `browser/patches/chromium/chrome/browser/ui/views/frame/browser_view.cc.patch`, `browser/foundation/main_menu_mac.mm`, `browser/foundation/settings_window.cc`.
- **Checks**: `Cmd+Shift+D` toggles the toolbar cleanly with sidebar open or collapsed; toggling full URL updates the displayed URL immediately.

### 7. Enable Picture in Picture when you leave a video tab

- **Pref**: Local State boolean `myarc.auto_pip_on_tab_switch` (default `true`).
- **Implementation**: when leaving a tab with active playing video (respecting `disablePictureInPicture`), automatically pop out a Picture-in-Picture window; close PiP and restore playback in-page when returning to that tab. Build on Chromium's `AutoPictureInPictureTabHelper` and `PictureInPictureWindowManager` rather than a custom player.
- **Where to look**: `browser/foundation/browser_workspace_adapter.cc`, `chrome/browser/picture_in_picture/auto_picture_in_picture_tab_helper.{h,cc}`.
- **Checks**: switching away from a playing HTML5 video tab opens PiP when on and does not when off; returning to the tab closes PiP; muted/background-paused videos do not trigger PiP.

## Verification

Every phase runs the standard gates in `AGENTS.md` (`check_docs.py`, `cargo fmt`, `rustfmt`, `cargo clippy`, `cargo test`, `export_patches.py --check`) plus a native capture of `Settings > Advanced` and a live check of the new behavior.
