#include "myarc/arc_import.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/command_line.h"
#include "base/files/file_util.h"
#include "base/process/launch.h"
#include "build/build_config.h"
#if BUILDFLAG(IS_POSIX)
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include "base/files/file.h"
#include "base/files/scoped_file.h"
#include "base/posix/eintr_wrapper.h"
#endif
#include "base/functional/bind.h"
#include "base/logging.h"
#include "base/memory/ref_counted.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/single_thread_task_runner.h"
#include "base/task/thread_pool.h"
#include "base/time/time.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/profiles/keep_alive/profile_keep_alive_types.h"
#include "chrome/browser/profiles/keep_alive/scoped_profile_keep_alive.h"
#include "chrome/browser/profiles/nuke_profile_directory_utils.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_attributes_entry.h"
#include "chrome/browser/profiles/profile_attributes_storage.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/ui/select_file_policy/chrome_select_file_policy.h"
#include "chrome/common/pref_names.h"
#include "components/constrained_window/constrained_window_views.h"
#include "components/prefs/pref_service.h"
#include "crypto/hash.h"
#include "myarc/agent_profile.h"
#include "myarc/glass_mac.h"
#include "myarc/test_buildflags.h"
#include "myarc/workspace_service.h"
#if defined(USE_AURA)
// gfx::NativeWindow is aura::Window* here, not NSWindow*: base::BindOnce needs
// the complete type to decide on unretained storage.
#include "ui/aura/window.h"
#endif
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/base/models/dialog_model.h"
#include "ui/color/color_id.h"
#include "ui/color/color_provider.h"
#include "ui/gfx/color_utils.h"
#include "ui/gfx/font_list.h"
#include "ui/shell_dialogs/select_file_dialog.h"
#include "ui/shell_dialogs/selected_file_info.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/background.h"
#include "ui/views/border.h"
#include "ui/views/bubble/bubble_dialog_model_host.h"
#include "ui/views/controls/button/button.h"
#include "ui/views/controls/label.h"
#include "ui/views/controls/scroll_view.h"
#include "ui/views/layout/box_layout.h"
#include "ui/views/view.h"
#include "ui/views/widget/widget.h"
#include "ui/views/window/dialog_delegate.h"

namespace myarc {

namespace {

constexpr char16_t kTitle[] = u"Import from Arc";
// Lines of each list the preview shows before "and N more".
constexpr size_t kShownLines = 10;
// The workspace file of a Profile and its bound (workspace_service.cc).
constexpr char kWorkspaceFile[] = "myarc-workspace-v1.json";
constexpr size_t kMaxWorkspaceBytes = 20 * 1024 * 1024;

using Confirmed = base::OnceCallback<void(uint64_t)>;

// Runs the caller's ArcImportDone. A commit runs it at once, before anything
// else, so the caller can save it before a kill. Otherwise it runs once the
// last step holding it lets go: the picker, the preview's buttons or the
// apply. Posted then, since the last release may happen while a dialog
// closes. Also holds the caller's report_closed until the report takes it,
// and runs it if no report ever shows.
class Outcome : public base::RefCounted<Outcome> {
 public:
  Outcome(ArcImportDone done, base::OnceClosure report_closed)
      : done_(std::move(done)), report_closed_(std::move(report_closed)) {}
  Outcome(const Outcome&) = delete;
  Outcome& operator=(const Outcome&) = delete;

  void Commit(std::string content_hash,
              uint64_t first_space,
              std::u16string source) {
    outcome_.committed = true;
    outcome_.content_hash = std::move(content_hash);
    outcome_.source = std::move(source);
    if (first_space) {
      outcome_.space_ids = {first_space};
    }
    if (done_) {
      std::move(done_).Run(outcome_);
    }
  }

  base::OnceClosure TakeReportClosed() { return std::move(report_closed_); }

 private:
  friend class base::RefCounted<Outcome>;
  ~Outcome() {
    if (done_) {
      base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
          FROM_HERE, base::BindOnce(std::move(done_), std::move(outcome_)));
    }
    if (report_closed_) {
      base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
          FROM_HERE, std::move(report_closed_));
    }
  }

  ArcImportDone done_;
  base::OnceClosure report_closed_;
  ArcImportOutcome outcome_;
};

enum class DiaStatus {
  kOk,
  kNotRunning,
  kNoWindows,
  kPermissionDenied,
  kError,
};

struct ReadResult {
  std::string error;
  std::optional<rust::Box<foundation::ArcExport>> export_data;
  std::string content_hash;
  // Arc's sidebar file rather than its Markdown export.
  bool sidebar = false;
  bool dia = false;
  // True when Dia profiles and pinned tabs were read live from Dia via
  // AppleScript rather than bookmarks-only from disk.
  bool dia_live = false;
  DiaStatus dia_status = DiaStatus::kOk;
  // The browser's name for an import other than Arc's or Dia's.
  std::u16string source;
  // From the import picker, which showed the preview already: Import applies
  // at once when there is something new.
  bool direct = false;
};

// "Import from Arc", "Import from Dia" or "Import from Google Chrome".
std::u16string TitleFor(bool dia, const std::u16string& source) {
  if (dia) {
    return u"Import from Dia";
  }
  return source.empty() ? std::u16string(kTitle)
                        : base::StrCat({u"Import from ", source});
}

// Arc's sidebar file, which keeps Favorites apart from Space pins. Read only
// after the user chooses Import from Arc.
constexpr char kArcSidebarName[] = "StorableSidebar.json";

// Worker sequence: `kind`'s data directory on this platform, such as Dia's
// `User Data`, from the import registry; empty when it isn't there.
base::FilePath DataDir(foundation::BrowserImportKind kind) {
  const auto dirs = foundation::browser_import_data_dirs(
      base::GetHomeDir().AsUTF8Unsafe(), kind);
  return dirs.empty() ? base::FilePath()
                      : base::FilePath(std::string(dirs.front()));
}

// Worker sequence: Arc's sidebar file, or empty when Arc isn't here.
base::FilePath ArcSidebarFile() {
  const base::FilePath dir = DataDir(foundation::BrowserImportKind::Arc);
  const base::FilePath file =
      dir.empty() ? base::FilePath() : dir.AppendASCII(kArcSidebarName);
  return !file.empty() && base::PathExists(file) ? file : base::FilePath();
}

// Arc's Local State, beside the sidebar file in `User Data`. Like Chrome's, it
// keeps each profile's name under `profile.info_cache`.
constexpr char kArcUserDataDir[] = "User Data";
constexpr char kArcLocalStateName[] = "Local State";

// A .json file is Arc's sidebar file; anything else is read as the Markdown
// export.
bool IsSidebarFile(const base::FilePath& path) {
  return path.MatchesExtension(FILE_PATH_LITERAL(".json"));
}

// Worker sequence: reads at most the export limit and parses. The file is
// only read, never written.
ReadResult ReadExport(const base::FilePath& path) {
  const bool sidebar = IsSidebarFile(path);
  const size_t max = sidebar ? foundation::arc_sidebar_max_bytes()
                             : foundation::arc_export_max_bytes();
  const std::optional<int64_t> size = base::GetFileSize(path);
  if (!size) {
    return {"myArc couldn't open this file.", std::nullopt};
  }
  if (*size < 0 || static_cast<uint64_t>(*size) > max) {
    return {base::StrCat({"This file is larger than ",
                          base::NumberToString(max / (1024 * 1024)),
                          " MB, so it isn't an Arc export."}),
            std::nullopt};
  }
  std::string bytes;
  if (!base::ReadFileToStringWithMaxSize(path, &bytes, max)) {
    return {"myArc couldn't read this file.", std::nullopt};
  }
  // The names of Arc's profiles, when a Local State sits next to the sidebar
  // file. Only read; a missing, large or unreadable one leaves them unnamed.
  std::string local_state;
  if (sidebar && !base::ReadFileToStringWithMaxSize(
                     path.DirName()
                         .AppendASCII(kArcUserDataDir)
                         .AppendASCII(kArcLocalStateName),
                     &local_state, foundation::arc_local_state_max_bytes())) {
    local_state.clear();
  }
  return {std::string(),
          WorkspaceService::ParseArcExport(base::as_byte_span(bytes), sidebar,
                                           base::as_byte_span(local_state)),
          base::HexEncodeLower(crypto::hash::Sha256(bytes)), sidebar};
}


// Open each component relative to an open directory, refusing symlinks even
// when a directory is replaced while reading.
bool ReadDiaFile(const base::FilePath& path,
                 size_t max,
                 std::string& bytes,
                 bool* missing = nullptr) {
#if BUILDFLAG(IS_POSIX)
  const auto components = path.GetComponents();
  base::ScopedFD directory(
      HANDLE_EINTR(open("/", O_RDONLY | O_DIRECTORY | O_CLOEXEC)));
  if (!directory.is_valid() || !path.IsAbsolute()) {
    return false;
  }
  for (size_t i = 1; i < components.size(); ++i) {
    const bool last = i + 1 == components.size();
    base::ScopedFD next(
        HANDLE_EINTR(openat(directory.get(), components[i].c_str(),
                            O_RDONLY | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK |
                                (last ? 0 : O_DIRECTORY))));
    if (!next.is_valid()) {
      if (missing) {
        *missing = errno == ENOENT;
      }
      return false;
    }
    if (!last) {
      directory = std::move(next);
      continue;
    }
    struct stat info;
    if (fstat(next.get(), &info) != 0 || !S_ISREG(info.st_mode) ||
        info.st_size < 0 || static_cast<uint64_t>(info.st_size) > max) {
      return false;
    }
    base::File file(next.release());
    bytes.resize(static_cast<size_t>(info.st_size));
    return file.ReadAtCurrentPosAndCheck(base::as_writable_byte_span(bytes));
  }
#endif
  return false;
}

