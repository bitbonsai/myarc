#include "myarc/site_search_prefs.h"

#include <algorithm>
#include <cstddef>

#include "base/values.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/prefs/pref_service.h"
#include "myarc/bridge.rs.h"

namespace myarc {

namespace {

constexpr size_t kMaxSiteSearchEntries = 64;

std::vector<SiteSearchEntry> StockEntries() {
  std::vector<SiteSearchEntry> out;
  for (const auto& entry : myarc::foundation::site_search_defaults()) {
    out.push_back({std::string(entry.name), std::string(entry.shortcut),
                   std::string(entry.url_template), entry.color_rgb});
  }
  return out;
}

}  // namespace

void RegisterSiteSearchPrefs(PrefRegistrySimple& registry) {
  registry.RegisterListPref(kSiteSearchEntriesPref);
  registry.RegisterBooleanPref(kSiteSearchCustomizedPref, false);
}

std::vector<SiteSearchEntry> GetSiteSearchEntries(
    const PrefService* local_state) {
  if (!local_state || !local_state->FindPreference(kSiteSearchCustomizedPref) ||
      !local_state->GetBoolean(kSiteSearchCustomizedPref)) {
    return StockEntries();
  }
  if (!local_state->FindPreference(kSiteSearchEntriesPref)) {
    return StockEntries();
  }
  const base::ListValue& list = local_state->GetList(kSiteSearchEntriesPref);
  std::vector<SiteSearchEntry> out;
  out.reserve(std::min(list.size(), kMaxSiteSearchEntries));
  for (const base::Value& item : list) {
    if (out.size() >= kMaxSiteSearchEntries) {
      break;
    }
    const base::DictValue* dict = item.GetIfDict();
    if (!dict) {
      continue;
    }
    const std::string* name = dict->FindString("name");
    const std::string* shortcut = dict->FindString("shortcut");
    const std::string* url = dict->FindString("url");
    if (!name || !shortcut || !url) {
      continue;
    }
    SiteSearchEntry entry{*name, *shortcut, *url,
                          static_cast<uint32_t>(
                              dict->FindInt("color").value_or(0x4148D7)) &
                              0xFFFFFFu};
    if (ValidateSiteSearchEntry(entry).empty()) {
      out.push_back(std::move(entry));
    }
  }
  return out;
}

void SaveSiteSearchEntries(PrefService* local_state,
                           const std::vector<SiteSearchEntry>& entries) {
  if (!local_state) {
    return;
  }
  base::ListValue list;
  for (const SiteSearchEntry& entry : entries) {
    if (list.size() >= kMaxSiteSearchEntries) {
      break;
    }
    if (!ValidateSiteSearchEntry(entry).empty()) {
      continue;
    }
    base::DictValue dict;
    dict.Set("name", entry.name);
    dict.Set("shortcut", entry.shortcut);
    dict.Set("url", entry.url_template);
    dict.Set("color", static_cast<int>(entry.color_rgb & 0xFFFFFFu));
    list.Append(std::move(dict));
  }
  local_state->SetList(kSiteSearchEntriesPref, std::move(list));
  local_state->SetBoolean(kSiteSearchCustomizedPref, true);
}

void ResetSiteSearchEntries(PrefService* local_state) {
  if (!local_state) {
    return;
  }
  // The switch goes first, so observers never see an empty list in between.
  local_state->SetBoolean(kSiteSearchCustomizedPref, false);
  local_state->ClearPref(kSiteSearchEntriesPref);
}

std::string ValidateSiteSearchEntry(const SiteSearchEntry& entry) {
  return std::string(myarc::foundation::site_search_validate(
      rust::Str(entry.name.data(), entry.name.size()),
      rust::Str(entry.shortcut.data(), entry.shortcut.size()),
      rust::Str(entry.url_template.data(), entry.url_template.size())));
}

std::optional<SiteSearchEntry> MatchSiteSearch(
    const PrefService* local_state,
    std::string_view query,
    const std::vector<std::string>& history_hosts) {
  std::vector<SiteSearchEntry> entries = GetSiteSearchEntries(local_state);
  if (entries.empty()) {
    return std::nullopt;
  }
  rust::Vec<myarc::foundation::SiteSearchEntryRecord> records;
  records.reserve(entries.size());
  for (const SiteSearchEntry& entry : entries) {
    records.push_back({rust::String(entry.name), rust::String(entry.shortcut),
                       rust::String(entry.url_template), entry.color_rgb});
  }
  rust::Vec<rust::String> hosts;
  hosts.reserve(history_hosts.size());
  for (const std::string& host : history_hosts) {
    hosts.push_back(rust::String(host));
  }
  const int64_t idx = myarc::foundation::site_search_match(
      rust::Str(query.data(), query.size()),
      rust::Slice<const myarc::foundation::SiteSearchEntryRecord>(
          records.data(), records.size()),
      rust::Slice<const rust::String>(hosts.data(), hosts.size()));
  if (idx < 0 || static_cast<size_t>(idx) >= entries.size()) {
    return std::nullopt;
  }
  return entries[static_cast<size_t>(idx)];
}

std::string BuildSiteSearchUrl(std::string_view url_template,
                               std::string_view query) {
  return std::string(myarc::foundation::site_search_build_url(
      rust::Str(url_template.data(), url_template.size()),
      rust::Str(query.data(), query.size())));
}

bool IsExplicitNavigationUrl(std::string_view input) {
  return myarc::foundation::is_explicit_navigation_url(
      rust::Str(input.data(), input.size()));
}

}  // namespace myarc
