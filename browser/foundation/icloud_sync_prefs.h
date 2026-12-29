#ifndef MYARC_ICLOUD_SYNC_PREFS_H_
#define MYARC_ICLOUD_SYNC_PREFS_H_

class PrefRegistrySimple;

namespace user_prefs {
class PrefRegistrySyncable;
}  // namespace user_prefs

namespace myarc {

// Prefs of Folder Sync, which Settings no longer offers: a Profile that had it
// on keeps syncing until Direct Sync, below, takes over. The names date from
// when iCloud Drive on macOS was the only folder; stored prefs keep them.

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

// Prefs of Settings > General > Direct Sync.

// Local State boolean: whether this browser syncs all its regular Profiles
// with the user's other devices over iroh. Off by default, and nothing runs
// while it is off. A Profile pref of the same name, from when each Profile
// synced by itself, only turns this one on once and is then cleared.
inline constexpr char kDirectSyncEnabled[] = "myarc.direct_sync.enabled";

// Optional Local State URL of an iroh relay to use instead of the default
// ones. No UI. Also a Profile pref once, which moves here the same way.
inline constexpr char kDirectSyncRelayUrl[] = "myarc.direct_sync.relay_url";

// Local State dictionary: what DirectSyncManager has left to do after a
// pairing, and the Profile keys that don't follow from a name.
inline constexpr char kDirectSyncStatePref[] = "myarc.direct_sync.state";

// Local State hash of the app's settings, like the two Profile ones below.
inline constexpr char kDirectSyncPushedGlobal[] =
    "myarc.direct_sync.pushed_global";

// Hashes of the workspace and settings the synced document has from this
// device or that it took from there, so a restart pushes only what is new.
inline constexpr char kDirectSyncPushedWorkspace[] =
    "myarc.direct_sync.pushed_workspace";
inline constexpr char kDirectSyncPushedSettings[] =
    "myarc.direct_sync.pushed_settings";

// Registers the Local State prefs of both.
void RegisterFolderSyncPrefs(PrefRegistrySimple& registry);
// Registers the per-Profile prefs of both.
void RegisterICloudSyncProfilePrefs(user_prefs::PrefRegistrySyncable& registry);

}  // namespace myarc

#endif  // MYARC_ICLOUD_SYNC_PREFS_H_