ReadResult ReadDiaBookmarksExport() {
  const base::FilePath root = DataDir(foundation::BrowserImportKind::Dia);
  if (root.empty()) {
    return {"myArc couldn't find Dia on this computer.", std::nullopt,
            std::string(), false, true, false, DiaStatus::kError};
  }
  std::string state;
  bool missing = false;
  if (!ReadDiaFile(root.AppendASCII("Local State"),
                   foundation::dia_local_state_max_bytes(), state, &missing) &&
      !missing) {
    return {
        "myArc couldn't safely read Dia's Local State. Symbolic links and "
        "oversized files aren't accepted.",
        std::nullopt, std::string(), false, true, false, DiaStatus::kError};
  }
  const auto profiles = foundation::dia_profiles(rust::Slice<const uint8_t>(
      reinterpret_cast<const uint8_t*>(state.data()), state.size()));
  if (profiles.empty()) {
    return {"myArc couldn't find any Dia profiles.", std::nullopt,
            std::string(), false, true, false, DiaStatus::kError};
  }
  auto export_data = foundation::new_dia_export();
  crypto::hash::Hasher hasher(crypto::hash::kSha256);
  size_t files_read = 0;
  for (const auto& entry : profiles) {
    const std::string dir(entry.directory.data(), entry.directory.size());
    std::string bytes;
    bool bookmarks_missing = false;
    const bool read_ok = ReadDiaFile(
        root.Append(base::FilePath::FromUTF8Unsafe(dir))
            .AppendASCII("Bookmarks"),
        foundation::dia_bookmarks_max_bytes(), bytes, &bookmarks_missing);
    if (!read_ok && !bookmarks_missing) {
      return {
          "myArc couldn't safely read Dia's bookmarks. Symbolic links and "
          "oversized files aren't accepted.",
          std::nullopt, std::string(), false, true, false, DiaStatus::kError};
    }
    hasher.Update(dir);
    hasher.Update(std::string_view("\0", 1));
    if (read_ok) {
      ++files_read;
      hasher.Update(bytes);
    }
    hasher.Update(std::string_view("\0", 1));
    foundation::add_dia_profile_bookmarks(
        *export_data, entry.directory, entry.name,
        rust::Slice<const uint8_t>(
            reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size()),
        read_ok);
  }
  if (files_read == 0) {
    return {"myArc couldn't find any Dia Bookmarks files to import.",
            std::nullopt, std::string(), false, true, false, DiaStatus::kError};
  }
  WorkspaceService::CanonicalizeArcExport(*export_data);
  std::array<uint8_t, crypto::hash::kSha256Size> digest{};
  hasher.Finish(digest);
  return {std::string(), std::move(export_data), base::HexEncodeLower(digest),
          false, true, false, DiaStatus::kOk};
}

ReadResult ReadDiaExport() {
#if BUILDFLAG(IS_MAC)
  static constexpr char kDiaJxa[] = R"jxa(
ObjC.import('AppKit')
const running = $.NSRunningApplication.runningApplicationsWithBundleIdentifier('company.thebrowser.dia').count > 0
if (!running) {
  JSON.stringify({ status: 'not_running', profiles: [] })
} else {
  const dia = Application('Dia')
  const wins = dia.windows()
  if (wins.length === 0) {
    JSON.stringify({ status: 'no_windows', profiles: [] })
  } else {
    const byName = new Map()
    const order = []
    for (let w = 0; w < wins.length; w++) {
      let profs = []
      try { profs = wins[w].profiles() } catch (e) { continue }
      for (let i = 0; i < profs.length; i++) {
        const p = profs[i]
        let name = ''
        try { name = String(p.name() || '') } catch (e) {}
        const key = name || ('Profile ' + (i + 1))
        if (!byName.has(key)) {
          byName.set(key, { name: key, pinned: [], seen: new Set() })
          order.push(key)
        }
        const entry = byName.get(key)
        let tabs = []
        try { tabs = p.tabs() } catch (e) { continue }
        for (let j = 0; j < tabs.length; j++) {
          const t = tabs[j]
          let pinned = false
          try { pinned = Boolean(t.isPinned()) } catch (e) {}
          if (!pinned) continue
          let url = ''
          let title = ''
          try { url = String(t.url() || '') } catch (e) {}
          try { title = String(t.title() || '') } catch (e) {}
          if (!url || entry.seen.has(url)) continue
          entry.seen.add(url)
          entry.pinned.push({ url, title })
        }
      }
    }
    JSON.stringify({
      status: 'ok',
      profiles: order.map(k => ({ name: byName.get(k).name, pinned: byName.get(k).pinned }))
    })
  }
}
)jxa";
  base::CommandLine cmd(base::FilePath(FILE_PATH_LITERAL("/usr/bin/osascript")));
  cmd.AppendArg("-l");
  cmd.AppendArg("JavaScript");
  cmd.AppendArg("-e");
  cmd.AppendArg(kDiaJxa);
  std::string output;
  const bool ok = base::GetAppOutputAndError(cmd, &output);
  if (!ok) {
    if (output.find("-1743") != std::string::npos ||
        base::ToLowerASCII(output).find("not authorized") !=
            std::string::npos) {
      return {std::string(), std::nullopt, std::string(), false, true, false,
              DiaStatus::kPermissionDenied};
    }
    return ReadDiaBookmarksExport();
  }
  if (output.find("\"not_running\"") != std::string::npos) {
    return {std::string(), std::nullopt, std::string(), false, true, false,
            DiaStatus::kNotRunning};
  }
  if (output.find("\"no_windows\"") != std::string::npos) {
    return {std::string(), std::nullopt, std::string(), false, true, false,
            DiaStatus::kNoWindows};
  }
  auto export_data = foundation::parse_dia_live_profiles(
      rust::Slice<const uint8_t>(
          reinterpret_cast<const uint8_t*>(output.data()), output.size()));
  crypto::hash::Hasher hasher(crypto::hash::kSha256);
  hasher.Update(output);
  // Also merge any matching per-profile Bookmarks from disk.
  const base::FilePath root = DataDir(foundation::BrowserImportKind::Dia);
  std::string state;
  bool missing = false;
  if (!root.empty() && ReadDiaFile(root.AppendASCII("Local State"),
                  foundation::dia_local_state_max_bytes(), state, &missing)) {
    const auto disk_profiles =
        foundation::dia_profiles(rust::Slice<const uint8_t>(
            reinterpret_cast<const uint8_t*>(state.data()), state.size()));
    for (const auto& entry : disk_profiles) {
      if (entry.name.empty()) {
        continue;
      }
      const std::string dir(entry.directory.data(), entry.directory.size());
      std::string bytes;
      bool bm_missing = false;
      if (ReadDiaFile(root.Append(base::FilePath::FromUTF8Unsafe(dir))
                          .AppendASCII("Bookmarks"),
                      foundation::dia_bookmarks_max_bytes(), bytes,
                      &bm_missing)) {
        if (foundation::merge_dia_profile_bookmarks(
                *export_data, entry.name,
                rust::Slice<const uint8_t>(
                    reinterpret_cast<const uint8_t*>(bytes.data()),
                    bytes.size()))) {
          hasher.Update(bytes);
        }
      }
    }
  }
  WorkspaceService::CanonicalizeArcExport(*export_data);
  std::array<uint8_t, crypto::hash::kSha256Size> digest{};
  hasher.Finish(digest);
  return {std::string(), std::move(export_data), base::HexEncodeLower(digest),
          false, true, true, DiaStatus::kOk};
#else
  return ReadDiaBookmarksExport();
#endif
}

// Worker sequence: the workspace of each Profile in `dirs` that isn't loaded,
// read from its file, which stays untouched. None for a Profile without one,
// which holds only the empty default Space.
std::vector<std::optional<foundation::StateSnapshot>> ReadWorkspaces(
    const std::vector<base::FilePath>& dirs) {
  std::vector<std::optional<foundation::StateSnapshot>> snapshots;
  for (const base::FilePath& dir : dirs) {
    std::string json;
    if (base::ReadFileToStringWithMaxSize(dir.AppendASCII(kWorkspaceFile),
                                          &json, kMaxWorkspaceBytes)) {
      snapshots.push_back(
          std::move(internal::DecodeWorkspaceMetadata(json).snapshot));
    } else {
      snapshots.push_back(std::nullopt);
    }
  }
  return snapshots;
}

std::u16string Count(size_t count,
                     std::u16string_view one,
                     std::u16string_view many) {
  return base::StrCat(
      {base::NumberToString16(count), u" ", count == 1 ? one : many});
}

// "a", "a and b" or "a, b and c".
std::u16string Join(const std::vector<std::u16string>& parts) {
  std::u16string text;
  for (size_t i = 0; i < parts.size(); ++i) {
    if (i) {
      text += i + 1 == parts.size() ? u" and " : u", ";
    }
    text += parts[i];
  }
  return text;
}

std::u16string Utf16(const rust::String& text) {
  return base::UTF8ToUTF16(std::string_view(text.data(), text.size()));
}

// Compact one-line excerpt for a skipped URL or unrecognized line.
std::u16string OneLine(std::u16string_view text) {
  std::u16string flat = base::CollapseWhitespace(text, true);
  constexpr size_t kMaxChars = 120;
  if (flat.size() > kMaxChars) {
    flat.resize(kMaxChars - 1);
    flat.push_back(u'\u2026');
  }
  return flat;
}

