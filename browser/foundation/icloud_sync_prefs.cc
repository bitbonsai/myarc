#include "myarc/icloud_sync_prefs.h"

#include "components/pref_registry/pref_registry_syncable.h"

namespace myarc {

void RegisterICloudSyncProfilePrefs(
    user_prefs::PrefRegistrySyncable& registry) {
  registry.RegisterBooleanPref(kICloudSyncEnabled, false);
}

}  // namespace myarc
