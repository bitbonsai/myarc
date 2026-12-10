#ifndef MYARC_DRM_FALLBACK_POLICY_H_
#define MYARC_DRM_FALLBACK_POLICY_H_

namespace url {
class Origin;
}  // namespace url

namespace myarc {

// Process-global, in-memory session deduplication for the macOS DRM fallback
// dialog. Inserts `origin` and returns true only the first time for a
// non-opaque origin; returns false for opaque origins or already-seen origins.
bool RecordDrmFallbackOriginShown(const url::Origin& origin);
bool HasShownDrmFallbackForOrigin(const url::Origin& origin);
void ResetDrmFallbackOriginsForTesting();

}  // namespace myarc

#endif  // MYARC_DRM_FALLBACK_POLICY_H_