// Human-readable bucket summary for skipped URLs, e.g.
// "2 bookmarklets, 6 browser pages".
std::u16string SummarizeSkipped(const std::vector<std::u16string>& skipped,
                                size_t total) {
  size_t bookmarklets = 0;
  size_t browser_pages = 0;
  size_t local_files = 0;
  size_t other = 0;
  for (const std::u16string& item : skipped) {
    std::u16string_view view(item);
    // Strip optional "line N: " prefix from Markdown exports.
    if (base::StartsWith(view, u"line ", base::CompareCase::INSENSITIVE_ASCII)) {
      const size_t colon = view.find(u": ");
      if (colon != std::u16string_view::npos) {
        view = view.substr(colon + 2);
      }
    }
    if (base::StartsWith(view, u"javascript:",
                         base::CompareCase::INSENSITIVE_ASCII)) {
      ++bookmarklets;
    } else if (base::StartsWith(view, u"chrome://",
                                base::CompareCase::INSENSITIVE_ASCII) ||
               base::StartsWith(view, u"chrome-extension://",
                                base::CompareCase::INSENSITIVE_ASCII) ||
               base::StartsWith(view, u"about:",
                                base::CompareCase::INSENSITIVE_ASCII) ||
               base::StartsWith(view, u"arc://",
                                base::CompareCase::INSENSITIVE_ASCII) ||
               base::StartsWith(view, u"dia://",
                                base::CompareCase::INSENSITIVE_ASCII) ||
               base::StartsWith(view, u"edge://",
                                base::CompareCase::INSENSITIVE_ASCII)) {
      ++browser_pages;
    } else if (base::StartsWith(view, u"file://",
                                base::CompareCase::INSENSITIVE_ASCII)) {
      ++local_files;
    } else {
      ++other;
    }
  }
  if (total > skipped.size()) {
    other += total - skipped.size();
  }
  std::vector<std::u16string> parts;
  if (bookmarklets) {
    parts.push_back(Count(bookmarklets, u"bookmarklet", u"bookmarklets"));
  }
  if (browser_pages) {
    parts.push_back(Count(browser_pages, u"browser page", u"browser pages"));
  }
  if (local_files) {
    parts.push_back(Count(local_files, u"local file", u"local files"));
  }
  if (other) {
    parts.push_back(Count(other, u"other link", u"other links"));
  }
  return Join(parts);
}

constexpr int kPreviewCardWidth = 384;

// One rounded card representing a detected source profile and what it adds.
class ProfileCardView : public views::View {
  METADATA_HEADER(ProfileCardView, views::View)

 public:
  ProfileCardView(std::u16string title,
                  std::u16string badge,
                  std::u16string detail,
                  bool muted)
      : muted_(muted) {
    title_ = AddChildView(std::make_unique<views::Label>(
        std::move(title), views::style::CONTEXT_DIALOG_BODY_TEXT,
        views::style::STYLE_BODY_3_EMPHASIS));
    title_->SetHorizontalAlignment(gfx::ALIGN_LEFT);
    title_->SetMultiLine(false);
    title_->SetElideBehavior(gfx::ELIDE_TAIL);

    badge_container_ = AddChildView(std::make_unique<views::View>());
    badge_container_->SetLayoutManager(std::make_unique<views::BoxLayout>(
        views::BoxLayout::Orientation::kHorizontal, gfx::Insets::VH(2, 8)));
    badge_ = badge_container_->AddChildView(std::make_unique<views::Label>(
        std::move(badge), views::style::CONTEXT_LABEL,
        views::style::STYLE_CAPTION));
    badge_->SetHorizontalAlignment(gfx::ALIGN_CENTER);

    detail_ = AddChildView(std::make_unique<views::Label>(
        std::move(detail), views::style::CONTEXT_DIALOG_BODY_TEXT,
        views::style::STYLE_SECONDARY));
    detail_->SetHorizontalAlignment(gfx::ALIGN_LEFT);
    detail_->SetMultiLine(true);
  }

  gfx::Size CalculatePreferredSize(
      const views::SizeBounds& available_size) const override {
    const int w = available_size.width().is_bounded()
                      ? available_size.width().value()
                      : kPreviewCardWidth;
    const int inner_w = std::max(1, w - 24);
    const int top_h = std::max(title_->GetPreferredSize().height(),
                               badge_container_->GetPreferredSize().height());
    const int detail_h = detail_->GetHeightForWidth(inner_w);
    return gfx::Size(w, 10 + top_h + 4 + detail_h + 10);
  }

  void Layout(PassKey) override {
    const int inner_w = std::max(1, width() - 24);
    const gfx::Size badge_sz = badge_container_->GetPreferredSize();
    const int title_h = title_->GetPreferredSize().height();
    const int top_h = std::max(title_h, badge_sz.height());
    const int title_w = std::max(0, inner_w - badge_sz.width() - 8);
    title_->SetBounds(12, 10 + (top_h - title_h) / 2, title_w, title_h);
    badge_container_->SetBounds(width() - 12 - badge_sz.width(),
                                10 + (top_h - badge_sz.height()) / 2,
                                badge_sz.width(), badge_sz.height());
    const int detail_h = detail_->GetHeightForWidth(inner_w);
    detail_->SetBounds(12, 10 + top_h + 4, inner_w, detail_h);
  }

  void OnThemeChanged() override {
    views::View::OnThemeChanged();
    const ui::ColorProvider* cp = GetColorProvider();
    if (!cp) {
      return;
    }
    const SkColor fg = cp->GetColor(ui::kColorDialogForeground);
    const SkColor sec = cp->GetColor(ui::kColorLabelForegroundSecondary);
    SetBackground(
        views::CreateRoundedRectBackground(SkColorSetA(fg, 12), 10));
    SetBorder(views::CreateRoundedRectBorder(1, 10, SkColorSetA(fg, 24)));
    title_->SetEnabledColor(muted_ ? sec : fg);
    detail_->SetEnabledColor(sec);
    badge_container_->SetBackground(
        views::CreateRoundedRectBackground(SkColorSetA(fg, 18), 6));
    badge_->SetEnabledColor(sec);
  }

 private:
  const bool muted_;
  raw_ptr<views::Label> title_ = nullptr;
  raw_ptr<views::View> badge_container_ = nullptr;
  raw_ptr<views::Label> badge_ = nullptr;
  raw_ptr<views::Label> detail_ = nullptr;
};

BEGIN_METADATA(ProfileCardView)
END_METADATA

class DisclosureHeaderButton : public views::Button {
  METADATA_HEADER(DisclosureHeaderButton, views::Button)

 public:
  explicit DisclosureHeaderButton(PressedCallback callback)
      : views::Button(std::move(callback)) {}
};

BEGIN_METADATA(DisclosureHeaderButton)
END_METADATA

// Compact, collapsible disclosure card for skipped links or unreadable lines.
class CollapsibleListCard : public views::View {
  METADATA_HEADER(CollapsibleListCard, views::View)

 public:
  CollapsibleListCard(std::u16string title,
                      std::u16string subtitle,
                      std::vector<std::u16string> items,
                      size_t total) {
    header_btn_ = AddChildView(std::make_unique<DisclosureHeaderButton>(
        base::BindRepeating(&CollapsibleListCard::Toggle,
                            base::Unretained(this))));
    header_btn_->GetViewAccessibility().SetName(title);

    title_ = header_btn_->AddChildView(std::make_unique<views::Label>(
        std::move(title), views::style::CONTEXT_DIALOG_BODY_TEXT,
        views::style::STYLE_BODY_3_EMPHASIS));
    title_->SetHorizontalAlignment(gfx::ALIGN_LEFT);
    title_->SetMultiLine(false);
    title_->SetElideBehavior(gfx::ELIDE_TAIL);

    if (!subtitle.empty()) {
      subtitle_ = header_btn_->AddChildView(std::make_unique<views::Label>(
          std::move(subtitle), views::style::CONTEXT_LABEL,
          views::style::STYLE_CAPTION));
      subtitle_->SetHorizontalAlignment(gfx::ALIGN_LEFT);
      subtitle_->SetMultiLine(true);
    }

    toggle_label_ = header_btn_->AddChildView(std::make_unique<views::Label>(
        u"Show", views::style::CONTEXT_LABEL, views::style::STYLE_LINK));

    details_ = AddChildView(std::make_unique<views::ScrollView>());
    details_->SetBackgroundColor(std::nullopt);
    details_->SetDrawOverflowIndicator(false);
    details_->SetHorizontalScrollBarMode(
        views::ScrollView::ScrollBarMode::kDisabled);
    details_->ClipHeightTo(0, 132);
    details_->SetVisible(false);

    auto list_view = std::make_unique<views::View>();
    list_view->SetLayoutManager(std::make_unique<views::BoxLayout>(
        views::BoxLayout::Orientation::kVertical, gfx::Insets::TLBR(4, 0, 2, 0),
        3));
    const size_t shown = std::min(items.size(), kShownLines);
    for (size_t i = 0; i < shown; ++i) {
      auto* row = list_view->AddChildView(std::make_unique<views::Label>(
          OneLine(items[i]), views::style::CONTEXT_LABEL,
          views::style::STYLE_CAPTION));
      row->SetHorizontalAlignment(gfx::ALIGN_LEFT);
      row->SetMultiLine(false);
      row->SetElideBehavior(gfx::ELIDE_TAIL);
      item_labels_.push_back(row);
    }
    if (total > shown) {
      auto* more = list_view->AddChildView(std::make_unique<views::Label>(
          base::StrCat({u"and ", base::NumberToString16(total - shown),
                        u" more"}),
          views::style::CONTEXT_LABEL, views::style::STYLE_CAPTION));
      more->SetHorizontalAlignment(gfx::ALIGN_LEFT);
      item_labels_.push_back(more);
    }
    list_contents_ = details_->SetContents(std::move(list_view));
  }

  gfx::Size CalculatePreferredSize(
      const views::SizeBounds& available_size) const override {
    const int w = available_size.width().is_bounded()
                      ? available_size.width().value()
                      : kPreviewCardWidth;
    const int inner_w = std::max(1, w - 24);
    const int toggle_w = toggle_label_->GetPreferredSize().width();
    const int left_w = std::max(1, inner_w - toggle_w - 12);
    int header_h = title_->GetPreferredSize().height();
    if (subtitle_) {
      header_h += 2 + subtitle_->GetHeightForWidth(left_w);
    }
    header_h = std::max(header_h, toggle_label_->GetPreferredSize().height());
    int total_h = 8 + header_h + 8;
    if (expanded_) {
      const int list_h =
          std::min(132, list_contents_->GetPreferredSize().height());
      total_h += 6 + list_h + 4;
    }
    return gfx::Size(w, total_h);
  }

