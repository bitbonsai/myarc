#ifndef MYARC_ARC_IMPORT_H_
#define MYARC_ARC_IMPORT_H_

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "base/files/file_path.h"
#include "base/functional/callback.h"
#include "myarc/bridge.rs.h"
#include "ui/gfx/native_ui_types.h"

class Profile;

namespace myarc {

// Settings' "Import from Arc" and the welcome screen's import button. Looks
// for Arc's sidebar file (StorableSidebar.json in Arc's data directory for this
// platform, from the import registry) off the UI sequence and opens its preview directly. Only when Arc isn't
// found on this Mac does it offer a fallback dialog to choose an Arc export
// or sidebar file manually. Arc's sidebar file can hold several Arc profiles:
// the main one imports into `profile`, and each other one into the myArc
// Profile named after Arc's profile (or "Arc <its directory>"), which Import
// creates when missing. The preview names each mapping and loads or creates no
// Profile; it reads an unloaded Profile's workspace file without changing it.
// Import writes the Profiles' workspaces, then shows a report of every kind of
// entry it left out or changed, with counts; Cancel changes nothing. Opens no
// tabs and fetches nothing. UI sequence only.
//
// `done`, when given, runs once the import is over: committed when Import
// wrote something, and not committed when the dialog, picker or preview was
// cancelled or closed, the file was unreadable, or nothing was new. A commit
// runs it right after `profile`'s workspace is saved, inside the Import press
// and before other Profiles import and the report shows, so the caller can
// save the outcome before a kill and should post any UI change.
// `report_closed`, when given with `done`, runs once the report after a
// commit closes, or once the import is over when no report shows. In
// captures the report closes itself after 2 s.
struct ArcImportOutcome {
  bool committed = false;
  // Lowercase hex SHA-256 of the export file.
  std::string content_hash;
  // The first Space the export put in `profile`, the only one the commit
  // reports. Empty when it put none there.
  std::vector<uint64_t> space_ids;
  // The browser it came from, such as "Arc" or "Google Chrome".
  std::u16string source;
};
using ArcImportDone = base::OnceCallback<void(const ArcImportOutcome&)>;
void ImportFromArc(Profile& profile,
                   gfx::NativeWindow parent,
                   ArcImportDone done = ArcImportDone(),
                   base::OnceClosure report_closed = base::OnceClosure());

// Imports only the last-used Dia profile's bookmarks, using the same preview,
// canonical URL checks, idempotent apply and completion callbacks as Arc.
// Local State and Bookmarks reads are bounded and refuse symbolic links.
void ImportFromDia(Profile& profile,
                   gfx::NativeWindow parent,
                   ArcImportDone done = ArcImportDone(),
                   base::OnceClosure report_closed = base::OnceClosure());

// A browser found on this computer, for the unified import picker
// (import_picker.h), with what its bookmarks hold.
struct ImportBrowser {
  foundation::BrowserImportKind kind;
  // "Google Chrome".
  std::u16string name;
  // "2 Profiles · 6 Favorites · 42 folders", or why it can't be read.
  std::u16string summary;
  // The picker's preview rows: what imports, and how much of it.
  std::vector<std::pair<std::u16string, std::u16string>> items;
};

// Finds Arc, Chrome, Safari, Firefox, Brave, Zen and Dia under the home
// directory and reads each one's bookmarks off the UI sequence, without
// following symbolic links, then runs `callback` on the UI sequence with the
// browsers found, in picker order. Reads only; nothing changes.
void DetectImportBrowsers(
    base::OnceCallback<void(std::vector<ImportBrowser>)> callback);

// The picker's Import button: reads `kind`'s bookmarks (or, for HTML
// bookmarks, a file the user picks) and applies them through the same
// canonical URL checks and idempotent, all-or-nothing workspace apply as
// ImportFromArc, without a second preview: the picker showed it. Arc's other
// profiles import into their own Profiles, as with ImportFromArc; every other
// browser's profiles import as Spaces of `profile`. Then the report shows.
// `done` and `report_closed` run as ImportFromArc's do.
void ImportFromBrowser(Profile& profile,
                       gfx::NativeWindow parent,
                       foundation::BrowserImportKind kind,
                       ArcImportDone done = ArcImportDone(),
                       base::OnceClosure report_closed = base::OnceClosure());

// Checks off the UI sequence whether Arc's sidebar file exists on this Mac,
// without reading it, and runs `callback` on the UI sequence.
void HasArcData(base::OnceCallback<void(bool)> callback);

// Checks for Dia's User Data directory without reading any profile data.
void HasDiaData(base::OnceCallback<void(bool)> callback);

// For background captures: skips auto-detection and the file picker, reads
// `path` and shows the preview without taking focus. A non-null `confirmed`
// presses Import after a short delay and gets the export's first Space, or 0
// when nothing was imported. `done` runs as ImportFromArc's does.
void ImportArcFileForCapture(
    Profile& profile,
    gfx::NativeWindow parent,
    const base::FilePath& path,
    base::OnceCallback<void(uint64_t first_space)> confirmed,
    ArcImportDone done = ArcImportDone(),
    base::OnceClosure report_closed = base::OnceClosure());

}  // namespace myarc

#endif  // MYARC_ARC_IMPORT_H_
