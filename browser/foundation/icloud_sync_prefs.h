#ifndef MYARC_ICLOUD_SYNC_PREFS_H_
#define MYARC_ICLOUD_SYNC_PREFS_H_

namespace user_prefs {
class PrefRegistrySyncable;
}  // namespace user_prefs

namespace myarc {

// Per-Profile boolean pref behind Settings > Sync with iCloud Drive (macOS).
// Off by default; never inherited by off-the-record Profiles.
inline constexpr char kICloudSyncEnabled[] = "myarc.icloud_sync.enabled";

// Random lowercase UUID naming the Profile's folder in iCloud Drive, so two
// Profiles never share a mirror. Empty until the first sync.
inline constexpr char kICloudSyncId[] = "myarc.icloud_sync.id";

void RegisterICloudSyncProfilePrefs(user_prefs::PrefRegistrySyncable& registry);

}  // namespace myarc

#endif  // MYARC_ICLOUD_SYNC_PREFS_H_
