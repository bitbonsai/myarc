#include "myarc/bookmarks_export.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/strings/strcat.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/thread_pool.h"
#include "base/time/time.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/select_file_policy/chrome_select_file_policy.h"
#include "components/constrained_window/constrained_window_views.h"
#include "myarc/boosts_service.h"
#include "myarc/feeds_service.h"
#include "myarc/glass_mac.h"
#include "myarc/workspace_service.h"
#if defined(USE_AURA)
// gfx::NativeWindow is aura::Window* here, not NSWindow*: base::BindOnce needs
// the complete type to decide on unretained storage.
#include "ui/aura/window.h"
#endif
#include "ui/base/models/dialog_model.h"
#include "ui/color/color_id.h"
#include "ui/color/color_provider.h"
#include "ui/gfx/color_utils.h"
#include "ui/shell_dialogs/select_file_dialog.h"
#include "ui/shell_dialogs/selected_file_info.h"
#include "ui/views/bubble/bubble_dialog_model_host.h"
#include "ui/views/widget/widget.h"

namespace myarc {

namespace {

constexpr char16_t kTitle[] = u"Export Data";
constexpr char16_t kSpaceTitle[] = u"Export Space";
constexpr char kWorkspaceFile[] = "myarc-workspace-v1.json";
constexpr char kBoostsFile[] = "myarc-boosts-v1.json";
constexpr char kFeedsFile[] = "myarc-feeds-v1.json";
// The workspace file's own bound (workspace_service.cc).
constexpr size_t kMaxWorkspaceBytes = 20 * 1024 * 1024;

// A Profile to write: its live state, or its directory to read files from.
struct Source {
  std::u16string name;
  std::optional<foundation::StateSnapshot> snapshot;
  std::optional<std::string> workspace_json;
  std::optional<std::string> boosts_json;
  std::optional<std::string> feeds_json;
  bool feeds_load_failed = false;
  base::FilePath dir;
};

struct Result {
  bool written = false;
  // Profiles whose data couldn't be read, so they're left out.
  std::vector<std::u16string> skipped;
};

// Reads an optional JSON file on the worker sequence. Missing files return an
// empty string; unreadable or oversized files return nullopt.
std::optional<std::string> ReadOptionalJsonFile(const base::FilePath& path,
                                                size_t max_bytes) {
  if (!base::PathExists(path)) {
    return std::string();
  }
  std::string contents;
  if (!base::ReadFileToStringWithMaxSize(path, &contents, max_bytes)) {
    return std::nullopt;
  }
  return contents;
}

// Worker sequence: reads the files of Profiles that aren't loaded, builds the
// requested export (myArc Backup JSON or Netscape Bookmarks HTML) and writes it
// to `path`. Profile files are only read.
Result Write(std::vector<Source> sources,
             bool as_html,
             const base::FilePath& path) {
  Result result;
  if (as_html) {
    rust::Box<foundation::BookmarksExport> bookmarks =
        foundation::new_bookmarks_export();
    for (Source& source : sources) {
      if (!source.snapshot) {
        const base::FilePath workspace_file =
            source.dir.AppendASCII(kWorkspaceFile);
        if (!base::PathExists(workspace_file)) {
          continue;
        }
        std::string json;
        if (base::ReadFileToStringWithMaxSize(workspace_file, &json,
                                              kMaxWorkspaceBytes)) {
          source.snapshot =
              std::move(internal::DecodeWorkspaceMetadata(json).snapshot);
        }
      }
      const std::string name = base::UTF16ToUTF8(source.name);
      if (!source.snapshot ||
          !foundation::add_bookmarks_profile(
              *bookmarks, rust::Str(name.data(), name.size()),
              std::move(*source.snapshot))) {
        result.skipped.push_back(std::move(source.name));
      }
    }
    const rust::String html = foundation::bookmarks_export_html(*bookmarks);
    result.written =
        base::WriteFile(path, std::string_view(html.data(), html.size()));
    return result;
  }

  rust::Box<foundation::BackupExport> backup = foundation::new_backup_export();
  const size_t max_boosts = foundation::boosts_limits().max_file_bytes;
  const size_t max_feeds = foundation::feed_max_bytes();
  for (Source& source : sources) {
    if (!source.workspace_json) {
      source.workspace_json = ReadOptionalJsonFile(
          source.dir.AppendASCII(kWorkspaceFile), kMaxWorkspaceBytes);
    }
    if (!source.boosts_json) {
      source.boosts_json =
          ReadOptionalJsonFile(source.dir.AppendASCII(kBoostsFile), max_boosts);
    }
    if (!source.feeds_json && !source.feeds_load_failed) {
      source.feeds_json =
          ReadOptionalJsonFile(source.dir.AppendASCII(kFeedsFile), max_feeds);
    }
    if (!source.workspace_json || !source.boosts_json || !source.feeds_json) {
      result.skipped.push_back(std::move(source.name));
      continue;
    }
    if (source.workspace_json->empty() && source.boosts_json->empty() &&
        source.feeds_json->empty()) {
      continue;
    }
    const std::string name = base::UTF16ToUTF8(source.name);
    if (!foundation::add_backup_profile(
            *backup, rust::Str(name.data(), name.size()),
            rust::Str(source.workspace_json->data(),
                      source.workspace_json->size()),
            rust::Str(source.boosts_json->data(), source.boosts_json->size()),
            rust::Str(source.feeds_json->data(), source.feeds_json->size()))) {
      result.skipped.push_back(std::move(source.name));
    }
  }
  const int64_t now_secs = base::Time::Now().InSecondsFSinceUnixEpoch();
  const uint64_t exported_at =
      now_secs > 0 ? static_cast<uint64_t>(now_secs) : 0;
  const rust::String payload =
      foundation::backup_export_json(*backup, exported_at);
  if (!payload.empty()) {
    result.written =
        base::WriteFile(path, std::string_view(payload.data(), payload.size()));
  }
  return result;
}

void ShowMessage(std::u16string title,
                 std::u16string message,
                 gfx::NativeWindow parent) {
  views::Widget* widget = constrained_window::CreateBrowserModalDialogViews(
      views::BubbleDialogModelHost::CreateModal(
          ui::DialogModel::Builder()
              .SetTitle(std::move(title))
              .AddParagraph(ui::DialogModelLabel(std::move(message)))
              .AddOkButton(base::DoNothing(),
                           ui::DialogModel::Button::Params().SetLabel(u"OK"))
              .Build(),
          ui::mojom::ModalType::kWindow),
      parent);
  const ui::ColorProvider* provider = widget->GetColorProvider();
  const bool dark =
      !provider ||
      color_utils::IsDark(provider->GetColor(ui::kColorDialogBackground));
  ApplyBubbleGlass(
      *widget, GlassMaterial::kSheet, dark,
      dark ? SkColorSetARGB(0x80, 0x1E, 0x1E, 0x24)
           : SkColorSetARGB(0xD4, 0xFA, 0xFA, 0xFD),
      provider ? provider->GetColor(ui::kColorDialogBackground)
               : (dark ? SkColorSetRGB(0x25, 0x25, 0x28) : SK_ColorWHITE));
  widget->Show();
}

void Written(gfx::NativeWindow parent, Result result) {
  if (!result.written) {
    ShowMessage(
        kTitle,
        u"myArc couldn’t save the file there. Pick another folder and "
        u"try again.",
        parent);
    return;
  }
  if (!result.skipped.empty()) {
    std::u16string names;
    for (const std::u16string& name : result.skipped) {
      names = names.empty() ? name : base::StrCat({names, u", ", name});
    }
    ShowMessage(kTitle,
                base::StrCat({u"The file is saved, but myArc couldn’t "
                              u"read the data of these Profiles, so they "
                              u"are left out: ",
                              names, u"."}),
                parent);
  }
}

bool WriteSpace(foundation::StateSnapshot snapshot,
                uint64_t space_id,
                bool as_json,
                const base::FilePath& path) {
  const rust::String payload = foundation::export_space_bookmarks(
      std::move(snapshot), space_id, as_json);
  if (payload.empty()) {
    return false;
  }
  return base::WriteFile(path,
                         std::string_view(payload.data(), payload.size()));
}

void SpaceWritten(gfx::NativeWindow parent, bool written) {
  if (!written) {
    ShowMessage(
        kSpaceTitle,
        u"myArc couldn’t save the file there. Pick another folder and "
        u"try again.",
        parent);
  }
}

// Owns itself while the save panel is up.
class Picker : public ui::SelectFileDialog::Listener {
 public:
  Picker(BookmarksProfiles profiles, gfx::NativeWindow parent)
      : profiles_(std::move(profiles)), parent_(parent) {}
  Picker(const Picker&) = delete;
  Picker& operator=(const Picker&) = delete;
  ~Picker() override { dialog_->ListenerDestroyed(); }

