#ifndef MYARC_BOOKMARKS_EXPORT_H_
#define MYARC_BOOKMARKS_EXPORT_H_

#include <cstdint>
#include <string>
#include <vector>

#include "base/files/file_path.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "ui/gfx/native_ui_types.h"

class Profile;

namespace myarc {

// One regular Profile to export: its display name, the Profile when it is
// loaded, and its directory, whose workspace file is read when it is not.
struct BookmarksProfile {
  std::u16string name;
  raw_ptr<Profile> profile = nullptr;
  base::FilePath dir;
};
// Every regular Profile in display order, without Guest, ephemeral Profiles
// and ones being deleted.
using BookmarksProfiles =
    base::RepeatingCallback<std::vector<BookmarksProfile>()>;

// Settings' "Export Data…" and the command bar's export action. Opens a save
// panel over `parent` offering a full myArc Backup (JSON: Spaces, folders,
// pins, Favorites, Boosts and feeds for every regular Profile, with no
// cookies, passwords or history) or Netscape Bookmarks HTML for another
// browser. Loaded Profiles export live state; unloaded Profiles are read from
// their files without mutating them. Cancel writes nothing. A failed write, or
// a Profile that couldn't be read, shows why over `parent`. UI sequence only.
void ExportPinsAndFavorites(BookmarksProfiles profiles,
                            gfx::NativeWindow parent);

// Space context menu's "Export Space…". Opens a save panel over `parent` named
// "<space_name>.html" (accepting Netscape HTML or JSON), and once the user
// picks a file writes that Space's Pins and folders there (JSON when the
// chosen file ends in ".json", otherwise Netscape bookmarks HTML). Cancel
// writes nothing. A failed write shows why over `parent`. UI sequence only.
void ExportSpaceBookmarks(Profile& profile,
                          uint64_t space_id,
                          std::u16string space_name,
                          gfx::NativeWindow parent);

}  // namespace myarc

#endif  // MYARC_BOOKMARKS_EXPORT_H_
