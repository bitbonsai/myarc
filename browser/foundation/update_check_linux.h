#ifndef MYARC_UPDATE_CHECK_LINUX_H_
#define MYARC_UPDATE_CHECK_LINUX_H_

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

class BrowserWindowInterface;
class Profile;

// Not base/functional/callback_forward.h: tools/check_update_toast.py compiles
// this header without Chromium.
namespace base {
template <typename Signature>
class OnceCallback;
}  // namespace base

namespace myarc {

// Linux's stand-in for Sparkle, which macOS runs from updater_mac.mm. Once per
// run, about 15 seconds after the first regular window starts, reads
// https://myarc.dev/download/release.json and, when it lists a newer Linux
// build than this one carries, offers the download in a toast whose primary
// button opens the Linux download page in a new tab. Never on the launch path:
// the delay plus the fetch are both off the critical path. Does nothing in a
// build without a release label (dev builds), offline, or when the listing
// has no Linux build. UI thread.
void MaybeCheckForUpdate(BrowserWindowInterface& browser);

enum class UpdateCheckResult {
  kUpToDate,
  kAvailable,
  // The listing could not be read, as when offline.
  kFailed,
  // A build without a release label has nothing to compare.
  kNoRelease,
};

// Reads the same listing now, for Settings, and shows nothing itself.
// `version` is the newer build's when one is available. A second call drops
// the first one's callback. `profile` must not be off the record. UI thread.
void CheckForUpdateNow(
    Profile& profile,
    base::OnceCallback<void(UpdateCheckResult, const std::string& version)>
        callback);

// Opens the Linux download page in a tab of `profile` and shows its window.
void OpenUpdateDownload(Profile& profile);

namespace update_detail {

// Releases moved from dates (2026.12.08) to SemVer (1.0.3), so every SemVer
// release is newer than every dated one. Same test as tools/package_release.sh:
// a first component below 2000 is SemVer.
inline constexpr uint32_t kFirstCalVerYear = 2000;

// Reads "2026.12.02" or "2026.11.20.2" into up to eight numeric components.
// False for an empty, over-long or non-numeric component.
inline bool ParseDottedVersion(std::string_view text,
                               std::array<uint32_t, 8>* components,
                               size_t* count) {
  size_t parsed = 0;
  while (true) {
    const size_t dot = text.find('.');
    const std::string_view part = text.substr(0, dot);
    if (part.empty() || part.size() > 9 || parsed == components->size()) {
      return false;
    }
    uint32_t value = 0;
    for (char digit : part) {
      if (digit < '0' || digit > '9') {
        return false;
      }
      value = value * 10 + static_cast<uint32_t>(digit - '0');
    }
    (*components)[parsed++] = value;
    if (dot == std::string_view::npos) {
      break;
    }
    text.remove_prefix(dot + 1);
  }
  *count = parsed;
  return true;
}

}  // namespace update_detail

// True when `candidate` ("1.1.5" or "2026.12.02") is a dotted numeric version
// that sorts after `running`. SemVer sorts after any dated version. A missing trailing component counts as zero, so 2026.12.2
// and 2026.12.02 are the same version and 2026.12.02.1 is newer. Anything
// non-numeric is never newer. Header-only so tools/check_update_toast.py can
// compile and run it without Chromium.
inline bool IsNewerVersion(std::string_view candidate,
                           std::string_view running) {
  std::array<uint32_t, 8> candidate_parts{};
  std::array<uint32_t, 8> running_parts{};
  size_t candidate_count = 0;
  size_t running_count = 0;
  if (!update_detail::ParseDottedVersion(candidate, &candidate_parts,
                                         &candidate_count) ||
      !update_detail::ParseDottedVersion(running, &running_parts,
                                         &running_count)) {
    return false;
  }
  const bool candidate_semver =
      candidate_parts[0] < update_detail::kFirstCalVerYear;
  const bool running_semver =
      running_parts[0] < update_detail::kFirstCalVerYear;
  if (candidate_semver != running_semver) {
    return candidate_semver;
  }
  const size_t count =
      candidate_count > running_count ? candidate_count : running_count;
  for (size_t i = 0; i < count; ++i) {
    const uint32_t left = i < candidate_count ? candidate_parts[i] : 0;
    const uint32_t right = i < running_count ? running_parts[i] : 0;
    if (left != right) {
      return left > right;
    }
  }
  return false;
}

}  // namespace myarc

#endif  // MYARC_UPDATE_CHECK_LINUX_H_
