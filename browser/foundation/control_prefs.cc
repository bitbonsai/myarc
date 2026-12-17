#include "myarc/control_prefs.h"

#include <atomic>

#include "base/command_line.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/prefs/pref_service.h"

namespace myarc {
namespace {

// In-memory session-only toggle; resets to false on browser restart.
std::atomic<bool> g_control_auto_approve_session{false};

}  // namespace

void RegisterControlPrefs(PrefRegistrySimple& registry) {
  registry.RegisterBooleanPref(kControlEnabledPref, false);
  registry.RegisterBooleanPref(kControlEvalEnabledPref, false);
}

bool IsControlForcedOn() {
  return base::CommandLine::ForCurrentProcess()->HasSwitch(
      kEnableControlSwitch);
}

bool IsControlEnabled(const PrefService* local_state) {
  return IsControlForcedOn() ||
         (local_state && local_state->FindPreference(kControlEnabledPref) &&
          local_state->GetBoolean(kControlEnabledPref));
}

bool IsControlEvalForcedOn() {
  return base::CommandLine::ForCurrentProcess()->HasSwitch(
      kAllowControlEvalSwitch);
}

bool IsControlEvalEnabled(const PrefService* local_state) {
  return IsControlEvalForcedOn() ||
         (local_state &&
          local_state->FindPreference(kControlEvalEnabledPref) &&
          local_state->GetBoolean(kControlEvalEnabledPref));
}

bool IsControlAutoApproveForcedOn() {
  return base::CommandLine::ForCurrentProcess()->HasSwitch(
      kAutoApproveControlSwitch);
}

bool IsControlAutoApproveEnabled() {
  return IsControlAutoApproveForcedOn() ||
         g_control_auto_approve_session.load(std::memory_order_relaxed);
}

void SetControlAutoApproveForSession(bool enabled) {
  g_control_auto_approve_session.store(enabled, std::memory_order_relaxed);
}

}  // namespace myarc
