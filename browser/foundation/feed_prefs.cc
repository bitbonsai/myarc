#include "myarc/feed_prefs.h"

#include "components/pref_registry/pref_registry_syncable.h"

namespace myarc {

void RegisterFeedProfilePrefs(user_prefs::PrefRegistrySyncable& registry) {
  registry.RegisterBooleanPref(kRefuseCookieBannersPref, true);
}

}  // namespace myarc