  void Open() {
    dialog_ = ui::SelectFileDialog::Create(
        this, std::make_unique<ChromeSelectFilePolicy>(nullptr));
    ui::SelectFileDialog::FileTypeInfo types;
    types.extensions = {{FILE_PATH_LITERAL("json")},
                        {FILE_PATH_LITERAL("html"), FILE_PATH_LITERAL("htm")}};
    types.extension_description_overrides = {u"myArc Backup (JSON)",
                                             u"Netscape Bookmarks HTML"};
    const std::string name(foundation::backup_export_file_name());
    dialog_->SelectFile(ui::SelectFileDialog::SELECT_SAVEAS_FILE, kTitle,
                        base::GetHomeDir().Append("Downloads").Append(name),
                        &types, 1, FILE_PATH_LITERAL("json"), parent_);
  }

  // ui::SelectFileDialog::Listener:
  void FileSelected(const ui::SelectedFileInfo& file, int index) override {
    const bool as_html =
        file.path().MatchesExtension(FILE_PATH_LITERAL(".html")) ||
        file.path().MatchesExtension(FILE_PATH_LITERAL(".htm")) ||
        (!file.path().MatchesExtension(FILE_PATH_LITERAL(".json")) &&
         index == 2);
    // Taken only now, so the file holds the workspaces as they are when saved.
    std::vector<Source> sources;
    for (const BookmarksProfile& profile : profiles_.Run()) {
      Source source{.name = profile.name, .dir = profile.dir};
      if (profile.profile) {
        source.snapshot =
            WorkspaceService::ForProfile(*profile.profile).ExportSnapshot();
        if (!as_html) {
          if (source.snapshot) {
            source.workspace_json =
                internal::EncodeWorkspaceMetadata(*source.snapshot);
          }
          source.boosts_json =
              BoostsService::ForProfile(*profile.profile).ExportJson();
          source.feeds_json =
              FeedsService::ForProfile(*profile.profile).ExportJson();
          source.feeds_load_failed = !source.feeds_json.has_value();
        }
      }
      sources.push_back(std::move(source));
    }
    base::ThreadPool::PostTaskAndReplyWithResult(
        FROM_HERE,
        {base::MayBlock(), base::TaskPriority::USER_VISIBLE,
         base::TaskShutdownBehavior::BLOCK_SHUTDOWN},
        base::BindOnce(&Write, std::move(sources), as_html, file.path()),
        base::BindOnce(&Written, parent_));
    delete this;
  }
  void FileSelectionCanceled() override { delete this; }

