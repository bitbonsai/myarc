#include "myarc/drm_fallback_policy.h"

#include <set>

#include "base/no_destructor.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace myarc {
namespace {

std::set<url::Origin>& ShownOrigins() {
  static base::NoDestructor<std::set<url::Origin>> origins;
  return *origins;
}

}  // namespace

bool RecordDrmFallbackOriginShown(const url::Origin& origin) {
  if (origin.opaque() || !origin.GetURL().SchemeIsHTTPOrHTTPS()) {
    return false;
  }
  return ShownOrigins().insert(origin).second;
}

bool HasShownDrmFallbackForOrigin(const url::Origin& origin) {
  if (origin.opaque() || !origin.GetURL().SchemeIsHTTPOrHTTPS()) {
    return false;
  }
  return ShownOrigins().contains(origin);
}

void ResetDrmFallbackOriginsForTesting() {
  ShownOrigins().clear();
}

}  // namespace myarc
