#ifndef MYARC_DIRECT_SYNC_FILES_H_
#define MYARC_DIRECT_SYNC_FILES_H_

#include <string>
#include <string_view>

#include "base/files/file_path.h"
#include "myarc/bridge.rs.h"

namespace myarc {

// Blocking file work that DirectSyncManager, for the browser's settings, and
// WorkspaceService, for a Profile's workspace and settings, share.

inline constexpr char kDirectSyncUnreadable[] =
    "Another device sent data this myArc can’t read. Update myArc on all your "
    "devices.";

// A mirror file's content; empty when missing.
std::string ReadMirrorFile(const base::FilePath& path);
// Puts `content` in a mirror file; empty removes it.
bool WriteMirrorFile(const base::FilePath& path, std::string_view content);

// One sync of a settings file with what another device sent, if anything.
struct DirectSettingsRequest {
  foundation::SettingsSyncTarget target;
  // The mirror that `target` names.
  base::FilePath mirror;
  // This device's settings.
  std::string json;
  rust::Vec<foundation::SyncSpaceRef> spaces;
  // What another device sent, or empty.
  std::string remote;
  // Forget the last sync, so `remote` wins wherever the two differ.
  bool joining = false;
  // `remote` is the main device's: settings it leaves at their default go back
  // to that here too.
  bool authoritative = false;
  // Shortcuts are kept apart for each OS. Whether the main device runs this
  // one's, and so has a say in them.
  bool same_os = false;
};

struct DirectSettingsPrepared {
  foundation::SettingsSyncPlan plan;
  // `remote` can't be read and changed nothing.
  bool unreadable = false;
};

DirectSettingsPrepared PrepareDirectSettings(
    const DirectSettingsRequest& request);
// `json` is this device's settings with the plan's changes applied.
foundation::FolderSyncCommit CommitDirectSettings(
    const DirectSettingsRequest& request,
    const std::string& json,
    const foundation::SettingsSyncPlan& plan);

}  // namespace myarc

#endif  // MYARC_DIRECT_SYNC_FILES_H_
