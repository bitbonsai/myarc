#ifndef MYARC_SITE_SEARCH_PREFS_H_
#define MYARC_SITE_SEARCH_PREFS_H_

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

class PrefRegistrySimple;
class PrefService;

namespace myarc {

// Local State prefs storing custom and edited Site Search entries.
inline constexpr char kSiteSearchEntriesPref[] = "myarc.site_search.entries";
inline constexpr char kSiteSearchCustomizedPref[] =
    "myarc.site_search.customized";

struct SiteSearchEntry {
  std::string name;
  std::string shortcut;
  std::string url_template;
  uint32_t color_rgb = 0x4148D7;
  bool operator==(const SiteSearchEntry&) const = default;
};

void RegisterSiteSearchPrefs(PrefRegistrySimple& registry);

// Returns the active Site Search entries (stock nine until customized).
std::vector<SiteSearchEntry> GetSiteSearchEntries(
    const PrefService* local_state);

// Persists `entries` to Local State and marks Site Search as customized.
void SaveSiteSearchEntries(PrefService* local_state,
                           const std::vector<SiteSearchEntry>& entries);

// Restores the nine stock Site Search entries.
void ResetSiteSearchEntries(PrefService* local_state);

// Validates `entry`. Empty string means valid; otherwise returns an actionable
// error message.
std::string ValidateSiteSearchEntry(const SiteSearchEntry& entry);

// Matches a typed command-bar prefix before Tab, ranked by `history_hosts`
// (most relevant first).
std::optional<SiteSearchEntry> MatchSiteSearch(
    const PrefService* local_state,
    std::string_view query,
    const std::vector<std::string>& history_hosts);

// Expands `%s` in `url_template` with percent-encoded `query`, or returns an
// empty string on invalid input.
std::string BuildSiteSearchUrl(std::string_view url_template,
                               std::string_view query);

// True when `input` is an explicit http://, https://, or chrome:// URL.
bool IsExplicitNavigationUrl(std::string_view input);

}  // namespace myarc

#endif  // MYARC_SITE_SEARCH_PREFS_H_