 private:
  const BookmarksProfiles profiles_;
  const gfx::NativeWindow parent_;
  scoped_refptr<ui::SelectFileDialog> dialog_;
};

// Owns itself while the single-Space save panel is up.
class SpacePicker : public ui::SelectFileDialog::Listener {
 public:
  SpacePicker(base::WeakPtr<Profile> profile,
              uint64_t space_id,
              std::u16string space_name,
              gfx::NativeWindow parent)
      : profile_(std::move(profile)),
        space_id_(space_id),
        space_name_(std::move(space_name)),
        parent_(parent) {}
  SpacePicker(const SpacePicker&) = delete;
  SpacePicker& operator=(const SpacePicker&) = delete;
  ~SpacePicker() override { dialog_->ListenerDestroyed(); }

  void Open() {
    dialog_ = ui::SelectFileDialog::Create(
        this, std::make_unique<ChromeSelectFilePolicy>(nullptr));
    ui::SelectFileDialog::FileTypeInfo types;
    types.extensions = {{FILE_PATH_LITERAL("html"), FILE_PATH_LITERAL("htm")},
                        {FILE_PATH_LITERAL("json")}};
    types.extension_description_overrides = {u"Netscape Bookmarks HTML",
                                             u"JSON"};
    const std::string utf8_name = base::UTF16ToUTF8(space_name_);
    const std::string file_name(foundation::space_export_file_name(
        rust::Str(utf8_name.data(), utf8_name.size())));
    dialog_->SelectFile(ui::SelectFileDialog::SELECT_SAVEAS_FILE, kSpaceTitle,
                        base::GetHomeDir().Append("Downloads").Append(file_name),
                        &types, 1, FILE_PATH_LITERAL("html"), parent_);
  }

  // ui::SelectFileDialog::Listener:
  void FileSelected(const ui::SelectedFileInfo& file, int index) override {
    if (!profile_) {
      delete this;
      return;
    }
    std::optional<foundation::StateSnapshot> snapshot =
        WorkspaceService::ForProfile(*profile_).ExportSnapshot();
    if (!snapshot) {
      SpaceWritten(parent_, false);
      delete this;
      return;
    }
    const bool as_json =
        file.path().MatchesExtension(FILE_PATH_LITERAL(".json")) || index == 2;
    base::ThreadPool::PostTaskAndReplyWithResult(
        FROM_HERE,
        {base::MayBlock(), base::TaskPriority::USER_VISIBLE,
         base::TaskShutdownBehavior::BLOCK_SHUTDOWN},
        base::BindOnce(&WriteSpace, std::move(*snapshot), space_id_, as_json,
                       file.path()),
        base::BindOnce(&SpaceWritten, parent_));
    delete this;
  }
  void FileSelectionCanceled() override { delete this; }

 private:
  const base::WeakPtr<Profile> profile_;
  const uint64_t space_id_;
  const std::u16string space_name_;
  const gfx::NativeWindow parent_;
  scoped_refptr<ui::SelectFileDialog> dialog_;
};

}  // namespace

void ExportPinsAndFavorites(BookmarksProfiles profiles,
                            gfx::NativeWindow parent) {
  (new Picker(std::move(profiles), parent))->Open();
}

void ExportSpaceBookmarks(Profile& profile,
                          uint64_t space_id,
                          std::u16string space_name,
                          gfx::NativeWindow parent) {
  (new SpacePicker(profile.GetWeakPtr(), space_id, std::move(space_name),
                   parent))
      ->Open();
}

}  // namespace myarc
