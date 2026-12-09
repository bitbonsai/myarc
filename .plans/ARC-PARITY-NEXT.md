# Arc parity: Downloads, Archive, Screenshot, Media

Date: 2026-12-09
Status: Proposed
Scope: four sidebar/Library items that close the remaining visual and behavioral gaps against Arc. Each item is independent and can ship alone, in the order below.

Shared rules: pages, file names and folder contents are untrusted input — bound counts, string lengths and decode sizes, and show a readable empty or error row instead of dropping the section. No new network access. Linux gets the same rows and the same strings; only the file-thumbnail backend differs.

## #6 Downloads stack polish

### Goal

Each row of the sidebar Downloads stack reads as a real recent file: `name`, a relative age (`14 hours ago`), and a crisp visual that says what the file is — a page thumbnail for images and PDFs, an SVG glyph plus extension for everything else.

### Current state

- `browser/foundation/downloads_stack.cc` already draws a rounded 8 DIP square, a generic `kInsertDriveFileOutlineOldIcon`, an extension label, and `library::AgeLabel` (`Just now`, `N minutes/hours/days ago`).
- `SidebarView::DownloadPresentation` carries `thumbnail` and `is_video` from `MediaLibraryService` (`media_library_service.h`), filled by filename in `downloads_stack.cc` (`by_name.try_emplace`).
- Gaps: the age is computed in `Row::Update` only, so an open stack shows a stale `Just now`; every non-media file gets the same glyph; there is no distinction between a live download, a failed one and a finished one.

### Changes

1. `browser/foundation/library_logic.{h,cc}`: extend `AgeLabel` with `weeks` (`8 weeks ago`) and keep the existing minute/hour/day steps; add `FileKindLabel(base::FilePath)` returning a small enum (`kImage`, `kPdf`, `kVideo`, `kArchive`, `kDocument`, `kAudio`, `kCode`, `kOther`) from the lowercase extension. Both are pure functions and get unit tests.
2. `browser/foundation/downloads_stack.{h,cc}`:
   - Pick the glyph by `FileKindLabel` from existing `vector_icons` (`kInsertDriveFileOutlineOldIcon` stays as `kOther`; reuse any image/pdf/archive icons already in the tree, otherwise add them to `browser/foundation/icons.cc`).
   - Keep the extension label only for `kOther` and `kArchive`, where the glyph alone is ambiguous. Image, video and PDF rows show the thumbnail (already wired) and no label.
   - Restart the age label on a 60 s `base::RepeatingTimer` while the stack is visible, and recompute on show; stop it on hide.
   - Draw a thin progress arc over the thumbnail for an in-flight download when `DownloadPresentation` exposes progress (`received/total`); failed rows get a red `!` badge and a `Failed` second line. This needs two new fields on the presentation struct (see 3).
3. `browser/foundation/sidebar_view.h`: add `int64_t received_bytes = 0;` and `int64_t total_bytes = -1;` (or `std::optional<uint64_t>`) to `DownloadPresentation`, filled where the struct is built in `browser_view` from `DownloadItem`.
4. `browser/foundation/library_view.cc`: reuse `AgeLabel` (already used) and `FileKindLabel` for the Library Downloads list so both surfaces agree.

### Acceptance

- A stack opened once shows `14 hours ago` changing to `15 hours ago` without reopening.
- A `.png`, `.pdf`, `.mp4`, `.zip`, `.dmg` and unknown extension each draw a distinguishable row; PNG/PDF show a real thumbnail and no extension label.
- A download in progress shows an arc; a cancelled or failed one shows the failure state and no spinner.
- Unit tests for `AgeLabel` boundaries (59 s, 1 min, 23 h, 24 h, 6 d, 8 d, 8 weeks) and `FileKindLabel` for uppercase extensions and no extension.
- Linux: same rows; thumbnails come from `media_library_linux.cc`. If thumbnails are unavailable, the kind glyph is the fallback and the row keeps its height.

## #7 Date-grouped Archived Tabs + search

### Goal

Library > Archived Tabs groups rows under `Today`, `Yesterday`, `N days ago`, `1 week ago`, `N weeks ago`, with a `Search Archive...` field that filters title, URL host and Space name.