  void Layout(PassKey) override {
    const int inner_w = std::max(1, width() - 24);
    const gfx::Size toggle_sz = toggle_label_->GetPreferredSize();
    const int left_w = std::max(1, inner_w - toggle_sz.width() - 12);
    const int title_h = title_->GetPreferredSize().height();
    const int sub_h = subtitle_ ? subtitle_->GetHeightForWidth(left_w) : 0;
    const int left_h = subtitle_ ? title_h + 2 + sub_h : title_h;
    const int header_h = std::max(left_h, toggle_sz.height());

    header_btn_->SetBounds(12, 8, inner_w, header_h);
    const int left_y = (header_h - left_h) / 2;
    title_->SetBounds(0, left_y, left_w, title_h);
    if (subtitle_) {
      subtitle_->SetBounds(0, left_y + title_h + 2, left_w, sub_h);
    }
    toggle_label_->SetBounds(inner_w - toggle_sz.width(),
                             (header_h - toggle_sz.height()) / 2,
                             toggle_sz.width(), toggle_sz.height());
    if (expanded_) {
      const int list_h =
          std::min(132, list_contents_->GetPreferredSize().height());
      list_contents_->SetSize(
          gfx::Size(inner_w, list_contents_->GetPreferredSize().height()));
      details_->SetBounds(12, 8 + header_h + 6, inner_w, list_h);
    }
  }

  void OnThemeChanged() override {
    views::View::OnThemeChanged();
    const ui::ColorProvider* cp = GetColorProvider();
    if (!cp) {
      return;
    }
    const SkColor fg = cp->GetColor(ui::kColorDialogForeground);
    const SkColor sec = cp->GetColor(ui::kColorLabelForegroundSecondary);
    const SkColor link = cp->GetColor(ui::kColorLinkForeground);
    SetBackground(
        views::CreateRoundedRectBackground(SkColorSetA(fg, 10), 10));
    SetBorder(views::CreateRoundedRectBorder(1, 10, SkColorSetA(fg, 22)));
    title_->SetEnabledColor(fg);
    if (subtitle_) {
      subtitle_->SetEnabledColor(sec);
    }
    toggle_label_->SetEnabledColor(link);
    for (views::Label* label : item_labels_) {
      label->SetEnabledColor(sec);
    }
  }

 private:
  void Toggle() {
    expanded_ = !expanded_;
    details_->SetVisible(expanded_);
    toggle_label_->SetText(expanded_ ? u"Hide" : u"Show");
    PreferredSizeChanged();
    if (views::Widget* widget = GetWidget()) {
      if (widget->widget_delegate()) {
        if (auto* bubble =
                widget->widget_delegate()->AsBubbleDialogDelegate()) {
          bubble->SizeToContents();
        }
      }
    }
  }

  bool expanded_ = false;
  raw_ptr<DisclosureHeaderButton> header_btn_ = nullptr;
  raw_ptr<views::Label> title_ = nullptr;
  raw_ptr<views::Label> subtitle_ = nullptr;
  raw_ptr<views::Label> toggle_label_ = nullptr;
  raw_ptr<views::ScrollView> details_ = nullptr;
  raw_ptr<views::View> list_contents_ = nullptr;
  std::vector<raw_ptr<views::Label>> item_labels_;
};

BEGIN_METADATA(CollapsibleListCard)
END_METADATA

// The first lines of `lines`, then "and N more" when `total` is larger.
std::u16string List(const std::vector<std::u16string>& lines, size_t total) {
  std::u16string text;
  for (size_t i = 0; i < lines.size() && i < kShownLines; ++i) {
    if (!text.empty()) {
      text += u"\n";
    }
    text += lines[i];
  }
  const size_t shown = std::min(lines.size(), kShownLines);
  if (total > shown) {
    base::StrAppend(
        &text, {u"\nand ", base::NumberToString16(total - shown), u" more"});
  }
  return text;
}

// What one or more parts add, move or keep.
struct Counts {
  size_t new_profiles = 0;
  size_t new_favorites = 0;
  size_t new_spaces = 0;
  size_t new_folders = 0;
  size_t new_pins = 0;
  size_t moved_pins = 0;
  size_t kept_pins = 0;

  void Add(const foundation::ArcImportPreview& preview) {
    new_favorites += preview.new_favorites;
    new_spaces += preview.new_spaces;
    new_folders += preview.new_folders;
    new_pins += preview.new_pins;
    moved_pins += preview.moved_pins;
    kept_pins += preview.kept_pins;
  }

  bool Writes() const {
    return new_favorites || new_spaces || new_folders || new_pins || moved_pins;
  }

  // "4 Spaces, 1 folder and 13 pinned tabs", or empty when nothing is new.
  std::u16string Additions() const {
    std::vector<std::u16string> adds;
    if (new_profiles) {
      adds.push_back(Count(new_profiles, u"Profile", u"Profiles"));
    }
    if (new_favorites) {
      adds.push_back(Count(new_favorites, u"Favorite", u"Favorites"));
    }
    if (new_spaces) {
      adds.push_back(Count(new_spaces, u"Space", u"Spaces"));
    }
    if (new_folders) {
      adds.push_back(Count(new_folders, u"folder", u"folders"));
    }
    if (new_pins) {
      adds.push_back(Count(new_pins, u"pinned tab", u"pinned tabs"));
    }
    return Join(adds);
  }

  // Bookmarks-only wording for Dia when Dia isn't open: "2 Profiles and 9 bookmarks".
  std::u16string BookmarkAdditions() const {
    std::vector<std::u16string> adds;
    if (new_profiles) {
      adds.push_back(Count(new_profiles, u"Profile", u"Profiles"));
    }
    if (new_folders) {
      adds.push_back(Count(new_folders, u"folder", u"folders"));
    }
    if (new_pins) {
      adds.push_back(Count(new_pins, u"bookmark", u"bookmarks"));
    }
    return Join(adds);
  }
};

Counts CountsOf(const foundation::ArcImportPreview& preview) {
  Counts counts;
  counts.Add(preview);
  return counts;
}

views::Widget* Show(std::unique_ptr<ui::DialogModel> model,
                    gfx::NativeWindow parent,
                    bool inactive) {
  auto* parent_widget = views::Widget::GetWidgetForNativeWindow(parent);
  auto host = views::BubbleDialogModelHost::CreateModal(
      std::move(model), ui::mojom::ModalType::kWindow);
  if (parent_widget) {
    host->SetAnchorRect(parent_widget->GetWindowBoundsInScreen());
    host->SetArrow(views::BubbleBorder::FLOAT);
  }
  views::Widget* widget = views::DialogDelegate::CreateDialogWidget(
      std::move(host), parent,
      parent_widget ? parent_widget->GetNativeView() : gfx::NativeView());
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
  if (inactive) {
    widget->ShowInactive();
  } else {
    widget->Show();
  }
  if (parent_widget) {
    const gfx::Rect parent_bounds = parent_widget->GetWindowBoundsInScreen();
    const gfx::Size size = widget->GetWindowBoundsInScreen().size();
    if (!parent_bounds.IsEmpty() && !size.IsEmpty()) {
      gfx::Rect centered = parent_bounds;
      centered.ClampToCenteredSize(size);
      widget->SetBounds(centered);
    }
  }
  return widget;
}

void ShowMessage(std::u16string message,
                 gfx::NativeWindow parent,
                 bool inactive,
                 std::u16string title) {
  Show(ui::DialogModel::Builder()
           .SetTitle(std::move(title))
           .AddParagraph(ui::DialogModelLabel(std::move(message)))
           .AddOkButton(base::DoNothing(),
                        ui::DialogModel::Button::Params().SetLabel(u"OK"))
           .Build(),
       parent, inactive);
}

// The Profile directory of the listed, regular myArc Profile named `name`,
// or empty when there is none.
base::FilePath FindProfile(const std::u16string& name) {
  ProfileManager* manager = g_browser_process->profile_manager();
  if (!manager) {
    return {};
  }
  for (const ProfileAttributesEntry* entry :
       manager->GetProfileAttributesStorage()
           .GetAllProfilesAttributesSortedForDisplay()) {
    if (!entry->IsOmitted() && !entry->IsEphemeral() &&
        !IsAgentProfileDir(entry->GetPath().BaseName().AsUTF8Unsafe()) &&
        entry->GetLocalProfileName() == name &&
        !IsProfileDirectoryMarkedForDeletion(entry->GetPath())) {
      return entry->GetPath();
    }
  }
  return {};
}

// Where one Arc profile's part of the export goes.
struct Target {
  // Arc's name for the profile and the myArc Profile's name; both empty for
  // the main profile, which goes into the Profile running the import.
  std::u16string arc_name;
  std::u16string myarc_name;
  // The existing myArc Profile it goes into, unless it's the main profile's.
  base::FilePath dir;
  // No myArc Profile has the name yet, so Import creates one.
  bool create = false;
  foundation::ArcImportPreview preview;
};

// One import from the moment its file is read: the preview, then Import
// writing each part into its Profile, then the report. Held by the callbacks
// of whichever step runs.
class Session : public base::RefCounted<Session> {
 public:
  Session(base::WeakPtr<Profile> profile,
          gfx::NativeWindow parent,
          bool inactive,
          scoped_refptr<Outcome> outcome,
          Confirmed confirmed,
          ReadResult read)
      : profile_(std::move(profile)),
        parent_(parent),
        inactive_(inactive),
        outcome_(std::move(outcome)),
        confirmed_(std::move(confirmed)),
        export_(std::move(*read.export_data)),
        content_hash_(std::move(read.content_hash)),
        sidebar_(read.sidebar),
        dia_(read.dia),
        dia_live_(read.dia_live),
        source_(std::move(read.source)),
        direct_(read.direct) {}
  Session(const Session&) = delete;
  Session& operator=(const Session&) = delete;

  // Finds each part's Profile, reads the workspaces of those not loaded and
  // shows the preview. Loads and creates nothing.
  void Start() {
    if (!profile_) {
      return;
    }
    std::vector<base::FilePath> unloaded;
    ProfileManager* manager = g_browser_process->profile_manager();
    for (const auto& part : foundation::arc_export_profiles(*export_)) {
      Target target{.arc_name = Utf16(part.arc_name),
                    .myarc_name = Utf16(part.myarc_name)};
      if (!target.myarc_name.empty()) {
        target.dir = FindProfile(target.myarc_name);
        // An import from before Arc's names were read made "Arc Profile 1";
        // keep using it rather than adding a second Profile.
        const std::u16string old_name = Utf16(part.old_myarc_name);
        if (target.dir.empty() && !old_name.empty()) {
          target.dir = FindProfile(old_name);
          if (!target.dir.empty()) {
            target.myarc_name = old_name;
          }
        }
        target.create = target.dir.empty();
        if (!target.create &&
            !(manager && manager->GetProfileByPath(target.dir))) {
          unloaded.push_back(target.dir);
        }
      }
      targets_.push_back(std::move(target));
    }
    base::ThreadPool::PostTaskAndReplyWithResult(
        FROM_HERE, {base::MayBlock(), base::TaskPriority::USER_VISIBLE},
        base::BindOnce(&ReadWorkspaces, unloaded),
        base::BindOnce(&Session::ShowPreview, base::WrapRefCounted(this),
                       unloaded));
  }

