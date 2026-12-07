#include "myarc/little_arc_prefs.h"

#include <string_view>

#include "base/strings/string_number_conversions.h"
#include "base/values.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/prefs/pref_service.h"
#include "myarc/site_search_prefs.h"

namespace myarc {

namespace {

constexpr size_t kMaxAtcRules = 128;
constexpr size_t kMaxAtcPatternBytes = 512;
constexpr size_t kMaxAtcProfileDirBytes = 255;

bool IsValidArchiveSecs(uint64_t secs) {
  switch (secs) {
    case 6 * 60 * 60:
    case 12 * 60 * 60:
    case 24 * 60 * 60:
    case 7 * 24 * 60 * 60:
    case 30 * 24 * 60 * 60:
      return true;
    default:
      return false;
  }
}

std::string_view MatchKindToString(AirTrafficMatchKind kind) {
  switch (kind) {
    case AirTrafficMatchKind::kContains:
      return "contains";
    case AirTrafficMatchKind::kStartsWith:
      return "starts_with";
    case AirTrafficMatchKind::kEndsWith:
      return "ends_with";
    case AirTrafficMatchKind::kEquals:
      return "equals";
  }
}

AirTrafficMatchKind MatchKindFromString(std::string_view value) {
  if (value == "starts_with") {
    return AirTrafficMatchKind::kStartsWith;
  }
  if (value == "ends_with") {
    return AirTrafficMatchKind::kEndsWith;
  }
  if (value == "equals") {
    return AirTrafficMatchKind::kEquals;
  }
  return AirTrafficMatchKind::kContains;
}

base::DictValue EncodeTarget(const AirTrafficTarget& target) {
  base::DictValue dict;
  switch (target.kind) {
    case AirTrafficTargetKind::kLittleArc:
      dict.Set("kind", "little_arc");
      break;
    case AirTrafficTargetKind::kMostRecentSpace:
      dict.Set("kind", "most_recent_space");
      break;
    case AirTrafficTargetKind::kSpace:
      dict.Set("kind", "space");
      dict.Set("profile_dir", target.profile_dir);
      dict.Set("space_id", base::NumberToString(target.space_id));
      break;
  }
  return dict;
}

AirTrafficTarget DecodeTarget(const base::DictValue* dict,
                              AirTrafficTarget fallback) {
  if (!dict) {
    return fallback;
  }
  const std::string* kind = dict->FindString("kind");
  if (!kind) {
    return fallback;
  }
  if (*kind == "little_arc") {
    return {.kind = AirTrafficTargetKind::kLittleArc};
  }
  if (*kind == "most_recent_space") {
    return {.kind = AirTrafficTargetKind::kMostRecentSpace};
  }
  if (*kind == "space") {
    const std::string* profile_dir = dict->FindString("profile_dir");
    const std::string* space_str = dict->FindString("space_id");
    uint64_t space_id = 0;
    if (profile_dir && !profile_dir->empty() &&
        profile_dir->size() <= kMaxAtcProfileDirBytes && space_str &&
        base::StringToUint64(*space_str, &space_id) && space_id != 0) {
      return {.kind = AirTrafficTargetKind::kSpace,
              .profile_dir = *profile_dir,
              .space_id = space_id};
    }
  }
  return fallback;
}

bool ReadBoolPref(const PrefService* local_state, const char* name) {
  return !local_state || !local_state->FindPreference(name) ||
         local_state->GetBoolean(name);
}

}  // namespace

void RegisterLittleArcPrefs(PrefRegistrySimple& registry) {
  registry.RegisterBooleanPref(kLittleArcLinksPref, true);
  registry.RegisterBooleanPref(kLittleArcHotkeyPref, true);
  registry.RegisterBooleanPref(kLittleArcModifierClickPref, true);
  registry.RegisterIntegerPref(
      kLittleArcArchiveAfterSecsPref,
      static_cast<int>(kDefaultLittleArcArchiveSecs));
  registry.RegisterBooleanPref(kPeekEnabledPref, true);
  registry.RegisterBooleanPref(kPeekShiftClickPref, true);
  registry.RegisterBooleanPref(kLocalPageRingPref, true);
  registry.RegisterDictionaryPref(kAirTrafficControlPref);
  RegisterSiteSearchPrefs(registry);
}

bool IsLittleArcLinksEnabled(const PrefService* local_state) {
  return ReadBoolPref(local_state, kLittleArcLinksPref);
}

bool IsLittleArcHotkeyEnabled(const PrefService* local_state) {
  return ReadBoolPref(local_state, kLittleArcHotkeyPref);
}

bool IsLittleArcModifierClickEnabled(const PrefService* local_state) {
  return ReadBoolPref(local_state, kLittleArcModifierClickPref);
}

uint64_t LittleArcArchiveAfterSecs(const PrefService* local_state) {
  if (!local_state ||
      !local_state->FindPreference(kLittleArcArchiveAfterSecsPref)) {
    return kDefaultLittleArcArchiveSecs;
  }
  const int raw = local_state->GetInteger(kLittleArcArchiveAfterSecsPref);
  const uint64_t secs = raw > 0 ? static_cast<uint64_t>(raw) : 0;
  return IsValidArchiveSecs(secs) ? secs : kDefaultLittleArcArchiveSecs;
}

void SetLittleArcArchiveAfterSecs(PrefService* local_state, uint64_t secs) {
  if (!local_state || !IsValidArchiveSecs(secs)) {
    return;
  }
  local_state->SetInteger(kLittleArcArchiveAfterSecsPref,
                          static_cast<int>(secs));
}

bool IsPeekEnabled(const PrefService* local_state) {
  return ReadBoolPref(local_state, kPeekEnabledPref);
}

bool IsPeekShiftClickEnabled(const PrefService* local_state) {
  return ReadBoolPref(local_state, kPeekShiftClickPref);
}

AirTrafficConfig ReadAirTrafficConfig(const PrefService* local_state) {
  AirTrafficConfig config;
  const AirTrafficTarget links_fallback = {
      .kind = IsLittleArcLinksEnabled(local_state)
                  ? AirTrafficTargetKind::kLittleArc
                  : AirTrafficTargetKind::kMostRecentSpace};
  config.default_target = links_fallback;
  if (!local_state || !local_state->FindPreference(kAirTrafficControlPref)) {
    return config;
  }
  const base::DictValue& dict = local_state->GetDict(kAirTrafficControlPref);
  if (const base::DictValue* def = dict.FindDict("default")) {
    config.default_target = DecodeTarget(def, links_fallback);
  }
  if (const base::ListValue* rules = dict.FindList("rules")) {
    for (const base::Value& entry : *rules) {
      if (config.rules.size() >= kMaxAtcRules) {
        break;
      }
      const base::DictValue* row = entry.GetIfDict();
      if (!row) {
        continue;
      }
      const std::string* pattern = row->FindString("pattern");
      std::string text = pattern ? *pattern : std::string();
      if (text.size() > kMaxAtcPatternBytes) {
        text.resize(kMaxAtcPatternBytes);
      }
      const std::string* match = row->FindString("match");
      AirTrafficRule rule;
      rule.match_kind =
          match ? MatchKindFromString(*match) : AirTrafficMatchKind::kContains;
      rule.pattern = std::move(text);
      rule.target =
          DecodeTarget(row->FindDict("target"),
                       {.kind = AirTrafficTargetKind::kMostRecentSpace});
      config.rules.push_back(std::move(rule));
    }
  }
  return config;
}

void WriteAirTrafficConfig(PrefService* local_state,
                           const AirTrafficConfig& config) {
  if (!local_state) {
    return;
  }
  base::DictValue dict;
  dict.Set("version", 1);
  dict.Set("default", EncodeTarget(config.default_target));
  base::ListValue rules;
  for (size_t i = 0; i < config.rules.size() && i < kMaxAtcRules; ++i) {
    const AirTrafficRule& rule = config.rules[i];
    base::DictValue row;
    row.Set("match", MatchKindToString(rule.match_kind));
    row.Set("pattern", rule.pattern.substr(0, kMaxAtcPatternBytes));
    row.Set("target", EncodeTarget(rule.target));
    rules.Append(std::move(row));
  }
  dict.Set("rules", std::move(rules));
  local_state->SetDict(kAirTrafficControlPref, std::move(dict));
  local_state->SetBoolean(
      kLittleArcLinksPref,
      config.default_target.kind == AirTrafficTargetKind::kLittleArc);
}

void SetLittleArcLinksEnabled(PrefService* local_state, bool enabled) {
  if (!local_state) {
    return;
  }
  AirTrafficConfig config = ReadAirTrafficConfig(local_state);
  if (enabled) {
    config.default_target = {.kind = AirTrafficTargetKind::kLittleArc};
  } else if (config.default_target.kind == AirTrafficTargetKind::kLittleArc) {
    config.default_target = {.kind = AirTrafficTargetKind::kMostRecentSpace};
  }
  WriteAirTrafficConfig(local_state, config);
}

}  // namespace myarc
