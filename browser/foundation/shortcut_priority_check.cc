#include <iostream>

#include "base/time/time.h"
#include "chrome/app/chrome_command_ids.h"
#include "components/prefs/scoped_user_pref_update.h"
#include "components/prefs/testing_pref_service.h"
#include "myarc/command_ids.h"
#include "myarc/shortcut_prefs.h"
#include "myarc/shortcut_priority_tracker.h"

namespace {

bool CheckTracker() {
  using myarc::ShortcutPriorityTracker;
  ShortcutPriorityTracker tracker;
  const base::TimeTicks t0 = base::TimeTicks() + base::Seconds(100);

  if (tracker.IsDoubleTapArmed(IDC_TOGGLE_VERTICAL_TABS_COLLAPSE, t0)) {
    return false;
  }

  tracker.ArmDeferredWebsiteShortcut(IDC_TOGGLE_VERTICAL_TABS_COLLAPSE, t0);

  // Repeated queries for the same press must stay idempotent.
  if (!tracker.IsDoubleTapArmed(IDC_TOGGLE_VERTICAL_TABS_COLLAPSE, t0)) {
    return false;
  }
  if (!tracker.IsDoubleTapArmed(
          IDC_TOGGLE_VERTICAL_TABS_COLLAPSE,
          t0 + ShortcutPriorityTracker::kDoubleTapWindow)) {
    return false;
  }

  // Different command must not match.
  if (tracker.IsDoubleTapArmed(IDC_CLOSE_TAB, t0 + base::Milliseconds(100))) {
    return false;
  }

  // Expired past window must not match.
  if (tracker.IsDoubleTapArmed(
          IDC_TOGGLE_VERTICAL_TABS_COLLAPSE,
          t0 + ShortcutPriorityTracker::kDoubleTapWindow +
              base::Milliseconds(1))) {
    return false;
  }

  // Clock rollback must not match.
  if (tracker.IsDoubleTapArmed(IDC_TOGGLE_VERTICAL_TABS_COLLAPSE,
                               t0 - base::Milliseconds(1))) {
    return false;
  }

  // Disarm clears armed state.
  tracker.Disarm();
  if (tracker.IsDoubleTapArmed(IDC_TOGGLE_VERTICAL_TABS_COLLAPSE,
                               t0 + base::Milliseconds(50))) {
    return false;
  }

  return true;
}

bool CheckPrefs() {
  using myarc::ShortcutPriority;

  TestingPrefServiceSimple prefs;
  myarc::RegisterShortcutPrefs(*prefs.registry());
  myarc::BindShortcutLocalState(&prefs);

  // Defaults match Chromium's reserved command split.
  if (myarc::DefaultShortcutPriority(IDC_CLOSE_TAB) !=
      ShortcutPriority::kPreferBrowser) {
    return false;
  }
  if (myarc::DefaultShortcutPriority(IDC_TOGGLE_VERTICAL_TABS_COLLAPSE) !=
      ShortcutPriority::kPreferWebsite) {
    return false;
  }
  if (!myarc::IsShortcutPriorityLocked(IDC_EXIT) ||
      myarc::IsShortcutPriorityLocked(IDC_CLOSE_TAB)) {
    return false;
  }
  if (myarc::HasAnyShortcutOverrides(&prefs)) {
    return false;
  }

  // Switch Show/Hide Sidebar to Prefer myArc.
  myarc::SetShortcutPriority(prefs, "toggle_sidebar",
                             ShortcutPriority::kPreferBrowser);
  if (myarc::GetEffectiveShortcutPriority(&prefs, "toggle_sidebar") !=
          ShortcutPriority::kPreferBrowser ||
      myarc::GetEffectiveShortcutPriorityForCommand(
          IDC_TOGGLE_VERTICAL_TABS_COLLAPSE) !=
          ShortcutPriority::kPreferBrowser ||
      !myarc::HasPriorityOverrideById(&prefs, "toggle_sidebar") ||
      !myarc::HasShortcutOverrideById(&prefs, "toggle_sidebar") ||
      !myarc::HasAnyShortcutOverrides(&prefs)) {
    return false;
  }

  // Key override cache must remain separate from priority overrides.
  if (myarc::HasShortcutOverride(IDC_TOGGLE_VERTICAL_TABS_COLLAPSE)) {
    return false;
  }

  // Switch Archive Tab to Prefer Websites.
  myarc::SetShortcutPriority(prefs, "archive_tab",
                             ShortcutPriority::kPreferWebsite);
  if (myarc::GetEffectiveShortcutPriority(&prefs, "archive_tab") !=
          ShortcutPriority::kPreferWebsite ||
      myarc::GetEffectiveShortcutPriorityForCommand(IDC_CLOSE_TAB) !=
          ShortcutPriority::kPreferWebsite) {
    return false;
  }

  // Quit stays locked to Prefer myArc even if SetShortcutPriority is called.
  myarc::SetShortcutPriority(prefs, "quit", ShortcutPriority::kPreferWebsite);
  if (myarc::GetEffectiveShortcutPriority(&prefs, "quit") !=
          ShortcutPriority::kPreferBrowser ||
      myarc::GetEffectiveShortcutPriorityForCommand(IDC_EXIT) !=
          ShortcutPriority::kPreferBrowser ||
      myarc::HasPriorityOverrideById(&prefs, "quit")) {
    return false;
  }

  // Setting back to default clears the stored entry.
  myarc::SetShortcutPriority(prefs, "toggle_sidebar",
                             ShortcutPriority::kPreferWebsite);
  if (myarc::HasPriorityOverrideById(&prefs, "toggle_sidebar") ||
      myarc::HasShortcutOverrideById(&prefs, "toggle_sidebar")) {
    return false;
  }

  // Reset single removes remaining priority override.
  myarc::ResetShortcutOverride(prefs, "archive_tab");
  if (myarc::HasPriorityOverrideById(&prefs, "archive_tab") ||
      myarc::HasAnyShortcutOverrides(&prefs) ||
      myarc::GetEffectiveShortcutPriorityForCommand(IDC_CLOSE_TAB) !=
          ShortcutPriority::kPreferBrowser) {
    return false;
  }

  // Malformed and locked entries in prefs are ignored safely on reload.
  {
    ScopedDictPrefUpdate update(&prefs, myarc::kShortcutPrioritiesPref);
    update->Set("toggle_sidebar", "bogus");
    update->Set("quit", "website");
    update->Set("unknown_action", "browser");
  }
  myarc::BindShortcutLocalState(&prefs);
  if (myarc::GetEffectiveShortcutPriorityForCommand(
          IDC_TOGGLE_VERTICAL_TABS_COLLAPSE) !=
          ShortcutPriority::kPreferWebsite ||
      myarc::GetEffectiveShortcutPriorityForCommand(IDC_EXIT) !=
          ShortcutPriority::kPreferBrowser ||
      myarc::HasAnyShortcutOverrides(&prefs)) {
    return false;
  }

  // ResetAllShortcuts clears both overrides and priorities.
  myarc::SetShortcutPriority(prefs, "toggle_sidebar",
                             ShortcutPriority::kPreferBrowser);
  myarc::ResetAllShortcuts(prefs);
  if (myarc::HasAnyShortcutOverrides(&prefs) ||
      myarc::GetEffectiveShortcutPriorityForCommand(
          IDC_TOGGLE_VERTICAL_TABS_COLLAPSE) !=
          ShortcutPriority::kPreferWebsite) {
    return false;
  }

  // Modifier-only key helper.
  if (!myarc::IsModifierOnlyKey(ui::VKEY_SHIFT) ||
      !myarc::IsModifierOnlyKey(ui::VKEY_CONTROL) ||
      !myarc::IsModifierOnlyKey(ui::VKEY_LWIN) ||
      myarc::IsModifierOnlyKey(ui::VKEY_S)) {
    return false;
  }

  myarc::BindShortcutLocalState(nullptr);
  return true;
}

}  // namespace

int main() {
  if (!CheckTracker()) {
    std::cerr << "FAIL: CheckTracker\n";
    return 1;
  }
  if (!CheckPrefs()) {
    std::cerr << "FAIL: CheckPrefs\n";
    return 1;
  }
  std::cout << "PASS: shortcut_priority_check\n";
  return 0;
}
