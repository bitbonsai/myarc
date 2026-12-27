#ifndef MYARC_SETTINGS_SYNC_H_
#define MYARC_SETTINGS_SYNC_H_

#include <string>
#include <string_view>
#include <vector>

class PrefService;

namespace myarc {

// Reads and writes the prefs that Folder Sync shares, as the JSON objects
// crates/workspace/src/settings_sync.rs merges. Each key there maps to one pref
// here, `null` for a pref at its default. A pref this platform lacks has no
// key, so its synced value is left alone. Anything not listed in
// settings_sync.cc never reaches the core, which has a list of its own.

// Local State prefs, shared by every Profile.
std::string ExportAppSettings(const PrefService& local_state);
// `prefs` are a Profile's.
std::string ExportProfileSettings(const PrefService& prefs);

// Applies the changes a sync worked out. Values a pref can't take are skipped.
void ApplyAppSettings(PrefService& local_state, std::string_view json);
void ApplyProfileSettings(PrefService& prefs, std::string_view json);

// The registered prefs behind the exports, to watch for changes.
std::vector<std::string> SyncedAppPrefs(const PrefService& local_state);
std::vector<std::string> SyncedProfilePrefs(const PrefService& prefs);

// The name Settings shows for the Profile in `profile_dir`, from Local State's
// list of Profiles, or empty when it isn't listed.
std::string SyncedProfileName(const PrefService& local_state,
                              std::string_view profile_dir);

// The sync IDs of this device's Profiles other than `profile_dir`.
std::vector<std::string> OtherProfileSyncIds(const PrefService& local_state,
                                             std::string_view profile_dir);
void RememberProfileSyncId(PrefService& local_state,
                           std::string_view profile_dir,
                           std::string_view sync_id);

}  // namespace myarc

#endif  // MYARC_SETTINGS_SYNC_H_