 private:
  friend class base::RefCounted<Session>;
  ~Session() = default;

  std::u16string Title() const { return TitleFor(dia_, source_); }
  std::u16string SourceName() const {
    return dia_ ? u"Dia" : source_.empty() ? u"Arc" : source_;
  }

  // The preview of every part, against its Profile's workspace as it is now:
  // the live one, the one read from `unloaded`'s files, or a new Profile's.
  void ShowPreview(
      const std::vector<base::FilePath>& unloaded,
      std::vector<std::optional<foundation::StateSnapshot>> snapshots) {
    if (!profile_) {
      return;
    }
    ProfileManager* manager = g_browser_process->profile_manager();
    for (size_t part = 0; part < targets_.size(); ++part) {
      Target& target = targets_[part];
      Profile* loaded = part == 0 ? profile_.get()
                        : target.create || !manager
                            ? nullptr
                            : manager->GetProfileByPath(target.dir);
      if (loaded) {
        target.preview = WorkspaceService::ForProfile(*loaded).PreviewArcImport(
            *export_, part, dia_);
        continue;
      }
      // A new Profile, or one not loaded: its workspace from the file, or a
      // new Profile's.
      rust::Box<foundation::Workspace> workspace = foundation::new_workspace();
      const auto it = std::ranges::find(unloaded, target.dir);
      if (!target.create && it != unloaded.end()) {
        auto& snapshot = snapshots[it - unloaded.begin()];
        if (snapshot) {
          foundation::restore_snapshot(*workspace, std::move(*snapshot));
          snapshot.reset();
        }
      }
      target.preview =
          foundation::preview_arc_import(*workspace, *export_, part);
    }

    ui::DialogModel::Builder builder;
    builder.SetTitle(Title());
    Counts total;
    std::u16string error;
    for (const Target& target : targets_) {
      total.Add(target.preview);
      if (!target.preview.ok && error.empty()) {
        error = Utf16(target.preview.error);
      }
    }
    const bool noop = error.empty() && !total.Writes();
    if (!error.empty()) {
      builder.AddParagraph(ui::DialogModelLabel(
          base::StrCat({u"This file can't be imported. ", error})));
    } else if (noop) {
      builder.AddParagraph(ui::DialogModelLabel(
          dia_ || !source_.empty()
              ? base::StrCat({u"Everything in your ", SourceName(),
                              u" bookmarks is already in myArc."})
              : std::u16string(
                    u"Everything in this file is already in myArc.")));
    } else {
      // Structured profile cards showing every detected profile and what it
      // will add.
      auto cards_holder = std::make_unique<views::View>();
      cards_holder->SetLayoutManager(std::make_unique<views::BoxLayout>(
          views::BoxLayout::Orientation::kVertical, gfx::Insets(), 8));
      const std::u16string source_name = SourceName();
      for (const Target& target : targets_) {
        const Counts counts = CountsOf(target.preview);
        const bool writes = counts.Writes();
        std::u16string title =
            !target.arc_name.empty()
                ? target.arc_name
                : (targets_.size() == 1
                       ? base::StrCat({source_name, u" profile"})
                       : base::StrCat({u"Main ", source_name, u" profile"}));
        std::u16string badge;
        if (target.myarc_name.empty()) {
          badge = u"This Profile";
        } else if (target.create) {
          badge = target.myarc_name == target.arc_name
                      ? std::u16string(u"New Profile")
                      : base::StrCat({u"New: ", target.myarc_name});
        } else {
          badge = target.myarc_name == target.arc_name
                      ? std::u16string(u"Existing Profile")
                      : target.myarc_name;
        }
        std::u16string detail;
        if (writes) {
          detail = base::StrCat({u"Adds ", dia_ && !dia_live_
                                               ? counts.BookmarkAdditions()
                                               : counts.Additions()});
        } else if (target.preview.kept_pins > 0) {
          detail = u"Already in myArc";
        } else {
          detail = dia_ ? (dia_live_ ? u"No pinned tabs" : u"No bookmarks found")
                        : u"Nothing new";
        }
        cards_holder->AddChildView(std::make_unique<ProfileCardView>(
            std::move(title), std::move(badge), std::move(detail), !writes));
      }

      std::unique_ptr<views::View> profile_section;
      if (targets_.size() > 3) {
        auto scroll = std::make_unique<views::ScrollView>();
        scroll->SetBackgroundColor(std::nullopt);
        scroll->SetDrawOverflowIndicator(false);
        scroll->SetHorizontalScrollBarMode(
            views::ScrollView::ScrollBarMode::kDisabled);
        scroll->ClipHeightTo(0, 240);
        scroll->SetContents(std::move(cards_holder));
        profile_section = std::move(scroll);
      } else {
        profile_section = std::move(cards_holder);
      }
      builder.AddCustomField(
          std::make_unique<views::BubbleDialogModelHost::CustomView>(
              std::move(profile_section),
              views::BubbleDialogModelHost::FieldType::kControl));
    }
    if (error.empty() && !noop) {
      if (total.moved_pins) {
        builder.AddParagraph(ui::DialogModelLabel(base::StrCat(
            {u"Moves ", Count(total.moved_pins, u"pinned tab", u"pinned tabs"),
             u" you already have into the folder ", SourceName(),
             u" keeps ", total.moved_pins == 1 ? u"it" : u"them", u" in."})));
      }
      if (total.kept_pins) {
        builder.AddParagraph(ui::DialogModelLabel(base::StrCat(
            {Count(total.kept_pins, u"pinned tab is", u"pinned tabs are"),
             u" already in myArc and stay as they are."})));
      }
      builder.AddParagraph(
          ui::DialogModelLabel(
              dia_
                  ? (dia_live_
                         ? u"Pinned tabs from each Dia profile import into "
                           u"their own Space. Nothing opens until you click it."
                         : u"Saved in a Dia Bookmarks Space per Profile. Open "
                           u"Dia to import Spaces and pinned tabs.")
              : !source_.empty()
                  ? u"Bookmarks bar links become Favorites, and folders keep "
                    u"their nesting in the browser's Space. Nothing opens "
                    u"until you click it."
                  : sidebar_
                        ? u"Favorites stay Favorites, pinned tabs keep their "
                          u"names, and Arc folders keep their nested structure "
                          u"in each Space. Nothing opens until you click it."
                        : u"Each Arc folder becomes a folder in its Space. "
                          u"Favorites become pinned tabs there, because the "
                          u"export doesn't mark them apart. Nothing opens "
                          u"until you click it.")
              .set_is_secondary());
    }
    std::vector<std::u16string> skipped;
    size_t skipped_count = 0;
    for (const Target& target : targets_) {
      skipped_count += target.preview.skipped_count;
      for (const auto& line : target.preview.skipped) {
        skipped.push_back(Utf16(line));
      }
    }
    if (skipped_count) {
      builder.AddCustomField(
          std::make_unique<views::BubbleDialogModelHost::CustomView>(
              std::make_unique<CollapsibleListCard>(
                  Count(skipped_count, u"link left out", u"links left out"),
                  SummarizeSkipped(skipped, skipped_count), std::move(skipped),
                  skipped_count),
              views::BubbleDialogModelHost::FieldType::kControl));
    }
    const foundation::ArcImportPreview& main = targets_[0].preview;
    if (main.unrecognized_count) {
      std::vector<std::u16string> lines;
      for (const auto& line : main.unrecognized) {
        lines.push_back(Utf16(line));
      }
      builder.AddCustomField(
          std::make_unique<views::BubbleDialogModelHost::CustomView>(
              std::make_unique<CollapsibleListCard>(
                  base::StrCat({u"Lines myArc couldn't read (",
                                base::NumberToString16(main.unrecognized_count),
                                u")"}),
                  std::u16string(), std::move(lines), main.unrecognized_count),
              views::BubbleDialogModelHost::FieldType::kControl));
    }
    const bool can_import = error.empty() && !noop;
    if (direct_ && can_import) {
      // The picker showed what imports; its Import button was the yes.
      Apply();
      return;
    }
    const bool press = can_import && !confirmed_.is_null();
    if (can_import) {
      builder.AddOkButton(
          base::BindOnce(&Session::Apply, base::WrapRefCounted(this)),
          ui::DialogModel::Button::Params().SetLabel(u"Import"));
      builder.AddCancelButton(base::DoNothing());
    } else {
      builder.AddOkButton(base::DoNothing(),
                          ui::DialogModel::Button::Params().SetLabel(u"OK"));
    }
    views::Widget* widget = Show(builder.Build(), parent_, inactive_);
    if (!can_import && confirmed_) {
      std::move(confirmed_).Run(0);
      return;
    }
    if (press) {
      // Captures press Import once the sheet has settled.
      base::SingleThreadTaskRunner::GetCurrentDefault()->PostDelayedTask(
          FROM_HERE,
          base::BindOnce(
              [](base::WeakPtr<views::Widget> widget) {
                if (widget && widget->widget_delegate()) {
                  if (auto* dialog =
                          widget->widget_delegate()->AsDialogDelegate()) {
                    dialog->AcceptDialog();
                  }
                }
              },
              widget->GetWeakPtr()),
          base::Milliseconds(1500));
    }
  }

