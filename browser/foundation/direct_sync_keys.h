#ifndef MYARC_DIRECT_SYNC_KEYS_H_
#define MYARC_DIRECT_SYNC_KEYS_H_

#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace myarc {

// How a Profile finds its counterpart on the user's other devices.
//
// Two Profiles sync when their keys are equal. The Profile in "Default", which
// every device has, always gets "default", whatever it or its Spaces are called:
// a fresh device's must match one in use. Any other key comes from the
// Profile's name, never from its directory, since "Profile 2" is a different
// Profile on every device:
//
// 1. A name the user gave: NormalizeProfileKey(name). "bitbonsai" and
//    "BitBonsai" both give "bitbonsai"; "Personal" gives "personal".
// 2. A name Chromium gave ("Person 1"), which says nothing and is localized:
//    the name of the Profile's first Space, normalized the same way. The caller remembers that key while the Profile keeps such a
//    name, so renaming or reordering Spaces later doesn't change it.
// 3. A Chromium name and no Space yet, or a Space named like another Profile
//    here: "default-2" and so on. So a "Person 1" Profile whose first Space is
//    "BitBonsai" never takes the key of a Profile named "bitbonsai".
//
// Keys are unique on a device. When two names still give the same key, as
// "A B" and "a-b" do, the later directory gets "-2", "-3" and so on.

// The key for settings of the whole browser. No Profile gets it.
inline constexpr char kGlobalSyncKey[] = "__global__";
inline constexpr char kDefaultProfileKey[] = "default";
inline constexpr size_t kMaxProfileKeyBytes = 64;

// `name` in lowercase, with every run of characters outside [a-z0-9_-] as one
// "-", none at the ends. A name with characters outside ASCII also gets a
// checksum, so two such names never share a key. "default" for a blank name.
std::string NormalizeProfileKey(std::string_view name);

// Whether another device may have sent `key` for a Profile.
bool IsProfileKey(std::string_view key);

struct ProfileKeyInput {
  // Directory name, such as "Profile 1".
  std::string dir;
  std::string name;
  // Chromium chose `name`.
  bool generic_name = false;
  // The first Space's name, or empty.
  std::string first_space;
  // The key remembered for this Profile, or empty.
  std::string remembered;
};

struct SyncedProfile {
  std::string key;
  // What other devices call the Profile when they create it.
  std::string name;
  // The key came from a Space, so it should be remembered.
  bool from_space = false;
  bool operator==(const SyncedProfile&) const = default;
};

// The key of every Profile on this device, by directory.
std::map<std::string, SyncedProfile> AssignProfileKeys(
    std::vector<ProfileKeyInput> profiles);

}  // namespace myarc

#endif  // MYARC_DIRECT_SYNC_KEYS_H_
