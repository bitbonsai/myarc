#ifndef MYARC_ICLOUD_SYNC_PREFS_H_
#define MYARC_ICLOUD_SYNC_PREFS_H_

class PrefRegistrySimple;

namespace user_prefs {
class PrefRegistrySyncable;
}  // namespace user_prefs

namespace myarc {

// Prefs of Settings > General > Folder Sync. The names date from when iCloud
// Drive on macOS was the only folder; stored prefs keep them.

// Local State file path: the folder every Profile on this device syncs with.
// Empty until the user picks one or the first sync settles on the default. It
// names a path on this device, so it never syncs itself.
inline constexpr char kSyncFolderPref[] = "myarc.sync.folder";

// Local State dictionary of Profile directory name to kICloudSyncId, so a
// Profile never joins the mirror of another one on this device.
inline constexpr char kSyncProfileIdsPref[] = "myarc.sync.profile_ids";

// Per-Profile boolean: whether this Profile syncs. Off by default; never
// inherited by off-the-record Profiles.
inline constexpr char kICloudSyncEnabled[] = "myarc.icloud_sync.enabled";

// Random lowercase UUID naming the Profile's directory in the sync folder, so
// two Profiles never share a mirror. Empty until the first sync.
inline constexpr char kICloudSyncId[] = "myarc.icloud_sync.id";

// The folder kICloudSyncId was picked for. In another folder, the Profile
// looks for a mirror to join again.
inline constexpr char kSyncLinkedFolderPref[] = "myarc.sync.linked_folder";

void RegisterFolderSyncPrefs(PrefRegistrySimple& registry);
void RegisterICloudSyncProfilePrefs(user_prefs::PrefRegistrySyncable& registry);

}  // namespace myarc

#endif  // MYARC_ICLOUD_SYNC_PREFS_H_