  // Import: the main profile's part right away, then each other part once
  // its Profile is loaded or created, one after another.
  void Apply() {
    if (!profile_) {
      return;
    }
    auto result = WorkspaceService::ForProfile(*profile_).ApplyArcImport(
        *export_, 0, false, dia_);
    if (!result.ok) {
      // Post: the preview is still closing.
      base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
          FROM_HERE, base::BindOnce(&ShowMessage,
                                    base::StrCat({u"Nothing was imported. ",
                                                  Utf16(result.error)}),
                                    parent_, inactive_, Title()));
      if (confirmed_) {
        std::move(confirmed_).Run(0);
      }
      return;
    }
    added_.Add(result);
    first_space_ = result.first_space;
    if (outcome_) {
      outcome_->Commit(content_hash_, first_space_, SourceName());
    }
    ApplyPart(1);
  }

  void ApplyPart(size_t part) {
    // Parts with nothing new need no Profile opened, let alone created.
    while (part < targets_.size() &&
           !CountsOf(targets_[part].preview).Writes()) {
      ++part;
    }
    if (part >= targets_.size()) {
      // Post: the preview may still be closing.
      base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
          FROM_HERE,
          base::BindOnce(&Session::Finish, base::WrapRefCounted(this)));
      return;
    }
    ProfileManager* manager = g_browser_process->profile_manager();
    const Target& target = targets_[part];
    auto opened =
        base::BindOnce(&Session::Opened, base::WrapRefCounted(this), part);
    if (!manager) {
      std::move(opened).Run(nullptr);
    } else if (target.create) {
      ProfileManager::CreateMultiProfileAsync(
          target.myarc_name,
          manager->GetProfileAttributesStorage()
              .ChooseAvatarIconIndexForNewProfile(),
          /*is_hidden=*/false, std::move(opened));
    } else if (Profile* loaded = manager->GetProfileByPath(target.dir)) {
      std::move(opened).Run(loaded);
    } else if (!manager->LoadProfileByPath(target.dir, /*incognito=*/false,
                                           std::move(opened))) {
      Failed(part);
    }
  }

  void Opened(size_t part, Profile* profile) {
    std::unique_ptr<ScopedProfileKeepAlive> keep_alive =
        profile ? ScopedProfileKeepAlive::TryAcquire(
                      profile, ProfileKeepAliveOrigin::kProfileCreationFlow)
                : nullptr;
    if (!keep_alive) {
      Failed(part);
      return;
    }
    if (targets_[part].create) {
      // Arc has no Profile picker, so launch never shows Chromium's once
      // there are several Profiles, as with New Profile…. A value set
      // before stays.
      PrefService* local_state = g_browser_process->local_state();
      if (local_state && !local_state->HasPrefPath(
                             prefs::kBrowserShowProfilePickerOnStartup)) {
        local_state->SetBoolean(prefs::kBrowserShowProfilePickerOnStartup,
                                false);
      }
    }
    // Waits once if the Profile's workspace is still loading.
    WorkspaceService::ForProfile(*profile).WhenLoaded(
        base::BindOnce(&Session::Loaded, base::WrapRefCounted(this), part,
                       profile->GetWeakPtr(), std::move(keep_alive)));
  }

  void Loaded(size_t part,
              base::WeakPtr<Profile> profile,
              std::unique_ptr<ScopedProfileKeepAlive>) {
    if (!profile) {
      Failed(part);
      return;
    }
    auto result = WorkspaceService::ForProfile(*profile).ApplyArcImport(
        *export_, part, targets_[part].create, dia_);
    if (result.ok) {
      added_.Add(result);
      added_.new_profiles += targets_[part].create;
    } else {
      failed_.push_back(targets_[part].myarc_name);
    }
    ApplyPart(part + 1);
  }

  void Failed(size_t part) {
    failed_.push_back(targets_[part].myarc_name);
    ApplyPart(part + 1);
  }

  // The done state: what the import added, then every kind of entry it left
  // out or changed, with counts from Rust.
  void Finish() {
    ui::DialogModel::Builder builder;
    base::OnceClosure closed =
        outcome_ ? outcome_->TakeReportClosed() : base::OnceClosure();
    const bool waited_on = !closed.is_null();
    if (waited_on) {
      builder.SetDialogDestroyingCallback(std::move(closed));
    }
    builder.SetTitle(Title());
    const std::u16string adds =
        dia_ && !dia_live_ ? added_.BookmarkAdditions() : added_.Additions();
    builder.AddParagraph(ui::DialogModelLabel(
        adds.empty() ? std::u16string(u"Import finished.")
                     : base::StrCat({u"Import finished. Added ", adds, u"."})));
    if (added_.moved_pins) {
      builder.AddParagraph(ui::DialogModelLabel(base::StrCat(
          {u"Moved ", Count(added_.moved_pins, u"pinned tab", u"pinned tabs"),
           u" into ", added_.moved_pins == 1 ? u"its" : u"their", u" ",
           SourceName(), u" folder."})));
    }
    if (!failed_.empty()) {
      std::vector<std::u16string> names;
      for (const std::u16string& name : failed_) {
        names.push_back(base::StrCat({u"'", name, u"'"}));
      }
      builder.AddParagraph(ui::DialogModelLabel(base::StrCat(
          {u"myArc couldn't open or create the Profile",
           failed_.size() == 1 ? u" " : u"s ", Join(names),
           u", so nothing went there. Import the file again to try once "
           u"more."})));
    }
    const auto report = foundation::arc_import_report(*export_);
    std::vector<std::u16string> lines;
    for (const auto& line : report.lines) {
      lines.push_back(Utf16(line));
    }
    if (lines.empty()) {
      if (!dia_) {
        builder.AddParagraph(ui::DialogModelLabel(
            u"Nothing in the file was left out or changed."));
      }
    } else {
      builder.AddParagraph(
          ui::DialogModelLabel(List(lines, lines.size())).set_is_secondary(),
          u"Left out or changed");
    }
    if (!report.note.empty()) {
      builder.AddParagraph(
          ui::DialogModelLabel(Utf16(report.note)).set_is_secondary());
    }
#if BUILDFLAG(MYARC_TEST_HOOKS)
    // Background runs can't read the sheet, so log what it says.
    std::string logged;
    for (const auto& line : report.lines) {
      logged += " [" + std::string(line) + "]";
    }
    LOG(WARNING) << "Test Arc import report: added=\""
                 << base::UTF16ToUTF8(adds) << "\" lines=" << logged
                 << " failed=" << failed_.size() << " note=\""
                 << std::string(report.note) << "\"";
#endif  // BUILDFLAG(MYARC_TEST_HOOKS)
    builder.AddOkButton(base::DoNothing(),
                        ui::DialogModel::Button::Params().SetLabel(u"OK"));
    views::Widget* widget = Show(builder.Build(), parent_, inactive_);
    if (inactive_ && waited_on) {
      // A capture can't press OK, and its caller waits for the report to
      // close.
      base::SingleThreadTaskRunner::GetCurrentDefault()->PostDelayedTask(
          FROM_HERE,
          base::BindOnce(
              [](base::WeakPtr<views::Widget> widget) {
                if (widget) {
                  widget->Close();
                }
              },
              widget->GetWeakPtr()),
          base::Milliseconds(2000));
    }
    if (confirmed_) {
      std::move(confirmed_).Run(first_space_);
    }
  }

  const base::WeakPtr<Profile> profile_;
  const gfx::NativeWindow parent_;
  const bool inactive_;
  const scoped_refptr<Outcome> outcome_;
  Confirmed confirmed_;
  rust::Box<foundation::ArcExport> export_;
  const std::string content_hash_;
  const bool sidebar_;
  const bool dia_;
  const bool dia_live_;
  const std::u16string source_;
  const bool direct_;
  std::vector<Target> targets_;
  // What Import has written so far, and the myArc Profiles it couldn't open.
  Counts added_;
  std::vector<std::u16string> failed_;
  uint64_t first_space_ = 0;
};

void StartDiaImport(base::WeakPtr<Profile> profile,
                    gfx::NativeWindow parent,
                    bool inactive,
                    scoped_refptr<Outcome> outcome,
                    Confirmed confirmed,
                    bool bookmarks_only);

void Begin(base::WeakPtr<Profile> profile,
           gfx::NativeWindow parent,
           bool inactive,
           scoped_refptr<Outcome> outcome,
           Confirmed confirmed,
           ReadResult read) {
  if (!profile) {
    return;
  }
  if (!read.export_data) {
    if (read.dia && (read.dia_status == DiaStatus::kNotRunning ||
                     read.dia_status == DiaStatus::kNoWindows ||
                     read.dia_status == DiaStatus::kPermissionDenied)) {
      const bool permission_denied =
          read.dia_status == DiaStatus::kPermissionDenied;
      const std::u16string body =
          permission_denied
              ? u"Allow myArc to control Dia in System Settings \u2192 Privacy "
                u"& Security \u2192 Automation to import profiles and pinned "
                u"tabs. You can also import bookmarks only."
              : (read.dia_status == DiaStatus::kNoWindows
                     ? u"Open a Dia window to import your profiles and pinned "
                       u"tabs. You can also import bookmarks only."
                     : u"Open Dia to import your profiles and pinned tabs. You "
                       u"can also import bookmarks only.");
      auto run_next = [](base::WeakPtr<Profile> p, gfx::NativeWindow w,
                         bool inact, scoped_refptr<Outcome> out,
                         Confirmed conf, bool bm_only) {
        base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
            FROM_HERE, base::BindOnce(&StartDiaImport, std::move(p), w, inact,
                                      std::move(out), std::move(conf),
                                      bm_only));
      };
      ui::DialogModel::Builder builder;
      builder.SetTitle(u"Import from Dia")
          .AddParagraph(ui::DialogModelLabel(body));
      if (permission_denied) {
        builder.AddOkButton(
            base::BindOnce(run_next, profile, parent, inactive, outcome,
                           std::move(confirmed), /*bm_only=*/true),
            ui::DialogModel::Button::Params().SetLabel(u"Bookmarks Only"));
        builder.AddCancelButton(base::DoNothing());
        Show(builder.Build(), parent, inactive);
      } else {
        auto widget_holder = std::make_shared<base::WeakPtr<views::Widget>>();
        builder.AddOkButton(
            base::BindOnce(run_next, profile, parent, inactive, outcome,
                           Confirmed(), /*bm_only=*/false),
            ui::DialogModel::Button::Params().SetLabel(u"Try Again"));
        builder.AddExtraButton(
            base::BindRepeating(
                [](std::shared_ptr<base::WeakPtr<views::Widget>> holder,
                   base::WeakPtr<Profile> p, gfx::NativeWindow w, bool inact,
                   scoped_refptr<Outcome> out, const ui::Event&) {
                  if (holder && *holder) {
                    (*holder)->Close();
                  }
                  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
                      FROM_HERE,
                      base::BindOnce(&StartDiaImport, std::move(p), w, inact,
                                     std::move(out), Confirmed(),
                                     /*bookmarks_only=*/true));
                },
                widget_holder, profile, parent, inactive, outcome),
            ui::DialogModel::Button::Params().SetLabel(u"Bookmarks Only"));
        builder.AddCancelButton(base::DoNothing());
        views::Widget* shown = Show(builder.Build(), parent, inactive);
        *widget_holder = shown->GetWeakPtr();
      }
      return;
    }
    ShowMessage(base::UTF8ToUTF16(read.error), parent, inactive,
                TitleFor(read.dia, read.source));
    return;
  }
  base::MakeRefCounted<Session>(std::move(profile), parent, inactive,
                                std::move(outcome), std::move(confirmed),
                                std::move(read))
      ->Start();
}

