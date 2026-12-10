#ifndef MYARC_WIDEVINE_PREFS_H_
#define MYARC_WIDEVINE_PREFS_H_

class PrefRegistrySimple;
class PrefService;

namespace myarc {

// Local State boolean pref behind Settings > General > "Play DRM-protected
// content (Widevine)". Off by default so the browser never downloads Google's
// Widevine CDM without explicit user opt-in.
inline constexpr char kWidevineEnabledPref[] = "myarc.drm.widevine_enabled";

void RegisterWidevinePrefs(PrefRegistrySimple& registry);
bool IsWidevineEnabled(const PrefService* local_state);

}  // namespace myarc

#endif  // MYARC_WIDEVINE_PREFS_H_
