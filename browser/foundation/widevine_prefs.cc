#include "myarc/widevine_prefs.h"

#include "components/prefs/pref_registry_simple.h"
#include "components/prefs/pref_service.h"

namespace myarc {

void RegisterWidevinePrefs(PrefRegistrySimple& registry) {
  registry.RegisterBooleanPref(kWidevineEnabledPref, false);
}

bool IsWidevineEnabled(const PrefService* local_state) {
  return local_state && local_state->GetBoolean(kWidevineEnabledPref);
}

}  // namespace myarc
