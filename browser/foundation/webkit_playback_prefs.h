#ifndef MYARC_WEBKIT_PLAYBACK_PREFS_H_
#define MYARC_WEBKIT_PLAYBACK_PREFS_H_

#include <string>
#include <string_view>
#include <vector>

class GURL;
class PrefService;

namespace user_prefs {
class PrefRegistrySyncable;
}  // namespace user_prefs

namespace myarc {

// Profile prefs for playing DRM video with macOS WebKit inside a tab.
// Registrable domains the user chose "Always for this site" for.
inline constexpr char kWebKitPlaybackSitesPref[] = "myarc.drm.webkit_sites";
// Settings > General > "Play protected video with macOS WebKit". Off by
// default.
inline constexpr char kWebKitPlaybackAutoPref[] = "myarc.drm.webkit_auto";
// Random identifier of this Profile's own WebKit data store, so WebKit
// logins persist per Profile and never mix with another Profile or Safari.
inline constexpr char kWebKitPlaybackStoreIdPref[] = "myarc.webkit.store_id";

void RegisterWebKitPlaybackProfilePrefs(
    user_prefs::PrefRegistrySyncable& registry);

// The registrable domain of an http(s) URL with a real host ("netflix.com"
// for "https://www.netflix.com/watch/1"). Empty for other schemes, IP
// literals, hosts without a registrable domain and invalid URLs.
std::string WebKitPlaybackSite(const GURL& url);

// The site plus the few reviewed domains its login lives on (Prime Video
// signs in on amazon.com). Only cookies of these domains are copied into
// WebKit, and only their pages may load there.
std::vector<std::string> WebKitPlaybackDomains(std::string_view site);

// Whether a cookie or host `domain` ("." prefix allowed) is `site` or one of
// its subdomains.
bool DomainInSite(std::string_view domain, std::string_view site);

// Whether `host` belongs to any of `domains`.
bool HostInDomains(std::string_view host,
                   const std::vector<std::string>& domains);

bool IsWebKitPlaybackSiteRemembered(const PrefService& prefs,
                                    std::string_view site);
void RememberWebKitPlaybackSite(PrefService& prefs, std::string_view site);
void ForgetWebKitPlaybackSite(PrefService& prefs, std::string_view site);
std::vector<std::string> RememberedWebKitPlaybackSites(
    const PrefService& prefs);
bool IsWebKitPlaybackAuto(const PrefService& prefs);

}  // namespace myarc

#endif  // MYARC_WEBKIT_PLAYBACK_PREFS_H_
