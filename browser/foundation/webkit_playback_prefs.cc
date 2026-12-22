#include "myarc/webkit_playback_prefs.h"

#include <algorithm>
#include <array>
#include <utility>

#include "base/strings/string_util.h"
#include "base/values.h"
#include "components/pref_registry/pref_registry_syncable.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/scoped_user_pref_update.h"
#include "net/base/registry_controlled_domains/registry_controlled_domain.h"
#include "url/gurl.h"

namespace myarc {
namespace {

// Reviewed login domains per streaming site. Keep this short: every entry
// widens which cookies reach WebKit.
constexpr std::array<std::pair<std::string_view, std::string_view>, 4>
    kCompanions = {{
        {"primevideo.com", "amazon.com"},
        {"max.com", "hbomax.com"},
        {"hbomax.com", "max.com"},
        {"disneyplus.com", "bamgrid.com"},
    }};

}  // namespace

void RegisterWebKitPlaybackProfilePrefs(
    user_prefs::PrefRegistrySyncable& registry) {
  registry.RegisterListPref(kWebKitPlaybackSitesPref);
  registry.RegisterBooleanPref(kWebKitPlaybackAutoPref, false);
  registry.RegisterStringPref(kWebKitPlaybackStoreIdPref, std::string());
}

std::string WebKitPlaybackSite(const GURL& url) {
  if (!url.is_valid() || !url.SchemeIsHTTPOrHTTPS() || url.HostIsIPAddress()) {
    return std::string();
  }
  return net::registry_controlled_domains::GetDomainAndRegistry(
      url, net::registry_controlled_domains::EXCLUDE_PRIVATE_REGISTRIES);
}

std::vector<std::string> WebKitPlaybackDomains(std::string_view site) {
  std::vector<std::string> domains;
  if (site.empty()) {
    return domains;
  }
  domains.emplace_back(site);
  for (const auto& [from, to] : kCompanions) {
    if (from == site) {
      domains.emplace_back(to);
    }
  }
  return domains;
}

bool DomainInSite(std::string_view domain, std::string_view site) {
  if (domain.starts_with('.')) {
    domain.remove_prefix(1);
  }
  if (domain.empty() || site.empty()) {
    return false;
  }
  if (base::EqualsCaseInsensitiveASCII(domain, site)) {
    return true;
  }
  return domain.size() > site.size() + 1 &&
         domain[domain.size() - site.size() - 1] == '.' &&
         base::EqualsCaseInsensitiveASCII(
             domain.substr(domain.size() - site.size()), site);
}

bool HostInDomains(std::string_view host,
                   const std::vector<std::string>& domains) {
  return std::ranges::any_of(domains, [host](const std::string& domain) {
    return DomainInSite(host, domain);
  });
}

bool IsWebKitPlaybackSiteRemembered(const PrefService& prefs,
                                    std::string_view site) {
  if (site.empty()) {
    return false;
  }
  for (const base::Value& value : prefs.GetList(kWebKitPlaybackSitesPref)) {
    if (value.is_string() && value.GetString() == site) {
      return true;
    }
  }
  return false;
}

void RememberWebKitPlaybackSite(PrefService& prefs, std::string_view site) {
  if (site.empty() || IsWebKitPlaybackSiteRemembered(prefs, site)) {
    return;
  }
  ScopedListPrefUpdate update(&prefs, kWebKitPlaybackSitesPref);
  update->Append(std::string(site));
}

void ForgetWebKitPlaybackSite(PrefService& prefs, std::string_view site) {
  ScopedListPrefUpdate update(&prefs, kWebKitPlaybackSitesPref);
  update->EraseIf([site](const base::Value& value) {
    return value.is_string() && value.GetString() == site;
  });
}

std::vector<std::string> RememberedWebKitPlaybackSites(
    const PrefService& prefs) {
  std::vector<std::string> sites;
  for (const base::Value& value : prefs.GetList(kWebKitPlaybackSitesPref)) {
    if (value.is_string() && !value.GetString().empty()) {
      sites.push_back(value.GetString());
    }
  }
  return sites;
}

bool IsWebKitPlaybackAuto(const PrefService& prefs) {
  return prefs.GetBoolean(kWebKitPlaybackAutoPref);
}

}  // namespace myarc
