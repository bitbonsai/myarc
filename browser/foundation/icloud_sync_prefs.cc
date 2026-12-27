#include "myarc/icloud_sync_prefs.h"

#include <string>

#include "components/pref_registry/pref_registry_syncable.h"

namespace myarc {

void RegisterICloudSyncProfilePrefs(
    user_prefs::PrefRegistrySyncable& registry) {
  registry.RegisterBooleanPref(kICloudSyncEnabled, false);
  registry.RegisterStringPref(kICloudSyncId, std::string());
}

}  // namespace myarc