void StartDiaImport(base::WeakPtr<Profile> profile,
                    gfx::NativeWindow parent,
                    bool inactive,
                    scoped_refptr<Outcome> outcome,
                    Confirmed confirmed,
                    bool bookmarks_only) {
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, {base::MayBlock(), base::TaskPriority::USER_VISIBLE},
      base::BindOnce(bookmarks_only ? &ReadDiaBookmarksExport : &ReadDiaExport),
      base::BindOnce(&Begin, std::move(profile), parent, inactive,
                     std::move(outcome), std::move(confirmed)));
}

void Read(base::WeakPtr<Profile> profile,
          gfx::NativeWindow parent,
          bool inactive,
          const base::FilePath& path,
          scoped_refptr<Outcome> outcome,
          Confirmed confirmed) {
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, {base::MayBlock(), base::TaskPriority::USER_VISIBLE},
      base::BindOnce(&ReadExport, path),
      base::BindOnce(&Begin, profile, parent, inactive, std::move(outcome),
                     std::move(confirmed)));
}

scoped_refptr<Outcome> MakeOutcome(ArcImportDone done,
                                   base::OnceClosure report_closed) {
  return done ? base::MakeRefCounted<Outcome>(std::move(done),
                                              std::move(report_closed))
              : nullptr;
}

// Owns itself while the file picker is up.
class Picker : public ui::SelectFileDialog::Listener {
 public:
  Picker(Profile& profile,
         gfx::NativeWindow parent,
         scoped_refptr<Outcome> outcome)
      : profile_(profile.GetWeakPtr()),
        parent_(parent),
        outcome_(std::move(outcome)) {}
  Picker(const Picker&) = delete;
  Picker& operator=(const Picker&) = delete;
  ~Picker() override { dialog_->ListenerDestroyed(); }

  void Open() {
    dialog_ = ui::SelectFileDialog::Create(
        this, std::make_unique<ChromeSelectFilePolicy>(nullptr));
    ui::SelectFileDialog::FileTypeInfo types;
    types.extensions = {{FILE_PATH_LITERAL("json")},
                        {FILE_PATH_LITERAL("md"), FILE_PATH_LITERAL("markdown"),
                         FILE_PATH_LITERAL("txt")}};
    types.include_all_files = true;
    dialog_->SelectFile(ui::SelectFileDialog::SELECT_OPEN_FILE, kTitle,
                        base::FilePath(), &types, 1,
                        base::FilePath::StringType(), parent_);
  }

  // ui::SelectFileDialog::Listener:
  void FileSelected(const ui::SelectedFileInfo& file, int index) override {
    Read(profile_, parent_, /*inactive=*/false, file.path(), outcome_,
         Confirmed());
    delete this;
  }
  void FileSelectionCanceled() override { delete this; }

 private:
  const base::WeakPtr<Profile> profile_;
  const gfx::NativeWindow parent_;
  const scoped_refptr<Outcome> outcome_;
  scoped_refptr<ui::SelectFileDialog> dialog_;
};

void OnArcDataFound(base::WeakPtr<Profile> profile,
                    gfx::NativeWindow parent,
                    scoped_refptr<Outcome> outcome,
                    const base::FilePath& sidebar) {
  if (!profile) {
    return;
  }
  if (!sidebar.empty()) {
    Read(profile, parent, /*inactive=*/false, sidebar, std::move(outcome),
         Confirmed());
    return;
  }
  // Arc wasn't found at its default Mac path: explain cleanly and offer a
  // fallback file picker for an export or backup from another Mac.
  Show(ui::DialogModel::Builder()
           .SetTitle(kTitle)
           .AddParagraph(ui::DialogModelLabel(
               u"myArc couldn\u2019t find Arc on this Mac. If you have an Arc "
               u"export or sidebar file from another Mac, you can pick it "
               u"manually."))
           .AddOkButton(
               base::BindOnce(
                   [](base::WeakPtr<Profile> profile, gfx::NativeWindow parent,
                      scoped_refptr<Outcome> outcome) {
                     // Posted so the modal sheet finishes closing before the
                     // native file picker attaches to `parent`.
                     base::SingleThreadTaskRunner::GetCurrentDefault()
                         ->PostTask(
                             FROM_HERE,
                             base::BindOnce(
                                 [](base::WeakPtr<Profile> profile,
                                    gfx::NativeWindow parent,
                                    scoped_refptr<Outcome> outcome) {
                                   if (!profile) {
                                     return;
                                   }
                                   (new Picker(*profile, parent,
                                               std::move(outcome)))
                                       ->Open();
                                 },
                                 std::move(profile), parent,
                                 std::move(outcome)));
                   },
                   profile, parent, std::move(outcome)),
               ui::DialogModel::Button::Params().SetLabel(u"Choose a file…"))
           .AddCancelButton(base::DoNothing())
           .Build(),
       parent, /*inactive=*/false);
}

rust::Slice<const uint8_t> Bytes(const std::string& bytes) {
  return rust::Slice<const uint8_t>(
      reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size());
}

// Worker sequence: reads each of `kind`'s `sources` into one export for the
// Profile running the import, every browser profile as its own Space.
ReadResult ReadBrowserSources(
    foundation::BrowserImportKind kind,
    const std::vector<foundation::BrowserImportSource>& sources) {
  auto export_data = foundation::new_browser_export();
  crypto::hash::Hasher hasher(crypto::hash::kSha256);
  std::u16string name;
  size_t parsed = 0;
  size_t found = 0;
  for (const auto& source : sources) {
    if (source.kind != kind) {
      continue;
    }
    ++found;
    name = Utf16(source.name);
    std::string bytes;
    if (!ReadDiaFile(base::FilePath(std::string(source.path)),
                     foundation::browser_import_max_bytes(kind), bytes)) {
      continue;
    }
    hasher.Update(std::string(source.space));
    hasher.Update(std::string_view("\0", 1));
    hasher.Update(bytes);
    parsed += foundation::add_browser_bookmarks(*export_data, kind,
                                                source.space, Bytes(bytes));
  }
  if (!parsed) {
    const std::string error(foundation::arc_export_summary(*export_data).error);
    ReadResult result;
    result.source = name;
    result.error =
        !found ? "myArc couldn't find this browser's bookmarks."
        : error.empty()
            ? "myArc couldn't safely read this browser's bookmarks. Symbolic "
              "links and oversized files aren't accepted."
            : base::StrCat({"myArc couldn't read this browser's bookmarks. ",
                            error});
    return result;
  }
  WorkspaceService::CanonicalizeArcExport(*export_data);
  std::array<uint8_t, crypto::hash::kSha256Size> digest{};
  hasher.Finish(digest);
  ReadResult result;
  result.export_data = std::move(export_data);
  result.content_hash = base::HexEncodeLower(digest);
  result.source = name;
  return result;
}

ReadResult ReadBrowserExport(foundation::BrowserImportKind kind) {
  const auto sources =
      foundation::browser_import_sources(base::GetHomeDir().AsUTF8Unsafe());
  return ReadBrowserSources(
      kind, std::vector<foundation::BrowserImportSource>(sources.begin(),
                                                         sources.end()));
}

// Worker sequence: an HTML bookmarks file any browser exports, into one
// Space named after the file.
ReadResult ReadHtmlBookmarks(const base::FilePath& path) {
  ReadResult result;
  result.source = u"HTML Bookmarks";
  const auto kind = foundation::BrowserImportKind::HtmlBookmarks;
  std::string bytes;
  if (!base::ReadFileToStringWithMaxSize(
          path, &bytes, foundation::browser_import_max_bytes(kind))) {
    result.error =
        "myArc couldn't read this file, or it's too large to be a bookmarks "
        "file.";
    return result;
  }
  auto export_data = foundation::new_browser_export();
  const std::string space =
      path.BaseName().RemoveFinalExtension().AsUTF8Unsafe();
  if (!foundation::add_browser_bookmarks(*export_data, kind, space,
                                         Bytes(bytes))) {
    result.error = base::StrCat(
        {"This file can't be imported. ",
         std::string(foundation::arc_export_summary(*export_data).error)});
    return result;
  }
  WorkspaceService::CanonicalizeArcExport(*export_data);
  result.export_data = std::move(export_data);
  result.content_hash = base::HexEncodeLower(crypto::hash::Sha256(bytes));
  return result;
}