### Current state

- `library_logic.cc` already has `DayLabel(time, now)` (`Today`, `Yesterday`, `N days ago`) and `MatchesArchiveFilter(space, time, now, space_id, range)`.
- `library_view.cc` builds section headers from `DayLabel` and enables `search_` with the placeholder `Search Archive...`; rows are filtered by `library::MatchesSearch`.
- Gaps: `8 days ago` reads as a number instead of `1 week ago`; the search does not match Space names or URL hosts; a day with 0 matches still leaves a gap if the header is emitted before filtering (verify); the section does not scroll to the selected row.

### Changes

1. `library_logic.cc`:
   - `DayLabel`: after 6 days switch to weeks (`1 week ago` … `8 weeks ago`), after 8 weeks fall back to `N days ago`. Clamp future timestamps to `Today`. Add tests.
   - `MatchesSearch`: accept the archived tab's Space name and URL host in addition to the title. Keep it case-insensitive and substring-based; no fuzzy matching.
2. `library_view.cc`:
   - Emit a day header only when at least one row under it survives the search and filter.
   - Show the count-free header style the Downloads list already uses; keep the header sticky (`views::ScrollView` pinning) if the Downloads list already does.
   - Empty state strings stay distinct for “no archive” vs “no match”.
3. `library_logic.h`: no new types; `ArchivedTabPresentation` already carries `space_id` (added for the Space filter).

### Acceptance

- Archive with entries today, yesterday, 3 days ago, 8 days ago and 40 days ago renders `Today`, `Yesterday`, `3 days ago`, `1 week ago`, `5 weeks ago`.
- Typing a Space name or a URL host narrows the list; clearing restores every row and every header.
- A day whose rows are all filtered out shows no header.
- `library_logic` unit tests cover the week boundaries and the Space/host search.
- macOS and Linux draw the same headers; no platform-specific code.

## #8 Screenshot button in Site Controls

### Goal

The camera tile in the Site Controls popover captures the visible page, copies the PNG to the clipboard, and shows a `Screenshot copied` toast — one click, no share hub.

### Current state

- `site_control_center_view.cc` builds a camera `ActionTileButton` that runs `IDC_SHARING_HUB_SCREENSHOT`, which opens Chromium's share hub rather than taking the shot.
- `browser/foundation/control_tabs.cc` (`ScreenshotTaker`) already does `RenderWidgetHostView::CopyFromSurface` → `EncodeScreenshotBitmap` on a thread-pool task, with a 1280 px cap and page-refusal checks. It is tied to the CLI reply path and cannot be reused directly.
- `browser/foundation/toast.h` already draws controller toasts.

### Changes

1. `browser/foundation/browser_view.{h,cc}`: add `void CaptureScreenshot(bool copy_to_clipboard)` on `BrowserView`. It takes the active `WebContents`, gets its `RenderWidgetHostView`, and calls `CopyFromSurface(gfx::Rect(), bounds, timeout, callback)` guarded by `IncrementCapturerCount` exactly as `ScreenshotTaker::Start` does. Include `components/viz/common/frame_sinks/copy_output_result.h` (see AGENTS.md gotcha) before `base::BindPostTask`.
2. On the UI thread, encode to PNG on the thread pool (`EncodeScreenshotBitmap` is already in `control_tabs.cc`; move it to a shared `browser/foundation/screenshot.{h,cc}` and include it from both callers).
   - `copy_to_clipboard = true` (the Site Controls action): write the bitmap with `ui::ScopedClipboardWriter` (`WriteImage`), also the PNG as a file when the platform clipboard supports it. Show the existing toast with `Screenshot copied`.
   - `copy_to_clipboard = false` (menu item, follow-up): save to the default Downloads directory with a timestamped name and show `Saved to Downloads`.
3. `site_control_center_view.cc`: bind the camera tile to `BrowserView::CaptureScreenshot(true)` and close the popover after the call starts. Disable the tile when there is no committed `http(s)` page (same `can_boost`-style gate).
4. `browser_view` menu: add `Copy Screenshot` beside Copy URL, `Cmd+Shift+4`-free (do not steal a system shortcut), same code path with `true`.

