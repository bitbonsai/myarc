// Checks the prefs side of Folder Sync: which prefs are exported, that a merge
// from another device applies through the core and back, and that Profiles on
// one device keep their sync IDs apart.

#include <algorithm>
#include <iostream>
#include <string>
#include <string_view>
#include <vector>

#include "base/command_line.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/json/json_reader.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/common/pref_names.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/prefs/testing_pref_service.h"
#include "myarc/auto_pip_prefs.h"
#include "myarc/bridge.rs.h"
#include "myarc/control_prefs.h"
#include "myarc/icloud_sync_prefs.h"
#include "myarc/little_arc_prefs.h"
#include "myarc/settings_sync.h"
#include "myarc/shortcut_prefs.h"
#include "myarc/site_search_prefs.h"

namespace {

int failures = 0;

void Expect(bool ok, std::string_view what) {
  if (!ok) {
    std::cerr << "FAIL: " << what << "\n";
    ++failures;
  }
}

rust::Str Str(std::string_view text) {
  return rust::Str(text.data(), text.size());
}

// One device: its Local State, its user data directory and its Spaces.
struct Device {
  Device() {
    auto& registry = *prefs.registry();
    myarc::RegisterShortcutPrefs(registry);
    myarc::RegisterLittleArcPrefs(registry);
    myarc::RegisterControlPrefs(registry);
    myarc::RegisterFolderSyncPrefs(registry);
    registry.RegisterBooleanPref(myarc::kAutoPipOnTabSwitch, true);
    registry.RegisterDictionaryPref(prefs::kProfileAttributes);
#if BUILDFLAG(IS_MAC)
    registry.RegisterBooleanPref(prefs::kConfirmToQuitEnabled, false);
#endif
    Expect(dir.CreateUniqueTempDir(), "temp dir");
  }

  // A whole sync, as WorkspaceService runs it. Returns the core's error.
  std::string Sync(const base::FilePath& folder) {
    const myarc::foundation::SettingsSyncTarget target{
        .folder = folder.AsUTF8Unsafe(),
        .base_dir = dir.GetPath().AsUTF8Unsafe(),
        .sync_id = {},
        .profile_name = {}};
    const auto plan = myarc::foundation::prepare_settings_sync(
        target, Str(myarc::ExportAppSettings(prefs)), spaces);
    if (!plan.ok) {
      return std::string(plan.error);
    }
    changed = !plan.local.empty();
    wrote = !std::ranges::equal(plan.mirror, plan.observed);
    if (changed) {
      myarc::ApplyAppSettings(prefs, std::string(plan.local));
    }
    const auto commit = myarc::foundation::commit_settings_sync(
        target, Str(myarc::ExportAppSettings(prefs)), spaces, plan);
    Expect(commit.written, "commit");
    return std::string(commit.error);
  }

