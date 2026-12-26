#ifndef MYARC_ICLOUD_SYNC_PREFS_H_
#define MYARC_ICLOUD_SYNC_PREFS_H_

namespace user_prefs {
class PrefRegistrySyncable;
}  // namespace user_prefs

namespace myarc {

// False while iCloud Sync is rebuilt around several Profiles and a two-phase
// merge. Nothing syncs then, whatever the pref below says; the pref itself is
// kept, so a Profile that opted in keeps its choice.
inline constexpr bool kICloudSyncAvailable = false;

// Per-Profile boolean pref behind Settings > Sync with iCloud Drive (macOS).
// Off by default; never inherited by off-the-record Profiles.
inline constexpr char kICloudSyncEnabled[] = "myarc.icloud_sync.enabled";

void RegisterICloudSyncProfilePrefs(user_prefs::PrefRegistrySyncable& registry);

}  // namespace myarc

#endif  // MYARC_ICLOUD_SYNC_PREFS_H_
