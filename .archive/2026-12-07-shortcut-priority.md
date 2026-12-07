# Per-Shortcut Priority: Prefer Websites vs Prefer myArc

Date: 2026-12-07
Status: Implemented (Linux build & C++ unit checks verified; macOS runtime capture pending on Mac)
Follow-up to: [Custom Shortcuts and Settings > Shortcuts Panel](../.plans/2026-12-05-custom-shortcuts.md)

## Goal

Close the remaining Shortcuts parity gap from the Arc Settings walkthrough: let users choose, per shortcut, whether a website or myArc gets the keypress first when both use the same key combination, with quick double-press override when Prefer Websites is active.

## Scope

- Per-shortcut **Prefer Websites** vs **Prefer myArc** setting in `Settings > Shortcuts`.
- Shared priority persistence and O(1) cache in `browser/foundation/shortcut_prefs.{h,cc}`.
- Per-window 600ms double-press override tracker so a website consuming a key (`event.preventDefault()`) never blocks myArc when you press the shortcut twice quickly.
- Runtime dispatch on both macOS and Linux through Chromium's existing `IsReservedCommandOrKey` path.
- Keep `Quit myArc` (`IDC_EXIT`) locked to **Prefer myArc** so a page cannot trap quit, and keep Chromium's fullscreen exit safety intact.

### Out of scope

- Full-screen `Esc` behavior toggle (tracked separately as its own follow-up).

## Behavior

1. **Defaults**: when no priority override is stored for an action, fall back to Chromium's existing `IsReservedCommand(command_id)` split (the 12 stock reserved commands such as `Cmd+W`, `Cmd+T`, `Cmd+N`, `Cmd+Q`, and tab cycling default to **Prefer myArc**; everything else defaults to **Prefer Websites**). Existing installs see zero behavior change on upgrade.
2. **Prefer myArc**: `IsReservedCommandOrKey` returns `true`. myArc handles the shortcut before Blink receives the keypress.
3. **Prefer Websites**: `IsReservedCommandOrKey` returns `false`, so the page gets first shot.
   - If the page does not consume the event, myArc executes the command on the unhandled fallback path as usual.
   - If the page consumes the event (`preventDefault()`), pressing the same shortcut a second time within **600ms** (non-auto-repeat keydown) overrides the page and runs myArc's command.
   - Any unrelated non-modifier keydown, window focus loss, command execution, or timeout disarms the pending double-press state.
   - Key auto-repeat (`event.isARepeat` / `kIsAutoRepeat`) never arms or triggers the double-press override.

## Architecture and wiring

### 1. Persistence and cache (`browser/foundation/shortcut_prefs.{h,cc}`)

- Register a second Local State dictionary pref `myarc.shortcuts.priorities` alongside `myarc.shortcuts.overrides` in `RegisterShortcutPrefs` (`browser_ui_prefs.cc`).
  - Maps `action_id -> "browser" | "website"`.
  - Storing priorities in a separate dictionary keeps `myarc.shortcuts.overrides` backward-compatible with existing profiles and lets users toggle priority without remapping the key combo.
  - Bound stored entries by `kMaxShortcutOverrides` (128) and ignore unknown IDs or invalid values.
- Mirror priorities into `ShortcutCache` (`std::map<int, ShortcutPriority> priority_by_command`) for O(1) lookup on the UI thread without a `PrefService*`.
- Public API additions:
  - `enum class ShortcutPriority { kPreferBrowser, kPreferWebsite };`
  - `bool IsShortcutPriorityLocked(int command_id);` (`true` for `IDC_EXIT`).
  - `ShortcutPriority DefaultShortcutPriority(int command_id);`
  - `ShortcutPriority GetEffectiveShortcutPriority(const PrefService* local_state, std::string_view id);`
  - `ShortcutPriority GetEffectiveShortcutPriorityForCommand(int command_id);`
  - `bool HasPriorityOverrideById(const PrefService* local_state, std::string_view id);`
  - `void SetShortcutPriority(PrefService& local_state, std::string_view id, ShortcutPriority priority);` (removes the stored entry when set back to the default, reloads cache, notifies callbacks).
- Include priority overrides in `HasShortcutOverrideById`, `HasAnyShortcutOverrides`, `ResetShortcutOverride`, and `ResetAllShortcuts` so custom grouping and Reset controls cover both key and priority changes.

### 2. Double-press tracker (`browser/foundation/shortcut_priority_tracker.{h,cc}`)

Owned per-window on `BrowserCommandController` so windows never interfere with each other:

- `bool IsDoubleTapArmed(int command_id, base::TimeTicks now) const;`
  - Pure read-only check. Must not mutate state because macOS `prePerformKeyEquivalent:` calls `WillExecuteCommand` and then `ExecuteCommand` (which calls `WillExecuteCommand` again) for the same keypress.
- `void ArmDeferredWebsiteShortcut(int command_id, base::TimeTicks now);`
- `void Disarm();`
- `static constexpr base::TimeDelta kDoubleTapWindow = base::Milliseconds(600);`

### 3. Keyboard dispatch

