# Split View Controls, Icons, and Drag-to-Split

Date: 2026-11-29
Status: Planned (ready for implementation in a dedicated session)

## Goal

Bring myArc's Split View pane header, split menu, and tab-dragging gestures in line with Arc:
- Match Arc's pane header icons and active-only visibility.
- Replace the 2-item split menu (dropping `Expand Current Split`) with Arc's pane-management menu and icons.
- Support dragging Today tabs to create splits (both onto another Today tab in the sidebar and onto the left/right edge of the active page viewport).

## 1. Split pane header icons & active-only visibility

Files:
- `browser/foundation/split_pane_header.h`
- `browser/foundation/split_pane_header.cc`
- `browser/foundation/icons.h`

Changes:
- **Split menu button icon:** Replace `kSpaceMoreIcon` (`...`) with the two-pane split rectangle icon (`[|]`). Reuse `kPeekSplitIcon` in `browser/foundation/icons.h` if it matches at 14 DIP, or add a dedicated `kSplitColumnsIcon` with a vertical center divider.
- **Site Controls icon:** Match Arc's rounded-box sliders glyph (currently bare `kSlidersHorizontalIcon`).
- **Active-only visibility:** Keep `site_controls_` and `split_menu_` visible only when `active_ == true`. Inactive panes show only Back, Forward (dimmed), centered domain, and Close (`×`). Reload remains active-or-hovered only.
- **Active/open button highlight:** Paint a subtle rounded-square pill behind Site Controls and Split View when hovered or while their menu/popover is open.

## 2. Replace Split View menu items & add menu icons

Files:
- `browser/foundation/split_pane_header.cc`
- `browser/foundation/command_ids.h`
- `browser/foundation/browser_workspace_adapter.h`
- `browser/foundation/browser_workspace_adapter.cc`
- `browser/foundation/icons.h`
- `crates/workspace/src/split.rs`
- `browser/foundation/bridge.rs`

Build the `ui::SimpleMenuModel` dynamically on open (so enabled/disabled states and labels reflect the pane's current position and layout), with a vector icon on every row:

1. **Move Left** (`←]` icon) — enabled only when this pane is not the leftmost/topmost pane (`pane_index > 0`). Swaps panes via Chromium's `TabStripModel::ReverseTabsInSplit()` and a new `Workspace::swap_split(item_id)` in `crates/workspace/src/split.rs` (exposed through `browser/foundation/bridge.rs`) so the sidebar split row order and persisted snapshot stay in sync.
2. **Move Right** (`[→` icon) — enabled only when this pane is the leftmost/topmost pane (`pane_index == 0`). Same swap path.
3. *(separator)*
4. **Separate Tab from Split** (`↙` out-of-split icon) — replaces `Separate All Tabs`; runs `IDC_MYARC_SEPARATE_SPLIT`.
5. **Convert to Vertical Split View** / **Convert to Horizontal Split View** (stacked-panes / side-by-side-panes icon) — toggles Chromium's existing `SplitTabLayout::kSideBySide` ↔ `SplitTabLayout::kStacked` (`components/split_tabs/split_tab_visual_data.h`).
   - Verify `MultiContentsView` under `--myarc-visual-parity` when `kStacked`: `kMyarcPaneGap` along the vertical axis, `#0B86FE` active ring bounds, resize handle orientation, and `SplitPaneHeader` layout on top and bottom cards.
   - Start with runtime layout toggle; persisting `stacked` vs `side_by_side` in `Split` can follow if needed.

Explicitly deferred (out of scope for this slice):
- **Add Left Split / Add Right Split:** Chromium's `MultiContentsView` is 2-pane only (`contents_container_views_[0..1]`). Omit these until 3+ pane splits are designed separately rather than shipping disabled stubs.
- **Share Split View...:** Hosted sharing is out of scope per `AGENTS.md`.
- **Drop `Expand Current Split`** from the split header menu.

## 3. Drag tabs to split

Files:
- `browser/foundation/sidebar_view.h`
- `browser/foundation/sidebar_view.cc`
- `crates/workspace/src/drag.rs`
- `browser/patches/chromium/chrome/browser/ui/views/frame/browser_view.cc.patch` (via `~/.cache/myarc-m0/chromium/src/chrome/browser/ui/views/frame/browser_view.cc`)

Support both Arc entry points:

### A. Sidebar drag-onto-tab (Today tab → Today tab)
- Currently `SidebarView` (`browser/foundation/sidebar_view.cc`) only resolves Today rows to `DropTargetKind::Today` with a horizontal insertion line for reordering.
- When dragging an unsplit Today tab over another unsplit Today tab in the same Space, divide the target row into three hit bands:
  - Top ~25%: reorder before (existing horizontal line).
  - Middle ~50%: **drop to split** — draw a rounded outline / pill highlight around the target row instead of an insertion line.
  - Bottom ~25%: reorder after (existing horizontal line).
- On drop in the middle band: call `Delegate::CreateSplit(target_item, dragged_item)` → `BrowserWorkspaceAdapter` → `Workspace::create_split` + `SyncSplits()`.
- Guard rails: disallow splitting a tab with itself, an already-split tab, or Pins/Favorites (matching `crates/workspace/src/split.rs`).

### B. Drag Today tab onto page viewport edge (left / right)
- When a sidebar drag of an unsplit Today tab of the current Space moves past the sidebar's right edge over `MultiContentsView` (while not already in a split):
  - Show a translucent rounded drop-target card over the left or right half of `MultiContentsView` (reusing or mirroring Chromium's `MultiContentsDropTargetView` styled to match myArc's rounded card).
  - On drop: call `CreateSplit(dragged, active)` for the left half or `CreateSplit(active, dragged)` for the right half.

## 4. Verification checklist

- **Rust:**
  - Unit tests for `Workspace::swap_split` (swaps `left`/`right`, persists cleanly, no-op on unsplit item).
  - `cargo fmt --all -- --check`
  - `rustfmt --check --edition 2024 browser/foundation/bridge.rs`
  - `cargo clippy --workspace --all-targets --locked -- -D warnings`
  - `cargo test --workspace --locked`
- **Chromium & repo:**
  - Rebuild `out/MyarcRelease` `chrome` under `/usr/bin/lockf -k /tmp/myarc-build.lock`.
  - `python3 tools/export_patches.py --check`
  - `python3 tools/check_docs.py`
- **Visual & interactive checks (`tools/capture_native.sh` and `myarc-dev`):**
  1. Active pane shows Site Controls box + `[|]` split icon + Close; inactive pane shows only Back, Forward, domain, and Close.
  2. Split menu opens with icons, accurate `Move Left` / `Move Right` enabled states, swaps panes cleanly in both viewport and sidebar, separates cleanly, and toggles `Convert to Vertical Split View` (stacked layout) with proper gap and active ring.
  3. Dragging a Today tab onto the middle of another Today tab highlights the target row and creates a split; top/bottom edges still reorder cleanly.
  4. Dragging a Today tab onto the left/right edge of the viewport shows the drop card and opens the split on the chosen side.
