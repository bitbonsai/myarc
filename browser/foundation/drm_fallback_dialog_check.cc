#include <iostream>

#include "myarc/drm_fallback_policy.h"
#include "myarc/open_in_safari_mac.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace {

bool CheckSchemeValidation() {
  const char* const kAllowed[] = {
      "http://example.com/",
      "https://example.com/watch?v=1#t=2",
      "HTTPS://STREAM.EXAMPLE.COM:8443/video",
  };
  for (const char* spec : kAllowed) {
    const GURL url(spec);
    if (!myarc::IsAllowedSafariFallbackUrl(url)) {
      std::cerr << "FAIL: expected allowed URL: " << spec << "\n";
      return false;
    }
  }

  // Rejected schemes must fail both IsAllowedSafariFallbackUrl() and
  // OpenUrlInSafari() without invoking NSWorkspace or activating Safari.
  const char* const kRejected[] = {
      "",
      "not a url",
      "javascript:alert(1)",
      "file:///etc/passwd",
      "chrome://settings",
      "chrome-extension://abcdefghijklmnop/index.html",
      "about:blank",
      "data:text/html,<h1>drm</h1>",
      "blob:https://example.com/1234",
      "ftp://example.com/file",
      "mailto:user@example.com",
      "safari://example.com",
      "tel:+1234567890",
  };
  for (const char* spec : kRejected) {
    const GURL url(spec);
    if (myarc::IsAllowedSafariFallbackUrl(url)) {
      std::cerr << "FAIL: expected rejected URL: " << spec << "\n";
      return false;
    }
    if (myarc::OpenUrlInSafari(url)) {
      std::cerr << "FAIL: OpenUrlInSafari accepted disallowed URL: " << spec
                << "\n";
      return false;
    }
  }

  return true;
}

bool CheckOriginDedup() {
  myarc::ResetDrmFallbackOriginsForTesting();

  // Opaque and non-HTTP(S) origins are never recorded.
  const url::Origin opaque_default;
  const url::Origin opaque_data =
      url::Origin::Create(GURL("data:text/html,hi"));
  const url::Origin file_origin = url::Origin::Create(GURL("file:///tmp/a"));
  if (myarc::RecordDrmFallbackOriginShown(opaque_default) ||
      myarc::HasShownDrmFallbackForOrigin(opaque_default) ||
      myarc::RecordDrmFallbackOriginShown(opaque_data) ||
      myarc::HasShownDrmFallbackForOrigin(opaque_data) ||
      myarc::RecordDrmFallbackOriginShown(file_origin) ||
      myarc::HasShownDrmFallbackForOrigin(file_origin)) {
    std::cerr << "FAIL: opaque or non-web origin should not be recorded\n";
    return false;
  }

  const url::Origin origin_a1 =
      url::Origin::Create(GURL("https://stream.example.com/watch/1"));
  const url::Origin origin_a2 =
      url::Origin::Create(GURL("https://stream.example.com/watch/2?q=1"));
  const url::Origin origin_http =
      url::Origin::Create(GURL("http://stream.example.com/watch/1"));
  const url::Origin origin_port =
      url::Origin::Create(GURL("https://stream.example.com:8443/watch/1"));
  const url::Origin origin_other =
      url::Origin::Create(GURL("https://other.example.com/"));

  if (myarc::HasShownDrmFallbackForOrigin(origin_a1)) {
    std::cerr << "FAIL: origin should not be marked before first show\n";
    return false;
  }
  if (!myarc::RecordDrmFallbackOriginShown(origin_a1)) {
    std::cerr << "FAIL: first show for origin_a1 should succeed\n";
    return false;
  }
  if (!myarc::HasShownDrmFallbackForOrigin(origin_a2)) {
    std::cerr << "FAIL: same origin with different path should be marked\n";
    return false;
  }
  if (myarc::RecordDrmFallbackOriginShown(origin_a2)) {
    std::cerr << "FAIL: duplicate show for same origin should be suppressed\n";
    return false;
  }

  // Distinct scheme, port, or host are distinct origins.
  if (!myarc::RecordDrmFallbackOriginShown(origin_http) ||
      myarc::RecordDrmFallbackOriginShown(origin_http)) {
    std::cerr << "FAIL: http origin dedup mismatch\n";
    return false;
  }
  if (!myarc::RecordDrmFallbackOriginShown(origin_port) ||
      myarc::RecordDrmFallbackOriginShown(origin_port)) {
    std::cerr << "FAIL: port origin dedup mismatch\n";
    return false;
  }
  if (!myarc::RecordDrmFallbackOriginShown(origin_other) ||
      myarc::RecordDrmFallbackOriginShown(origin_other)) {
    std::cerr << "FAIL: other host origin dedup mismatch\n";
    return false;
  }

  myarc::ResetDrmFallbackOriginsForTesting();
  if (myarc::HasShownDrmFallbackForOrigin(origin_a1) ||
      !myarc::RecordDrmFallbackOriginShown(origin_a1)) {
    std::cerr << "FAIL: reset did not clear origins\n";
    return false;
  }

  myarc::ResetDrmFallbackOriginsForTesting();
  return true;
}

}  // namespace

int main() {
  if (!CheckSchemeValidation()) {
    return 1;
  }
  if (!CheckOriginDedup()) {
    return 1;
  }
  std::cout << "PASS: drm_fallback_dialog_check\n";
  return 0;
}
