#ifndef MYARC_ONBOARDING_PREFS_H_
#define MYARC_ONBOARDING_PREFS_H_

#include <optional>
#include <string>

#include "myarc/bridge.rs.h"

class PrefRegistrySimple;
class PrefService;

namespace myarc {

// Local State pref holding the welcome record, one per install. Rust
// (onboarding.rs) encodes and decodes it and treats it as untrusted; an
// unreadable record, or one the removed coach-mark tour left mid-way, reads
// as a finished welcome.
inline constexpr char kOnboardingTourPref[] = "myarc.onboarding.tour";

void RegisterOnboardingPrefs(PrefRegistrySimple& registry);

// Decides the welcome the first time a Profile's workspace loads in this
// process, and saves the record before anything shows. `first_run` means the
// load found no workspace file and no backup. Only a fresh workspace with no
// record starts the welcome; an existing workspace gets a finished one. Later
// loads, as other Profiles open, leave the record alone. `local_state` may
// be null, which decides nothing.
//
// With test hooks, --myarc-test-onboarding logs the decision for captures.
// --myarc-test-onboarding=<state> first replaces the saved record with a
// fresh one at that state: welcome, importing, reveal or complete.
void DecideOnboardingOnLoad(PrefService* local_state,
                            bool first_run,
                            const std::string& profile_dir);

// The saved record, or nothing while no load in this run decided it yet, so a
// relaunch always passes through the decision first.
std::optional<foundation::OnboardingTour> ReadOnboardingTour(
    PrefService& local_state);

// Applies `event` to the saved record and commits the new record before
// returning, so the caller runs the returned effect only once it is saved.
foundation::OnboardingTransition FeedOnboardingEvent(
    PrefService& local_state,
    const foundation::OnboardingEvent& event);

}  // namespace myarc

#endif  // MYARC_ONBOARDING_PREFS_H_
