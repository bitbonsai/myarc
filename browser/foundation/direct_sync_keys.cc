#include "myarc/direct_sync_keys.h"

#include <algorithm>
#include <set>

#include "base/hash/hash.h"
#include "base/numerics/byte_conversions.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"

namespace myarc {

namespace {

// Room for "-" and a checksum of 8 digits.
constexpr size_t kMaxPlainKeyBytes = kMaxProfileKeyBytes - 9;
// chrome::kInitialProfile, the one directory every device has.
constexpr char kDefaultProfileDir[] = "Default";

}  // namespace

std::string NormalizeProfileKey(std::string_view name) {
  const std::string lower =
      base::ToLowerASCII(base::TrimWhitespaceASCII(name, base::TRIM_ALL));
  std::string key;
  bool gap = false;
  bool ascii = true;
  for (const char c : lower) {
    ascii = ascii && static_cast<unsigned char>(c) < 0x80;
    if (!base::IsAsciiAlphaNumeric(c) && c != '_' && c != '-') {
      gap = true;
      continue;
    }
    if (gap && !key.empty() && !key.ends_with('-')) {
      key.push_back('-');
    }
    gap = false;
    if (c != '-' || (!key.empty() && !key.ends_with('-'))) {
      key.push_back(c);
    }
  }
  if (!ascii || key.size() > kMaxPlainKeyBytes) {
    key.resize(std::min(key.size(), kMaxPlainKeyBytes));
    if (!key.empty() && !key.ends_with('-')) {
      key.push_back('-');
    }
    key += base::ToLowerASCII(
        base::HexEncode(base::U32ToBigEndian(base::PersistentHash(lower))));
  }
  while (key.ends_with('-')) {
    key.pop_back();
  }
  // Left to browser-wide settings.
  if (key == kGlobalSyncKey) {
    key = "global";
  }
  return key.empty() ? kDefaultProfileKey : key;
}

bool IsProfileKey(std::string_view key) {
  return !key.empty() && key.size() <= kMaxProfileKeyBytes &&
         key != kGlobalSyncKey && std::ranges::all_of(key, [](char c) {
           return base::IsAsciiLower(c) || base::IsAsciiDigit(c) || c == '_' ||
                  c == '-';
         });
}

std::map<std::string, SyncedProfile> AssignProfileKeys(
    std::vector<ProfileKeyInput> profiles) {
  std::ranges::sort(profiles, {}, &ProfileKeyInput::dir);
  std::map<std::string, SyncedProfile> assigned;
  std::set<std::string> taken;
  const auto assign = [&](const ProfileKeyInput& profile, std::string key,
                          std::string name, bool from_space) {
    const std::string wanted = key.substr(0, kMaxProfileKeyBytes - 4);
    for (int n = 2; taken.contains(key); ++n) {
      key = base::StrCat({wanted, "-", base::NumberToString(n)});
    }
    taken.insert(key);
    assigned[profile.dir] = {std::move(key), std::move(name), from_space};
  };
  const auto space_or_default = [](const ProfileKeyInput& profile) {
    return profile.first_space.empty() ? "Default" : profile.first_space;
  };
  // First, so nothing else takes its key.
  for (const ProfileKeyInput& profile : profiles) {
    if (profile.dir == kDefaultProfileDir) {
      assign(profile, kDefaultProfileKey,
             profile.generic_name ? space_or_default(profile) : profile.name,
             false);
    }
  }
  for (const ProfileKeyInput& profile : profiles) {
    if (!assigned.contains(profile.dir) && IsProfileKey(profile.remembered)) {
      assign(profile, profile.remembered,
             profile.generic_name ? space_or_default(profile) : profile.name,
             false);
    }
  }
  for (const ProfileKeyInput& profile : profiles) {
    if (!assigned.contains(profile.dir) && !profile.generic_name) {
      assign(profile, NormalizeProfileKey(profile.name), profile.name, false);
    }
  }
  for (const ProfileKeyInput& profile : profiles) {
    if (assigned.contains(profile.dir)) {
      continue;
    }
    const std::string key = profile.first_space.empty()
                                ? kDefaultProfileKey
                                : NormalizeProfileKey(profile.first_space);
    if (profile.first_space.empty() || taken.contains(key)) {
      assign(profile, kDefaultProfileKey, "Default", false);
    } else {
      assign(profile, key, profile.first_space, true);
    }
  }
  return assigned;
}

}  // namespace myarc
