#include "myarc/spaces_index.h"

#include <algorithm>
#include <optional>
#include <utility>

#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/prefs/pref_service.h"

namespace myarc {
namespace {

bool ValidText(std::string_view text, size_t limit) {
  return text.size() <= limit && base::IsStringUTF8(text);
}

bool ValidIcon(IndexedSpace::IconKind kind, std::string_view icon) {
  switch (kind) {
    case IndexedSpace::IconKind::kUnset:
      return icon.empty();
    case IndexedSpace::IconKind::kEmoji:
    case IndexedSpace::IconKind::kNamed:
      return !icon.empty() && ValidText(icon, kMaxIndexedIconBytes);
  }
  return false;
}

base::ListValue Encode(base::span<const IndexedSpace> spaces) {
  base::ListValue list;
  for (const auto& space : spaces) {
    if (list.size() == kMaxIndexedSpaces) {
      break;
    }
    if (!space.space_id || space.name.empty() ||
        !ValidText(space.name, kMaxIndexedNameBytes)) {
      continue;
    }
    base::DictValue record;
    record.Set("id", base::NumberToString(space.space_id));
    record.Set("name", space.name);
    if (space.icon_kind != IndexedSpace::IconKind::kUnset &&
        ValidIcon(space.icon_kind, space.icon)) {
      record.Set("icon_kind", static_cast<int>(space.icon_kind));
      record.Set("icon", space.icon);
    }
    if (space.agent) {
      record.Set("agent", true);
    }
    list.Append(std::move(record));
  }
  return list;
}

IndexedProfileFilter g_profile_filter = nullptr;

}  // namespace

void RegisterSpacesIndexPref(PrefRegistrySimple& registry) {
  registry.RegisterDictionaryPref(kSpacesIndexPref);
  registry.RegisterListPref(kProfileOrderPref);
  registry.RegisterDictionaryPref(kLegacyPinTilesMigratedPref);
}

std::vector<std::string> DecodeProfileOrder(const base::ListValue& list) {
  std::vector<std::string> order;
  for (const base::Value& entry : list) {
    if (order.size() == kMaxProfileOrderEntries) {
      break;
    }
    const std::string* dir = entry.GetIfString();
    if (!dir || !IsIndexableProfileDir(*dir) ||
        std::ranges::find(order, *dir) != order.end()) {
      continue;
    }
    order.push_back(*dir);
  }
  return order;
}

std::vector<std::string> ReadProfileOrder(const PrefService& local_state) {
  return DecodeProfileOrder(local_state.GetList(kProfileOrderPref));
}

void WriteProfileOrder(PrefService& local_state,
                       base::span<const std::string> order) {
  base::ListValue list;
  for (const std::string& dir : order) {
    if (list.size() == kMaxProfileOrderEntries) {
      break;
    }
    if (!IsIndexableProfileDir(dir) ||
        std::ranges::any_of(list, [&dir](const base::Value& entry) {
          const std::string* existing = entry.GetIfString();
          return existing && *existing == dir;
        })) {
      continue;
    }
    list.Append(dir);
  }
  if (local_state.GetList(kProfileOrderPref) == list) {
    return;
  }
  local_state.SetList(kProfileOrderPref, std::move(list));
}

bool MoveProfileBefore(std::vector<std::string>& order,
                       std::string_view profile_dir,
                       std::string_view before_profile_dir) {
  const auto dragged = std::ranges::find(order, profile_dir);
  if (dragged == order.end()) {
    return false;
  }
  const size_t from = dragged - order.begin();
  if (before_profile_dir.empty()) {
    if (from + 1 == order.size()) {
      return false;
    }
    std::string moved = std::move(order[from]);
    order.erase(order.begin() + from);
    order.push_back(std::move(moved));
    return true;
  }
  if (before_profile_dir == profile_dir) {
    return false;
  }
  const auto target = std::ranges::find(order, before_profile_dir);
  if (target == order.end()) {
    return false;
  }
  const size_t before = target - order.begin();
  if (before == from + 1) {
    return false;
  }
  std::string moved = std::move(order[from]);
  order.erase(order.begin() + from);
  const auto insert = std::ranges::find(order, before_profile_dir);
  order.insert(insert, std::move(moved));
  return true;
}

bool IsIndexableProfileDir(std::string_view dir) {
  return !dir.empty() && ValidText(dir, kMaxProfileDirBytes) && dir != "." &&
         dir != ".." && dir.find_first_of("/\\") == std::string_view::npos;
}

bool MergeIndexedSpaces(base::DictValue& index,
                        std::string_view profile_dir,
                        base::span<const IndexedSpace> spaces) {
  if (!IsIndexableProfileDir(profile_dir)) {
    return false;
  }
  base::ListValue list = Encode(spaces);
  const base::Value* old = index.Find(profile_dir);
  if (list.empty()) {
    return index.Remove(profile_dir);
  }
  if (old && old->is_list() && old->GetList() == list) {
    return false;
  }
  if (!old && index.size() >= kMaxIndexedProfiles) {
    return false;
  }
  index.Set(profile_dir, std::move(list));
  return true;
}

std::vector<IndexedSpace> DecodeSpacesIndex(const base::DictValue& index) {
  std::vector<IndexedSpace> result;
  size_t profiles = 0;
  for (const auto [dir, value] : index) {
    if (profiles == kMaxIndexedProfiles) {
      break;
    }
    const base::ListValue* list = value.GetIfList();
    if (!list || !IsIndexableProfileDir(dir)) {
      continue;
    }
    ++profiles;
    size_t order = 0;
    for (const base::Value& entry : *list) {
      if (order == kMaxIndexedSpaces) {
        break;
      }
      const base::DictValue* record = entry.GetIfDict();
      const std::string* id = record ? record->FindString("id") : nullptr;
      const std::string* name = record ? record->FindString("name") : nullptr;
      IndexedSpace space;
      // Canonical decimal only: no sign, padding or overflow.
      if (!id || id->size() > 20 ||
          !base::StringToUint64(*id, &space.space_id) || !space.space_id ||
          base::NumberToString(space.space_id) != *id || !name ||
          name->empty() || !ValidText(*name, kMaxIndexedNameBytes)) {
        continue;
      }
      space.profile_dir = dir;
      space.name = *name;
      // A bad icon reads as none, as in the workspace file.
      const std::optional<int> kind = record->FindInt("icon_kind");
      const std::string* icon = record->FindString("icon");
      if (kind && icon &&
          (*kind == static_cast<int>(IndexedSpace::IconKind::kEmoji) ||
           *kind == static_cast<int>(IndexedSpace::IconKind::kNamed)) &&
          ValidIcon(static_cast<IndexedSpace::IconKind>(*kind), *icon)) {
        space.icon_kind = static_cast<IndexedSpace::IconKind>(*kind);
        space.icon = *icon;
      }
      space.agent = record->FindBool("agent").value_or(false);
      space.order = order++;
      result.push_back(std::move(space));
    }
  }
  return result;
}

bool PruneSpacesIndex(base::DictValue& index,
                      base::FunctionRef<bool(std::string_view)> keep) {
  std::vector<std::string> gone;
  for (const auto [dir, value] : index) {
    if (!keep(dir)) {
      gone.push_back(dir);
    }
  }
  for (const std::string& dir : gone) {
    index.Remove(dir);
  }
  return !gone.empty();
}

void SetIndexedProfileFilter(IndexedProfileFilter filter) {
  g_profile_filter = filter;
}

void WriteIndexedSpaces(PrefService& local_state,
                        std::string_view profile_dir,
                        base::span<const IndexedSpace> spaces) {
  // Merge into a copy first, so an unchanged index schedules no write.
  base::DictValue index = local_state.GetDict(kSpacesIndexPref).Clone();
  bool changed = false;
  if (g_profile_filter) {
    changed = PruneSpacesIndex(index, g_profile_filter);
    if (!g_profile_filter(profile_dir)) {
      spaces = {};
    }
  }
  changed |= MergeIndexedSpaces(index, profile_dir, spaces);
  if (changed) {
    local_state.SetDict(kSpacesIndexPref, std::move(index));
  }
}

void PruneSpacesIndex(PrefService& local_state) {
  base::DictValue index = local_state.GetDict(kSpacesIndexPref).Clone();
  if (g_profile_filter && PruneSpacesIndex(index, g_profile_filter)) {
    local_state.SetDict(kSpacesIndexPref, std::move(index));
  }
}

std::vector<IndexedSpace> ReadSpacesIndex(const PrefService& local_state) {
  return DecodeSpacesIndex(local_state.GetDict(kSpacesIndexPref));
}

bool IsLegacyPinTilesMigrated(const PrefService& local_state,
                              std::string_view profile_dir) {
  if (!local_state.FindPreference(kLegacyPinTilesMigratedPref)) {
    return true;
  }
  return local_state.GetDict(kLegacyPinTilesMigratedPref)
      .FindBool(profile_dir)
      .value_or(false);
}

void MarkLegacyPinTilesMigrated(PrefService& local_state,
                                std::string_view profile_dir) {
  if (!local_state.FindPreference(kLegacyPinTilesMigratedPref)) {
    return;
  }
  base::DictValue next =
      local_state.GetDict(kLegacyPinTilesMigratedPref).Clone();
  next.Set(profile_dir, true);
  local_state.SetDict(kLegacyPinTilesMigratedPref, std::move(next));
}

}  // namespace myarc