  TestingPrefServiceSimple prefs;
  base::ScopedTempDir dir;
  rust::Vec<myarc::foundation::SyncSpaceRef> spaces;
  bool changed = false;
  bool wrote = false;
};

void CheckRoundTrip() {
  base::ScopedTempDir folder;
  Expect(folder.CreateUniqueTempDir(), "folder");
  Device a;
  Device b;
  a.spaces.push_back({"Default", "Me", 3, "Work"});
  b.spaces.push_back({"Profile 1", "Me", 9, "Work"});

  a.prefs.SetBoolean(myarc::kPeekEnabledPref, false);
  a.prefs.SetInteger(myarc::kLittleArcArchiveAfterSecsPref, 12 * 60 * 60);
  a.prefs.SetBoolean(myarc::kControlEnabledPref, true);
  a.prefs.SetFilePath(myarc::kSyncFolderPref, folder.GetPath());
  const ui::Accelerator custom(ui::VKEY_J,
                               ui::EF_CONTROL_DOWN | ui::EF_SHIFT_DOWN);
  myarc::SetShortcutOverride(a.prefs, "find", custom);
  myarc::SetShortcutOverride(a.prefs, "print", std::nullopt);
  myarc::SetShortcutPriority(a.prefs, "find",
                             myarc::ShortcutPriority::kPreferWebsite);
  myarc::AirTrafficConfig config;
  config.default_target = {
      .kind = myarc::AirTrafficTargetKind::kMostRecentSpace};
  config.rules.push_back({.match_kind = myarc::AirTrafficMatchKind::kEndsWith,
                          .pattern = "work.test",
                          .target = {
                              .kind = myarc::AirTrafficTargetKind::kSpace,
                              .profile_dir = "Default",
                              .space_id = 3}});
  myarc::WriteAirTrafficConfig(&a.prefs, config);
  myarc::SaveSiteSearchEntries(
      &a.prefs, {{"Docs", "docs", "https://docs.test/?q=%s", 0x112233}});

  Expect(a.Sync(folder.GetPath()).empty() && a.wrote, "a syncs");
  std::string file;
  Expect(base::ReadFileToString(folder.GetPath().AppendASCII("settings.json"),
                                &file),
         "settings.json");
  for (const std::string& secret :
       {std::string("control.enabled"), std::string("sync.folder"),
        std::string("Default\""), folder.GetPath().AsUTF8Unsafe()}) {
    Expect(file.find(secret) == std::string::npos, "leaves out " + secret);
  }

  Expect(b.Sync(folder.GetPath()).empty() && b.changed, "b syncs");
  Expect(!b.prefs.GetBoolean(myarc::kPeekEnabledPref), "bool");
  Expect(myarc::LittleArcArchiveAfterSecs(&b.prefs) == 12 * 60 * 60, "int");
  Expect(!b.prefs.GetBoolean(myarc::kControlEnabledPref),
         "agent control stays off");
  Expect(myarc::GetEffectiveShortcut(&b.prefs, "find") == custom, "shortcut");
  Expect(!myarc::GetEffectiveShortcut(&b.prefs, "print"), "unbound shortcut");
  Expect(myarc::GetEffectiveShortcutPriority(&b.prefs, "find") ==
             myarc::ShortcutPriority::kPreferWebsite,
         "priority");
  const myarc::AirTrafficConfig routed = myarc::ReadAirTrafficConfig(&b.prefs);
  Expect(routed.default_target == config.default_target &&
             !b.prefs.GetBoolean(myarc::kLittleArcLinksPref),
         "default destination and its switch");
  Expect(routed.rules.size() == 1 &&
             routed.rules[0].target.profile_dir == "Profile 1" &&
             routed.rules[0].target.space_id == 9,
         "a rule finds its Space by name");
  const auto searches = myarc::GetSiteSearchEntries(&b.prefs);
  Expect(searches.size() == 1 && searches[0].color_rgb == 0x112233, "search");

  for (Device* device : {&a, &b, &a}) {
    Expect(device->Sync(folder.GetPath()).empty(), "settled sync");
    Expect(!device->wrote && !device->changed, "settled devices rest");
  }

  // Back to the defaults on one device, and so on the other.
  b.prefs.ClearPref(myarc::kPeekEnabledPref);
  myarc::ResetAllShortcuts(b.prefs);
  myarc::ResetSiteSearchEntries(&b.prefs);
  b.prefs.ClearPref(myarc::kAirTrafficControlPref);
  b.prefs.ClearPref(myarc::kLittleArcLinksPref);
  Expect(b.Sync(folder.GetPath()).empty() && b.wrote, "b resets");
  Expect(a.Sync(folder.GetPath()).empty() && a.changed, "a follows");
  Expect(a.prefs.GetBoolean(myarc::kPeekEnabledPref) &&
             !myarc::HasAnyShortcutOverrides(&a.prefs) &&
             !a.prefs.GetBoolean(myarc::kSiteSearchCustomizedPref) &&
             myarc::ReadAirTrafficConfig(&a.prefs).rules.empty() &&
             a.prefs.GetBoolean(myarc::kLittleArcLinksPref),
         "defaults are back");
  Expect(a.Sync(folder.GetPath()).empty() && !a.wrote && !a.changed,
         "reset settles");
}

void CheckBadInput() {
  base::ScopedTempDir folder;
  Expect(folder.CreateUniqueTempDir(), "folder");
  Device a;
  const base::FilePath file = folder.GetPath().AppendASCII("settings.json");
  Expect(base::WriteFile(file, "{\"version\":1,"), "write");
  const std::string before = myarc::ExportAppSettings(a.prefs);
  Expect(!a.Sync(folder.GetPath()).empty(), "damaged file is an error");
  Expect(!a.Sync(folder.GetPath().AppendASCII("gone")).empty(),
         "missing folder is an error");
  myarc::ApplyAppSettings(a.prefs, "not json");
  myarc::ApplyAppSettings(
      a.prefs,
      R"({"peek.enabled":"no","shortcuts.mac/find":7,"shortcuts.linux/find":7,)"
      R"("site_search.entries":[1],"myarc.control.enabled":true})");
  Expect(a.prefs.GetBoolean(myarc::kPeekEnabledPref) &&
             !a.prefs.GetBoolean(myarc::kControlEnabledPref),
         "wrong types and unlisted keys do nothing");
  a.prefs.ClearPref(myarc::kSiteSearchEntriesPref);
  a.prefs.ClearPref(myarc::kSiteSearchCustomizedPref);
  Expect(myarc::ExportAppSettings(a.prefs) == before, "nothing else changed");
}

void CheckProfiles() {
  Device a;
  const auto profiles = base::JSONReader::ReadDict(
      R"({"Default":{"name":"Person 1","is_using_default_name":true},)"
      R"("Profile 1":{"name":"Work"}})",
      base::JSON_PARSE_RFC);
  a.prefs.SetDict(prefs::kProfileAttributes, profiles->Clone());
  Expect(myarc::SyncedProfileName(a.prefs, "Default") == "Default",
         "built-in name");
  Expect(myarc::SyncedProfileName(a.prefs, "Profile 1") == "Work", "name");
  Expect(myarc::SyncedProfileName(a.prefs, "Profile 9").empty(), "no name");
  myarc::RememberProfileSyncId(a.prefs, "Default", "one");
  myarc::RememberProfileSyncId(a.prefs, "Profile 1", "two");
  myarc::RememberProfileSyncId(a.prefs, "Profile 9", "deleted");
  Expect(myarc::OtherProfileSyncIds(a.prefs, "Default") ==
             std::vector<std::string>({"two"}),
         "other IDs");
}

}  // namespace

int main(int argc, char** argv) {
  base::CommandLine::Init(argc, argv);
  CheckRoundTrip();
  CheckBadInput();
  CheckProfiles();
  if (failures) {
    std::cerr << failures << " check(s) failed\n";
    return 1;
  }
  std::cout << "PASS: settings_sync_check\n";
  return 0;
}
