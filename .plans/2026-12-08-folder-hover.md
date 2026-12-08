# Folder hover popover

Date: 2026-12-08
Status: Built on macOS; hover, keyboard, Linux and VoiceOver checks open

## Goal

Hovering a closed folder row in the sidebar opens a floating panel to the right of the sidebar, as in Arc (`/tmp/myarc-m5/arc-folder-hover.png`): a search field on top, then the folder's links with favicon, title and a muted "last visited" time. Clicking a link opens it without opening the folder.

## Current state

- `SidebarView::MakeFolder` (`browser/foundation/sidebar_view.cc`) builds a `FolderRow` that already tracks hover for its own fill (`GetFills(...).tile`, radius 10). A click toggles the folder through `Delegate::SetFolderOpen`.
- A closed folder hides its Pins except the selected or live one (`show_items` in the row loop). `FolderRecord.items` (ids) and `model.pins` (`ItemRecord`) still hold every link, and nested folders are their own `FolderRecord` with `parent_id` and `depth`.
- **There is no last-visit time for Pins.** `ItemRecord.last_viewed_secs` is only recorded for Today (temporary) items and is reset to 0 when an item is pinned or moved (`crates/workspace/src/lib.rs`, `drag.rs`). The only source is Chromium history by URL. `BrowserWorkspaceAdapter` already holds a `history::HistoryService` observer (`HistoryWatcher`) and a history-backed favicon cache (`SavedIcon`, `CachedIcon`).
- Reusable pieces: `PaintDarkGlassSurface` (`glass_surface.cc`) and the toast's glass tokens (`toast.cc`) for the panel look; `feed_popover.cc` as the pattern for a views popup with its own source_set. Not reusable as is: the toast (fixed top-right, no input) and `BubbleDialogDelegate` (it activates and closes on deactivate, which a hover panel must not do). I found no list view in the Command Bar to borrow (it lives in the Chromium `browser_view` patches, which I only grepped).

## Behavior

**Opens**
- Only for a closed folder row. An open folder already shows its links. RSS/Feeds folders are skipped in v1.
- After the pointer rests on the row for 300 ms. While a panel is already showing, moving to another closed folder row swaps it at once.
- Keyboard: with focus on a closed folder row, Right Arrow opens the panel and puts focus in the search field. Enter and Space keep toggling the folder. (Check how arrows move in the sidebar first; `TrackFocus` is the hook.)

**Closes**
- 200 ms after the pointer leaves both the row and the panel, so the diagonal move from row to panel works.
- Immediately on: click on the folder row (it toggles open), Escape (focus returns to the folder row), a link click, window deactivation, Space or Profile switch, a row drag starting, a context menu opening, sidebar scroll, and the folder being deleted or opened by other means.
- Rows rebuild on title and load ticks (the sidebar re-sends hover at `sidebar_view.cc` ~2089), so the panel is keyed by folder id, not by row view pointer.

**Search**
- Case-insensitive substring over the link's name (the Pin's own name), page title, and URL host and path. Empty field lists everything. No matches shows "No results".
- Matches the folder's whole subtree, flat, in tree order. See open question 3.

**Rows**
- Favicon (`SavedIcon`, globe when none), title, and the last-visit line. Highlight follows the pointer and Up/Down, same fill as `FolderRow`.
- Last visit comes from `HistoryService::QueryURL` per canonical URL, fetched once per open and cached for that open. Format with `ui::TimeFormat` elapsed ("1 week ago"; confirm the elapsed format yields "ago"). A link with a live page shows "Open now".
- Unknown (never visited, history cleared, private window where history is off): show the host in the same muted style, so rows keep one height and nothing looks broken. History deletions (`OnHistoryDeletions`) refresh an open panel.

**Click on a row**
- Activates the Pin exactly as a sidebar click does (loads a dormant Pin into a live tab and selects it), closes the panel, and leaves the folder closed. The folder then shows that link as its selected child, as today.
- Enter on the highlighted row does the same. Modifier-clicks are out of scope.

**Nested folders**
- A closed nested folder row is only visible when its ancestors are open, and gets its own panel for its subtree. A closed parent's panel includes the nested links (flat) rather than nested rows.

## Linux

- Hover and keyboard work the same. The panel is a non-activating popup widget positioned inside the window, so it needs no xdg_popup beyond what views already does.
- `glass_mac.h` has an inline `ShouldReduceTransparency` stub off Mac; Linux gets a solid rounded fill and rim from `GetFills`, no glass. Check on bb8 under a tiling window manager that the popup doesn't tile or steal focus.

## Accessibility

- Hover isn't the only path: the keyboard route above is required, not optional.
- The search field is named "Search <folder>". Results are a list with list items; the highlighted row is announced with its title and last-visit text. VoiceOver hears "<n> links" when the panel opens and when the query changes the count.
- Escape closes and returns focus to the folder row. Tab leaves the panel and closes it.
- Light and dark Spaces both work because colors come from `GetFills`, not fixed dark values. Honor reduced transparency and reduced motion (no fade).

## Files

- New `browser/foundation/folder_popover.{h,cc}` and a `folder_popover` source_set in `browser/foundation/BUILD.gn`, following `feed_popover`.
- New `browser/foundation/folder_popover_logic.{h,cc}`: pure search matching and relative-time text, with a unit test (pattern: `library_logic.cc`).
- `browser/foundation/sidebar_view.{h,cc}`: `FolderRow` hover and key hooks, the open/close timers, calling the popover from `MakeFolder`, closing on rebuild triggers.
- `browser/foundation/browser_workspace_adapter.{h,cc}`: `FolderLinks(folder)` returning title, name, URL, icon, live flag, and an async last-visit lookup. This file has uncommitted edits from another agent right now, so land this after those do.
- A capture flag `--myarc-capture-folder-popover=<folder id>` in the style of `MaybeScheduleBlockerPopupForCapture`, so `tools/capture_native.sh` can screenshot it.
- Docs: three lines in `log/DEVLOG.md`, one entry in `.plans/INDEX.md`, and a behavior contract if Arc parity is claimed.

## Checks

- Unit: search matching (name vs title vs URL, case, no match), relative-time text including unknown and clock skew.
- Live on macOS with the CLI's `hover`: panel opens after the delay, swaps between folders, survives a row rebuild, closes on leave, Escape and click; a link click opens the Pin and the folder stays closed.
- Keyboard-only pass and a VoiceOver pass. Capture at 1512x850 on macOS and on Linux. Needs Mauricio's go for any keyboard-level or foreground run (see memory).

## Decisions

1. Hover does not take focus. The search field gets focus on a click in it or on a keyboard open.
2. Last visit comes from browser history only. Cleared history shows the host.
3. Nested folders: flat subtree list.
4. RSS/Feeds folders are skipped.
5. Hover delay 300 ms, close grace 200 ms.
