#include "myarc/settings_sync.h"

#include <optional>
#include <utility>

#include "base/containers/span.h"
#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/strings/strcat.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/common/pref_names.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/scoped_user_pref_update.h"
#include "myarc/auto_pip_prefs.h"
#include "myarc/feed_prefs.h"
#include "myarc/icloud_sync_prefs.h"
#include "myarc/little_arc_prefs.h"
#include "myarc/media_prefs.h"
#include "myarc/shortcut_prefs.h"
#include "myarc/site_search_prefs.h"

namespace myarc {

namespace {

// Matches the core's nesting limit.
constexpr size_t kMaxJsonDepth = 8;

#if BUILDFLAG(IS_MAC)
constexpr char kShortcutsPrefix[] = "shortcuts.mac/";
#else
constexpr char kShortcutsPrefix[] = "shortcuts.linux/";
#endif
constexpr char kPrioritiesPrefix[] = "shortcut_priorities/";
constexpr char kDefaultTargetKey[] = "air_traffic_control.default";
constexpr char kRulesKey[] = "air_traffic_control.rules";
constexpr char kSiteSearchKey[] = "site_search.entries";

struct SyncedPref {
  const char* key;
  const char* pref;
};

// Prefs whose value is the setting. Left out on purpose: agent control, which
// is a permission; Widevine and WebKit playback, which depend on the device;
// and anything that names a Profile directory or path.
constexpr SyncedPref kAppPrefs[] = {
    {"auto_pip", kAutoPipOnTabSwitch},
#if BUILDFLAG(IS_MAC)
    {"confirm_to_quit", prefs::kConfirmToQuitEnabled},
#endif
    {"little_arc.archive_after_secs", kLittleArcArchiveAfterSecsPref},
    {"little_arc.global_hotkey", kLittleArcHotkeyPref},
    {"little_arc.modifier_click", kLittleArcModifierClickPref},
    {"local_page.ring", kLocalPageRingPref},
    {"peek.enabled", kPeekEnabledPref},
    {"peek.shift_click", kPeekShiftClickPref},
    {"show_toolbar", kShowToolbarPref},
};

constexpr SyncedPref kProfilePrefs[] = {
    {"feeds.refuse_cookie_banners", kRefuseCookieBannersPref},
    {"library.media_enabled", kMediaLibraryEnabledPref},
    {"sidebar.side", kSidebarSidePref},
};

// Prefs a function below reads or writes as a whole.
constexpr const char* kStructuredAppPrefs[] = {
    kAirTrafficControlPref,   kLittleArcLinksPref,       kShortcutOverridesPref,
    kShortcutPrioritiesPref,  kSiteSearchCustomizedPref, kSiteSearchEntriesPref,
};

// The user's own value, or null at the default. A policy's is the device's.
base::Value UserValue(const PrefService& prefs, std::string_view name) {
  const base::Value* value = prefs.GetUserPrefValue(name);
  return value ? value->Clone() : base::Value();
}

void ExportPlain(const PrefService& prefs,
                 base::span<const SyncedPref> synced,
                 base::DictValue& out) {
  for (const SyncedPref& entry : synced) {
    if (prefs.FindPreference(entry.pref)) {
      out.Set(entry.key, UserValue(prefs, entry.pref));
    }
  }
}

void ApplyPlain(PrefService& prefs,
                base::span<const SyncedPref> synced,
                const base::DictValue& changes) {
  for (const SyncedPref& entry : synced) {
    const base::Value* value = changes.Find(entry.key);
    const PrefService::Preference* pref = prefs.FindPreference(entry.pref);
    if (!value || !pref) {
      continue;
    }
    if (value->is_none()) {
      prefs.ClearPref(entry.pref);
    } else if (value->type() == pref->GetType()) {
      prefs.Set(entry.pref, *value);
    }
  }
}

void ExportShortcuts(const PrefService& local_state, base::DictValue& out) {
  if (!local_state.FindPreference(kShortcutOverridesPref) ||
      !local_state.FindPreference(kShortcutPrioritiesPref)) {
    return;
  }
  const base::DictValue& overrides =
      local_state.GetDict(kShortcutOverridesPref);
  const base::DictValue& priorities =
      local_state.GetDict(kShortcutPrioritiesPref);
  for (const ShortcutSpec& spec : ShortcutCatalog()) {
    const base::Value* shortcut = overrides.Find(spec.id);
    base::Value value;
    if (shortcut && shortcut->is_none()) {
      value = base::Value("unbound");
    } else if (shortcut) {
      value = shortcut->Clone();
    }
    out.Set(base::StrCat({kShortcutsPrefix, spec.id}), std::move(value));
    const base::Value* priority = priorities.Find(spec.id);
    out.Set(base::StrCat({kPrioritiesPrefix, spec.id}),
            priority ? priority->Clone() : base::Value());
  }
}

void ApplyShortcuts(PrefService& local_state, const base::DictValue& changes) {
  if (!local_state.FindPreference(kShortcutOverridesPref) ||
      !local_state.FindPreference(kShortcutPrioritiesPref)) {
    return;
  }
  for (const ShortcutSpec& spec : ShortcutCatalog()) {
    if (const base::Value* value =
            changes.Find(base::StrCat({kShortcutsPrefix, spec.id}))) {
      const base::DictValue* dict = value->GetIfDict();
      const std::optional<int> key =
          dict ? dict->FindInt("key") : std::nullopt;
      const std::optional<int> modifiers =
          dict ? dict->FindInt("modifiers") : std::nullopt;
      if (value->is_none()) {
        SetShortcutOverride(local_state, spec.id, DefaultShortcutFor(spec));
      } else if (value->is_string()) {
        SetShortcutOverride(local_state, spec.id, std::nullopt);
      } else if (key && modifiers) {
        // SetShortcutOverride refuses what Settings wouldn't record.
        const ui::Accelerator accelerator(static_cast<ui::KeyboardCode>(*key),
                                          *modifiers);
        if (!ReservedSystemShortcutReason(accelerator)) {
          SetShortcutOverride(local_state, spec.id, accelerator);
        }
      }
    }
    if (const base::Value* value =
            changes.Find(base::StrCat({kPrioritiesPrefix, spec.id}))) {
      const std::string* priority = value->GetIfString();
      SetShortcutPriority(local_state, spec.id,
                          !priority ? DefaultShortcutPriority(spec.command_id)
                          : *priority == "website"
                              ? ShortcutPriority::kPreferWebsite
                              : ShortcutPriority::kPreferBrowser);
    }
  }
}

void ExportAirTraffic(const PrefService& local_state, base::DictValue& out) {
  if (!local_state.FindPreference(kAirTrafficControlPref) ||
      !local_state.FindPreference(kLittleArcLinksPref)) {
    return;
  }
  const base::DictValue& config = local_state.GetDict(kAirTrafficControlPref);
  const base::Value* target = config.Find("default");
  base::Value exported = target ? target->Clone() : base::Value();
  // Older builds stored only the switch the default destination replaced.
  const base::Value* links = local_state.GetUserPrefValue(kLittleArcLinksPref);
  if (!target && links && links->is_bool()) {
    exported = base::Value(base::DictValue().Set(
        "kind", links->GetBool() ? "little_arc" : "most_recent_space"));
  }
  out.Set(kDefaultTargetKey, std::move(exported));
  const base::ListValue* rules = config.FindList("rules");
  out.Set(kRulesKey, rules && !rules->empty() ? base::Value(rules->Clone())
                                              : base::Value());
}

void ApplyAirTraffic(PrefService& local_state, const base::DictValue& changes) {
  const base::Value* target = changes.Find(kDefaultTargetKey);
  const base::Value* rules = changes.Find(kRulesKey);
  if ((!target && !rules) ||
      !local_state.FindPreference(kAirTrafficControlPref) ||
      !local_state.FindPreference(kLittleArcLinksPref)) {
    return;
  }
  base::DictValue config = local_state.GetDict(kAirTrafficControlPref).Clone();
  if (target) {
    config.Remove("default");
    if (target->is_dict()) {
      config.Set("default", target->Clone());
    } else {
      local_state.ClearPref(kLittleArcLinksPref);
    }
  }
  if (rules) {
    config.Remove("rules");
    if (rules->is_list()) {
      config.Set("rules", rules->Clone());
    }
  }
  const bool has_target = config.contains("default");
  if (!has_target && !config.contains("rules")) {
    local_state.ClearPref(kAirTrafficControlPref);
    return;
  }
  local_state.SetDict(kAirTrafficControlPref, std::move(config));
  if (has_target) {
    // Rewrites the config in full and keeps the switch in step with it.
    WriteAirTrafficConfig(&local_state, ReadAirTrafficConfig(&local_state));
  }
}

void ExportSiteSearch(const PrefService& local_state, base::DictValue& out) {
  if (!local_state.FindPreference(kSiteSearchCustomizedPref) ||
      !local_state.FindPreference(kSiteSearchEntriesPref)) {
    return;
  }
  out.Set(kSiteSearchKey,
          local_state.GetBoolean(kSiteSearchCustomizedPref)
              ? base::Value(local_state.GetList(kSiteSearchEntriesPref).Clone())
              : base::Value());
}

void ApplySiteSearch(PrefService& local_state, const base::DictValue& changes) {
  const base::Value* value = changes.Find(kSiteSearchKey);
  if (!value || !local_state.FindPreference(kSiteSearchCustomizedPref) ||
      !local_state.FindPreference(kSiteSearchEntriesPref)) {
    return;
  }
  const base::ListValue* list = value->GetIfList();
  if (!list) {
    ResetSiteSearchEntries(&local_state);
    return;
  }
  std::vector<SiteSearchEntry> entries;
  for (const base::Value& item : *list) {
    const base::DictValue* dict = item.GetIfDict();
    const std::string* name = dict ? dict->FindString("name") : nullptr;
    const std::string* shortcut = dict ? dict->FindString("shortcut") : nullptr;
    const std::string* url = dict ? dict->FindString("url") : nullptr;
    const std::optional<int> color =
        dict ? dict->FindInt("color") : std::nullopt;
    if (name && shortcut && url && color) {
      entries.push_back(
          {*name, *shortcut, *url, static_cast<uint32_t>(*color)});
    }
  }
  SaveSiteSearchEntries(&local_state, entries);
}

std::string ToJson(const base::DictValue& dict) {
  return base::WriteJson(dict).value_or("{}");
}

std::vector<std::string> Registered(const PrefService& prefs,
                                    base::span<const SyncedPref> synced) {
  std::vector<std::string> names;
  for (const SyncedPref& entry : synced) {
    if (prefs.FindPreference(entry.pref)) {
      names.emplace_back(entry.pref);
    }
  }
  return names;
}

}  // namespace

std::string ExportAppSettings(const PrefService& local_state) {
  base::DictValue out;
  ExportPlain(local_state, kAppPrefs, out);
  ExportShortcuts(local_state, out);
  ExportAirTraffic(local_state, out);
  ExportSiteSearch(local_state, out);
  return ToJson(out);
}

std::string ExportProfileSettings(const PrefService& prefs) {
  base::DictValue out;
  ExportPlain(prefs, kProfilePrefs, out);
  return ToJson(out);
}

void ApplyAppSettings(PrefService& local_state, std::string_view json) {
  const std::optional<base::DictValue> changes =
      base::JSONReader::ReadDict(json, base::JSON_PARSE_RFC, kMaxJsonDepth);
  if (!changes) {
    return;
  }
  ApplyPlain(local_state, kAppPrefs, *changes);
  ApplyShortcuts(local_state, *changes);
  ApplyAirTraffic(local_state, *changes);
  ApplySiteSearch(local_state, *changes);
}

void ApplyProfileSettings(PrefService& prefs, std::string_view json) {
  const std::optional<base::DictValue> changes =
      base::JSONReader::ReadDict(json, base::JSON_PARSE_RFC, kMaxJsonDepth);
  if (changes) {
    ApplyPlain(prefs, kProfilePrefs, *changes);
  }
}

std::vector<std::string> SyncedAppPrefs(const PrefService& local_state) {
  std::vector<std::string> names = Registered(local_state, kAppPrefs);
  for (const char* name : kStructuredAppPrefs) {
    if (local_state.FindPreference(name)) {
      names.emplace_back(name);
    }
  }
  return names;
}

std::vector<std::string> SyncedProfilePrefs(const PrefService& prefs) {
  return Registered(prefs, kProfilePrefs);
}

std::string SyncedProfileName(const PrefService& local_state,
                              std::string_view profile_dir) {
  if (!local_state.FindPreference(prefs::kProfileAttributes)) {
    return std::string();
  }
  const base::DictValue* entry =
      local_state.GetDict(prefs::kProfileAttributes).FindDict(profile_dir);
  if (!entry) {
    return std::string();
  }
  // The first Profile's built-in name is localized; two devices must agree.
  if (profile_dir == "Default" &&
      entry->FindBool("is_using_default_name").value_or(false)) {
    return "Default";
  }
  const std::string* name = entry->FindString("name");
  return name ? *name : std::string();
}

std::vector<std::string> OtherProfileSyncIds(const PrefService& local_state,
                                             std::string_view profile_dir) {
  std::vector<std::string> ids;
  if (!local_state.FindPreference(kSyncProfileIdsPref) ||
      !local_state.FindPreference(prefs::kProfileAttributes)) {
    return ids;
  }
  const base::DictValue& profiles =
      local_state.GetDict(prefs::kProfileAttributes);
  for (const auto [dir, id] : local_state.GetDict(kSyncProfileIdsPref)) {
    // A deleted Profile gives its ID up.
    if (dir != profile_dir && id.is_string() && profiles.contains(dir)) {
      ids.push_back(id.GetString());
    }
  }
  return ids;
}

void RememberProfileSyncId(PrefService& local_state,
                           std::string_view profile_dir,
                           std::string_view sync_id) {
  if (!local_state.FindPreference(kSyncProfileIdsPref)) {
    return;
  }
  const std::string* old =
      local_state.GetDict(kSyncProfileIdsPref).FindString(profile_dir);
  if (!old || *old != sync_id) {
    ScopedDictPrefUpdate(&local_state, kSyncProfileIdsPref)
        ->Set(profile_dir, sync_id);
  }
}

}  // namespace myarc
