// Checks the portable parts of WebKit playback: which site a page belongs
// to, which domains its cookies and pages may come from, and the remembered
// sites list.

#include <iostream>
#include <memory>
#include <string>
#include <vector>

#include "components/prefs/pref_registry_simple.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/testing_pref_service.h"
#include "myarc/webkit_playback_prefs.h"
#include "url/gurl.h"

namespace {

int failures = 0;

void Expect(bool ok, const std::string& what) {
  if (!ok) {
    std::cerr << "FAIL: " << what << "\n";
    ++failures;
  }
}

void CheckSite() {
  Expect(myarc::WebKitPlaybackSite(GURL("https://www.netflix.com/watch/1")) ==
             "netflix.com",
         "netflix site");
  Expect(myarc::WebKitPlaybackSite(GURL("https://open.spotify.com/")) ==
             "spotify.com",
         "spotify site");
  Expect(
      myarc::WebKitPlaybackSite(GURL("https://tv.apple.com/")) == "apple.com",
      "apple tv site");
  Expect(myarc::WebKitPlaybackSite(GURL("https://www.bbc.co.uk/iplayer")) ==
             "bbc.co.uk",
         "multi-part registry");
  for (const char* spec :
       {"", "file:///etc/passwd", "chrome://settings", "about:blank",
        "https://127.0.0.1/", "http://[::1]/", "https://localhost/",
        "data:text/html,x", "javascript:alert(1)"}) {
    Expect(myarc::WebKitPlaybackSite(GURL(spec)).empty(),
           std::string("no site for ") + spec);
  }
}

void CheckDomains() {
  using myarc::DomainInSite;
  Expect(DomainInSite(".netflix.com", "netflix.com"), "dot domain");
  Expect(DomainInSite("www.netflix.com", "netflix.com"), "host in site");
  Expect(DomainInSite("NETFLIX.COM", "netflix.com"), "case");
  Expect(!DomainInSite("evilnetflix.com", "netflix.com"), "suffix trick");
  Expect(!DomainInSite("netflix.com.evil.io", "netflix.com"), "prefix trick");
  Expect(!DomainInSite(".com", "netflix.com"), "registry only");
  Expect(!DomainInSite("", "netflix.com"), "empty domain");
  Expect(!DomainInSite("netflix.com", ""), "empty site");

  const std::vector<std::string> prime =
      myarc::WebKitPlaybackDomains("primevideo.com");
  Expect(prime == std::vector<std::string>({"primevideo.com", "amazon.com"}),
         "prime companions");
  Expect(myarc::WebKitPlaybackDomains("netflix.com") ==
             std::vector<std::string>({"netflix.com"}),
         "netflix has no companions");
  Expect(myarc::WebKitPlaybackDomains("").empty(), "no site, no domains");
  Expect(myarc::HostInDomains("www.amazon.com", prime), "companion host");
  Expect(!myarc::HostInDomains("www.google.com", prime), "other host");
}

void CheckRememberedSites() {
  TestingPrefServiceSimple prefs;
  prefs.registry()->RegisterListPref(myarc::kWebKitPlaybackSitesPref);
  prefs.registry()->RegisterBooleanPref(myarc::kWebKitPlaybackAutoPref, false);
  Expect(!myarc::IsWebKitPlaybackAuto(prefs), "auto off by default");
  Expect(!myarc::IsWebKitPlaybackSiteRemembered(prefs, "netflix.com"),
         "nothing remembered");
  myarc::RememberWebKitPlaybackSite(prefs, "netflix.com");
  myarc::RememberWebKitPlaybackSite(prefs, "netflix.com");
  myarc::RememberWebKitPlaybackSite(prefs, "");
  myarc::RememberWebKitPlaybackSite(prefs, "max.com");
  Expect(myarc::RememberedWebKitPlaybackSites(prefs) ==
             std::vector<std::string>({"netflix.com", "max.com"}),
         "remember once, skip empty");
  myarc::ForgetWebKitPlaybackSite(prefs, "netflix.com");
  Expect(!myarc::IsWebKitPlaybackSiteRemembered(prefs, "netflix.com") &&
             myarc::IsWebKitPlaybackSiteRemembered(prefs, "max.com"),
         "forget one");
}

}  // namespace

int main() {
  CheckSite();
  CheckDomains();
  CheckRememberedSites();
  if (failures) {
    std::cerr << failures << " check(s) failed\n";
    return 1;
  }
  std::cout << "PASS: webkit_playback_check\n";
  return 0;
}