### Acceptance

- Camera tile on a loaded page puts a PNG of exactly the visible page area on the clipboard and shows the toast within one frame budget (~300 ms on a warm page).
- Off-the-record windows copy to the clipboard and write nothing to Downloads.
- A blank, crashing or not-yet-committed tab shows `Couldn't capture this page` and copies nothing.
- Bitmap dimensions are capped at 1280 px on the long side; nothing larger is encoded.
- Instrumented test: shot a `data:`-free local page, paste into Preview, confirm size. Capture a Linux screenshot for `site/screenshots-src/linux/` and a macOS one for `site/screenshots-src/macos/`, registered in `site/screenshots.py`.
- Linux: clipboard image write goes through `ui::ScopedClipboardWriter` (X11/Wayland backends), no NSImage code in the shared path.

## #9 Library > Media grid

### Goal

Library > Media shows a 2-column grid of recent screenshots, images and videos from Downloads and Desktop, with search and drag-to-page.

### Current state

`browser/foundation/media_library_service.{h,cc}` plus `media_library_mac.mm` / `media_library_linux.cc` already implement the opt-in scan, pruning and thumbnails, and `downloads_stack.cc` consumes `MediaItemPresentation`. `.plans/2026-11-25-library-media.md` holds the full design for the opt-in card, 2-column grid, hover pills and lightbox; the Library section itself is still behind `IsBuilt(Section)`.

### Changes

1. `library_view.cc`: allow `Section::kMedia` in `IsBuilt`, wire `delegate_->GetMediaItems()` into the existing `list_` rebuild path, and reuse `library::MatchesSearch` over the filename.
2. `library_view.{h,cc}`: `MediaTile` (rounded 10 DIP tile, aspect-fit thumbnail on a white 2 DIP mat, play badge for video, filename pill on hover, skeleton while the thumbnail decodes). Drag starts through `delegate_->DragMediaItem(id)` on drag threshold.
3. `browser_view.cc`: implement the delegate methods the existing plan lists (`IsMediaLibraryEnabled`, `SetMediaLibraryEnabled`, `GetMediaItems`, `SetMediaLibraryShown`, `DragMediaItem`, `OpenMediaInPreview`, `RevealMediaInFinder`, `CopyMediaFile`), all forwarding to `MediaLibraryService`.
4. Drag-to-page: the file drag must expose `text/uri-list` and `NSFilenamesPboardType` so a page's drop target receives the file, and must be bound to the grid tile (not the whole Library). Use the existing `DragDownload` helper in `sidebar_view.cc`; do not add a second drag implementation.
5. Preference `myarc.library.media_enabled` (per Profile, default `false`) as in the 2026-11-25 plan; off-the-record Profiles stay disabled and never inherit it.

### Acceptance

- Media is opt-in: first open shows the `Show Media` card and scans nothing until pressed.
- Grid renders at most 120 items, 2 columns, 8 DIP gaps, in mtime-descending order; filenames with spaces and non-ASCII characters drag and open correctly.
- Search narrows by filename substring; an empty result shows `No media matches your search.`
- Dragging a tile onto a page `<input type=file>` fills the input on macOS and Linux.
- Turning Media off removes the grid, clears thumbnails and stops watchers within one frame.
- One clean macOS and one Linux screenshot registered in `site/screenshots.py`.
- Linux: `media_library_linux.cc` provides the same item list and thumbnails; when a folder is unreadable the section shows the permission state, not an empty grid.

## Order and dependencies

1. #6 and #7 are small, self-contained `library_logic` + view changes; ship together and add the `AgeLabel`/`DayLabel` unit tests first.
2. #8 needs the `screenshot.{h,cc}` extraction from `control_tabs.cc`; keep the CLI's reply path unchanged and its tests green.
3. #9 follows the 2026-11-25 plan; only the `IsBuilt` gate, the tile and the drag binding are new work beyond `MediaLibraryService`.

Each item ends with `cargo test --workspace --locked`, `python3 tools/check_docs.py` and a macOS screenshot check; Linux parity is verified on bb8 before the item is called done.