// The picker's row for one browser: what its export holds.
ImportBrowser Describe(foundation::BrowserImportKind kind,
                       std::u16string name,
                       const ReadResult& read,
                       std::vector<std::u16string> profiles) {
  ImportBrowser browser{kind, std::move(name), {}, {}};
  if (!read.export_data) {
    browser.summary = u"Couldn't read its bookmarks";
    browser.items.emplace_back(u"Bookmarks", u"Unreadable");
    return browser;
  }
  const auto summary = foundation::arc_export_summary(**read.export_data);
  const bool arc = kind == foundation::BrowserImportKind::Arc;
  const size_t profile_count = arc || read.dia ? summary.profiles
                                               : profiles.size();
  std::vector<std::u16string> parts;
  if (profile_count > 1) {
    parts.push_back(Count(profile_count, u"Profile", u"Profiles"));
  }
  if (arc && summary.spaces) {
    parts.push_back(Count(summary.spaces, u"Space", u"Spaces"));
  }
  if (summary.favorites) {
    parts.push_back(Count(summary.favorites, u"Favorite", u"Favorites"));
  }
  if (!arc && summary.folders) {
    parts.push_back(Count(summary.folders, u"folder", u"folders"));
  }
  if (summary.pins && parts.size() < 3) {
    parts.push_back(arc ? base::StrCat({base::NumberToString16(summary.pins),
                                        u" pinned"})
                        : Count(summary.pins, u"bookmark", u"bookmarks"));
  }
  for (size_t i = 0; i < parts.size() && i < 3; ++i) {
    browser.summary += (i ? u" \u00B7 " : u"") + parts[i];
  }
  if (browser.summary.empty()) {
    browser.summary = u"No bookmarks found";
  }
  if (arc) {
    browser.items.emplace_back(u"Spaces & themes",
                               Count(summary.spaces, u"Space", u"Spaces"));
    browser.items.emplace_back(
        u"Favorites", Count(summary.favorites, u"Favorite", u"Favorites"));
    browser.items.emplace_back(
        u"Pinned tabs & folders",
        base::StrCat({Count(summary.pins, u"pin", u"pins"), u", ",
                      Count(summary.folders, u"folder", u"folders")}));
    if (summary.profiles > 1) {
      browser.items.emplace_back(
          u"Profiles", Count(summary.profiles, u"Profile", u"Profiles"));
    }
    return browser;
  }
  browser.items.emplace_back(
      u"Bookmarks bar \u2192 Favorites",
      Count(summary.favorites, u"Favorite", u"Favorites"));
  browser.items.emplace_back(u"Bookmark folders \u2192 Pinned folders",
                             Count(summary.folders, u"folder", u"folders"));
  browser.items.emplace_back(u"Bookmarks \u2192 Pinned tabs",
                             Count(summary.pins, u"pinned tab", u"pinned tabs"));
  if (profiles.size() > 1) {
    browser.items.emplace_back(u"Profiles \u2192 Spaces", Join(profiles));
  }
  return browser;
}

// Worker sequence: every browser found and what it holds.
std::vector<ImportBrowser> DetectBrowsers() {
  const auto found =
      foundation::browser_import_sources(base::GetHomeDir().AsUTF8Unsafe());
  const std::vector<foundation::BrowserImportSource> sources(found.begin(),
                                                             found.end());
  std::vector<ImportBrowser> browsers;
  for (size_t i = 0; i < sources.size(); ++i) {
    const auto kind = sources[i].kind;
    if (i && sources[i - 1].kind == kind) {
      continue;
    }
    std::vector<std::u16string> profiles;
    for (const auto& source : sources) {
      if (source.kind == kind) {
        profiles.push_back(Utf16(source.space));
      }
    }
    std::u16string name = Utf16(sources[i].name);
    if (kind == foundation::BrowserImportKind::Arc) {
      browsers.push_back(Describe(
          kind, std::move(name),
          ReadExport(base::FilePath(std::string(sources[i].path))),
          std::move(profiles)));
    } else if (kind == foundation::BrowserImportKind::Dia) {
      browsers.push_back(Describe(kind, std::move(name),
                                  ReadDiaBookmarksExport(),
                                  std::move(profiles)));
    } else {
      browsers.push_back(Describe(kind, std::move(name),
                                  ReadBrowserSources(kind, sources),
                                  std::move(profiles)));
    }
  }
  return browsers;
}

// Begin, for the picker: no second preview.
void BeginDirect(base::WeakPtr<Profile> profile,
                 gfx::NativeWindow parent,
                 scoped_refptr<Outcome> outcome,
                 ReadResult read) {
  read.direct = true;
  Begin(std::move(profile), parent, /*inactive=*/false, std::move(outcome),
        Confirmed(), std::move(read));
}

// Owns itself while the HTML bookmarks file picker is up.
class HtmlPicker : public ui::SelectFileDialog::Listener {
 public:
  HtmlPicker(Profile& profile,
             gfx::NativeWindow parent,
             scoped_refptr<Outcome> outcome)
      : profile_(profile.GetWeakPtr()),
        parent_(parent),
        outcome_(std::move(outcome)) {}
  HtmlPicker(const HtmlPicker&) = delete;
  HtmlPicker& operator=(const HtmlPicker&) = delete;
  ~HtmlPicker() override { dialog_->ListenerDestroyed(); }

  void Open() {
    dialog_ = ui::SelectFileDialog::Create(
        this, std::make_unique<ChromeSelectFilePolicy>(nullptr));
    ui::SelectFileDialog::FileTypeInfo types;
    types.extensions = {{FILE_PATH_LITERAL("html"), FILE_PATH_LITERAL("htm")}};
    types.include_all_files = true;
    dialog_->SelectFile(ui::SelectFileDialog::SELECT_OPEN_FILE,
                        u"Import HTML Bookmarks", base::FilePath(), &types, 1,
                        base::FilePath::StringType(), parent_);
  }

  // ui::SelectFileDialog::Listener:
  void FileSelected(const ui::SelectedFileInfo& file, int index) override {
    base::ThreadPool::PostTaskAndReplyWithResult(
        FROM_HERE, {base::MayBlock(), base::TaskPriority::USER_VISIBLE},
        base::BindOnce(&ReadHtmlBookmarks, file.path()),
        base::BindOnce(&BeginDirect, profile_, parent_, outcome_));
    delete this;
  }
  void FileSelectionCanceled() override { delete this; }

 private:
  const base::WeakPtr<Profile> profile_;
  const gfx::NativeWindow parent_;
  const scoped_refptr<Outcome> outcome_;
  scoped_refptr<ui::SelectFileDialog> dialog_;
};

}  // namespace

void DetectImportBrowsers(
    base::OnceCallback<void(std::vector<ImportBrowser>)> callback) {
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, {base::MayBlock(), base::TaskPriority::USER_VISIBLE},
      base::BindOnce(&DetectBrowsers), std::move(callback));
}

void ImportFromBrowser(Profile& profile,
                       gfx::NativeWindow parent,
                       foundation::BrowserImportKind kind,
                       ArcImportDone done,
                       base::OnceClosure report_closed) {
  scoped_refptr<Outcome> outcome =
      MakeOutcome(std::move(done), std::move(report_closed));
  const base::TaskTraits traits(base::MayBlock(),
                                base::TaskPriority::USER_BLOCKING);
  auto begin = base::BindOnce(&BeginDirect, profile.GetWeakPtr(), parent,
                              outcome);
  switch (kind) {
    case foundation::BrowserImportKind::Arc:
      base::ThreadPool::PostTaskAndReplyWithResult(
          FROM_HERE, traits, base::BindOnce([] {
            const base::FilePath file = ArcSidebarFile();
            return file.empty() ? ReadResult() : ReadExport(file);
          }),
          base::BindOnce(
              [](base::WeakPtr<Profile> profile, gfx::NativeWindow parent,
                 scoped_refptr<Outcome> outcome, ReadResult read) {
                if (!read.export_data && read.error.empty()) {
                  // Gone since the picker looked: offer the file picker.
                  OnArcDataFound(std::move(profile), parent, std::move(outcome),
                                 base::FilePath());
                  return;
                }
                BeginDirect(std::move(profile), parent, std::move(outcome),
                            std::move(read));
              },
              profile.GetWeakPtr(), parent, outcome));
      return;
    case foundation::BrowserImportKind::Dia:
      base::ThreadPool::PostTaskAndReplyWithResult(
          FROM_HERE, traits, base::BindOnce(&ReadDiaExport), std::move(begin));
      return;
    case foundation::BrowserImportKind::HtmlBookmarks:
      (new HtmlPicker(profile, parent, std::move(outcome)))->Open();
      return;
    default:
      base::ThreadPool::PostTaskAndReplyWithResult(
          FROM_HERE, traits, base::BindOnce(&ReadBrowserExport, kind),
          std::move(begin));
      return;
  }
}

void ImportFromArc(Profile& profile,
                   gfx::NativeWindow parent,
                   ArcImportDone done,
                   base::OnceClosure report_closed) {
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, {base::MayBlock(), base::TaskPriority::USER_BLOCKING},
      base::BindOnce(&ArcSidebarFile),
      base::BindOnce(&OnArcDataFound, profile.GetWeakPtr(), parent,
                     MakeOutcome(std::move(done), std::move(report_closed))));
}

void ImportFromDia(Profile& profile,
                   gfx::NativeWindow parent,
                   ArcImportDone done,
                   base::OnceClosure report_closed) {
  StartDiaImport(profile.GetWeakPtr(), parent, /*inactive=*/false,
                 MakeOutcome(std::move(done), std::move(report_closed)),
                 Confirmed(), /*bookmarks_only=*/false);
}

void HasArcData(base::OnceCallback<void(bool)> callback) {
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, {base::MayBlock(), base::TaskPriority::USER_BLOCKING},
      base::BindOnce([] { return !ArcSidebarFile().empty(); }),
      std::move(callback));
}

void HasDiaData(base::OnceCallback<void(bool)> callback) {
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, {base::MayBlock(), base::TaskPriority::USER_BLOCKING},
      base::BindOnce([] {
        return !DataDir(foundation::BrowserImportKind::Dia).empty();
      }),
      std::move(callback));
}

void ImportArcFileForCapture(Profile& profile,
                             gfx::NativeWindow parent,
                             const base::FilePath& path,
                             Confirmed confirmed,
                             ArcImportDone done,
                             base::OnceClosure report_closed) {
  Read(profile.GetWeakPtr(), parent, /*inactive=*/true, path,
       MakeOutcome(std::move(done), std::move(report_closed)),
       std::move(confirmed));
}

}  // namespace myarc
