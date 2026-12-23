#ifndef MYARC_SHORTCUT_PREFS_H_
#define MYARC_SHORTCUT_PREFS_H_

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/callback_list.h"
#include "base/containers/span.h"
#include "base/functional/callback.h"
#include "ui/base/accelerators/accelerator.h"
#include "ui/events/keycodes/keyboard_codes.h"

class PrefRegistrySimple;
class PrefService;

namespace myarc {

inline constexpr char kShowToolbarPref[] = "myarc.show_toolbar";

// Profile string pref: which window edge the sidebar docks to, "left" (the
// default) or "right". Each Profile keeps its own.
inline constexpr char kSidebarSidePref[] = "myarc.sidebar.side";
inline constexpr char kSidebarSideLeft[] = "left";
inline constexpr char kSidebarSideRight[] = "right";

// True when the Profile's `prefs` dock the sidebar on the right edge.
bool IsSidebarOnRight(const PrefService* prefs);

// Local State dictionary mapping stable shortcut action IDs to either:
//   - {"key": int(ui::KeyboardCode), "modifiers": int(ui::EventFlags)}
//   - null (explicitly unbound, shown as "---")
// Absent entries use their platform default.
inline constexpr char kShortcutOverridesPref[] = "myarc.shortcuts.overrides";

// Local State dictionary mapping stable shortcut action IDs to:
//   - "browser" (Prefer myArc: intercept before the page)
//   - "website" (Prefer Websites: let the page handle first; quick double-press
//                triggers myArc)
// Absent entries use DefaultShortcutPriority(command_id).
inline constexpr char kShortcutPrioritiesPref[] = "myarc.shortcuts.priorities";

enum class ShortcutPriority {
  kPreferBrowser,
  kPreferWebsite,
};

struct ShortcutSpec {
  const char* id;
  int command_id;
  const char16_t* label;
  ui::KeyboardCode mac_key;
  int mac_modifiers;
  ui::KeyboardCode other_key;
  int other_modifiers;
  // Non-negative for Space slots (0..7, or 8 for "last Space") so Settings
  // can label them dynamically with current Space names.
  int space_slot = -1;
};

struct ActiveShortcutOverride {
  int command_id = 0;
  ui::Accelerator accelerator;
};

void RegisterShortcutPrefs(PrefRegistrySimple& registry);
// Profile prefs: the sidebar's docked edge.
void RegisterLayoutProfilePrefs(PrefRegistrySimple& registry);

// Binds Local State so keyboard dispatch and menu refresh can read overrides
// without depending on BrowserProcess. Safe to call repeatedly or with null.
void BindShortcutLocalState(PrefService* local_state);

// The canonical list of remappable shortcuts, in alphabetical display order.
base::span<const ShortcutSpec> ShortcutCatalog();

const ShortcutSpec* FindShortcutById(std::string_view id);
const ShortcutSpec* FindShortcutByCommand(int command_id);

// Platform default accelerator for `spec`, or nullopt when unbound by default.
std::optional<ui::Accelerator> DefaultShortcutFor(const ShortcutSpec& spec);

// True when `key` is a bare modifier key (Shift, Ctrl, Alt, Cmd, Caps Lock).
bool IsModifierOnlyKey(ui::KeyboardCode key);

// True when `accelerator` is acceptable as a user-defined browser shortcut:
// either a function key (F1-F12) or a non-modifier key with Cmd/Ctrl/Alt.
bool IsValidCustomAccelerator(const ui::Accelerator& accelerator);

// Returns the OS feature name (e.g. "Look Up") when `accelerator` is reserved
// by the host OS and should not be bound, or nullopt otherwise.
std::optional<std::u16string> ReservedSystemShortcutReason(
    const ui::Accelerator& accelerator);

// True when `command_id` cannot be switched to Prefer Websites (e.g. Quit).
bool IsShortcutPriorityLocked(int command_id);

// Default website-vs-myArc priority for `command_id` (mirrors Chromium's
// reserved command set so existing behavior is preserved until changed).
ShortcutPriority DefaultShortcutPriority(int command_id);

// Effective priority for action `id` (stored override if valid, else default).
ShortcutPriority GetEffectiveShortcutPriority(const PrefService* local_state,
                                              std::string_view id);

// Effective priority for `command_id` using the bound Local State cache.
ShortcutPriority GetEffectiveShortcutPriorityForCommand(int command_id);

// True when action `id` has a stored non-default priority in `local_state`.
bool HasPriorityOverrideById(const PrefService* local_state,
                             std::string_view id);

// Stores `priority` for `id`, or clears the override when it matches default.
// Ignored for unknown IDs or locked commands.
void SetShortcutPriority(PrefService& local_state,
                         std::string_view id,
                         ShortcutPriority priority);

// Returns true if `command_id` has an active override (remapped or explicitly
// unbound) in the bound Local State cache. Fast and safe when unbound.
bool HasShortcutOverride(int command_id);

// Returns true if action `id` has a stored override in `local_state`.
bool HasShortcutOverrideById(const PrefService* local_state, std::string_view id);

// Returns true if any valid shortcut override is stored in `local_state`.
bool HasAnyShortcutOverrides(const PrefService* local_state);

// Effective accelerator for action `id` (override if present, else default).
// Returns std::nullopt when unbound.
std::optional<ui::Accelerator> GetEffectiveShortcut(
    const PrefService* local_state,
    std::string_view id);

// Effective accelerator for `command_id` using the bound Local State cache.
std::optional<ui::Accelerator> GetEffectiveShortcutForCommand(int command_id);

// All active (non-null) custom overrides from the bound Local State cache.
std::vector<ActiveShortcutOverride> GetActiveShortcutOverrides();

// Stores a custom accelerator for `id`, or `std::nullopt` to explicitly unbind
// it. If `accelerator` matches the platform default, removes the override.
void SetShortcutOverride(PrefService& local_state,
                         std::string_view id,
                         std::optional<ui::Accelerator> accelerator);

void ResetShortcutOverride(PrefService& local_state, std::string_view id);
void ResetAllShortcuts(PrefService& local_state);

// Other catalog actions whose effective accelerator equals `id`'s effective
// accelerator. Empty when `id` is unbound or unique.
std::vector<const ShortcutSpec*> FindConflictingShortcuts(
    const PrefService* local_state,
    std::string_view id);

// Formats an accelerator for Settings keycap pills ("⌃⇧=", "⌘W", "---").
std::u16string FormatShortcutKeycap(
    const std::optional<ui::Accelerator>& accelerator);

// Splits an accelerator into individual keycap labels (e.g. {"⌃", "⇧", "="}
// on macOS or {"Alt", "Shift", "="} on Linux; {"---"} when unbound).
std::vector<std::u16string> FormatShortcutKeycapParts(
    const std::optional<ui::Accelerator>& accelerator);

// True when `query` matches `display_label`, the formatted keycap, or modifier
// names ("command", "cmd", "control", "ctrl", "option", "opt", "alt", "shift").
bool ShortcutMatchesQuery(const ShortcutSpec& spec,
                          std::u16string_view display_label,
                          const std::optional<ui::Accelerator>& current,
                          std::u16string_view query);

// Notified whenever shortcut overrides change via Set/Reset/ResetAll.
base::CallbackListSubscription AddShortcutChangeCallback(
    base::RepeatingClosure callback);

}  // namespace myarc

#endif  // MYARC_SHORTCUT_PREFS_H_
