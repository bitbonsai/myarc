# Top Toolbar Polish (`Address Bar in Toolbar`)

**Status:** Implemented 2026-12-24 (t006, Chromium `ecd8fd025d`): pill spans the page card with navigation and pinned extensions inside, per the lead's revised design. Screenshots pending.
**Goal:** Re-enable `Address Bar in Toolbar` (`Show Toolbar`, `Cmd+Shift+D` / `Ctrl+Shift+D`) only after its vertical alignment, page-card alignment, address pill proportions, and pinned extension icons meet macOS / Arc visual quality across all layout states.

## Problems Observed in `v1.1.0` / `v1.1.1`

1. **Double top inset & mismatched vertical midlines:**
   - `top_container` (`kMyarcToolbarHeight = 40`) sat above `kMyarcPageCardInset (8 DIP)` + card border (`3 DIP`), creating a `51 DIP` top gap.
   - macOS centered the traffic lights inside `40 DIP` (`y = 20.8 DIP`), while the sidebar toggle and address pill centered at `y = 24 DIP` (`3 DIP` off from the traffic lights).
2. **Not aligned with the content box (page card) below:**
   - Left nav (`← → ↻`) started at a hardcoded `x = 12`, ignoring the page card's actual left edge (`0` beside a left sidebar, `8` when sidebar is hidden or on the right).
   - Right pinned extensions ended at `width - 12`, not flush with the page card's right edge (`width - 8`).
   - Address pill centered on `ToolbarView` rather than the page card bounds.
3. **Icons & pill internals:**
   - `ToolbarView` forced `extensions_container_->SetMyarcSidebarMode(true)` in top-toolbar mode, which was built for the sidebar URL pill hover reveal (no ink-drop hover circle, `FooterTooltip`, hidden extensions menu button, cramped badge placement).
   - Inside the `28 DIP` pill, inline chips (`Reading mode`, `RSS`, `Boost`, `Copy URL`) and icons were sized for the taller `36 DIP` sidebar pill.

## Plan

### 1. Single shared vertical midline (`y = 23 DIP` in a `46 DIP` strip)
- **Files:**
  - `chrome/browser/ui/views/frame/layout/browser_view_tabbed_layout_impl.cc`
  - `chrome/browser/ui/views/toolbar/toolbar_view.cc`
- Set `kMyarcToolbarHeight = 46` and drop the extra `top_inset` (`top_inset = 0`) on the page card when `IsParentedTo(views().toolbar, views().top_container)`.
- Result: `top_container` spans the exact `46 DIP` strip from window top (`y = 0`) to the page card top (`y = 46`).
- Center **every** control on **`y = 23 DIP`**:
  - macOS traffic lights (auto-centered inside `46 DIP` titlebar → `y = 23 DIP`)
  - Sidebar toggle (`28×28` or `32×32` centered on `y = 23 DIP`)
  - Navigation buttons (`← → ↻`, `28×28` hit targets, `y = 9..37`)
  - Address pill (`28 DIP` tall, `y = 9..37` → exact `9 DIP` above, `9 DIP` below to page card)
  - Pinned extensions (`28×28` buttons, `y = 9..37`)

### 2. Align horizontally to the page card below
- **File:** `chrome/browser/ui/views/toolbar/toolbar_view.cc`
- Derive `card_left` and `card_right` from the active layout state:
  - **Sidebar on Left (visible):** `card_left = 0`, `card_right = width() - 8`
  - **Sidebar on Right (visible):** `card_left = max(8, traffic_lights_right + 8)`, `card_right = width()`
  - **Sidebar Hidden:** `card_left = traffic_lights_right + toggle_width + 12`, `card_right = width() - 8`
- Place:
  - **Leading nav (`← → ↻`):** starting at `card_left` (tight `28 DIP` pitch, crisp `16 DIP` icons).
  - **Trailing extensions:** ending flush at `card_right`.
  - **Address pill:** centered over `[card_left, card_right]`, clamped cleanly with `12 DIP` gutters between leading nav and trailing extensions, max width `640 DIP`.

### 3. Fix pinned extension icons & pill internals
- **Files:**
  - `chrome/browser/ui/views/extensions/extensions_toolbar_desktop.{h,cc}`
  - `chrome/browser/ui/views/location_bar/location_bar_view.{h,cc}`
- **Extensions:** Stop using `SetMyarcSidebarMode(true)` in top-toolbar mode. Add a dedicated top-toolbar mode (or keep standard toolbar mode with transparent container border): `28×28` centered buttons, subtle hover ink-drop circle, clean badge alignment, and visible extensions menu button when needed.
- **Address pill:** `28 DIP` height, `8 DIP` corner radius (matching the page card's corner language), `-1pt` omnibox font (`SetMyarcCompactFont(true)`), and `14–16 DIP` vertically centered inline chips/actions (`Reading mode`, `RSS`, `Boost`, `Copy URL`).

### 4. Re-enable menus & screenshots
- Restore `Address Bar in Sidebar` / `Address Bar in Toolbar` in:
  - `browser/foundation/main_menu_mac.mm`
  - `browser/foundation/sidebar_view.cc`
- Restore `('toolbar', 'Show Toolbar', ...)` in `site/screenshots.py` with fresh macOS + Linux `2880×1800` captures.

## Verification Matrix (Native Captures Required Before Shipping)

Capture and measure exact pixel coordinates on macOS (and Linux Wayland) for all 4 states:
1. **Sidebar on Left + Top Toolbar** (with pinned extension + `Reading mode` chip) — verify traffic lights, toggle, nav, pill, and extension icon all share `y = 23 ± 1 DIP` and align with page card edges.
2. **Sidebar on Right + Top Toolbar** — verify nav buttons clear macOS traffic lights cleanly and right edge aligns with sidebar.
3. **Sidebar Hidden + Top Toolbar** — verify traffic lights + sidebar toggle + nav + centered pill + right extensions align cleanly.
4. **Narrow window (`900 DIP`)** — verify pill shrinks cleanly with `12 DIP` gutters and zero overlap.