- **Shared (`chrome/browser/ui/browser_command_controller.cc`)**:
  - In `IsReservedCommandOrKey(int command_id, const input::NativeWebKeyboardEvent& event)`:
    - Preserve existing guards for Apps mode (`TYPE_APP` / `TYPE_APP_POPUP`), Linux Peek `IDC_OPEN_FILE`, fullscreen `IDC_EXIT`/`IDC_FULLSCREEN`, and Linux content-editing hotkeys.
    - For catalog commands where `!IsShortcutPriorityLocked(command_id)`:
      - `kPreferBrowser` -> return `true`.
      - `kPreferWebsite` -> return `!(event.GetModifiers() & blink::WebInputEvent::kIsAutoRepeat) && shortcut_priority_tracker_.IsDoubleTapArmed(command_id, base::TimeTicks::Now())`.
- **macOS (`chrome/browser/ui/cocoa/chrome_command_dispatcher_delegate.mm`, `chrome/browser/ui/views/frame/browser_native_widget_mac.mm`)**:
  - In `prePerformKeyEquivalent:`: skip the double-tap override check when `event.isARepeat` is true (or pass `is_repeat` / guard before `WillExecuteCommand`).
  - In `BrowserNativeWidgetMac::PreHandleKeyboardEvent(event)`: when `EventUsesPerformKeyEquivalent(ns_event)` resolves to a catalog `command_id` whose effective priority is `kPreferWebsite` and `!ns_event.isARepeat`, call `controller->ArmDeferredWebsiteShortcut(command_id, now)` before returning `NOT_HANDLED_IS_SHORTCUT`. On any other non-modifier keydown, call `controller->DisarmShortcutDoubleTap()`.
  - In `BrowserNativeWidgetMac::ExecuteCommand(...)`: call `controller->DisarmShortcutDoubleTap()` whenever a command runs (covers both pre-responder and post-responder fallback paths).
- **Linux (`chrome/browser/ui/views/frame/browser_view.cc`)**:
  - In `BrowserView::PreHandleKeyboardEvent(event)`:
    - When `FindCommandIdForAccelerator(accelerator, &id)` succeeds and `IsReservedCommandOrKey(id, event)` returns `true`: disarm and execute via `focus_manager->ProcessAccelerator(accelerator)`.
    - When `IsReservedCommandOrKey` returns `false`, `event.GetType() == kRawKeyDown`, `!(event.GetModifiers() & kIsAutoRepeat)`, and `GetEffectiveShortcutPriorityForCommand(id) == kPreferWebsite`: arm `{id, now}` before returning `NOT_HANDLED_IS_SHORTCUT`.
    - When `FindCommandIdForAccelerator` returns `false` on a non-modifier `kRawKeyDown`: disarm.
  - In `BrowserView::HandleKeyboardEvent(event)`: disarm when an unhandled event triggers a browser accelerator.
- Disarm on window deactivation / focus loss so stale arm state never leaks across window switches.

### 4. Settings UI (`browser/foundation/settings_window.cc` -> `ShortcutsPage`)

- In the right-hand detail panel (between `detail_hint_` and `conflict_panel_` / action buttons):
  - Label: `When a website uses this shortcut`
  - Two-option segmented control: **Prefer Websites** | **Prefer myArc**
  - Footnote when **Prefer Websites** is selected: `Press twice quickly to trigger myArc anyway.`
  - Hidden when the selected shortcut is unbound (`---`).
  - Disabled on `Quit myArc` with note `Always handled by myArc.`
- Update `detail_status_` to show custom status when either the key or priority differs from default.
- Expose accessible names (`"Prefer Websites"`, `"Prefer myArc"`) and selected state so keyboard focus and `bgcapture.swift` can interact with both buttons.

## Verification

1. **Unit tests**:
   - `shortcut_prefs`: default priority matches `IsReservedCommand`, setting browser/website priority, reset single removes priority override, `ResetAllShortcuts` clears both prefs, malformed values ignored, 128-entry cap enforced, `IDC_EXIT` stays locked.
   - `ShortcutPriorityTracker`: armed inside 600ms returns true, expired past 600ms returns false, mismatched command returns false, `Disarm()` clears state.
2. **Patch and repo gates**:
   - `python3 tools/export_patches.py` and `python3 tools/export_patches.py --check`
   - `python3 tools/check_docs.py`
   - `cargo fmt --all -- --check`, `cargo clippy --workspace --all-targets --locked -- -D warnings`, `cargo test --workspace --locked`
3. **Native visual capture**:
   - Capture `Settings > Shortcuts` with a selected row in both **Prefer Websites** and **Prefer myArc** states, plus `Quit myArc` (locked state), verifying layout inside `684 x 650`.
4. **Live interaction check (macOS and Linux)**:
   - Open a synthetic local HTML page with `window.addEventListener('keydown', e => { if ((e.metaKey || e.ctrlKey) && (e.key === 's' || e.key === 'w')) { e.preventDefault(); count++; } })`:
     - `Show/Hide Sidebar` set to **Prefer Websites**: first press increments page counter and leaves sidebar unchanged; quick second press toggles the sidebar; on a normal page without `preventDefault()`, single press toggles immediately.
     - `Show/Hide Sidebar` set to **Prefer myArc**: first press toggles the sidebar immediately and page counter stays `0`.
     - `Archive Tab` (`Cmd+W` / `Ctrl+W`) set to **Prefer Websites**: first press hits the page; quick double-press closes the tab.
     - `Quit myArc` stays locked and cannot be intercepted by the page.
5. **Docs and post update**:
   - Log 3 lines in `log/DEVLOG.md`, update `docs/ALPHA.md` if applicable, and remove the remaining-gap note in the Arc parity post once shipped.
