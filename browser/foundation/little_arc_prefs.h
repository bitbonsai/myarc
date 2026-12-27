#ifndef MYARC_LITTLE_ARC_PREFS_H_
#define MYARC_LITTLE_ARC_PREFS_H_

#include <cstdint>
#include <string>
#include <vector>

class PrefRegistrySimple;
class PrefService;

namespace myarc {

// Local State pref behind Settings > Links > "Links from other apps open in
// Little Arc". On by default, as in Arc. Off, a link another app opens goes
// to a main window as a normal tab. Stays synced with Air Traffic Control's
// Default target.
inline constexpr char kLittleArcLinksPref[] =
    "myarc.little_arc.links_from_other_apps";

// Local State pref behind Settings > Links > "Open Little Arc when I press
// Option+Cmd+N in any app". On by default.
inline constexpr char kLittleArcHotkeyPref[] =
    "myarc.little_arc.global_hotkey";

// Local State pref behind Settings > Links > "Open Little Arc when clicking on
// links with Option+Cmd held". On by default.
inline constexpr char kLittleArcModifierClickPref[] =
    "myarc.little_arc.modifier_click";

// Local State pref behind Settings > Links > "Archive Little Arcs after".
// Default is 6 hours (21600 seconds), as in Arc.
inline constexpr char kLittleArcArchiveAfterSecsPref[] =
    "myarc.little_arc.archive_after_secs";
inline constexpr uint64_t kDefaultLittleArcArchiveSecs = 6 * 60 * 60;

// Local State pref behind Settings > Links > "Open a Peek window when
// clicking on links to other sites", where Arc keeps it. On by default. Off,
// a link from a pinned tab or Favorite to another site opens in a new tab.
inline constexpr char kPeekEnabledPref[] = "myarc.peek.enabled";
// Whether a local development page shows the amber ring around its card.
// Clicking the port chip in the location pill flips it for every window.
inline constexpr char kLocalPageRingPref[] = "myarc.local_page.ring";

// Local State pref behind Settings > Links > "Open a Peek window when
// clicking on links with Shift held". On by default.
inline constexpr char kPeekShiftClickPref[] = "myarc.peek.shift_click";

// Local State dictionary pref storing Air Traffic Control rules and default
// destination.
inline constexpr char kAirTrafficControlPref[] = "myarc.air_traffic_control";

enum class AirTrafficMatchKind {
  kContains = 0,
  kStartsWith = 1,
  kEndsWith = 2,
  kEquals = 3,
};

enum class AirTrafficTargetKind {
  kLittleArc = 0,
  kMostRecentSpace = 1,
  kSpace = 2,
};

struct AirTrafficTarget {
  AirTrafficTargetKind kind = AirTrafficTargetKind::kLittleArc;
  std::string profile_dir;
  uint64_t space_id = 0;
  bool operator==(const AirTrafficTarget&) const = default;
};

struct AirTrafficRule {
  AirTrafficMatchKind match_kind = AirTrafficMatchKind::kContains;
  std::string pattern;
  AirTrafficTarget target;
  bool operator==(const AirTrafficRule&) const = default;
};

struct AirTrafficConfig {
  AirTrafficTarget default_target;
  std::vector<AirTrafficRule> rules;
  bool operator==(const AirTrafficConfig&) const = default;
};

void RegisterLittleArcPrefs(PrefRegistrySimple& registry);

// True when each pref is on. `local_state` may be null, which reads as on.
bool IsLittleArcLinksEnabled(const PrefService* local_state);
bool IsLittleArcHotkeyEnabled(const PrefService* local_state);
bool IsLittleArcModifierClickEnabled(const PrefService* local_state);
uint64_t LittleArcArchiveAfterSecs(const PrefService* local_state);
void SetLittleArcArchiveAfterSecs(PrefService* local_state, uint64_t secs);
bool IsPeekEnabled(const PrefService* local_state);
bool IsPeekShiftClickEnabled(const PrefService* local_state);

// Reads and writes Air Traffic Control configuration in Local State, keeping
// `kLittleArcLinksPref` synchronized with `default_target`.
AirTrafficConfig ReadAirTrafficConfig(const PrefService* local_state);
void WriteAirTrafficConfig(PrefService* local_state,
                           const AirTrafficConfig& config);
void SetLittleArcLinksEnabled(PrefService* local_state, bool enabled);

}  // namespace myarc

#endif  // MYARC_LITTLE_ARC_PREFS_H_
