# Profiles settings parity

Date: 2026-12-05
Status: Implemented

## Goal

Bring myArc's `Settings > Profiles` to practical parity with Arc by adding per-Profile search controls, download location, and Chromium data/settings deep links, while reorganizing Profile rename/icon editing into the list footer so the right column stays compact.

## Out of scope (explicitly skipped)

- **New documents** dropdown: Arc-specific shortcut for `doc.new` / Notion templates; myArc has no backing feature for it.
- **Account**, **Max**, and **Icon** top tabs: already intentionally omitted from `SettingsWindow` (no account, AI off by default, no app icon picker).

## Profile loading and cross-Profile safety

Today `ProfilesPage` (`browser/foundation/settings_window.cc`) only queries already-loaded Profiles via `ProfileManager::GetProfileByPath` (`browser/patches/chromium/chrome/browser/ui/views/frame/browser_view.cc.patch`), which leaves `Archive tabs after` disabled on unloaded Profiles.

- **Async Profile loading**: selecting an unloaded Profile in `ProfilesPage` should load it via `ProfileManager::LoadProfileByPath` without opening a browser window, then refresh the right pane once ready. Guard callbacks with `WeakPtr` and the currently selected Profile ID so fast switching never applies stale data.
- **Profile-scoped deep links**: every `chrome://settings/...` link on this page must open in the *selected* Profile, never in the Settings window's owning Profile if they differ. Reuse an open window of the selected Profile when one exists, or open one for that Profile (`profiles::FindOrCreateNewWindowForProfile`), so users cannot accidentally edit the wrong Profile's passwords or clear the wrong Profile's browsing data.

## Layout note

`SettingsWindow` is fixed at `684 x 650` (`browser/foundation/settings_window.cc`). To fit the Search card, Archive/Download card, and 5-row "Your Data and Settings" card cleanly on the right:

- Keep the left `Your Profiles` panel with Space counts, `+` (New Profile), and `-` (Delete Profile), and add Arc's third footer button (edit/rename) for changing the selected Profile's name and icon.
- Wrap the right column in a `views::ScrollView` if content height exceeds the window body under larger font metrics.
- Add a clickable `Learn more.` link at the end of the intro copy pointing to `https://myarc.dev/docs/spaces-and-profiles/`.

## Phases

### 1. Async Profile loading and Profile-scoped deep links

Lay the plumbing so every right-pane control works on any Profile in the list, loaded or not.

- **Interface**: extend `SettingsWindow::Profiles` in `browser/foundation/settings_window.h` with:
  - `ensure_loaded(id, done)` to asynchronously load an unloaded Profile via `ProfileManager::LoadProfileByPath`.
  - `open_settings_page(id, subpage)` to open a Chromium settings URL (`chrome://settings/...` or `chrome://password-manager/passwords`) in the selected Profile.
- **Wiring**: implement both in `BrowserView::CreateMyarcSettingsWindow()` (`browser/patches/chromium/chrome/browser/ui/views/frame/browser_view.cc.patch`).
- **Immediate win**: `Archive tabs after` becomes editable for unloaded Profiles too once loaded.
- **Checks**: selecting an unloaded Profile loads its archive timer without opening a stray browser window; switching Profiles mid-load does not flash stale values.

### 2. List-footer edit button and right-column layout

Free vertical space on the right for the three Arc cards without losing rename, icon picking, or the "Used by" Space list.

- **Left footer**: add the edit button next to `+` and `-` in `ProfilesPage` (also reachable by double-clicking a Profile row). Clicking it opens an inline rename field or compact popover with Name, Icon picker, and the "Used by" Spaces list, reusing existing `profiles_.rename` and `profiles_.set_icon` callbacks and validation.
- **Intro link**: turn `Learn more.` in the intro text into a clickable link opening `https://myarc.dev/docs/spaces-and-profiles/`.
- **Right column**: replace the single `Name / Icon / Archive` detail card with the three-section stack (Search card, Archive + Download card, `Your Data and Settings` card).
- **Checks**: creating, renaming, changing icon, and deleting Profiles still enforce all existing refusals (last Profile, in-use Spaces, open windows); keyboard navigation (`Enter`/`Escape`) works on rename.

### 3. Search card

Per-Profile search engine controls matching Arc's top right card.

- **Controls**:
  - **Search engine** pop-up button: lists the selected Profile's selectable search engines from `TemplateURLServiceFactory::GetForProfile(profile)` and calls `SetUserSelectedDefaultSearchProvider` on pick. If `TemplateURLService::loaded()` is false on a freshly loaded Profile, subscribe via `RegisterOnLoadedCallback` and refresh when ready.
  - **Manage search** (`Search Settings…` button): calls `open_settings_page(id, "searchEngines")` (`chrome://settings/searchEngines`).
  - **Include search engine suggestions** toggle: reads and writes `prefs::kSearchSuggestEnabled` on the selected Profile's `PrefService`.
- **Checks**: changing the default search engine or suggestions toggle in Profile B takes effect in Profile B's command bar/omnibox, leaves Profile A unchanged, and persists across restart.

### 4. Download location

Add **Download location** beneath **Archive tabs after** in the middle card.

- **Backing prefs**: read `DownloadPrefs::FromBrowserContext(profile)->DownloadPath()` (backed by `prefs::kDownloadDefaultDirectory`) and optionally `prefs::kPromptForDownload`.
- **UI**: pop-up button showing a folder icon and the current folder's basename (full path in tooltip), with choices for `Choose…` (opens `ui::SelectFileDialog::SELECT_FOLDER` parented to the Settings widget), `Downloads` (reset to system default), and `Ask where to save`.
- **Checks**: choosing a custom folder on Profile B saves downloads from Profile B there while Profile A continues using its own folder; state persists across restart.

### 5. "Your Data and Settings" card

Five deep-link rows at the bottom of the right column using the existing rounded icon tile style (`kTileSize = 20`, `kTileRadius = 5`) and a trailing right arrow:

- **Privacy and Security** -> `chrome://settings/privacy`
- **Passwords** -> `chrome://password-manager/passwords`
- **Credit Cards** -> `chrome://settings/payments`
- **Notifications** -> `chrome://settings/content/notifications`
- **Clear Browsing Data** -> `chrome://settings/clearBrowserData`

Each row invokes `open_settings_page(selected_id, subpage)` so credential, payment, and privacy UI stays inside Chromium's native machinery for the selected Profile.

- **Checks**: clicking each row opens the exact subpage in the selected Profile; when Profile B is selected from a Settings window opened in Profile A, the tab opens in Profile B.

## Verification

Every phase runs the standard gates in `AGENTS.md`:
- `python3 tools/check_docs.py`
- `cargo fmt --all -- --check`
- `rustfmt --check --edition 2024 browser/foundation/bridge.rs`
- `cargo clippy --workspace --all-targets --locked -- -D warnings`
- `cargo test --workspace --locked`
- `python3 tools/export_patches.py --check`

Plus a native capture of `Settings > Profiles` compared against the Arc reference screenshot, and a live two-Profile check confirming per-Profile isolation for search, downloads, and deep-linked Chromium settings pages.
