#include "myarc/shortcut_prefs.h"

#include <algorithm>
#include <map>
#include <string>
#include <utility>

#include "base/no_destructor.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/app/chrome_command_ids.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/scoped_user_pref_update.h"
#include "myarc/command_ids.h"
#include "ui/events/event_constants.h"

namespace myarc {

namespace {

constexpr size_t kMaxShortcutOverrides = 128;
constexpr int kAllowedModifiers = ui::EF_COMMAND_DOWN | ui::EF_CONTROL_DOWN |
                                  ui::EF_ALT_DOWN | ui::EF_SHIFT_DOWN;

constexpr int kNone = ui::EF_NONE;
constexpr int kCmd = ui::EF_COMMAND_DOWN;
constexpr int kCtrl = ui::EF_CONTROL_DOWN;
constexpr int kAlt = ui::EF_ALT_DOWN;
constexpr int kShift = ui::EF_SHIFT_DOWN;

constexpr int kCmdShift = kCmd | kShift;
constexpr int kCmdAlt = kCmd | kAlt;
constexpr int kCmdCtrl = kCmd | kCtrl;
constexpr int kCmdAltShift = kCmd | kAlt | kShift;
constexpr int kCmdCtrlShift = kCmd | kCtrl | kShift;
constexpr int kCtrlShift = kCtrl | kShift;
constexpr int kCtrlAlt = kCtrl | kAlt;
constexpr int kAltShift = kAlt | kShift;

constexpr ui::KeyboardCode kUnbound = ui::VKEY_UNKNOWN;

// Alphabetical by label, matching Arc's Settings > Shortcuts list.
constexpr ShortcutSpec kCatalog[] = {
    {"ad_blocking_site", IDC_MYARC_BLOCKER_POPUP,
     u"Ad Blocking for This Site", kUnbound, kNone, kUnbound, kNone},
    {"add_split_view", IDC_NEW_SPLIT_TAB, u"Add Split View",
     ui::VKEY_OEM_PLUS, kCtrlShift, ui::VKEY_OEM_PLUS, kAltShift},
    {"archive_tab", IDC_CLOSE_TAB, u"Archive Tab",
     ui::VKEY_W, kCmd, ui::VKEY_W, kCtrl},
    {"clear_archive", IDC_MYARC_CLEAR_ARCHIVE, u"Clear Archive",
     kUnbound, kNone, kUnbound, kNone},
    {"clear_cache_reload", IDC_MYARC_CLEAR_CACHE_RELOAD,
     u"Clear Cache and Refresh", kUnbound, kNone, kUnbound, kNone},
    {"clear_cookies_reload", IDC_MYARC_CLEAR_COOKIES_RELOAD,
     u"Clear Cookies and Refresh", kUnbound, kNone, kUnbound, kNone},
    {"clear_today", IDC_MYARC_CLEAR_TODAY, u"Clear Unpinned Tabs",
     ui::VKEY_K, kCmdShift, ui::VKEY_K, kCtrlShift},
    {"close_split_pane", IDC_MYARC_SEPARATE_SPLIT, u"Close this Split Pane",
     ui::VKEY_OEM_MINUS, kCtrlShift, ui::VKEY_OEM_MINUS, kAltShift},
    {"close_window", IDC_CLOSE_WINDOW, u"Close Window",
     ui::VKEY_W, kCmdShift, ui::VKEY_W, kCtrlShift},
    {"collapse_all_folders", IDC_MYARC_COLLAPSE_ALL_FOLDERS,
     u"Collapse All Folders", kUnbound, kNone, kUnbound, kNone},
    {"command_bar_actions", IDC_MYARC_COMMAND_BAR_ACTIONS,
     u"Command Bar Actions", ui::VKEY_P, kCmdShift, ui::VKEY_P, kCtrlShift},
    {"copy_url", IDC_COPY_URL, u"Copy URL",
     ui::VKEY_C, kCmdShift, ui::VKEY_C, kCtrlShift},
    {"copy_url_markdown", IDC_MYARC_COPY_URL_MARKDOWN,
     u"Copy URL as Markdown", ui::VKEY_C, kCmdAltShift, kUnbound, kNone},
    {"copy_url_quote", IDC_MYARC_COPY_URL_QUOTE, u"Copy URL as Quote",
     ui::VKEY_C, kCmdCtrlShift, kUnbound, kNone},
    {"dev_tools", IDC_DEV_TOOLS, u"Developer Tools",
     ui::VKEY_I, kCmdAlt, ui::VKEY_I, kCtrlShift},
    {"duplicate_tab", IDC_DUPLICATE_TAB, u"Duplicate Tab",
     kUnbound, kNone, kUnbound, kNone},
    {"edit_boost", IDC_MYARC_EDIT_BOOST, u"Edit Boost for This Site",
     kUnbound, kNone, kUnbound, kNone},
    {"toggle_fullscreen", IDC_FULLSCREEN, u"Enter/Exit Full Screen",
     ui::VKEY_F, kCmdCtrl, ui::VKEY_F11, kNone},
    {"expand_all_folders", IDC_MYARC_EXPAND_ALL_FOLDERS,
     u"Expand All Folders", kUnbound, kNone, kUnbound, kNone},
    {"find_next", IDC_FIND_NEXT, u"Find Next",
     ui::VKEY_G, kCmd, ui::VKEY_G, kCtrl},
    {"find_previous", IDC_FIND_PREVIOUS, u"Find Previous",
     ui::VKEY_G, kCmdShift, ui::VKEY_G, kCtrlShift},
    {"find", IDC_FIND, u"Find\u2026",
     ui::VKEY_F, kCmd, ui::VKEY_F, kCtrl},
    {"force_refresh", IDC_RELOAD_BYPASSING_CACHE, u"Force Refresh the Page",
     ui::VKEY_R, kCmdShift, ui::VKEY_R, kCtrlShift},
    {"go_back", IDC_BACK, u"Go Back",
     ui::VKEY_OEM_4, kCmd, ui::VKEY_LEFT, kAlt},
    {"go_forward", IDC_FORWARD, u"Go Forward",
     ui::VKEY_OEM_6, kCmd, ui::VKEY_RIGHT, kAlt},
    {"sidebar_item_1", IDC_SELECT_TAB_0, u"Go to Sidebar Item 1",
     ui::VKEY_1, kCmd, ui::VKEY_1, kCtrl},
    {"sidebar_item_2", IDC_SELECT_TAB_1, u"Go to Sidebar Item 2",
     ui::VKEY_2, kCmd, ui::VKEY_2, kCtrl},
    {"sidebar_item_3", IDC_SELECT_TAB_2, u"Go to Sidebar Item 3",
     ui::VKEY_3, kCmd, ui::VKEY_3, kCtrl},
    {"sidebar_item_4", IDC_SELECT_TAB_3, u"Go to Sidebar Item 4",
     ui::VKEY_4, kCmd, ui::VKEY_4, kCtrl},
    {"sidebar_item_5", IDC_SELECT_TAB_4, u"Go to Sidebar Item 5",
     ui::VKEY_5, kCmd, ui::VKEY_5, kCtrl},
    {"sidebar_item_6", IDC_SELECT_TAB_5, u"Go to Sidebar Item 6",
     ui::VKEY_6, kCmd, ui::VKEY_6, kCtrl},
    {"sidebar_item_7", IDC_SELECT_TAB_6, u"Go to Sidebar Item 7",
     ui::VKEY_7, kCmd, ui::VKEY_7, kCtrl},
    {"sidebar_item_8", IDC_SELECT_TAB_7, u"Go to Sidebar Item 8",
     ui::VKEY_8, kCmd, ui::VKEY_8, kCtrl},
    {"sidebar_item_last", IDC_SELECT_LAST_TAB, u"Go to Last Sidebar Item",
     ui::VKEY_9, kCmd, ui::VKEY_9, kCtrl},
    {"space_1", IDC_MYARC_SELECT_SPACE_0, u"Go to Space 1",
     ui::VKEY_1, kCtrl, ui::VKEY_1, kAlt, 0},
    {"space_2", IDC_MYARC_SELECT_SPACE_1, u"Go to Space 2",
     ui::VKEY_2, kCtrl, ui::VKEY_2, kAlt, 1},
    {"space_3", IDC_MYARC_SELECT_SPACE_2, u"Go to Space 3",
     ui::VKEY_3, kCtrl, ui::VKEY_3, kAlt, 2},
    {"space_4", IDC_MYARC_SELECT_SPACE_3, u"Go to Space 4",
     ui::VKEY_4, kCtrl, ui::VKEY_4, kAlt, 3},
    {"space_5", IDC_MYARC_SELECT_SPACE_4, u"Go to Space 5",
     ui::VKEY_5, kCtrl, ui::VKEY_5, kAlt, 4},
    {"space_6", IDC_MYARC_SELECT_SPACE_5, u"Go to Space 6",
     ui::VKEY_6, kCtrl, ui::VKEY_6, kAlt, 5},
    {"space_7", IDC_MYARC_SELECT_SPACE_6, u"Go to Space 7",
     ui::VKEY_7, kCtrl, ui::VKEY_7, kAlt, 6},
    {"space_8", IDC_MYARC_SELECT_SPACE_7, u"Go to Space 8",
     ui::VKEY_8, kCtrl, ui::VKEY_8, kAlt, 7},
    {"space_last", IDC_MYARC_SELECT_LAST_SPACE, u"Go to Last Space",
     ui::VKEY_9, kCtrl, ui::VKEY_9, kAlt, 8},
    {"inspect_elements", IDC_DEV_TOOLS_INSPECT, u"Inspect Elements",
     ui::VKEY_C, kCmdAlt, ui::VKEY_C, kCtrlShift},
    {"js_console", IDC_DEV_TOOLS_CONSOLE, u"JavaScript Console",
     ui::VKEY_J, kCmdAlt, ui::VKEY_J, kCtrlShift},
    {"manage_spaces", IDC_MYARC_MANAGE_SPACES, u"Manage Spaces\u2026",
     kUnbound, kNone, kUnbound, kNone},
    {"new_folder", IDC_MYARC_NEW_FOLDER, u"New Folder\u2026",
     kUnbound, kNone, kUnbound, kNone},
    {"new_incognito_window", IDC_NEW_INCOGNITO_WINDOW,
     u"New Incognito Window", ui::VKEY_N, kCmdShift, ui::VKEY_N, kCtrlShift},
    {"new_little_arc", IDC_MYARC_NEW_LITTLE_ARC, u"New Little Arc Window",
     ui::VKEY_N, kCmdAlt, ui::VKEY_N, kCtrlAlt},
    {"new_space", IDC_MYARC_NEW_SPACE, u"New Space\u2026",
     kUnbound, kNone, kUnbound, kNone},
    {"new_tab", IDC_NEW_TAB, u"New Tab\u2026",
     ui::VKEY_T, kCmd, ui::VKEY_T, kCtrl},
    {"new_window", IDC_NEW_WINDOW, u"New Window",
     ui::VKEY_N, kCmd, ui::VKEY_N, kCtrl},
    {"next_space", IDC_MYARC_SELECT_NEXT_SPACE, u"Next Space",
     ui::VKEY_RIGHT, kCmdAlt, ui::VKEY_RIGHT, kCtrlAlt},
    {"next_tab", IDC_SELECT_NEXT_TAB, u"Next Tab",
     ui::VKEY_DOWN, kCmdAlt, ui::VKEY_DOWN, kCtrlAlt},
    {"open_command_bar", IDC_FOCUS_LOCATION, u"Open Command Bar",
     ui::VKEY_L, kCmd, ui::VKEY_L, kCtrl},
    {"open_extensions", IDC_MANAGE_EXTENSIONS, u"Open Extensions",
     kUnbound, kNone, kUnbound, kNone},
    {"open_little_arc_in", IDC_OPEN_FILE, u"Open Little Arc or Peek in\u2026",
     ui::VKEY_O, kCmd, ui::VKEY_O, kCtrl},
    {"pin_tab", IDC_MYARC_TOGGLE_PIN, u"Pin/Unpin Tab",
     ui::VKEY_D, kCmd, ui::VKEY_D, kCtrl},
    {"preferences", IDC_OPTIONS, u"Settings\u2026",
     ui::VKEY_OEM_COMMA, kCmd, ui::VKEY_OEM_COMMA, kCtrl},
    {"previous_space", IDC_MYARC_SELECT_PREVIOUS_SPACE, u"Previous Space",
     ui::VKEY_LEFT, kCmdAlt, ui::VKEY_LEFT, kCtrlAlt},
    {"previous_tab", IDC_SELECT_PREVIOUS_TAB, u"Previous Tab",
     ui::VKEY_UP, kCmdAlt, ui::VKEY_UP, kCtrlAlt},
    {"print", IDC_PRINT, u"Print",
     ui::VKEY_P, kCmd, ui::VKEY_P, kCtrl},
    {"quit", IDC_EXIT, u"Quit myArc",
     ui::VKEY_Q, kCmd, ui::VKEY_Q, kCtrl},
    {"refresh", IDC_RELOAD, u"Refresh the Page",
     ui::VKEY_R, kCmd, ui::VKEY_R, kCtrl},
    {"reset_tab", IDC_MYARC_RESET_TAB, u"Reset Tab to Original URL",
     kUnbound, kNone, kUnbound, kNone},
    {"reset_space_tabs", IDC_MYARC_RESET_SPACE_TABS,
     u"Reset all tabs in this Space", kUnbound, kNone, kUnbound, kNone},
    {"restore_tab", IDC_RESTORE_TAB, u"Restore Last Closed Tab",
     ui::VKEY_T, kCmdShift, ui::VKEY_T, kCtrlShift},
    {"reveal_tab", IDC_MYARC_REVEAL_TAB, u"Reveal Tab in Sidebar",
     kUnbound, kNone, kUnbound, kNone},
    {"save_page", IDC_SAVE_PAGE, u"Save Page As",
     ui::VKEY_S, kCmdShift, ui::VKEY_S, kCtrlShift},
    {"little_arc_pick_space", IDC_MYARC_LITTLE_ARC_PICK_SPACE,
     u"Show Little Arc \"Open In\" Menu", ui::VKEY_O, kCmdAlt, ui::VKEY_O,
     kCtrlAlt},
    {"toggle_toolbar", IDC_MYARC_TOGGLE_TOOLBAR, u"Show/Hide Toolbar",
     ui::VKEY_D, kCmdShift, ui::VKEY_D, kCtrlShift},
    {"toggle_sidebar", IDC_TOGGLE_VERTICAL_TABS_COLLAPSE,
     u"Show/Hide Sidebar", ui::VKEY_S, kCmd, ui::VKEY_S, kCtrl},
    {"stop_loading", IDC_STOP, u"Stop Loading",
     ui::VKEY_OEM_PERIOD, kCmd, ui::VKEY_ESCAPE, kNone},
    {"split_pane_1", IDC_MYARC_FOCUS_SPLIT_PANE_0, u"Switch to Split View 1",
     ui::VKEY_1, kCtrlShift, ui::VKEY_1, kAltShift},
    {"split_pane_2", IDC_MYARC_FOCUS_SPLIT_PANE_1, u"Switch to Split View 2",
     ui::VKEY_2, kCtrlShift, ui::VKEY_2, kAltShift},
    {"tab_switcher_prev", IDC_CYCLE_TO_PREV_TAB, u"Tab Switcher (backward)",
     ui::VKEY_TAB, kCtrlShift, ui::VKEY_TAB, kCtrlShift},
    {"tab_switcher_next", IDC_CYCLE_TO_NEXT_TAB, u"Tab Switcher (forward)",
     ui::VKEY_TAB, kCtrl, ui::VKEY_TAB, kCtrl},
    {"toggle_boosts", IDC_MYARC_TOGGLE_BOOSTS, u"Toggle Boosts",
     kUnbound, kNone, kUnbound, kNone},
    {"view_archive", IDC_MYARC_VIEW_ARCHIVE, u"View Archive",
     kUnbound, kNone, kUnbound, kNone},
    {"view_downloads", IDC_SHOW_DOWNLOADS, u"View Downloads",
     ui::VKEY_L, kCmdAlt, ui::VKEY_J, kCtrl},
    {"view_history", IDC_SHOW_HISTORY, u"View History",
     ui::VKEY_Y, kCmd, ui::VKEY_H, kCtrl},
    {"view_library", IDC_MYARC_OPEN_LIBRARY, u"View Library",
     ui::VKEY_L, kCmdShift, ui::VKEY_L, kCtrlShift},
    {"zoom_in", IDC_ZOOM_PLUS, u"Zoom In",
     ui::VKEY_OEM_PLUS, kCmd, ui::VKEY_OEM_PLUS, kCtrl},
    {"zoom_out", IDC_ZOOM_MINUS, u"Zoom Out",
     ui::VKEY_OEM_MINUS, kCmd, ui::VKEY_OEM_MINUS, kCtrl},
    {"zoom_reset", IDC_ZOOM_NORMAL, u"Zoom to Actual Size",
     ui::VKEY_0, kCmd, ui::VKEY_0, kCtrl},
};

// Cached overrides mirrored from Local State so keyboard dispatch stays O(1)
// and works without a PrefService pointer.
struct ShortcutCache {
  // command_id -> override accelerator (nullopt means explicitly unbound).
  std::map<int, std::optional<ui::Accelerator>> by_command;
  // command_id -> explicit priority override (browser or website).
  std::map<int, ShortcutPriority> priority_by_command;
  base::RepeatingClosureList callbacks;
};

ShortcutCache& Cache() {
  static base::NoDestructor<ShortcutCache> cache;
  return *cache;
}

bool IsFunctionKey(ui::KeyboardCode key) {
  return key >= ui::VKEY_F1 && key <= ui::VKEY_F12;
}

std::optional<ShortcutPriority> DecodePriorityValue(const base::Value& value) {
  const std::string* str = value.GetIfString();
  if (!str) {
    return std::nullopt;
  }
  if (*str == "browser") {
    return ShortcutPriority::kPreferBrowser;
  }
  if (*str == "website") {
    return ShortcutPriority::kPreferWebsite;
  }
  return std::nullopt;
}

const char* EncodePriorityValue(ShortcutPriority priority) {
  return priority == ShortcutPriority::kPreferBrowser ? "browser" : "website";
}

// Decodes one entry from `myarc.shortcuts.overrides`. Returns std::nullopt if
// the entry is malformed and should be ignored; otherwise returns an optional
// accelerator (where inner nullopt means explicitly unbound).
std::optional<std::optional<ui::Accelerator>> DecodeOverrideValue(
    const base::Value& value) {
  if (value.is_none()) {
    return std::optional<ui::Accelerator>(std::nullopt);
  }
  const base::DictValue* dict = value.GetIfDict();
  if (!dict) {
    return std::nullopt;
  }
  std::optional<int> key = dict->FindInt("key");
  std::optional<int> mods = dict->FindInt("modifiers");
  if (!key || !mods || *key <= 0 || *key > ui::VKEY_OEM_CLEAR) {
    return std::nullopt;
  }
  ui::Accelerator accel(static_cast<ui::KeyboardCode>(*key),
                        *mods & kAllowedModifiers);
  if (!IsValidCustomAccelerator(accel)) {
    return std::nullopt;
  }
  return std::optional<ui::Accelerator>(accel);
}

void ReloadCacheFrom(const PrefService* local_state) {
  auto& cache = Cache();
  cache.by_command.clear();
  cache.priority_by_command.clear();
  if (!local_state) {
    return;
  }
  if (local_state->FindPreference(kShortcutOverridesPref)) {
    const base::DictValue& dict = local_state->GetDict(kShortcutOverridesPref);
    size_t count = 0;
    for (const auto [id, val] : dict) {
      if (++count > kMaxShortcutOverrides) {
        break;
      }
      const ShortcutSpec* spec = FindShortcutById(id);
      if (!spec) {
        continue;
      }
      if (auto decoded = DecodeOverrideValue(val)) {
        cache.by_command[spec->command_id] = *decoded;
      }
    }
  }
  if (local_state->FindPreference(kShortcutPrioritiesPref)) {
    const base::DictValue& dict = local_state->GetDict(kShortcutPrioritiesPref);
    size_t count = 0;
    for (const auto [id, val] : dict) {
      if (++count > kMaxShortcutOverrides) {
        break;
      }
      const ShortcutSpec* spec = FindShortcutById(id);
      if (!spec || IsShortcutPriorityLocked(spec->command_id)) {
        continue;
      }
      if (auto decoded = DecodePriorityValue(val)) {
        cache.priority_by_command[spec->command_id] = *decoded;
      }
    }
  }
}

std::u16string FormatKeyCode(ui::KeyboardCode key) {
  if (key >= ui::VKEY_A && key <= ui::VKEY_Z) {
    return std::u16string(1, static_cast<char16_t>(u'A' + (key - ui::VKEY_A)));
  }
  if (key >= ui::VKEY_0 && key <= ui::VKEY_9) {
    return std::u16string(1, static_cast<char16_t>(u'0' + (key - ui::VKEY_0)));
  }
  if (key >= ui::VKEY_F1 && key <= ui::VKEY_F12) {
    return u"F" + base::NumberToString16(1 + (key - ui::VKEY_F1));
  }
  switch (key) {
    case ui::VKEY_OEM_PLUS:
      return u"=";
    case ui::VKEY_OEM_MINUS:
      return u"-";
    case ui::VKEY_OEM_COMMA:
      return u",";
    case ui::VKEY_OEM_PERIOD:
      return u".";
    case ui::VKEY_OEM_4:
      return u"[";
    case ui::VKEY_OEM_6:
      return u"]";
    case ui::VKEY_OEM_2:
      return u"/";
    case ui::VKEY_OEM_5:
      return u"\\";
    case ui::VKEY_OEM_1:
      return u";";
    case ui::VKEY_OEM_7:
      return u"'";
    case ui::VKEY_OEM_3:
      return u"`";
    case ui::VKEY_SPACE:
#if BUILDFLAG(IS_MAC)
      return u"\u2423";
#else
      return u"Space";
#endif
    case ui::VKEY_TAB:
#if BUILDFLAG(IS_MAC)
      return u"\u21E5";
#else
      return u"Tab";
#endif
    case ui::VKEY_RETURN:
#if BUILDFLAG(IS_MAC)
      return u"\u21A9";
#else
      return u"Enter";
#endif
    case ui::VKEY_BACK:
#if BUILDFLAG(IS_MAC)
      return u"\u232B";
#else
      return u"Backspace";
#endif
    case ui::VKEY_ESCAPE:
#if BUILDFLAG(IS_MAC)
      return u"\u238B";
#else
      return u"Esc";
#endif
    case ui::VKEY_LEFT:
      return u"\u2190";
    case ui::VKEY_RIGHT:
      return u"\u2192";
    case ui::VKEY_UP:
      return u"\u2191";
    case ui::VKEY_DOWN:
      return u"\u2193";
    default:
      return u"?";
  }
}

}  // namespace

void RegisterShortcutPrefs(PrefRegistrySimple& registry) {
  registry.RegisterBooleanPref(kShowToolbarPref, false);
  registry.RegisterDictionaryPref(kShortcutOverridesPref);
  registry.RegisterDictionaryPref(kShortcutPrioritiesPref);
}

void RegisterLayoutProfilePrefs(PrefRegistrySimple& registry) {
  registry.RegisterStringPref(kSidebarSidePref, kSidebarSideLeft);
}

bool IsSidebarOnRight(const PrefService* prefs) {
  return prefs && prefs->FindPreference(kSidebarSidePref) &&
         prefs->GetString(kSidebarSidePref) == kSidebarSideRight;
}

void BindShortcutLocalState(PrefService* local_state) {
  ReloadCacheFrom(local_state);
}

base::span<const ShortcutSpec> ShortcutCatalog() {
  return kCatalog;
}

const ShortcutSpec* FindShortcutById(std::string_view id) {
  for (const auto& spec : kCatalog) {
    if (id == spec.id) {
      return &spec;
    }
  }
  return nullptr;
}

const ShortcutSpec* FindShortcutByCommand(int command_id) {
  for (const auto& spec : kCatalog) {
    if (spec.command_id == command_id) {
      return &spec;
    }
  }
  return nullptr;
}

std::optional<ui::Accelerator> DefaultShortcutFor(const ShortcutSpec& spec) {
#if BUILDFLAG(IS_MAC)
  if (spec.mac_key == kUnbound) {
    return std::nullopt;
  }
  return ui::Accelerator(spec.mac_key, spec.mac_modifiers & kAllowedModifiers);
#else
  if (spec.other_key == kUnbound) {
    return std::nullopt;
  }
  return ui::Accelerator(spec.other_key,
                         spec.other_modifiers & kAllowedModifiers);
#endif
}

bool IsModifierOnlyKey(ui::KeyboardCode key) {
  switch (key) {
    case ui::VKEY_SHIFT:
    case ui::VKEY_LSHIFT:
    case ui::VKEY_RSHIFT:
    case ui::VKEY_CONTROL:
    case ui::VKEY_LCONTROL:
    case ui::VKEY_RCONTROL:
    case ui::VKEY_MENU:
    case ui::VKEY_LMENU:
    case ui::VKEY_RMENU:
    case ui::VKEY_LWIN:
    case ui::VKEY_RWIN:
    case ui::VKEY_CAPITAL:
    case ui::VKEY_UNKNOWN:
      return true;
    default:
      return false;
  }
}

bool IsValidCustomAccelerator(const ui::Accelerator& accelerator) {
  const ui::KeyboardCode key = accelerator.key_code();
  if (IsModifierOnlyKey(key)) {
    return false;
  }
  if (IsFunctionKey(key)) {
    return true;
  }
  const int mods = accelerator.modifiers() & kAllowedModifiers;
  return (mods & (ui::EF_COMMAND_DOWN | ui::EF_CONTROL_DOWN |
                  ui::EF_ALT_DOWN)) != 0;
}

std::optional<std::u16string> ReservedSystemShortcutReason(
    const ui::Accelerator& accelerator) {
#if BUILDFLAG(IS_MAC)
  const ui::KeyboardCode key = accelerator.key_code();
  const int mods = accelerator.modifiers() & kAllowedModifiers;
  if (key == ui::VKEY_D && mods == kCmdCtrl) {
    return u"Look Up";
  }
  if (key == ui::VKEY_SPACE && mods == kCmdCtrl) {
    return u"Emoji & Symbols";
  }
  if (key == ui::VKEY_SPACE && mods == kCmd) {
    return u"Spotlight";
  }
  if (key == ui::VKEY_TAB && mods == kCmd) {
    return u"App Switcher";
  }
  if (key == ui::VKEY_OEM_3 && mods == kCmd) {
    return u"Cycle Windows";
  }
  if (key == ui::VKEY_H && mods == kCmd) {
    return u"Hide";
  }
  if (key == ui::VKEY_H && mods == kCmdAlt) {
    return u"Hide Others";
  }
  if (key == ui::VKEY_M && mods == kCmd) {
    return u"Minimize";
  }
  if (key == ui::VKEY_Q && mods == kCmdCtrl) {
    return u"Lock Screen";
  }
#endif
  return std::nullopt;
}

bool IsShortcutPriorityLocked(int command_id) {
  return command_id == IDC_EXIT;
}

ShortcutPriority DefaultShortcutPriority(int command_id) {
  switch (command_id) {
    case IDC_CLOSE_TAB:
    case IDC_CLOSE_WINDOW:
    case IDC_NEW_INCOGNITO_WINDOW:
    case IDC_NEW_ISOLATED_WINDOW:
    case IDC_NEW_TAB:
    case IDC_NEW_WINDOW:
    case IDC_RESTORE_TAB:
    case IDC_SELECT_NEXT_TAB:
    case IDC_SELECT_PREVIOUS_TAB:
    case IDC_CYCLE_TO_NEXT_TAB:
    case IDC_CYCLE_TO_PREV_TAB:
    case IDC_EXIT:
      return ShortcutPriority::kPreferBrowser;
    default:
      return ShortcutPriority::kPreferWebsite;
  }
}

ShortcutPriority GetEffectiveShortcutPriority(const PrefService* local_state,
                                              std::string_view id) {
  const ShortcutSpec* spec = FindShortcutById(id);
  if (!spec) {
    return ShortcutPriority::kPreferWebsite;
  }
  if (IsShortcutPriorityLocked(spec->command_id)) {
    return ShortcutPriority::kPreferBrowser;
  }
  if (local_state && local_state->FindPreference(kShortcutPrioritiesPref)) {
    if (const base::Value* val =
            local_state->GetDict(kShortcutPrioritiesPref).Find(id)) {
      if (auto decoded = DecodePriorityValue(*val)) {
        return *decoded;
      }
    }
  }
  return DefaultShortcutPriority(spec->command_id);
}

ShortcutPriority GetEffectiveShortcutPriorityForCommand(int command_id) {
  if (IsShortcutPriorityLocked(command_id)) {
    return ShortcutPriority::kPreferBrowser;
  }
  const auto& by_cmd = Cache().priority_by_command;
  if (auto it = by_cmd.find(command_id); it != by_cmd.end()) {
    return it->second;
  }
  return DefaultShortcutPriority(command_id);
}

bool HasPriorityOverrideById(const PrefService* local_state,
                             std::string_view id) {
  const ShortcutSpec* spec = FindShortcutById(id);
  if (!spec || IsShortcutPriorityLocked(spec->command_id) || !local_state ||
      !local_state->FindPreference(kShortcutPrioritiesPref)) {
    return false;
  }
  const base::Value* val =
      local_state->GetDict(kShortcutPrioritiesPref).Find(id);
  if (!val) {
    return false;
  }
  auto decoded = DecodePriorityValue(*val);
  return decoded && *decoded != DefaultShortcutPriority(spec->command_id);
}

void SetShortcutPriority(PrefService& local_state,
                         std::string_view id,
                         ShortcutPriority priority) {
  const ShortcutSpec* spec = FindShortcutById(id);
  if (!spec || IsShortcutPriorityLocked(spec->command_id)) {
    return;
  }
  const ShortcutPriority def = DefaultShortcutPriority(spec->command_id);
  {
    ScopedDictPrefUpdate update(&local_state, kShortcutPrioritiesPref);
    if (priority == def) {
      update->Remove(id);
    } else {
      update->Set(id, EncodePriorityValue(priority));
    }
  }
  ReloadCacheFrom(&local_state);
  Cache().callbacks.Notify();
}

bool HasShortcutOverride(int command_id) {
  return Cache().by_command.contains(command_id);
}

bool HasShortcutOverrideById(const PrefService* local_state,
                             std::string_view id) {
  if (HasPriorityOverrideById(local_state, id)) {
    return true;
  }
  if (!local_state || !local_state->FindPreference(kShortcutOverridesPref)) {
    return false;
  }
  const base::Value* val =
      local_state->GetDict(kShortcutOverridesPref).Find(id);
  return val && DecodeOverrideValue(*val).has_value();
}

bool HasAnyShortcutOverrides(const PrefService* local_state) {
  if (!local_state) {
    return false;
  }
  if (local_state->FindPreference(kShortcutOverridesPref)) {
    const base::DictValue& dict = local_state->GetDict(kShortcutOverridesPref);
    for (const auto [id, val] : dict) {
      if (FindShortcutById(id) && DecodeOverrideValue(val).has_value()) {
        return true;
      }
    }
  }
  if (local_state->FindPreference(kShortcutPrioritiesPref)) {
    const base::DictValue& dict = local_state->GetDict(kShortcutPrioritiesPref);
    for (const auto [id, val] : dict) {
      const ShortcutSpec* spec = FindShortcutById(id);
      if (!spec || IsShortcutPriorityLocked(spec->command_id)) {
        continue;
      }
      auto decoded = DecodePriorityValue(val);
      if (decoded && *decoded != DefaultShortcutPriority(spec->command_id)) {
        return true;
      }
    }
  }
  return false;
}

std::optional<ui::Accelerator> GetEffectiveShortcut(
    const PrefService* local_state,
    std::string_view id) {
  const ShortcutSpec* spec = FindShortcutById(id);
  if (!spec) {
    return std::nullopt;
  }
  if (local_state && local_state->FindPreference(kShortcutOverridesPref)) {
    if (const base::Value* val =
            local_state->GetDict(kShortcutOverridesPref).Find(id)) {
      if (auto decoded = DecodeOverrideValue(*val)) {
        return *decoded;
      }
    }
  }
  return DefaultShortcutFor(*spec);
}

std::optional<ui::Accelerator> GetEffectiveShortcutForCommand(int command_id) {
  const auto& by_cmd = Cache().by_command;
  if (auto it = by_cmd.find(command_id); it != by_cmd.end()) {
    return it->second;
  }
  if (const ShortcutSpec* spec = FindShortcutByCommand(command_id)) {
    return DefaultShortcutFor(*spec);
  }
  return std::nullopt;
}

std::vector<ActiveShortcutOverride> GetActiveShortcutOverrides() {
  std::vector<ActiveShortcutOverride> result;
  for (const auto& [command_id, accel] : Cache().by_command) {
    if (accel) {
      result.push_back({command_id, *accel});
    }
  }
  return result;
}

void SetShortcutOverride(PrefService& local_state,
                         std::string_view id,
                         std::optional<ui::Accelerator> accelerator) {
  const ShortcutSpec* spec = FindShortcutById(id);
  if (!spec) {
    return;
  }
  if (accelerator) {
    ui::Accelerator normalized(accelerator->key_code(),
                               accelerator->modifiers() & kAllowedModifiers);
    if (!IsValidCustomAccelerator(normalized)) {
      return;
    }
    accelerator = normalized;
  }
  const auto def = DefaultShortcutFor(*spec);
  {
    ScopedDictPrefUpdate update(&local_state, kShortcutOverridesPref);
    if (accelerator == def) {
      update->Remove(id);
    } else if (!accelerator) {
      update->Set(id, base::Value());
    } else {
      base::DictValue entry;
      entry.Set("key", static_cast<int>(accelerator->key_code()));
      entry.Set("modifiers", accelerator->modifiers() & kAllowedModifiers);
      update->Set(id, std::move(entry));
    }
  }
  ReloadCacheFrom(&local_state);
  Cache().callbacks.Notify();
}

void ResetShortcutOverride(PrefService& local_state, std::string_view id) {
  if (!FindShortcutById(id)) {
    return;
  }
  {
    ScopedDictPrefUpdate update(&local_state, kShortcutOverridesPref);
    update->Remove(id);
  }
  if (local_state.FindPreference(kShortcutPrioritiesPref)) {
    ScopedDictPrefUpdate update(&local_state, kShortcutPrioritiesPref);
    update->Remove(id);
  }
  ReloadCacheFrom(&local_state);
  Cache().callbacks.Notify();
}

void ResetAllShortcuts(PrefService& local_state) {
  local_state.ClearPref(kShortcutOverridesPref);
  if (local_state.FindPreference(kShortcutPrioritiesPref)) {
    local_state.ClearPref(kShortcutPrioritiesPref);
  }
  ReloadCacheFrom(&local_state);
  Cache().callbacks.Notify();
}

std::vector<const ShortcutSpec*> FindConflictingShortcuts(
    const PrefService* local_state,
    std::string_view id) {
  std::vector<const ShortcutSpec*> conflicts;
  const auto current = GetEffectiveShortcut(local_state, id);
  if (!current) {
    return conflicts;
  }
  for (const auto& other : kCatalog) {
    if (id == other.id) {
      continue;
    }
    if (GetEffectiveShortcut(local_state, other.id) == current) {
      conflicts.push_back(&other);
    }
  }
  return conflicts;
}

std::u16string FormatShortcutKeycap(
    const std::optional<ui::Accelerator>& accelerator) {
  if (!accelerator) {
    return u"---";
  }
  const int mods = accelerator->modifiers() & kAllowedModifiers;
  std::u16string out;
#if BUILDFLAG(IS_MAC)
  if (mods & ui::EF_CONTROL_DOWN) {
    out += u"\u2303";
  }
  if (mods & ui::EF_ALT_DOWN) {
    out += u"\u2325";
  }
  if (mods & ui::EF_SHIFT_DOWN) {
    out += u"\u21E7";
  }
  if (mods & ui::EF_COMMAND_DOWN) {
    out += u"\u2318";
  }
  out += FormatKeyCode(accelerator->key_code());
#else
  if (mods & ui::EF_CONTROL_DOWN) {
    out += u"Ctrl+";
  }
  if (mods & ui::EF_ALT_DOWN) {
    out += u"Alt+";
  }
  if (mods & ui::EF_SHIFT_DOWN) {
    out += u"Shift+";
  }
  if (mods & ui::EF_COMMAND_DOWN) {
    out += u"Meta+";
  }
  out += FormatKeyCode(accelerator->key_code());
#endif
  return out;
}

std::vector<std::u16string> FormatShortcutKeycapParts(
    const std::optional<ui::Accelerator>& accelerator) {
  if (!accelerator) {
    return {u"---"};
  }
  const int mods = accelerator->modifiers() & kAllowedModifiers;
  std::vector<std::u16string> parts;
#if BUILDFLAG(IS_MAC)
  if (mods & ui::EF_CONTROL_DOWN) {
    parts.emplace_back(u"\u2303");
  }
  if (mods & ui::EF_ALT_DOWN) {
    parts.emplace_back(u"\u2325");
  }
  if (mods & ui::EF_SHIFT_DOWN) {
    parts.emplace_back(u"\u21E7");
  }
  if (mods & ui::EF_COMMAND_DOWN) {
    parts.emplace_back(u"\u2318");
  }
#else
  if (mods & ui::EF_CONTROL_DOWN) {
    parts.emplace_back(u"Ctrl");
  }
  if (mods & ui::EF_ALT_DOWN) {
    parts.emplace_back(u"Alt");
  }
  if (mods & ui::EF_SHIFT_DOWN) {
    parts.emplace_back(u"Shift");
  }
  if (mods & ui::EF_COMMAND_DOWN) {
    parts.emplace_back(u"Meta");
  }
#endif
  parts.push_back(FormatKeyCode(accelerator->key_code()));
  return parts;
}

bool ShortcutMatchesQuery(const ShortcutSpec& spec,
                          std::u16string_view display_label,
                          const std::optional<ui::Accelerator>& current,
                          std::u16string_view query) {
  const std::u16string needle =
      base::ToLowerASCII(base::TrimWhitespace(query, base::TRIM_ALL));
  if (needle.empty()) {
    return true;
  }
  if (base::ToLowerASCII(display_label).find(needle) != std::u16string::npos) {
    return true;
  }
  const std::u16string keycap =
      base::ToLowerASCII(FormatShortcutKeycap(current));
  if (keycap.find(needle) != std::u16string::npos) {
    return true;
  }
  if (current) {
    const int mods = current->modifiers() & kAllowedModifiers;
    std::u16string words;
    if (mods & ui::EF_COMMAND_DOWN) {
      words += u"command cmd ";
    }
    if (mods & ui::EF_CONTROL_DOWN) {
      words += u"control ctrl ";
    }
    if (mods & ui::EF_ALT_DOWN) {
      words += u"option opt alt ";
    }
    if (mods & ui::EF_SHIFT_DOWN) {
      words += u"shift ";
    }
    words += base::ToLowerASCII(FormatKeyCode(current->key_code()));
    if (words.find(needle) != std::u16string::npos) {
      return true;
    }
  }
  return false;
}

base::CallbackListSubscription AddShortcutChangeCallback(
    base::RepeatingClosure callback) {
  return Cache().callbacks.Add(std::move(callback));
}

}  // namespace myarc
