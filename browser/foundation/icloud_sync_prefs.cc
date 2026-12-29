#include "myarc/icloud_sync_prefs.h"

#include <string>

#include "base/files/file_path.h"
#include "components/pref_registry/pref_registry_syncable.h"
#include "components/prefs/pref_registry_simple.h"

namespace myarc {

void RegisterFolderSyncPrefs(PrefRegistrySimple& registry) {
  registry.RegisterFilePathPref(kSyncFolderPref, base::FilePath());
  registry.RegisterDictionaryPref(kSyncProfileIdsPref);
  registry.RegisterBooleanPref(kDirectSyncEnabled, false);
  registry.RegisterStringPref(kDirectSyncRelayUrl, std::string());
  registry.RegisterDictionaryPref(kDirectSyncStatePref);
  registry.RegisterStringPref(kDirectSyncPushedGlobal, std::string());
}

void RegisterICloudSyncProfilePrefs(
    user_prefs::PrefRegistrySyncable& registry) {
  registry.RegisterBooleanPref(kICloudSyncEnabled, false);
  registry.RegisterStringPref(kICloudSyncId, std::string());
  registry.RegisterStringPref(kSyncLinkedFolderPref, std::string());
  registry.RegisterBooleanPref(kDirectSyncEnabled, false);
  registry.RegisterStringPref(kDirectSyncRelayUrl, std::string());
  registry.RegisterStringPref(kDirectSyncPushedWorkspace, std::string());
  registry.RegisterStringPref(kDirectSyncPushedSettings, std::string());
}

}  // namespace myarc
