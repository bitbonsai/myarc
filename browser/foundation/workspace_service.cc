#include "myarc/workspace_service.h"

#include <algorithm>
#include <array>
#include <limits>
#include <memory>
#include <unordered_set>
#include <utility>

#include "base/auto_reset.h"
#include "base/containers/span.h"
#include "base/files/file.h"
#include "base/files/file_path_watcher.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/hash/hash.h"
#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/json/string_escape.h"
#include "base/location.h"
#include "base/logging.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/task/bind_post_task.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/thread_pool.h"
#include "base/threading/sequence_local_storage_slot.h"
#include "base/time/time.h"
#include "base/timer/elapsed_timer.h"
#include "base/uuid.h"
#include "base/values.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/common/chrome_constants.h"
#include "components/prefs/pref_service.h"
#include "content/public/browser/browser_thread.h"
#include "myarc/agent_profile.h"
#include "myarc/direct_sync_files.h"
#include "myarc/direct_sync_manager.h"
#include "myarc/icloud_sync_prefs.h"
#include "myarc/onboarding_prefs.h"
#include "myarc/settings_sync.h"
#include "myarc/spaces_index.h"
#include "url/gurl.h"
#include "url/url_constants.h"

namespace myarc {
namespace {

const char kWorkspaceServiceKey = 0;
// Covers the core maximum (1024 saved URLs and 500 archived URLs of 8192
// bytes), including JSON escaping. JSONReader's input and depth limits bound
// its intermediate tree; per-field/count checks below precede allocation of
// owned bridge records.
constexpr size_t kMaxMetadataBytes = 20 * 1024 * 1024;
constexpr size_t kMaxJsonDepth = 8;
// Auto Archive's default "Archive tabs after", which files leave unwritten.
constexpr uint64_t kDefaultArchiveIntervalSecs = 12 * 60 * 60;
constexpr base::TimeDelta kFolderSyncDebounce = base::Seconds(5);
// Long enough for a burst of clicks, or for all that a new device is sent.
constexpr base::TimeDelta kDirectSyncDebounce = base::Seconds(1);
// How long a merge waits for another device's of the same changes: its
// debounce, and the way here.
constexpr base::TimeDelta kDirectSyncYield = base::Seconds(5);
// How long a device that just joined waits for the others' settings.
constexpr base::TimeDelta kJoinSettingsWait = base::Seconds(20);
// Unmerged documents from other devices held at once, each up to 8 MiB.
constexpr size_t kMaxRemoteDocuments = 16;
// Direct Sync has one mirror per Profile, so its ID only has to be valid.
constexpr char kDirectSyncMirrorId[] = "00000000-0000-4000-8000-000000000001";
scoped_refptr<base::SequencedTaskRunner> WorkspaceIoRunner() {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  // Serialize unload/final-write/reload even after the old service is gone.
  // Sequence-local ownership also avoids retaining a dead test ThreadPool.
  static base::SequenceLocalStorageSlot<
      scoped_refptr<base::SequencedTaskRunner>>
      slot;
  auto& runner = slot.GetOrCreateValue();
  if (!runner) {
    runner = base::ThreadPool::CreateSequencedTaskRunner(
        {base::MayBlock(), base::TaskPriority::USER_VISIBLE,
         base::TaskShutdownBehavior::BLOCK_SHUTDOWN});
  }
  return runner;
}

foundation::MutationResult Failure(std::string_view error) {
  return {false, 0, rust::String(error.data(), error.size())};
}

bool ReadId(const base::DictValue& dict, std::string_view key, uint64_t& id) {
  const auto* text = dict.FindString(key);
  return text && text->size() <= 20 && base::StringToUint64(*text, &id) &&
         base::NumberToString(id) == *text;
}

internal::MetadataResult InvalidMetadata(bool damaged = true) {
  return {std::nullopt,
          "Workspace metadata is corrupt, unsupported or exceeds limits. "
          "File preserved. Recover it or move it aside, then retry loading.",
          damaged};
}

internal::MetadataResult ReadMetadataFile(const base::FilePath& path) {
  base::File file(path, base::File::FLAG_OPEN | base::File::FLAG_READ);
  if (!file.IsValid()) {
    if (file.error_details() == base::File::FILE_ERROR_NOT_FOUND) {
      return {};  // First run, not a failed decode.
    }
    return {
        std::nullopt,
        "Cannot open workspace metadata. Check permissions and retry loading."};
  }
  const int64_t size = file.GetLength();
  if (size < 0 || static_cast<uint64_t>(size) > kMaxMetadataBytes) {
    return InvalidMetadata();
  }
  std::string json(static_cast<size_t>(size), '\0');
  std::array<uint8_t, 1> trailing;
  if (!file.ReadAtCurrentPosAndCheck(base::as_writable_byte_span(json)) ||
      file.ReadAtCurrentPos(trailing) != 0) {
    return {std::nullopt,
            "Workspace metadata read failed or changed while "
            "reading. Retry loading."};
  }
  auto result = internal::DecodeWorkspaceMetadata(json);
  if (result.snapshot) {
    // Validate workspace invariants (unique IDs, valid Space/window ownership)
    // before accepting the candidate so logically corrupt JSON falls back to .bak.
    auto probe = foundation::new_workspace();
    if (!foundation::restore_snapshot(*probe, *result.snapshot).ok) {
      return InvalidMetadata();
    }
  }
  return result;
}

rust::Str PathStr(const std::string& path) {
  return rust::Str(path.data(), path.size());
}

std::string BytesToString(const rust::Vec<uint8_t>& bytes) {
  return std::string(bytes.begin(), bytes.end());
}

rust::Slice<const uint8_t> ByteSlice(std::string_view text) {
  return rust::Slice<const uint8_t>(
      reinterpret_cast<const uint8_t*>(text.data()), text.size());
}

// Blocking: flushes the saved file and its directory to the disk.
void SyncMetadata(const base::FilePath& path) {
  const std::string text = path.AsUTF8Unsafe();
  const rust::String error = foundation::sync_workspace_file(PathStr(text));
  LOG_IF(ERROR, !error.empty())
      << "Workspace metadata flush failed: " << std::string(error)
      << ". The file is saved but a power loss may lose recent changes.";
}

// GURL is the parser at both untrusted restore and saved-URL mutation
// boundaries.
std::optional<std::string> CanonicalUrl(std::string_view text) {
  if (text.size() > foundation::bridge_limits().url_bytes)
    return std::nullopt;
  const GURL url(text);
  if (!url.is_valid() || url.has_username() || url.has_password() ||
      !(url.SchemeIsHTTPOrHTTPS() || url.spec() == "about:blank") ||
      url.spec().size() > foundation::bridge_limits().url_bytes)
    return std::nullopt;
  return url.spec();
}

std::optional<std::string> CanonicalPinUrl(std::string_view text) {
  if (auto web = CanonicalUrl(text))
    return web;
  if (text.size() > foundation::bridge_limits().url_bytes ||
      !base::IsStringUTF8(text))
    return std::nullopt;
  const GURL url(text);
  if (!url.is_valid() || !url.SchemeIs(url::kJavaScriptScheme))
    return std::nullopt;
  const std::string& spec = url.spec();
  if (spec.size() > foundation::bridge_limits().url_bytes)
    return std::nullopt;
  constexpr std::string_view kPrefix = "javascript:";
  if (!spec.starts_with(kPrefix))
    return std::nullopt;
  const std::string_view body = std::string_view(spec).substr(kPrefix.size());
  if (base::TrimWhitespaceASCII(body, base::TRIM_ALL).empty())
    return std::nullopt;
  for (unsigned char ch : spec) {
    if (ch < 0x20 || ch == 0x7f)
      return std::nullopt;
  }
  return spec;
}

bool BoundedText(std::string_view text, size_t limit) {
  return text.size() <= limit && base::IsStringUTF8(text);
}

// Wall-clock seconds for Archived Tabs; a time before 1970 reads as 0 and
// base::Time::Max() as the largest value.
uint64_t Secs(base::Time time) {
  if (time.is_max())
    return std::numeric_limits<uint64_t>::max();
  const time_t secs = time.is_null() ? 0 : time.ToTimeT();
  return secs > 0 ? static_cast<uint64_t>(secs) : 0;
}

uint64_t NowSecs() {
  return Secs(base::Time::Now());
}

}  // namespace

namespace internal {

bool CanonicalizeUrls(foundation::StateSnapshot& snapshot) {
  const auto limits = foundation::bridge_limits();
  if (snapshot.spaces.size() > limits.spaces ||
      snapshot.items.size() > limits.items ||
      snapshot.windows.size() > limits.windows) {
    return false;
  }
  for (auto& item : snapshot.items) {
    if (!item.has_url) {
      if (!item.canonical_url.empty())
        return false;
      continue;
    }
    const bool is_agent_space =
        item.placement == foundation::PlacementKind::Pin &&
        std::ranges::any_of(snapshot.spaces, [&](const auto& space) {
          return space.id == item.owner_id && space.agent;
        });
    const std::string_view raw(item.canonical_url.data(),
                               item.canonical_url.size());
    auto url =
        (item.placement == foundation::PlacementKind::Pin && !is_agent_space)
            ? CanonicalPinUrl(raw)
            : CanonicalUrl(raw);
    if (!url)
      return false;
    item.canonical_url = *url;
  }
  // A bad Archived Tab is dropped rather than failing the snapshot; only the
  // newest entries within the limit stay.
  rust::Vec<foundation::ArchivedTabRecord> archived;
  const size_t skip = snapshot.archived.size() > limits.archived_tabs
                          ? snapshot.archived.size() - limits.archived_tabs
                          : 0;
  for (size_t i = skip; i < snapshot.archived.size(); ++i) {
    auto& tab = snapshot.archived[i];
    auto url = CanonicalUrl(std::string_view(tab.url.data(), tab.url.size()));
    if (!url)
      continue;
    tab.url = *url;
    archived.push_back(std::move(tab));
  }
  snapshot.archived = std::move(archived);
  return true;
}

std::optional<std::string> EncodeWorkspaceMetadata(
    const foundation::StateSnapshot& snapshot) {
  // Serialize directly into a single buffer instead of building a base::Value
  // tree (which allocates thousands of heap nodes for large workspaces).
  std::string out;
  out.reserve(512 + snapshot.spaces.size() * 128 +
              snapshot.items.size() * 160 + snapshot.archived.size() * 128 +
              snapshot.folders.size() * 96);

  const auto append_uint = [&out](uint64_t value) {
    out.append(base::NumberToString(value));
  };
  const auto append_int = [&out](int value) {
    out.append(base::NumberToString(value));
  };
  const auto append_str = [&out](std::string_view value) {
    base::EscapeJSONString(value, /*put_in_quotes=*/true, &out);
  };
  const auto append_rstr = [&append_str](const rust::String& value) {
    append_str(std::string_view(value.data(), value.size()));
  };
  const auto append_quoted_uint = [&out, &append_uint](uint64_t value) {
    out.push_back('"');
    append_uint(value);
    out.push_back('"');
  };

  out.append("{\"version\":");
  append_int(static_cast<int>(snapshot.version));
  out.append(",\"profile_id\":");
  append_quoted_uint(snapshot.profile_id);
  out.append(",\"next_space_id\":");
  append_quoted_uint(snapshot.next_space_id);
  out.append(",\"next_item_id\":");
  append_quoted_uint(snapshot.next_item_id);
  out.append(",\"next_window_id\":");
  append_quoted_uint(snapshot.next_window_id);

  out.append(",\"spaces\":[");
  for (size_t i = 0; i < snapshot.spaces.size(); ++i) {
    const auto& space = snapshot.spaces[i];
    if (i > 0) {
      out.push_back(',');
    }
    out.append("{\"id\":");
    append_quoted_uint(space.id);
    out.append(",\"profile_id\":");
    append_quoted_uint(space.profile_id);
    out.append(",\"name\":");
    append_rstr(space.name);
    // Builds without Space icons reject the keys, so write them only when set.
    if (space.icon_kind != foundation::SpaceIconKind::Unset) {
      out.append(",\"icon_kind\":");
      append_int(static_cast<int>(space.icon_kind));
      out.append(",\"icon\":");
      append_rstr(space.icon);
    }
    // Likewise for themes, including the gradient stop, grain and angle only
    // when set, so older builds read the file unchanged.
    if (space.theme.set) {
      out.append(",\"theme_color\":");
      append_int(static_cast<int>(space.theme.color));
      out.append(",\"theme_opacity\":");
      append_int(static_cast<int>(space.theme.opacity));
      if (space.theme.color_2_set) {
        out.append(",\"theme_color_2\":");
        append_int(static_cast<int>(space.theme.color_2));
      }
      if (space.theme.grain) {
        out.append(",\"theme_grain\":");
        append_int(static_cast<int>(space.theme.grain));
      }
      if (space.theme.angle_set) {
        out.append(",\"theme_angle\":");
        append_int(static_cast<int>(space.theme.angle));
      }
    }
    // And for the agent Space's mark.
    if (space.agent) {
      out.append(",\"agent\":true");
    }
    out.push_back('}');
  }
  out.push_back(']');

  out.append(",\"items\":[");
  for (size_t i = 0; i < snapshot.items.size(); ++i) {
    const auto& item = snapshot.items[i];
    if (i > 0) {
      out.push_back(',');
    }
    out.append("{\"id\":");
    append_quoted_uint(item.id);
    out.append(",\"placement\":");
    append_int(static_cast<int>(item.placement));
    out.append(",\"owner_id\":");
    append_quoted_uint(item.owner_id);
    out.append(",\"has_url\":");
    out.append(item.has_url ? "true" : "false");
    out.append(",\"canonical_url\":");
    append_rstr(item.canonical_url);
    // Builds without saved titles reject the key, so write it only when set.
    if (!item.title.empty()) {
      out.append(",\"title\":");
      append_rstr(item.title);
    }
    // Builds without renames reject the key too.
    if (!item.name.empty()) {
      out.append(",\"name\":");
      append_rstr(item.name);
    }
    if (item.unread_badge_mode == foundation::UnreadBadgeMode::Dot)
      out.append(",\"unread_badge_mode\":\"dot\"");
    else if (item.unread_badge_mode == foundation::UnreadBadgeMode::Off)
      out.append(",\"unread_badge_mode\":\"off\"");
    // Builds without Auto Archive reject the key; saved items never carry it.
    if (item.last_viewed_secs) {
      out.append(",\"viewed_secs\":");
      append_quoted_uint(item.last_viewed_secs);
    }
    out.push_back('}');
  }
  out.push_back(']');

  out.append(",\"windows\":[");
  for (size_t i = 0; i < snapshot.windows.size(); ++i) {
    const auto& window = snapshot.windows[i];
    if (i > 0) {
      out.push_back(',');
    }
    out.append("{\"id\":");
    append_quoted_uint(window.id);
    out.append(",\"space_id\":");
    append_quoted_uint(window.space_id);
    out.append(",\"selected_item_id\":");
    append_quoted_uint(window.selected_item_id);
    out.push_back('}');
  }
  out.push_back(']');

  // Builds without Archived Tabs reject the key, so write it only when set.
  if (!snapshot.archived.empty()) {
    out.append(",\"archived\":[");
    for (size_t i = 0; i < snapshot.archived.size(); ++i) {
      const auto& tab = snapshot.archived[i];
      if (i > 0) {
        out.push_back(',');
      }
      out.append("{\"id\":");
      append_quoted_uint(tab.id);
      out.append(",\"space_id\":");
      append_quoted_uint(tab.space_id);
      out.append(",\"url\":");
      append_rstr(tab.url);
      out.append(",\"title\":");
      append_rstr(tab.title);
      out.append(",\"archived_secs\":");
      append_quoted_uint(tab.archived_secs);
      out.push_back('}');
    }
    out.push_back(']');
  }

  // Older builds ignore folders, which then show their Pins ungrouped; write
  // the keys only when there are folders.
  if (!snapshot.folders.empty()) {
    out.append(",\"folders\":[");
    for (size_t i = 0; i < snapshot.folders.size(); ++i) {
      const auto& folder = snapshot.folders[i];
      if (i > 0) {
        out.push_back(',');
      }
      out.append("{\"id\":");
      append_quoted_uint(folder.id);
      out.append(",\"space_id\":");
      append_quoted_uint(folder.space_id);
      if (folder.parent_id) {
        out.append(",\"parent_id\":");
        append_quoted_uint(folder.parent_id);
      }
      out.append(",\"name\":");
      append_rstr(folder.name);
      out.append(",\"open\":");
      out.append(folder.open ? "true" : "false");
      out.append(",\"items\":[");
      for (size_t j = 0; j < folder.items.size(); ++j) {
        if (j > 0) {
          out.push_back(',');
        }
        append_quoted_uint(folder.items[j]);
      }
      out.append("]}");
    }
    out.append("],\"next_folder_id\":");
    append_quoted_uint(snapshot.next_folder_id);
  }

  // Older builds ignore splits, which then show their tabs as normal rows;
  // write the key only when there are splits.
  if (!snapshot.splits.empty()) {
    out.append(",\"splits\":[");
    for (size_t i = 0; i < snapshot.splits.size(); ++i) {
      const auto& split = snapshot.splits[i];
      if (i > 0) {
        out.push_back(',');
      }
      out.append("{\"left\":");
      append_quoted_uint(split.left);
      out.append(",\"right\":");
      append_quoted_uint(split.right);
      out.push_back('}');
    }
    out.push_back(']');
  }

  // Builds without Auto Archive reject the key, so write it only when set.
  if (snapshot.open_secs) {
    out.append(",\"open_secs\":");
    append_quoted_uint(snapshot.open_secs);
  }
  // Builds without the archive timer reject the key, so write it only when it
  // is not the 12-hour default.
  if (snapshot.archive_interval_secs != kDefaultArchiveIntervalSecs) {
    out.append(",\"archive_interval_secs\":");
    append_quoted_uint(snapshot.archive_interval_secs);
  }
  // Only a fresh workspace whose tour hasn't ended carries it, so write it
  // only then, as the older keys above are.
  if (snapshot.quick_start_pending) {
    out.append(",\"quick_start_pending\":true");
  }
  out.push_back('}');

  if (out.size() <= kMaxMetadataBytes) {
    return out;
  }
  return std::nullopt;
}

MetadataResult DecodeWorkspaceMetadata(std::string_view json) {
  if (json.size() > kMaxMetadataBytes || !base::IsStringUTF8(json)) {
    return InvalidMetadata();
  }
  auto root =
      base::JSONReader::ReadDict(json, base::JSON_PARSE_RFC, kMaxJsonDepth);
  const auto limits = foundation::bridge_limits();
  // Unknown keys are ignored at every level, so a newer build can add
  // optional fields without breaking older ones. A change an older build must
  // not ignore needs a new version.
  if (!root) {
    return InvalidMetadata();
  }
  // A file a newer build wrote is not damaged; never replace it with the
  // backup.
  if (const auto version = root->FindInt("version");
      version != static_cast<int>(limits.version)) {
    return InvalidMetadata(/*damaged=*/!version.has_value());
  }
  const auto* spaces = root->FindList("spaces");
  const auto* items = root->FindList("items");
  const auto* windows = root->FindList("windows");
  // Files written before Archived Tabs existed have no "archived" key. A bad
  // archive never fails the file: it is a convenience, the rest is not.
  const auto* archived_value = root->Find("archived");
  const auto* archived = archived_value ? archived_value->GetIfList() : nullptr;
  // Nor does a bad Auto Archive clock (or one from before Auto Archive): it
  // reads as zero, and the next pass restamps every view, so nothing archives
  // early.
  const bool has_open_secs = root->contains("open_secs");
  // A bad archive timer reads as the default; Rust restore does the same for
  // any value that is not one of the four choices.
  const bool has_interval = root->contains("archive_interval_secs");
  if (!spaces || spaces->size() > limits.spaces || !items ||
      items->size() > limits.items || !windows ||
      windows->size() > limits.windows) {
    return InvalidMetadata();
  }
  foundation::StateSnapshot snapshot;
  snapshot.version = limits.version;
  if (!ReadId(*root, "profile_id", snapshot.profile_id) ||
      !ReadId(*root, "next_space_id", snapshot.next_space_id) ||
      !ReadId(*root, "next_item_id", snapshot.next_item_id) ||
      !ReadId(*root, "next_window_id", snapshot.next_window_id)) {
    return InvalidMetadata();
  }
  if (has_open_secs && !ReadId(*root, "open_secs", snapshot.open_secs))
    snapshot.open_secs = 0;
  if (has_interval && !ReadId(*root, "archive_interval_secs",
                              snapshot.archive_interval_secs)) {
    snapshot.archive_interval_secs = 0;
  }
  // Files from before the quick start page, or a bad value, read as done, so
  // an existing workspace never opens it.
  snapshot.quick_start_pending =
      root->FindBool("quick_start_pending").value_or(false);
  for (const auto& value : *spaces) {
    const auto* record = value.GetIfDict();
    foundation::SpaceRecord space;
    const auto* name = record ? record->FindString("name") : nullptr;
    if (!record || !name || !BoundedText(*name, limits.name_bytes) ||
        !ReadId(*record, "id", space.id) ||
        !ReadId(*record, "profile_id", space.profile_id)) {
      return InvalidMetadata();
    }
    space.name = *name;
    // Files written before Space icons have neither key. A bad icon reads as
    // none rather than failing the file: it is cosmetic, and Rust restore
    // drops one it rejects the same way.
    const auto icon_kind = record->FindInt("icon_kind");
    const auto* icon = record->FindString("icon");
    space.icon_kind = foundation::SpaceIconKind::Unset;
    if (icon_kind && icon && BoundedText(*icon, limits.icon_bytes) &&
        (*icon_kind == static_cast<int>(foundation::SpaceIconKind::Emoji) ||
         *icon_kind == static_cast<int>(foundation::SpaceIconKind::Named))) {
      space.icon_kind = static_cast<foundation::SpaceIconKind>(*icon_kind);
      space.icon = *icon;
    }
    // Files written before themes have no theme keys; a bad theme reads as
    // none, like a bad icon.
    const auto theme_color = record->FindInt("theme_color");
    const auto theme_opacity = record->FindInt("theme_opacity");
    space.theme = {};
    if (theme_color && theme_opacity && *theme_color >= 0 &&
        *theme_color <= 0xFFFFFF && *theme_opacity >= 0 &&
        *theme_opacity <= 100) {
      space.theme = {.set = true,
                     .color = static_cast<uint32_t>(*theme_color),
                     .opacity = static_cast<uint8_t>(*theme_opacity)};
      // The gradient stop, grain and angle are optional and cosmetic: a bad
      // value reads as unset, like a bad theme, rather than failing the file.
      const auto theme_color_2 = record->FindInt("theme_color_2");
      if (theme_color_2 && *theme_color_2 >= 0 && *theme_color_2 <= 0xFFFFFF) {
        space.theme.color_2_set = true;
        space.theme.color_2 = static_cast<uint32_t>(*theme_color_2);
      }
      const auto theme_grain = record->FindInt("theme_grain");
      if (theme_grain && *theme_grain > 0 && *theme_grain <= 100) {
        space.theme.grain = static_cast<uint8_t>(*theme_grain);
      }
      const auto theme_angle = record->FindInt("theme_angle");
      if (theme_angle && *theme_angle >= 0 && *theme_angle < 360) {
        space.theme.angle_set = true;
        space.theme.angle = static_cast<uint16_t>(*theme_angle);
      }
    }
    // Files written before the agent Space have no "agent" key. Rust restore
    // keeps the first mark per Profile.
    space.agent = record->FindBool("agent").value_or(false);
    snapshot.spaces.push_back(std::move(space));
  }
  for (const auto& value : *items) {
    const auto* record = value.GetIfDict();
    // Files written before saved titles or Auto Archive existed have no
    // "title" or "viewed_secs" key.
    if (!record) {
      return InvalidMetadata();
    }
    const auto kind = record->FindInt("placement");
    const auto has_url = record->FindBool("has_url");
    const auto* url = record->FindString("canonical_url");
    const auto* title = record->FindString("title");
    const bool viewed = record->contains("viewed_secs");
    foundation::ItemRecord item;
    const auto* mode = record->FindString("unread_badge_mode");
    item.unread_badge_mode = foundation::UnreadBadgeMode::Count;
    if (mode && *mode == "dot")
      item.unread_badge_mode = foundation::UnreadBadgeMode::Dot;
    else if (mode && *mode == "off")
      item.unread_badge_mode = foundation::UnreadBadgeMode::Off;
    if ((record->contains("title") && !title) ||
        (title && !BoundedText(*title, limits.title_bytes)) || !kind ||
        *kind < static_cast<int>(foundation::PlacementKind::Temporary) ||
        *kind > static_cast<int>(foundation::PlacementKind::Favorite) ||
        !has_url || !url || !BoundedText(*url, limits.url_bytes) ||
        (!*has_url && !url->empty()) || !ReadId(*record, "id", item.id) ||
        !ReadId(*record, "owner_id", item.owner_id)) {
      return InvalidMetadata();
    }
    // A bad view time reads as unrecorded: the next pass restamps it.
    if (viewed && !ReadId(*record, "viewed_secs", item.last_viewed_secs))
      item.last_viewed_secs = 0;
    item.placement = static_cast<foundation::PlacementKind>(*kind);
    item.has_url = *has_url;
    item.canonical_url = *url;
    if (title)
      item.title = *title;
    // A name is cosmetic: a bad one reads as none, as Rust restore does.
    if (const auto* name = record->FindString("name");
        name && BoundedText(*name, limits.title_bytes)) {
      item.name = *name;
    }
    snapshot.items.push_back(std::move(item));
  }
  for (const auto& value : *windows) {
    const auto* record = value.GetIfDict();
    foundation::WindowRecord window;
    if (!record || !ReadId(*record, "id", window.id) ||
        !ReadId(*record, "space_id", window.space_id) ||
        !ReadId(*record, "selected_item_id", window.selected_item_id)) {
      return InvalidMetadata();
    }
    snapshot.windows.push_back(std::move(window));
  }
  if (archived) {
    // Oldest first, so the newest entries within the limit stay.
    const size_t skip = archived->size() > limits.archived_tabs
                            ? archived->size() - limits.archived_tabs
                            : 0;
    for (size_t i = skip; i < archived->size(); ++i) {
      const auto* record = (*archived)[i].GetIfDict();
      const auto* url = record ? record->FindString("url") : nullptr;
      const auto* title = record ? record->FindString("title") : nullptr;
      foundation::ArchivedTabRecord tab;
      if (!record || !url ||
          !BoundedText(*url, limits.url_bytes) || !title ||
          !BoundedText(*title, limits.title_bytes) ||
          !ReadId(*record, "id", tab.id) ||
          !ReadId(*record, "space_id", tab.space_id) ||
          !ReadId(*record, "archived_secs", tab.archived_secs)) {
        continue;
      }
      tab.url = *url;
      tab.title = *title;
      snapshot.archived.push_back(std::move(tab));
    }
  }
  // Files written before folders have none. A bad folder or entry is dropped
  // rather than failing the file, and its Pins show ungrouped; Rust restore
  // drops what this misses.
  snapshot.next_folder_id = 1;
  if (const auto* folders = root->FindList("folders")) {
    if (!ReadId(*root, "next_folder_id", snapshot.next_folder_id))
      snapshot.next_folder_id = 1;
    for (const auto& value : *folders) {
      if (snapshot.folders.size() >= limits.folders)
        break;
      const auto* record = value.GetIfDict();
      const auto* name = record ? record->FindString("name") : nullptr;
      const auto* entries = record ? record->FindList("items") : nullptr;
      foundation::FolderRecord folder;
      if (!record || !name || !BoundedText(*name, limits.name_bytes) ||
          !entries || entries->size() > limits.items ||
          !ReadId(*record, "id", folder.id) ||
          !ReadId(*record, "space_id", folder.space_id)) {
        continue;
      }
      folder.name = *name;
      folder.open = record->FindBool("open").value_or(true);
      uint64_t parent_id = 0;
      if (ReadId(*record, "parent_id", parent_id)) {
        folder.parent_id = parent_id;
      }
      for (const auto& entry : *entries) {
        uint64_t item = 0;
        const auto* text = entry.GetIfString();
        if (text && base::StringToUint64(*text, &item) && item)
          folder.items.push_back(item);
      }
      snapshot.folders.push_back(std::move(folder));
    }
  }
  // Files written before Split View have none. A bad split is dropped and its
  // tabs show as normal rows; Rust restore drops what this misses.
  if (const auto* splits = root->FindList("splits")) {
    for (const auto& value : *splits) {
      if (snapshot.splits.size() >= limits.splits)
        break;
      const auto* record = value.GetIfDict();
      foundation::SplitRecord split;
      if (record && ReadId(*record, "left", split.left) &&
          ReadId(*record, "right", split.right)) {
        snapshot.splits.push_back(split);
      }
    }
  }
  if (!CanonicalizeUrls(snapshot))
    return InvalidMetadata();
  return {std::move(snapshot), {}};
}

MetadataResult ReadWorkspaceMetadata(const base::FilePath& path) {
  auto result = ReadMetadataFile(path);
  const bool missing = !result.snapshot && result.error.empty();
  if (!result.damaged && !missing) {
    return result;
  }
  const std::string text = path.AsUTF8Unsafe();
  const base::FilePath backup = base::FilePath::FromUTF8Unsafe(
      std::string(foundation::workspace_backup_path(PathStr(text))));
  auto from_backup = ReadMetadataFile(backup);
  if (!from_backup.snapshot) {
    // First run, or a damaged backup too: either way leave both files alone.
    return missing ? from_backup : result;
  }
  if (missing) {
    LOG(WARNING) << "Workspace file " << path << " is missing; loaded its "
                 << "backup " << backup << ".";
  } else {
    // A later save would make the damaged file the backup, so move it first.
    const std::string aside =
        std::string(foundation::set_aside_workspace_file(PathStr(text)));
    if (aside.empty()) {
      LOG(ERROR) << "Workspace file " << path << " is damaged and could not "
                 << "be moved aside; its backup was not loaded.";
      return result;
    }
    LOG(WARNING) << "Workspace file " << path << " is damaged; loaded the "
                 << "last good copy " << backup << " and kept the damaged "
                 << "file as " << aside << ".";
  }
  const std::string dir = path.DirName().AsUTF8Unsafe();
  foundation::forget_sync_base(PathStr(dir));
  from_backup.from_backup = true;
  return from_backup;
}

}  // namespace internal

WorkspaceService& WorkspaceService::ForProfile(Profile& profile) {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  auto* service = static_cast<WorkspaceService*>(
      profile.GetUserData(&kWorkspaceServiceKey));
  if (!service) {
    auto owned =
        std::unique_ptr<WorkspaceService>(new WorkspaceService(profile));
    service = owned.get();
    profile.SetUserData(&kWorkspaceServiceKey, std::move(owned));
    if (!service->ephemeral_) {
      service->StartLoad();
    }
  }
  return *service;
}

WorkspaceService::WorkspaceService(Profile& profile)
    : ephemeral_(profile.IsOffTheRecord() || profile.IsGuestSession() ||
                 profile.IsSystemProfile()),
      profile_(ephemeral_ ? nullptr : &profile),
      profile_dir_(profile.GetBaseName().AsUTF8Unsafe()),
      metadata_path_(ephemeral_ ? base::FilePath()
                                : profile.GetPath().AppendASCII(
                                      "myarc-workspace-v1.json")),
      io_runner_(ephemeral_ ? nullptr : WorkspaceIoRunner()),
      workspace_(foundation::new_workspace()),
      storage_state_(ephemeral_ ? StorageState::kEphemeral
                                : StorageState::kLoading) {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  if (profile_) {
    profile_observation_.Observe(profile_);
  }
}

WorkspaceService::~WorkspaceService() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  shutting_down_ = true;
  // Managed Profiles die in StartTearDown, before ThreadPool::Shutdown.
  FlushForShutdown();
}

void WorkspaceService::OnProfileWillBeDestroyed(Profile* profile) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // This service outlives the Profile's prefs. Saving still works.
  shutting_down_ = true;
  folder_sync_timer_.Stop();
  direct_yield_timer_.Stop();
  local_state_registrar_.Reset();
  profile_registrar_.Reset();
  folder_watcher_.Reset();
  if (!ephemeral_) {
    DirectSyncManager::Get().RemoveService(profile_dir_);
  }
  profile_observation_.Reset();
  profile_ = nullptr;
}

// static
std::string WorkspaceService::EmptyWorkspace() {
  return internal::EncodeWorkspaceMetadata(
             foundation::export_snapshot(*foundation::new_workspace()))
      .value_or(std::string());
}

uint64_t WorkspaceService::replace_generation() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return replace_generation_;
}

uint64_t WorkspaceService::reload_generation() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return reload_generation_;
}

void WorkspaceService::FlushForShutdown() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (ephemeral_ || !CanMutate() || !dirty_) {
    return;
  }
  Save();
  LOG_IF(ERROR, dirty_) << "Final workspace metadata write failed. Keep the "
                           "profile open and retry saving before closing.";
}

WorkspaceService::StorageState WorkspaceService::storage_state() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return storage_state_;
}

std::string WorkspaceService::storage_error() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return storage_error_;
}

base::CallbackListSubscription WorkspaceService::Subscribe(
    base::RepeatingClosure callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return changed_.Add(std::move(callback));
}

bool WorkspaceService::CanMutate() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return storage_state_ != StorageState::kLoading &&
         storage_state_ != StorageState::kLoadError;
}

void WorkspaceService::StartLoad() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  storage_state_ = StorageState::kLoading;
  storage_error_.clear();
  if (!io_runner_->PostTaskAndReplyWithResult(
          FROM_HERE,
          base::BindOnce(&internal::ReadWorkspaceMetadata, metadata_path_),
          base::BindOnce(&WorkspaceService::OnLoaded,
                         weak_factory_.GetWeakPtr()))) {
    storage_state_ = StorageState::kLoadError;
    storage_error_ = "Workspace load could not be scheduled. Retry loading.";
  }
}

void WorkspaceService::WhenLoaded(base::OnceClosure done) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (storage_state_ == StorageState::kLoading) {
    when_loaded_.push_back(std::move(done));
  } else {
    std::move(done).Run();
  }
}

void WorkspaceService::RetryLoad() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (storage_state_ == StorageState::kLoadError) {
    StartLoad();
    changed_.Notify();
  }
}

void WorkspaceService::OnLoaded(internal::MetadataResult result) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // No workspace file and no backup: a fresh workspace.
  const bool first_run = !result.snapshot && result.error.empty();
  if (result.snapshot) {
    auto restored =
        foundation::restore_snapshot(*workspace_, std::move(*result.snapshot));
    if (!restored.ok) {
      result.error = std::string(restored.error) +
                     ". Metadata preserved. Recover file and retry loading.";
    } else {
      file_exists_ = true;
      if (foundation::prune_archived_tabs(*workspace_, NowSecs()).id) {
        // Entries that expired while the browser was closed leave the file too.
        dirty_ = true;
      }
    }
    // The backup stood in for a damaged or missing file; write it back now.
    if (restored.ok && result.from_backup) {
      dirty_ = true;
    }
  }
  storage_error_ = std::move(result.error);
  storage_state_ =
      storage_error_.empty() ? StorageState::kReady : StorageState::kLoadError;
  if (storage_state_ == StorageState::kReady) {
    // Agents work only in the Agent Profile, whose one Space is the agent
    // Space. A user Profile's agent Space from an older build stays, with its
    // tabs, as an ordinary Space.
    if (IsAgentProfileDir(profile_dir_)) {
      const auto spaces = foundation::export_snapshot(*workspace_).spaces;
      const bool had_agent = std::ranges::any_of(
          spaces, [](const auto& space) { return space.agent; });
      if (foundation::ensure_agent_workspace(*workspace_).ok && !had_agent) {
        dirty_ = true;
      }
    } else if (foundation::release_agent_spaces(*workspace_).id) {
      dirty_ = true;
    }
    // Pre-v2026.12.16 builds rendered unfoldered Space Pins in the top tile
    // grid alongside Favorites. On first load after separating Favorite tiles
    // from Space Pin rows, promote unfoldered Pins to Favorites once for
    // Profiles that have no Favorites yet so existing top tiles stay put.
    if (!ephemeral_ && !IsAgentProfileDir(profile_dir_) &&
        g_browser_process && g_browser_process->local_state()) {
      PrefService& local_state = *g_browser_process->local_state();
      if (!IsLegacyPinTilesMigrated(local_state, profile_dir_)) {
        if (result.snapshot) {
          const auto snapshot = foundation::export_snapshot(*workspace_);
          const bool has_favorites = std::ranges::any_of(
              snapshot.items, [](const auto& item) {
                return item.placement == foundation::PlacementKind::Favorite;
              });
          if (!has_favorites && !snapshot.spaces.empty()) {
            std::unordered_set<uint64_t> foldered;
            for (const auto& folder : snapshot.folders) {
              for (uint64_t id : folder.items) {
                foldered.insert(id);
              }
            }
            const uint64_t profile_id = snapshot.spaces.front().profile_id;
            for (const auto& item : snapshot.items) {
              if (item.placement == foundation::PlacementKind::Pin &&
                  !foldered.contains(item.id) && item.has_url) {
                if (foundation::set_placement(
                        *workspace_, item.id,
                        foundation::PlacementKind::Favorite, profile_id,
                        /*has_url=*/true, std::string(item.canonical_url))
                        .ok) {
                  dirty_ = true;
                }
              }
            }
          }
        }
        MarkLegacyPinTilesMigrated(local_state, profile_dir_);
      }
    }
    Save();
    // Brings the index up to date after edits by an older build or by hand.
    UpdateSpacesIndex();
    DecideOnboardingOnLoad(
        g_browser_process ? g_browser_process->local_state() : nullptr,
        first_run, profile_dir_);
  }
  changed_.Notify();
  auto weak = weak_factory_.GetWeakPtr();
  if (CanMutate()) {
    // Before the callbacks, one of which may be the manager's.
    DirectSyncManager::Get().AddService(*this, profile_dir_);
  }
  // A callback may destroy this service, so run them from a local list.
  for (auto& done : std::exchange(when_loaded_, {})) {
    if (!weak) {
      return;
    }
    std::move(done).Run();
  }
  if (weak && CanMutate()) {
    if (IsDirectSyncEnabled() || IsFolderSyncEnabled()) {
      SyncFolderNow();
    }
  }
}

foundation::MutationResult WorkspaceService::Changed(
    foundation::MutationResult result) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (result.ok) {
    if (!ephemeral_) {
      dirty_ = true;
      if (!SaveSoon()) {
        result = Failure(storage_error_);
      }
      // A tab in an unused Profile's empty Space, or emptying a Profile,
      // changes what the Spaces index lists.
      if (foundation::workspace_unused(*workspace_) != indexed_unused_) {
        UpdateSpacesIndex();
      }
    }
    if (batch_depth_) {
      batch_notify_ = true;
    } else {
      changed_.Notify();
    }
  }
  return result;
}

WorkspaceService::ScopedBatch::ScopedBatch(WorkspaceService& service)
    : service_(service.weak_factory_.GetWeakPtr()) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(service.sequence_checker_);
  ++service.batch_depth_;
}

WorkspaceService::ScopedBatch::~ScopedBatch() {
  if (service_) {
    service_->EndBatch();
  }
}

bool WorkspaceService::SaveSoon() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (batch_depth_) {
    batch_save_ = true;
    return true;
  }
  return storage_state_ != StorageState::kWriteError && Save();
}

void WorkspaceService::EndBatch() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  DCHECK_GT(batch_depth_, 0);
  if (--batch_depth_) {
    return;
  }
  if (std::exchange(batch_save_, false)) {
    SaveSoon();
  }
  if (std::exchange(batch_notify_, false)) {
    changed_.Notify();
  }
}

foundation::MutationResult WorkspaceService::SpacesChanged(
    foundation::MutationResult result) {
  result = Changed(std::move(result));
  if (result.ok) {
    UpdateSpacesIndex();
  }
  return result;
}

void WorkspaceService::UpdateSpacesIndex() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  PrefService* local_state =
      g_browser_process ? g_browser_process->local_state() : nullptr;
  if (ephemeral_ || !CanMutate() || !local_state) {
    return;
  }
  std::vector<IndexedSpace> spaces;
  // An unused Profile lists no Space, so other windows' footers skip it.
  indexed_unused_ = foundation::workspace_unused(*workspace_);
  if (!indexed_unused_) {
    const auto snapshot = foundation::export_snapshot(*workspace_);
    for (const auto& space : snapshot.spaces) {
      spaces.push_back(
          {.space_id = space.id,
           .name = std::string(space.name),
           .icon_kind = static_cast<IndexedSpace::IconKind>(space.icon_kind),
           .icon = std::string(space.icon),
           .agent = space.agent});
    }
  }
  WriteIndexedSpaces(*local_state, profile_dir_, spaces);
}

bool WorkspaceService::Save() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!CanMutate()) {
    return false;
  }
  if (ephemeral_ || !dirty_) {
    return true;
  }
  // The write goes into the kernel without waiting for the disk: about 5 ms
  // with encoding for 1,000 Pins (bridge_check), under 1 ms for a few dozen.
  // A process kill after it keeps the change.
  const base::ElapsedTimer timer;
  const auto json =
      internal::EncodeWorkspaceMetadata(foundation::export_snapshot(*workspace_));
  const std::string path = metadata_path_.AsUTF8Unsafe();
  const rust::String error =
      json ? foundation::write_workspace_file(
                 PathStr(path),
                 rust::Slice<const uint8_t>(
                     reinterpret_cast<const uint8_t*>(json->data()),
                     json->size()))
           : rust::String("the workspace exceeds the file size limit");
  if (!error.empty()) {
    LOG(ERROR) << "Workspace metadata write failed: " << std::string(error)
               << ". Check disk space and profile-directory permissions, "
                  "then retry saving.";
    storage_state_ = StorageState::kWriteError;
    storage_error_ =
        "Workspace metadata write failed. Changes remain in "
        "memory. Check disk space/permissions and retry saving.";
    return false;
  }
  VLOG(1) << "Workspace saved in " << timer.Elapsed().InMicroseconds()
          << " us, " << json->size() << " bytes";
  dirty_ = false;
  storage_state_ = StorageState::kWritten;
  storage_error_.clear();
  Sync();
  file_exists_ = true;
  ++save_generation_;
  ScheduleFolderSync();
  return true;
}

void WorkspaceService::Sync() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (sync_in_flight_) {
    sync_again_ = true;
    return;
  }
  sync_in_flight_ = true;
  // The flush runs even if this service dies first; only the reply drops.
  if (!io_runner_->PostTaskAndReply(
          FROM_HERE, base::BindOnce(&SyncMetadata, metadata_path_),
          base::BindOnce(&WorkspaceService::OnSynced,
                         weak_factory_.GetWeakPtr()))) {
    sync_in_flight_ = false;
  }
}

void WorkspaceService::OnSynced() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  sync_in_flight_ = false;
  if (std::exchange(sync_again_, false)) {
    Sync();
  }
}

struct WorkspaceService::FolderSyncRequest {
  std::string profile_path;
  // Empty for the default.
  std::string folder;
  bool default_profile = false;
  // For foundation::link_sync_profile.
  std::string current_id;
  std::string fresh_id;
  std::string profile_name;
  std::vector<std::string> other_ids;
  bool relink = false;
  // Direct Sync: what other devices sent, one of which this sync may merge.
  bool direct = false;
  std::vector<std::string> remotes;
  // Or what takes the place of this workspace, in `file`.
  std::string replacement;
  base::FilePath file;
};

struct WorkspaceService::FolderPrepared {
  std::string folder;
  std::string sync_id;
  foundation::FolderSyncPlan plan;
  // The decoded `plan.local`, when there is one.
  internal::MetadataResult merged;
  // Direct Sync: what is left to merge, and whether what was merged can't be
  // read. `took_remote` is set when the mirror now is another device's.
  std::vector<std::string> remotes;
  bool unreadable = false;
  bool took_remote = false;
  // Set when another device's was merged: whether both changed apart, and this
  // one lets the other send its merge first.
  std::optional<bool> yields;
  // The request's replacement, unless it can't be read.
  std::string replacement;
};

struct WorkspaceService::SettingsRequest {
  foundation::SettingsSyncTarget app;
  foundation::SettingsSyncTarget profile;
  std::string app_json;
  std::string profile_json;
  rust::Vec<foundation::SyncSpaceRef> spaces;
};

struct WorkspaceService::SettingsPrepared {
  foundation::SettingsSyncPlan app;
  foundation::SettingsSyncPlan profile;
};

// Reports changes to the synced files. Lives on a sequence that may block.
class WorkspaceService::FolderWatcher {
 public:
  FolderWatcher(std::vector<base::FilePath> paths,
                base::RepeatingClosure changed) {
    for (const base::FilePath& path : paths) {
      auto watcher = std::make_unique<base::FilePathWatcher>();
      // Without a watch, as on some network drives, changes from other
      // devices arrive with the next sync.
      if (watcher->Watch(path, base::FilePathWatcher::Type::kNonRecursive,
                         base::BindRepeating(
                             [](const base::RepeatingClosure& changed,
                                const base::FilePath&, bool error) {
                               if (!error) {
                                 changed.Run();
                               }
                             },
                             changed))) {
        watchers_.push_back(std::move(watcher));
      } else {
        LOG(WARNING) << "Folder Sync can't watch " << path;
      }
    }
  }

 private:
  std::vector<std::unique_ptr<base::FilePathWatcher>> watchers_;
};

// static
WorkspaceService::FolderPrepared WorkspaceService::PrepareFolderSync(
    FolderSyncRequest request) {
  if (request.direct) {
    return PrepareDirectSync(std::move(request));
  }
  FolderPrepared out;
  out.folder = request.folder.empty()
                   ? std::string(foundation::default_sync_folder())
                   : std::move(request.folder);
  if (out.folder.empty()) {
    out.plan.error = "Choose a sync folder first.";
    return out;
  }
  rust::Vec<rust::String> taken;
  for (const std::string& id : request.other_ids) {
    taken.push_back(rust::String::lossy(id));
  }
  foundation::FolderSyncLink link = foundation::link_sync_profile(
      PathStr(out.folder), PathStr(request.current_id),
      PathStr(request.fresh_id), PathStr(request.profile_name), taken,
      request.relink);
  if (!link.error.empty()) {
    out.plan.error = std::move(link.error);
    return out;
  }
  out.sync_id = std::string(link.id);
  out.plan = foundation::prepare_folder_sync(
      PathStr(request.profile_path), PathStr(out.folder), PathStr(out.sync_id),
      request.default_profile);
  if (!out.plan.local.empty()) {
    out.merged = internal::DecodeWorkspaceMetadata(
        std::string_view(reinterpret_cast<const char*>(out.plan.local.data()),
                         out.plan.local.size()));
  }
  return out;
}

// static
WorkspaceService::FolderPrepared WorkspaceService::PrepareDirectSync(
    FolderSyncRequest request) {
  FolderPrepared out;
  out.folder = std::move(request.folder);
  out.sync_id = kDirectSyncMirrorId;
  const base::FilePath folder = base::FilePath::FromUTF8Unsafe(out.folder);
  const base::FilePath path = folder.AppendASCII("profiles")
                                  .AppendASCII(kDirectSyncMirrorId)
                                  .AppendASCII("workspace.json");
  if (!base::CreateDirectory(path.DirName())) {
    out.plan.error =
        "Direct Sync can\u2019t write to this Profile\u2019s folder. Check "
        "disk space and permissions.";
    return out;
  }
  const auto prepare = [&] {
    return foundation::prepare_folder_sync(
        PathStr(request.profile_path), PathStr(out.folder),
        PathStr(out.sync_id), /*default_profile=*/false);
  };
  if (!request.replacement.empty()) {
    const std::string current = ReadMirrorFile(request.file);
    const std::string adopted = BytesToString(foundation::adopt_mirror(
        ByteSlice(current), ByteSlice(request.replacement)));
    if (adopted.empty()) {
      out.plan.error = kDirectSyncUnreadable;
      out.unreadable = true;
      return out;
    }
    out.replacement = std::move(request.replacement);
    // The adopted workspace holds what the mirror does, so syncing the two
    // apart from the Profile gives the last sync that a commit then writes.
    const base::FilePath staging = folder.DirName().AppendASCII("replace");
    const base::FilePath staged = staging.Append(request.file.BaseName());
    if (!base::CreateDirectory(staging) || !base::WriteFile(staged, adopted) ||
        !WriteMirrorFile(path, out.replacement)) {
      out.plan.error = "Direct Sync can’t write what another device sent. "
                       "Check disk space.";
      return out;
    }
    const std::string staging_path = staging.AsUTF8Unsafe();
    out.plan = foundation::prepare_folder_sync(
        PathStr(staging_path), PathStr(out.folder), PathStr(out.sync_id),
        /*default_profile=*/false);
    base::DeleteFile(staged);
    if (!out.plan.ok) {
      return out;
    }
    out.took_remote =
        std::ranges::equal(out.plan.mirror, out.plan.observed);
    std::string local = BytesToString(out.plan.local);
    if (local.empty()) {
      local = adopted;
      std::ranges::copy(adopted, std::back_inserter(out.plan.local));
    }
    out.merged = internal::DecodeWorkspaceMetadata(local);
    return out;
  }
  const auto descends = [](const std::string& mirror,
                           const std::string& ancestor) {
    return foundation::mirror_descends_from(ByteSlice(mirror),
                                            ByteSlice(ancestor));
  };

  const std::string before = ReadMirrorFile(path);
  // Drop what the mirror already contains, or another of these does: merged
  // late, it would bring back what was deleted since.
  std::vector<std::string>& remotes = request.remotes;
  for (size_t i = 0; i < remotes.size();) {
    bool known = descends(before, remotes[i]);
    for (size_t j = 0; j < remotes.size() && !known; ++j) {
      known = i != j && descends(remotes[j], remotes[i]);
    }
    if (known) {
      remotes.erase(remotes.begin() + i);
    } else {
      ++i;
    }
  }
  bool prepared = false;
  if (!remotes.empty()) {
    const std::string remote = std::move(remotes.front());
    remotes.erase(remotes.begin());
    if (!WriteMirrorFile(path, remote)) {
      out.plan.error = "Direct Sync can\u2019t write what another device sent. "
                       "Check disk space.";
      remotes.insert(remotes.begin(), remote);
      out.remotes = std::move(remotes);
      WriteMirrorFile(path, before);
      return out;
    }
    out.plan = prepare();
    prepared = out.plan.ok;
    out.took_remote =
        prepared && std::ranges::equal(out.plan.mirror, out.plan.observed);
    if (!out.plan.ok) {
      LOG(WARNING) << "Direct Sync dropped a workspace from another device: "
                   << std::string(out.plan.error);
      out.unreadable = true;
      WriteMirrorFile(path, before);
    } else {
      // The other device merges the same two just now. When both changed one
      // thing, each keeps its own, so both would send theirs and swap them
      // forever. Comparing picks the same one on both.
      out.yields =
          !before.empty() && !descends(remote, before) && before > remote;
    }
    if (prepared && out.took_remote && !before.empty() &&
        !descends(remote, before)) {
      // Nothing to add to their mirror, which doesn't know this device's. Send
      // one that descends from both, or this device's, delivered again, would
      // bring back what is deleted from now on. When neither had anything to
      // add, both devices get here and must make the same one.
      const bool keep_ours = out.plan.local.empty() && before < remote;
      const std::string both = BytesToString(
          keep_ours
              ? foundation::absorb_mirror(ByteSlice(before), ByteSlice(remote))
              : foundation::absorb_mirror(ByteSlice(remote),
                                          ByteSlice(before)));
      if (!both.empty() && WriteMirrorFile(path, both)) {
        out.took_remote = false;
        prepared = false;
      }
    }
  }
  if (!prepared) {
    out.plan = prepare();
    if (!out.plan.ok && !ReadMirrorFile(path).empty()) {
      // A mirror damaged here is only a copy. Without it this syncs afresh.
      LOG(WARNING) << "Direct Sync starts a new mirror: "
                   << std::string(out.plan.error);
      WriteMirrorFile(path, std::string_view());
      out.plan = prepare();
    }
  }
  out.remotes = std::move(remotes);
  if (!out.plan.local.empty()) {
    out.merged = internal::DecodeWorkspaceMetadata(
        std::string_view(reinterpret_cast<const char*>(out.plan.local.data()),
                         out.plan.local.size()));
  }
  return out;
}

bool WorkspaceService::IsFolderSyncEnabled() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (ephemeral_ || shutting_down_ || !profile_ || IsDirectSyncEnabled()) {
    return false;
  }
  const PrefService* prefs = profile_->GetPrefs();
  return prefs && prefs->FindPreference(kICloudSyncEnabled) &&
         prefs->GetBoolean(kICloudSyncEnabled);
}

bool WorkspaceService::IsDirectSyncEnabled() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return !ephemeral_ && !shutting_down_ && profile_ &&
         DirectSyncManager::Get().IsSyncing(profile_dir_);
}

bool WorkspaceService::IsRunningSyncEnabled() const {
  return syncing_direct_ ? IsDirectSyncEnabled() : IsFolderSyncEnabled();
}

bool WorkspaceService::IsFolderSyncInFlight() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return folder_sync_in_flight_;
}

const std::optional<WorkspaceService::FolderSyncResult>&
WorkspaceService::last_folder_sync_result() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return last_folder_sync_result_;
}

void WorkspaceService::RelinkFolderSync() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  relink_ = true;
}

void WorkspaceService::CancelScheduledFolderSync() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  folder_sync_timer_.Stop();
  folder_sync_again_ = false;
  folder_watcher_.Reset();
  watched_.clear();
}

void WorkspaceService::ScheduleFolderSync() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (ephemeral_ || shutting_down_ ||
      (!IsDirectSyncEnabled() && !IsFolderSyncEnabled())) {
    return;
  }
  folder_sync_timer_.Start(
      FROM_HERE,
      IsDirectSyncEnabled() ? kDirectSyncDebounce : kFolderSyncDebounce,
      base::BindOnce(&WorkspaceService::SyncFolderNow,
                     weak_factory_.GetWeakPtr(), base::NullCallback()));
}

void WorkspaceService::SyncFolderNow(FolderSyncCallback callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (ephemeral_ || shutting_down_) {
    if (callback) {
      std::move(callback).Run(
          {.ok = false,
           .changed = false,
           .summary = {},
           .error = "Folder Sync is unavailable for this Profile."});
    }
    return;
  }
  if (storage_state_ == StorageState::kLoading) {
    WhenLoaded(base::BindOnce(&WorkspaceService::SyncFolderNow,
                              weak_factory_.GetWeakPtr(),
                              std::move(callback)));
    return;
  }
  if (!CanMutate()) {
    if (callback) {
      std::move(callback).Run(
          {.ok = false,
           .changed = false,
           .summary = {},
           .error = storage_error_.empty() ? "Workspace is not loaded."
                                           : storage_error_});
    }
    return;
  }
  if (folder_sync_in_flight_) {
    if (callback) {
      folder_sync_pending_callbacks_.push_back(std::move(callback));
    }
    folder_sync_again_ = true;
    return;
  }
  if (callback) {
    folder_sync_callbacks_.push_back(std::move(callback));
  }
  StartFolderSyncTask();
}

void WorkspaceService::StartFolderSyncTask() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (dirty_ || !file_exists_) {
    dirty_ = true;
    if (!Save()) {
      if (IsDirectSyncEnabled()) {
        SetDirectSyncError(storage_error_);
      }
      CompleteFolderSyncCallbacks(
          {.ok = false,
           .changed = false,
           .summary = {},
           .error = storage_error_.empty()
                        ? "Workspace metadata write failed."
                        : storage_error_});
      return;
    }
  }
  folder_sync_timer_.Stop();
  // One with only Favorites counts as unused elsewhere, but not here.
  const bool unused =
      foundation::workspace_unused(*workspace_) &&
      std::ranges::none_of(
          foundation::export_snapshot(*workspace_).items,
          [](const auto& item) { return item.has_url; });
  if (IsDirectSyncEnabled() && main_workspace_.empty()) {
    const bool waits = DirectSyncManager::Get().AwaitsWorkspace(profile_dir_);
    // Nobody needs an empty Profile on their other devices.
    const bool empty = unused && remote_workspaces_.empty() &&
                       profile_->GetPrefs()
                           ->GetString(kDirectSyncPushedWorkspace)
                           .empty();
    if (waits || empty) {
      syncing_direct_ = true;
      settings_joining_ = false;
      FinishFolderSync({.ok = true,
                        .changed = false,
                        .summary = waits ? "Waiting for the main device"
                                         : "Nothing to sync yet",
                        .error = {}});
      return;
    }
  }
  const PrefService* local_state =
      g_browser_process ? g_browser_process->local_state() : nullptr;
  const PrefService& prefs = *profile_->GetPrefs();
  FolderSyncRequest request;
  request.profile_path = metadata_path_.DirName().AsUTF8Unsafe();
  request.default_profile = profile_dir_ == chrome::kInitialProfile;
  request.current_id = prefs.GetString(kICloudSyncId);
  request.fresh_id = base::Uuid::GenerateRandomV4().AsLowercaseString();
  if (local_state) {
    request.folder = local_state->GetFilePath(kSyncFolderPref).AsUTF8Unsafe();
    request.profile_name = SyncedProfileName(*local_state, profile_dir_);
    request.other_ids = OtherProfileSyncIds(*local_state, profile_dir_);
  }
  // A Profile that synced before folders could be picked has no linked folder,
  // and keeps the mirror it has.
  const std::string linked = prefs.GetString(kSyncLinkedFolderPref);
  request.relink =
      relink_ || (!linked.empty() && !request.folder.empty() &&
                  linked != request.folder);
  syncing_direct_ = IsDirectSyncEnabled();
  if (syncing_direct_) {
    request.direct = true;
    request.folder = DirectSyncDir().AppendASCII("mirror").AsUTF8Unsafe();
    request.file = metadata_path_;
    if (unused && main_workspace_.empty() && !remote_workspaces_.empty()) {
      // A Profile just made for this, or never used. Merging would keep its
      // empty Space beside the ones it gets.
      main_workspace_ = std::move(remote_workspaces_.back());
      remote_workspaces_.pop_back();
    }
    if (!main_workspace_.empty()) {
      request.replacement = std::exchange(main_workspace_, {});
      workspace_settled_ = false;
    } else if (std::exchange(workspace_settled_, false)) {
      request.remotes = std::exchange(remote_workspaces_, {});
    }
  }
  folder_sync_in_flight_ = true;
  if (!io_runner_->PostTaskAndReplyWithResult(
          FROM_HERE,
          base::BindOnce(&WorkspaceService::PrepareFolderSync,
                         std::move(request)),
          base::BindOnce(&WorkspaceService::OnFolderPrepared,
                         weak_factory_.GetWeakPtr(), save_generation_))) {
    folder_sync_in_flight_ = false;
    CompleteFolderSyncCallbacks(
        {.ok = false,
         .changed = false,
         .summary = {},
         .error = "Folder Sync could not be scheduled."});
  }
}

void WorkspaceService::OnFolderPrepared(uint64_t started_gen,
                                        FolderPrepared prepared) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  FolderSyncResult result{.ok = prepared.plan.ok,
                          .changed = false,
                          .summary = std::string(prepared.plan.summary),
                          .error = std::string(prepared.plan.error)};
  if (syncing_direct_ && IsDirectSyncEnabled()) {
    // Ahead of what came meanwhile, which may build on these.
    remote_workspaces_.insert(
        remote_workspaces_.begin(),
        std::make_move_iterator(prepared.remotes.begin()),
        std::make_move_iterator(prepared.remotes.end()));
    if (prepared.unreadable) {
      SetDirectSyncError(kDirectSyncUnreadable);
    }
    if (prepared.yields.value_or(false)) {
      direct_yield_timer_.Start(FROM_HERE, kDirectSyncYield, this,
                                &WorkspaceService::OnDirectSyncYielded);
    } else if (prepared.yields || !prepared.replacement.empty()) {
      direct_yield_timer_.Stop();
    }
  }
  const bool replaced = !prepared.replacement.empty();
  // Until the replacement is saved, nothing of it is here.
  const auto keep_replacement = [&] {
    if (replaced && main_workspace_.empty() && IsDirectSyncEnabled()) {
      main_workspace_ = std::move(prepared.replacement);
    }
  };
  if (!result.ok) {
    keep_replacement();
    FinishFolderSync(result);
    return;
  }
  if (!IsRunningSyncEnabled()) {
    // Turned off meanwhile, so nothing more goes to the folder.
    result.summary = "Off";
    FinishFolderSync(result);
    return;
  }
  PrefService* local_state =
      g_browser_process ? g_browser_process->local_state() : nullptr;
  if (local_state && !syncing_direct_) {
    const base::FilePath picked = local_state->GetFilePath(kSyncFolderPref);
    if (picked.empty()) {
      // Settle on the default, so it can't change under a synced Profile.
      base::AutoReset<bool> applying(&applying_settings_, true);
      local_state->SetFilePath(kSyncFolderPref,
                               base::FilePath::FromUTF8Unsafe(prepared.folder));
    } else if (picked.AsUTF8Unsafe() != prepared.folder) {
      // Another folder was picked meanwhile.
      ScheduleFolderSync();
      result.summary = "Folder changed; syncing again shortly";
      FinishFolderSync(result);
      return;
    }
    RememberProfileSyncId(*local_state, profile_dir_, prepared.sync_id);
  }
  synced_folder_ = prepared.folder;
  synced_id_ = prepared.sync_id;
  if (syncing_direct_) {
    WatchSyncedPrefs();
  } else {
    relink_ = false;
    profile_->GetPrefs()->SetString(kICloudSyncId, prepared.sync_id);
    profile_->GetPrefs()->SetString(kSyncLinkedFolderPref, prepared.folder);
    WatchFolderSync();
  }
  if (dirty_ || save_generation_ != started_gen) {
    // The plan lacks a local edit made since. Drop it; nothing was written.
    keep_replacement();
    ScheduleFolderSync();
    result.summary = "Local changes pending; syncing again shortly";
    FinishFolderSync(result);
    return;
  }
  if (!prepared.plan.local.empty()) {
    if (prepared.merged.snapshot) {
      const auto restored = foundation::restore_snapshot(
          *workspace_, std::move(*prepared.merged.snapshot));
      result.ok = restored.ok;
      result.error = std::string(restored.error);
    } else {
      result.ok = false;
      result.error = prepared.merged.error;
    }
    if (!result.ok) {
      result.error = "Synced workspace could not be loaded: " + result.error;
      keep_replacement();
      FinishFolderSync(result);
      return;
    }
    result.changed = true;
    ++reload_generation_;
    if (replaced) {
      ++replace_generation_;
    }
    foundation::prune_archived_tabs(*workspace_, NowSecs());
    dirty_ = true;
    if (!Save()) {
      // The folder must not get ahead of the local file.
      result.ok = false;
      result.error = storage_error_;
      keep_replacement();
    }
  }
  if (result.ok) {
    std::string mirror;
    if (syncing_direct_) {
      mirror = BytesToString(prepared.plan.mirror);
    }
    const bool took_remote = prepared.took_remote;
    // Off the UI thread, since the folder can be slow. An edit from here on
    // is newer than the base this writes, so the next sync picks it up.
    io_runner_->PostTaskAndReplyWithResult(
        FROM_HERE,
        base::BindOnce(
            [](const std::string& dir, const FolderPrepared& prepared) {
              return foundation::commit_folder_sync(
                  PathStr(dir), PathStr(prepared.folder),
                  PathStr(prepared.sync_id), prepared.plan);
            },
            metadata_path_.DirName().AsUTF8Unsafe(), std::move(prepared)),
        base::BindOnce(&WorkspaceService::OnFolderCommitted,
                       weak_factory_.GetWeakPtr(), result, std::move(mirror),
                       took_remote, replaced));
  }
  auto weak = weak_factory_.GetWeakPtr();
  if (result.changed) {
    UpdateSpacesIndex();
    changed_.Notify();
  }
  if (weak && !result.ok) {
    FinishFolderSync(result);
  }
}

void WorkspaceService::OnFolderCommitted(FolderSyncResult result,
                                         std::string mirror,
                                         bool took_remote,
                                         bool replaced,
                                         foundation::FolderSyncCommit commit) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!commit.error.empty()) {
    result.ok = false;
    result.error = std::string(commit.error);
  } else if (!commit.written) {
    ScheduleFolderSync();
    result.summary = "The folder changed; syncing again shortly";
  }
  if (syncing_direct_ && result.ok && commit.written &&
      IsDirectSyncEnabled()) {
    workspace_settled_ = true;
    DirectSyncManager& manager = DirectSyncManager::Get();
    if (took_remote) {
      // The document has it already.
      profile_->GetPrefs()->SetString(
          kDirectSyncPushedWorkspace,
          DirectSyncManager::Hash(manager.Address(profile_dir_, mirror)));
    }
    direct_workspace_ = std::move(mirror);
    if (replaced) {
      manager.OnWorkspaceReplaced(profile_dir_);
    }
  }
  if (!result.ok || !commit.written || !IsRunningSyncEnabled() ||
      !g_browser_process || !g_browser_process->local_state()) {
    FinishFolderSync(result);
    return;
  }
  if (syncing_direct_) {
    StartDirectSettings(result);
    return;
  }
  // Settings go last, so a rule finds a Space the workspace just brought.
  SettingsRequest request = MakeSettingsRequest();
  SettingsRequest sent = request;
  if (!io_runner_->PostTaskAndReplyWithResult(
          FROM_HERE,
          base::BindOnce(&WorkspaceService::PrepareSettingsSync,
                         std::move(sent)),
          base::BindOnce(&WorkspaceService::OnSettingsPrepared,
                         weak_factory_.GetWeakPtr(), result,
                         std::move(request)))) {
    result.ok = false;
    result.error = "Settings could not be synced.";
    FinishFolderSync(result);
  }
}

WorkspaceService::SettingsRequest WorkspaceService::MakeSettingsRequest()
    const {
  const PrefService& local_state = *g_browser_process->local_state();
  const base::FilePath profile_path = metadata_path_.DirName();
  const rust::String folder = rust::String::lossy(synced_folder_);
  SettingsRequest request;
  request.app = {.folder = folder,
                 .base_dir = rust::String::lossy(
                     profile_path.DirName().AsUTF8Unsafe()),
                 .sync_id = {},
                 .profile_name = {}};
  request.profile = {
      .folder = folder,
      .base_dir = rust::String::lossy(profile_path.AsUTF8Unsafe()),
      .sync_id = rust::String::lossy(synced_id_),
      .profile_name =
          rust::String::lossy(SyncedProfileName(local_state, profile_dir_))};
  request.app_json = ExportAppSettings(local_state);
  request.profile_json = ExportProfileSettings(*profile_->GetPrefs());
  for (const IndexedSpace& space : ReadSpacesIndex(local_state)) {
    if (!space.agent) {
      request.spaces.push_back(
          {.profile_dir = rust::String::lossy(space.profile_dir),
           .profile_name = rust::String::lossy(
               SyncedProfileName(local_state, space.profile_dir)),
           .space_id = space.space_id,
           .space_name = rust::String::lossy(space.name)});
    }
  }
  return request;
}

// static
WorkspaceService::SettingsPrepared WorkspaceService::PrepareSettingsSync(
    SettingsRequest request) {
  return {.app = foundation::prepare_settings_sync(
              request.app, PathStr(request.app_json), request.spaces),
          .profile = foundation::prepare_settings_sync(
              request.profile, PathStr(request.profile_json), request.spaces)};
}

void WorkspaceService::OnSettingsPrepared(FolderSyncResult result,
                                          SettingsRequest request,
                                          SettingsPrepared prepared) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!IsRunningSyncEnabled()) {
    result.summary = "Off";
    FinishFolderSync(result);
    return;
  }
  for (const auto* plan : {&prepared.app, &prepared.profile}) {
    if (!plan->ok) {
      result.ok = false;
      result.error = std::string(plan->error);
      FinishFolderSync(result);
      return;
    }
  }
  SettingsRequest now = MakeSettingsRequest();
  if (now.app_json != request.app_json ||
      now.profile_json != request.profile_json) {
    // The plans lack an edit made since. Drop them; nothing was written.
    ScheduleFolderSync();
    FinishFolderSync(result);
    return;
  }
  const bool loaded =
      !prepared.app.local.empty() || !prepared.profile.local.empty();
  const bool saved =
      !std::ranges::equal(prepared.app.mirror, prepared.app.observed) ||
      !std::ranges::equal(prepared.profile.mirror, prepared.profile.observed);
  if (loaded) {
    base::AutoReset<bool> applying(&applying_settings_, true);
    ApplyAppSettings(*g_browser_process->local_state(),
                     std::string(prepared.app.local));
    ApplyProfileSettings(*profile_->GetPrefs(),
                         std::string(prepared.profile.local));
    now = MakeSettingsRequest();
  }
  if (result.summary == "Up to date") {
    result.summary = loaded  ? "Loaded settings from the sync folder"
                     : saved ? "Saved settings to the sync folder"
                             : result.summary;
  }
  if (!io_runner_->PostTaskAndReplyWithResult(
          FROM_HERE,
          base::BindOnce(&WorkspaceService::CommitSettingsSync, std::move(now),
                         std::move(prepared)),
          base::BindOnce(&WorkspaceService::OnSettingsCommitted,
                         weak_factory_.GetWeakPtr(), result))) {
    result.ok = false;
    result.error = "Settings could not be synced.";
    FinishFolderSync(result);
  }
}

// static
foundation::FolderSyncCommit WorkspaceService::CommitSettingsSync(
    SettingsRequest request,
    SettingsPrepared prepared) {
  const foundation::FolderSyncCommit app = foundation::commit_settings_sync(
      request.app, PathStr(request.app_json), request.spaces, prepared.app);
  const foundation::FolderSyncCommit profile =
      foundation::commit_settings_sync(request.profile,
                                       PathStr(request.profile_json),
                                       request.spaces, prepared.profile);
  return {.written = app.written && profile.written,
          .error = app.error.empty() ? profile.error : app.error};
}

void WorkspaceService::OnSettingsCommitted(
    FolderSyncResult result,
    foundation::FolderSyncCommit commit) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!commit.error.empty()) {
    result.ok = false;
    result.error = std::string(commit.error);
  } else if (!commit.written) {
    ScheduleFolderSync();
  }
  FinishFolderSync(result);
}

void WorkspaceService::StartDirectSettings(FolderSyncResult result) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  DirectSyncManager& manager = DirectSyncManager::Get();
  const bool waits = manager.AwaitsSettings(profile_dir_)
                         ? main_settings_.empty()
                         : settings_joining_ && remote_settings_.empty() &&
                               base::TimeTicks::Now() < settings_wait_until_;
  if (waits) {
    // Their arrival, or the end of the wait, syncs again.
    FinishFolderSync(result);
    return;
  }
  const base::FilePath folder = base::FilePath::FromUTF8Unsafe(synced_folder_);
  DirectSettingsRequest request;
  request.target = {
      .folder = rust::String::lossy(synced_folder_),
      .base_dir = rust::String::lossy(
          DirectSyncDir().AppendASCII("profile").AsUTF8Unsafe()),
      .sync_id = rust::String::lossy(synced_id_),
      .profile_name = rust::String::lossy(
          SyncedProfileName(*g_browser_process->local_state(), profile_dir_))};
  request.mirror = folder.AppendASCII("profiles")
                       .AppendASCII(synced_id_)
                       .AppendASCII("settings.json");
  request.json = ExportProfileSettings(*profile_->GetPrefs());
  request.spaces = manager.SpaceRefs();
  if (!main_settings_.empty()) {
    request.remote = std::exchange(main_settings_, {});
    request.authoritative = true;
    request.same_os = manager.HasPeerOnThisOs();
    settings_joining_ = false;
  } else {
    request.joining = std::exchange(settings_joining_, false);
    if ((std::exchange(settings_settled_, false) || request.joining) &&
        !remote_settings_.empty()) {
      request.remote = std::move(remote_settings_.front());
      remote_settings_.erase(remote_settings_.begin());
    }
  }
  DirectSettingsRequest sent = request;
  if (!io_runner_->PostTaskAndReplyWithResult(
          FROM_HERE, base::BindOnce(&PrepareDirectSettings, std::move(sent)),
          base::BindOnce(&WorkspaceService::OnDirectSettingsPrepared,
                         weak_factory_.GetWeakPtr(), result,
                         std::move(request)))) {
    result.ok = false;
    result.error = "Settings could not be synced.";
    FinishFolderSync(result);
  }
}

void WorkspaceService::OnDirectSettingsPrepared(
    FolderSyncResult result,
    DirectSettingsRequest request,
    DirectSettingsPrepared prepared) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!IsDirectSyncEnabled()) {
    result.summary = "Off";
    FinishFolderSync(result);
    return;
  }
  if (prepared.unreadable) {
    SetDirectSyncError(kDirectSyncUnreadable);
  }
  if (!prepared.plan.ok) {
    result.ok = false;
    result.error = std::string(prepared.plan.error);
    FinishFolderSync(result);
    return;
  }
  std::string json = ExportProfileSettings(*profile_->GetPrefs());
  if (json != request.json) {
    // The plan lacks an edit made since. Drop it; nothing was written.
    if (request.authoritative && main_settings_.empty()) {
      main_settings_ = std::move(request.remote);
    }
    ScheduleFolderSync();
    FinishFolderSync(result);
    return;
  }
  if (!prepared.plan.local.empty()) {
    base::AutoReset<bool> applying(&applying_settings_, true);
    ApplyProfileSettings(*profile_->GetPrefs(),
                         std::string(prepared.plan.local));
    json = ExportProfileSettings(*profile_->GetPrefs());
  }
  const bool took_remote =
      !request.remote.empty() && !prepared.unreadable &&
      std::ranges::equal(prepared.plan.mirror, prepared.plan.observed);
  const bool replaced = request.authoritative;
  std::string mirror = BytesToString(prepared.plan.mirror);
  if (!io_runner_->PostTaskAndReplyWithResult(
          FROM_HERE,
          base::BindOnce(
              [](const DirectSettingsRequest& request, const std::string& json,
                 const DirectSettingsPrepared& prepared) {
                return CommitDirectSettings(request, json, prepared.plan);
              },
              std::move(request), std::move(json), std::move(prepared)),
          base::BindOnce(&WorkspaceService::OnDirectSettingsCommitted,
                         weak_factory_.GetWeakPtr(), result, replaced,
                         took_remote, std::move(mirror)))) {
    result.ok = false;
    result.error = "Settings could not be synced.";
    FinishFolderSync(result);
  }
}

void WorkspaceService::OnDirectSettingsCommitted(
    FolderSyncResult result,
    bool replaced,
    bool took_remote,
    std::string mirror,
    foundation::FolderSyncCommit commit) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!commit.error.empty()) {
    result.ok = false;
    result.error = std::string(commit.error);
  } else if (!commit.written) {
    ScheduleFolderSync();
  } else if (IsDirectSyncEnabled()) {
    DirectSyncManager& manager = DirectSyncManager::Get();
    settings_settled_ = true;
    if (took_remote) {
      profile_->GetPrefs()->SetString(
          kDirectSyncPushedSettings,
          DirectSyncManager::Hash(manager.Address(profile_dir_, mirror)));
    }
    direct_settings_ = std::move(mirror);
    if (replaced) {
      manager.OnSettingsReplaced(profile_dir_);
    }
  }
  FinishFolderSync(result);
}

void WorkspaceService::WatchSyncedPrefs() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  PrefService* local_state =
      g_browser_process ? g_browser_process->local_state() : nullptr;
  if (local_state && local_state_registrar_.IsEmpty()) {
    // Unretained: the registrars go before this service and the Profile do.
    const auto changed = base::BindRepeating(
        &WorkspaceService::OnSyncedPrefChanged, base::Unretained(this));
    local_state_registrar_.Init(local_state);
    const auto app_changed = base::BindRepeating(
        &WorkspaceService::OnSyncedAppPrefChanged, base::Unretained(this));
    for (const std::string& pref : SyncedAppPrefs(*local_state)) {
      local_state_registrar_.Add(pref, app_changed);
    }
    local_state_registrar_.Add(
        kSyncFolderPref,
        base::BindRepeating(&WorkspaceService::OnSyncFolderPrefChanged,
                            base::Unretained(this)));
    PrefService* prefs = profile_->GetPrefs();
    profile_registrar_.Init(prefs);
    for (const std::string& pref : SyncedProfilePrefs(*prefs)) {
      profile_registrar_.Add(pref, changed);
    }
  }
}

void WorkspaceService::WatchFolderSync() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  WatchSyncedPrefs();
  const std::string watched = synced_folder_ + "\n" + synced_id_;
  if (watched == watched_) {
    return;
  }
  watched_ = watched;
  const base::FilePath folder = base::FilePath::FromUTF8Unsafe(synced_folder_);
  const base::FilePath mirror =
      folder.AppendASCII("profiles").AppendASCII(synced_id_);
  std::vector<base::FilePath> paths = {folder.AppendASCII("settings.json"),
                                       mirror.AppendASCII("settings.json"),
                                       mirror.AppendASCII("workspace.json")};
  // Our own writes report too. The sync they lead to finds nothing to do.
  folder_watcher_ = base::SequenceBound<FolderWatcher>(
      base::ThreadPool::CreateSequencedTaskRunner(
          {base::MayBlock(), base::TaskPriority::BEST_EFFORT,
           base::TaskShutdownBehavior::SKIP_ON_SHUTDOWN}),
      std::move(paths),
      base::BindPostTaskToCurrentDefault(
          base::BindRepeating(&WorkspaceService::ScheduleFolderSync,
                              weak_factory_.GetWeakPtr())));
}

void WorkspaceService::OnSyncedPrefChanged() {
  if (!applying_settings_) {
    ScheduleFolderSync();
  }
}

void WorkspaceService::OnSyncedAppPrefChanged() {
  // DirectSyncManager syncs these for the whole browser.
  if (!IsDirectSyncEnabled()) {
    OnSyncedPrefChanged();
  }
}

void WorkspaceService::OnSyncFolderPrefChanged() {
  if (!applying_settings_ && IsFolderSyncEnabled()) {
    SyncFolderNow();
  }
}

base::FilePath WorkspaceService::DirectSyncDir() const {
  return metadata_path_.DirName().AppendASCII("myarc-direct-sync");
}

void WorkspaceService::OnDirectSyncSwitched(bool enabled) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (ephemeral_ || shutting_down_ || !profile_) {
    return;
  }
  if (enabled) {
    PrefService& prefs = *profile_->GetPrefs();
    if (prefs.FindPreference(kICloudSyncEnabled) &&
        prefs.GetBoolean(kICloudSyncEnabled)) {
      CancelScheduledFolderSync();
      prefs.SetBoolean(kICloudSyncEnabled, false);
    }
    return;
  }
  folder_sync_timer_.Stop();
  direct_yield_timer_.Stop();
  folder_sync_again_ = false;
  // Merged content is in the mirror; the rest comes again.
  remote_workspaces_.clear();
  remote_settings_.clear();
  main_workspace_.clear();
  main_settings_.clear();
  workspace_settled_ = false;
  settings_settled_ = false;
  direct_workspace_.clear();
  direct_settings_.clear();
  settings_joining_ = false;
  direct_push_in_flight_ = false;
  direct_push_again_ = false;
  direct_merge_error_.clear();
  direct_push_error_.clear();
}

bool WorkspaceService::TakeOldDirectSyncPrefs(std::string& relay_url) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  PrefService& prefs = *profile_->GetPrefs();
  if (!prefs.FindPreference(kDirectSyncEnabled) ||
      !prefs.GetBoolean(kDirectSyncEnabled)) {
    return false;
  }
  relay_url = prefs.GetString(kDirectSyncRelayUrl);
  prefs.ClearPref(kDirectSyncEnabled);
  prefs.ClearPref(kDirectSyncRelayUrl);
  // They tell what another document has.
  ForgetDirectSyncPushes();
  return true;
}

std::string WorkspaceService::DirectSyncError() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return direct_merge_error_.empty() ? direct_push_error_ : direct_merge_error_;
}

void WorkspaceService::DirectSyncNow() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  direct_merge_error_.clear();
  direct_push_error_.clear();
  SyncFolderNow();
}

void WorkspaceService::RestartDirectSync(bool joined) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  ForgetDirectSyncPushes();
  settings_joining_ = joined;
  if (joined) {
    settings_wait_until_ = base::TimeTicks::Now() + kJoinSettingsWait;
    base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(
        FROM_HERE,
        base::BindOnce(&WorkspaceService::ScheduleFolderSync,
                       weak_factory_.GetWeakPtr()),
        kJoinSettingsWait);
  }
  SyncFolderNow();
}

void WorkspaceService::ForgetDirectSync() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  remote_workspaces_.clear();
  remote_settings_.clear();
  main_workspace_.clear();
  main_settings_.clear();
  settings_joining_ = false;
  direct_workspace_.clear();
  direct_settings_.clear();
  ForgetDirectSyncPushes();
  direct_push_error_.clear();
  SetDirectSyncError(std::string());
}

void WorkspaceService::ForgetDirectSyncPushes() {
  direct_yield_timer_.Stop();
  direct_push_stale_ = direct_push_in_flight_;
  PrefService& prefs = *profile_->GetPrefs();
  prefs.ClearPref(kDirectSyncPushedWorkspace);
  prefs.ClearPref(kDirectSyncPushedSettings);
}

void WorkspaceService::TakeRemoteWorkspace(std::string json,
                                           bool authoritative) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (authoritative) {
    main_workspace_ = std::move(json);
    remote_workspaces_.clear();
  } else {
    if (remote_workspaces_.size() >= kMaxRemoteDocuments) {
      // The newest matter most; an older one is usually part of them.
      remote_workspaces_.erase(remote_workspaces_.begin());
    }
    remote_workspaces_.push_back(std::move(json));
  }
  if (direct_merge_error_ == kDirectSyncUnreadable) {
    SetDirectSyncError(std::string());  // Unless this one can't be read too.
  }
  ScheduleFolderSync();
}

void WorkspaceService::TakeRemoteSettings(std::string json,
                                          bool authoritative) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (authoritative) {
    main_settings_ = std::move(json);
    remote_settings_.clear();
  } else {
    if (remote_settings_.size() >= kMaxRemoteDocuments) {
      remote_settings_.erase(remote_settings_.begin());
    }
    remote_settings_.push_back(std::move(json));
  }
  if (direct_merge_error_ == kDirectSyncUnreadable) {
    SetDirectSyncError(std::string());  // Unless this one can't be read too.
  }
  ScheduleFolderSync();
}

void WorkspaceService::SetDirectSyncError(std::string error) {
  if (direct_merge_error_ != error) {
    direct_merge_error_ = std::move(error);
    DirectSyncManager::Get().NotifyChanged();
  }
}

std::optional<IrohSyncClient::Document> WorkspaceService::UnsentWorkspace() {
  DirectSyncManager& manager = DirectSyncManager::Get();
  if (direct_workspace_.empty() || manager.AwaitsWorkspace(profile_dir_)) {
    return std::nullopt;
  }
  auto document = manager.Address(profile_dir_, direct_workspace_);
  if (DirectSyncManager::Hash(document) ==
      profile_->GetPrefs()->GetString(kDirectSyncPushedWorkspace)) {
    return std::nullopt;
  }
  return document;
}

std::optional<IrohSyncClient::Document> WorkspaceService::UnsentSettings() {
  DirectSyncManager& manager = DirectSyncManager::Get();
  if (direct_settings_.empty() || settings_joining_ ||
      manager.AwaitsWorkspace(profile_dir_) ||
      manager.AwaitsSettings(profile_dir_)) {
    return std::nullopt;
  }
  auto document = manager.Address(profile_dir_, direct_settings_);
  if (DirectSyncManager::Hash(document) ==
      profile_->GetPrefs()->GetString(kDirectSyncPushedSettings)) {
    return std::nullopt;
  }
  return document;
}

bool WorkspaceService::IsDirectSyncIdle() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return !folder_sync_in_flight_ && !folder_sync_again_ &&
         !folder_sync_timer_.IsRunning() && !direct_push_in_flight_ &&
         !settings_joining_ && main_workspace_.empty() &&
         main_settings_.empty() && remote_workspaces_.empty() &&
         remote_settings_.empty() && !UnsentWorkspace() && !UnsentSettings();
}

void WorkspaceService::ReportDirectSync(bool failed) {
  if (IsDirectSyncEnabled() && (failed || IsDirectSyncIdle())) {
    DirectSyncManager::Get().OnServiceIdle(profile_dir_, failed);
  }
}

void WorkspaceService::PushDirectSync() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  DirectSyncManager& manager = DirectSyncManager::Get();
  if (!manager.client() || !manager.client()->ready()) {
    return;  // The manager syncs once it is, and so pushes.
  }
  if (direct_yield_timer_.IsRunning()) {
    return;  // Its end pushes.
  }
  if (direct_push_in_flight_) {
    direct_push_again_ = true;
    return;
  }
  // One at a time, the workspace first: a rule in the settings may name a
  // Space it brings.
  if (const auto workspace = UnsentWorkspace()) {
    direct_push_in_flight_ = true;
    manager.PushWorkspace(
        *workspace,
        base::BindOnce(&WorkspaceService::OnDirectSyncPushed,
                       weak_factory_.GetWeakPtr(), kDirectSyncPushedWorkspace,
                       DirectSyncManager::Hash(*workspace)));
  } else if (const auto settings = UnsentSettings()) {
    direct_push_in_flight_ = true;
    manager.PushSettings(
        *settings,
        base::BindOnce(&WorkspaceService::OnDirectSyncPushed,
                       weak_factory_.GetWeakPtr(), kDirectSyncPushedSettings,
                       DirectSyncManager::Hash(*settings)));
  }
}

void WorkspaceService::OnDirectSyncYielded() {
  PushDirectSync();
  ReportDirectSync(/*failed=*/false);
}

void WorkspaceService::OnDirectSyncPushed(const char* pref,
                                          std::string hash,
                                          const std::string& error) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  direct_push_in_flight_ = false;
  // It may have gone to the document from before a pairing.
  const bool stale = std::exchange(direct_push_stale_, false);
  const bool again = std::exchange(direct_push_again_, false);
  if (!IsDirectSyncEnabled()) {
    return;
  }
  if (direct_push_error_ != error) {
    direct_push_error_ = error;
    DirectSyncManager::Get().NotifyChanged();
  }
  if (error.empty()) {
    if (!stale) {
      profile_->GetPrefs()->SetString(pref, hash);
    }
    PushDirectSync();
    ReportDirectSync(/*failed=*/false);
  } else {
    LOG(WARNING) << "Direct Sync push failed: " << error;
    // Otherwise the next change, Sync or restart tries again.
    if (again) {
      ScheduleFolderSync();
    }
    ReportDirectSync(/*failed=*/true);
  }
}

void WorkspaceService::FinishFolderSync(const FolderSyncResult& result) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  folder_sync_in_flight_ = false;
  const char* const name = syncing_direct_ ? "Direct Sync" : "Folder Sync";
  if (!result.ok) {
    LOG(WARNING) << name << " failed: " << result.error;
  } else {
    VLOG(1) << name << ": " << result.summary;
  }
  last_folder_sync_result_ = result;
  if (syncing_direct_ && IsDirectSyncEnabled()) {
    if (!result.ok) {
      SetDirectSyncError(result.error);
    } else if (direct_merge_error_ != kDirectSyncUnreadable) {
      SetDirectSyncError(std::string());
    }
    PushDirectSync();
    if (result.ok &&
        ((workspace_settled_ && !remote_workspaces_.empty()) ||
         (settings_settled_ && !remote_settings_.empty()) ||
         !main_workspace_.empty())) {
      ScheduleFolderSync();
    }
  }

  auto weak = weak_factory_.GetWeakPtr();
  CompleteFolderSyncCallbacks(result);
  if (!weak) {
    return;
  }

  if (std::exchange(folder_sync_again_, false)) {
    auto pending = std::exchange(folder_sync_pending_callbacks_, {});
    if (!shutting_down_ && (IsDirectSyncEnabled() || IsFolderSyncEnabled() ||
                            !pending.empty())) {
      folder_sync_callbacks_ = std::move(pending);
      StartFolderSyncTask();
      return;
    }
  }
  ReportDirectSync(/*failed=*/!result.ok);
}

void WorkspaceService::CompleteFolderSyncCallbacks(
    const FolderSyncResult& result) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  auto weak = weak_factory_.GetWeakPtr();
  for (auto& cb : std::exchange(folder_sync_callbacks_, {})) {
    if (!weak) {
      return;
    }
    if (cb) {
      std::move(cb).Run(result);
    }
  }
}

void WorkspaceService::RetrySave() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (storage_state_ == StorageState::kWriteError) {
    Save();
    changed_.Notify();
  }
}

foundation::MutationResult WorkspaceService::CreateSpace(
    std::string_view name) {
  if (!CanMutate())
    return Failure("Workspace is not loaded. Check storage state.");
  if (!BoundedText(name, foundation::bridge_limits().name_bytes))
    return Failure("Invalid UTF-8 or oversized Space name.");
  return SpacesChanged(foundation::create_space(
      *workspace_, rust::Str(name.data(), name.size())));
}

foundation::MutationResult WorkspaceService::CreateSpace(
    std::string_view name,
    foundation::SpaceIconKind icon_kind,
    std::string_view icon,
    const foundation::SpaceThemeRecord& theme) {
  if (!CanMutate())
    return Failure("Workspace is not loaded. Check storage state.");
  if (!BoundedText(name, foundation::bridge_limits().name_bytes))
    return Failure("Invalid UTF-8 or oversized Space name.");
  if (!BoundedText(icon, foundation::bridge_limits().icon_bytes))
    return Failure("Invalid UTF-8 or oversized Space icon.");
  return SpacesChanged(foundation::create_styled_space(
      *workspace_, rust::Str(name.data(), name.size()), icon_kind,
      rust::Str(icon.data(), icon.size()), theme));
}

foundation::MutationResult WorkspaceService::CreateFirstSpace(
    std::string_view name,
    foundation::SpaceIconKind icon_kind,
    std::string_view icon,
    const foundation::SpaceThemeRecord& theme) {
  if (!CanMutate())
    return Failure("Workspace is not loaded. Check storage state.");
  if (!BoundedText(name, foundation::bridge_limits().name_bytes))
    return Failure("Invalid UTF-8 or oversized Space name.");
  if (!BoundedText(icon, foundation::bridge_limits().icon_bytes))
    return Failure("Invalid UTF-8 or oversized Space icon.");
  return SpacesChanged(foundation::create_first_space(
      *workspace_, rust::Str(name.data(), name.size()), icon_kind,
      rust::Str(icon.data(), icon.size()), theme));
}

foundation::ControlPlan WorkspaceService::AnswerControlRequest(
    uint64_t window,
    foundation::ControlReply& reply,
    const std::vector<foundation::SharedTabRecord>& shared) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!CanMutate()) {
    foundation::refuse_control_request(
        reply, "Workspace is not loaded yet; retry shortly");
    return {};
  }
  auto plan = foundation::answer_control_request(
      reply, *workspace_, window, profile_dir_,
      rust::Slice<const foundation::SharedTabRecord>(shared.data(),
                                                     shared.size()));
  if (plan.changed) {
    const auto saved = SpacesChanged(foundation::MutationResult{true, 0, {}});
    // A nested UI loop may dispatch control while another task holds a batch.
    if (!saved.ok || !Save()) {
      foundation::refuse_control_request(reply, storage_error_);
      return {};
    }
  }
  // Only now, with the change in the file, does the client hear of it.
  foundation::send_control_answer(reply);
  return plan;
}

foundation::MutationResult WorkspaceService::EnsureAgentSpace() {
  if (!CanMutate())
    return Failure("Workspace is not loaded. Check storage state.");
  return SpacesChanged(foundation::ensure_agent_space(*workspace_));
}

foundation::MutationResult WorkspaceService::RenameSpace(
    uint64_t space,
    std::string_view name) {
  if (!CanMutate())
    return Failure("Workspace is not loaded. Check storage state.");
  if (!BoundedText(name, foundation::bridge_limits().name_bytes))
    return Failure("Invalid UTF-8 or oversized Space name.");
  auto result = foundation::rename_space(*workspace_, space,
                                         rust::Str(name.data(), name.size()));
  return SpacesChanged({result.ok, 0, std::move(result.error)});
}

foundation::MutationResult WorkspaceService::SetSpaceIcon(
    uint64_t space,
    foundation::SpaceIconKind icon_kind,
    std::string_view icon) {
  if (!CanMutate())
    return Failure("Workspace is not loaded. Check storage state.");
  if (!BoundedText(icon, foundation::bridge_limits().icon_bytes))
    return Failure("Invalid UTF-8 or oversized Space icon.");
  return SpacesChanged(foundation::set_space_icon(
      *workspace_, space, icon_kind, rust::Str(icon.data(), icon.size())));
}

foundation::MutationResult WorkspaceService::SetSpaceTheme(
    uint64_t space,
    const foundation::SpaceThemeRecord& theme) {
  if (!CanMutate())
    return Failure("Workspace is not loaded. Check storage state.");
  return SpacesChanged(foundation::set_space_theme(*workspace_, space, theme));
}

foundation::MutationResult WorkspaceService::CreateWindow(uint64_t space) {
  if (!CanMutate())
    return Failure("Workspace is not loaded. Check storage state.");
  return Changed(foundation::create_window(*workspace_, space));
}

foundation::MutationResult WorkspaceService::CloseWindow(uint64_t window) {
  if (!CanMutate())
    return Failure("Workspace is not loaded. Check storage state.");
  return Changed(foundation::close_window(*workspace_, window));
}

foundation::MutationResult WorkspaceService::SelectSpace(uint64_t window,
                                                         uint64_t space) {
  if (!CanMutate())
    return Failure("Workspace is not loaded. Check storage state.");
  return Changed(foundation::select_space(*workspace_, window, space));
}

foundation::MutationResult WorkspaceService::AddTemporaryItem(uint64_t space) {
  if (!CanMutate())
    return Failure("Workspace is not loaded. Check storage state.");
  return Changed(foundation::add_temporary_item(*workspace_, space));
}

foundation::MutationResult WorkspaceService::SelectItem(uint64_t window,
                                                        uint64_t item) {
  if (!CanMutate())
    return Failure("Workspace is not loaded. Check storage state.");
  return Changed(foundation::select_item(*workspace_, window, item));
}

foundation::MutationResult WorkspaceService::LiveTabClosed(uint64_t item) {
  if (!CanMutate())
    return Failure("Workspace is not loaded. Check storage state.");
  return Changed(foundation::live_tab_closed(*workspace_, item));
}

foundation::MutationResult WorkspaceService::ArchiveClosedTab(
    uint64_t item,
    std::string_view url,
    std::string_view title) {
  // Private browsing keeps no history, so it archives nothing.
  if (ephemeral_)
    return LiveTabClosed(item);
  if (!CanMutate())
    return Failure("Workspace is not loaded. Check storage state.");
  // An unarchivable URL (a Chrome page, say) still ends the item in Rust.
  const std::string canonical = CanonicalUrl(url).value_or(std::string());
  const std::string text = base::IsStringUTF8(title) ? std::string(title) : "";
  return Changed(foundation::archive_closed_tab(
      *workspace_, item, rust::Str(canonical.data(), canonical.size()),
      rust::Str(text.data(), text.size()), NowSecs()));
}

foundation::MutationResult WorkspaceService::ArchiveStandaloneUrl(
    uint64_t space_id,
    std::string_view url,
    std::string_view title) {
  if (ephemeral_)
    return Failure("Private browsing does not archive tabs.");
  if (!CanMutate())
    return Failure("Workspace is not loaded. Check storage state.");
  const std::string canonical = CanonicalUrl(url).value_or(std::string());
  if (canonical.empty())
    return Failure("URL is not archivable.");
  const std::string text = base::IsStringUTF8(title) ? std::string(title) : "";
  return Changed(foundation::archive_standalone_url(
      *workspace_, space_id, rust::Str(canonical.data(), canonical.size()),
      rust::Str(text.data(), text.size()), NowSecs()));
}

rust::Vec<uint64_t> WorkspaceService::AutoArchive(
    base::span<const uint64_t> viewed,
    base::span<const uint64_t> closable,
    base::span<const uint64_t> media) {
  // Private browsing keeps no history, so it archives nothing.
  if (ephemeral_ || !CanMutate())
    return {};
  // Whole monotonic seconds since the previous pass; the remainder carries
  // over. Rust caps the gap, so time asleep does not count either way.
  const base::TimeTicks now = base::TimeTicks::Now();
  if (last_pass_.is_null())
    last_pass_ = now;
  const int64_t elapsed = std::max<int64_t>(0, (now - last_pass_).InSeconds());
  last_pass_ += base::Seconds(elapsed);
  auto pass = foundation::auto_archive(
      *workspace_, rust::Slice<const uint64_t>(viewed.data(), viewed.size()),
      rust::Slice<const uint64_t>(closable.data(), closable.size()),
      rust::Slice<const uint64_t>(media.data(), media.size()),
      static_cast<uint64_t>(elapsed));
  // Like titles, the clock and view times touch no bindings: save them with
  // the next metadata write or the shutdown flush, without a notify.
  if (pass.changed)
    dirty_ = true;
  return std::move(pass.due);
}

rust::Vec<foundation::ArchivedTabRecord> WorkspaceService::ArchivedTabs()
    const {
  if (!CanMutate())
    return {};
  return foundation::archived_tabs(*workspace_, NowSecs());
}

uint64_t WorkspaceService::ArchiveIntervalSecs() const {
  if (!CanMutate())
    return 0;
  return foundation::archive_interval_secs(*workspace_);
}

foundation::MutationResult WorkspaceService::SetArchiveInterval(
    uint64_t secs) {
  if (!CanMutate())
    return Failure("Workspace is not loaded. Check storage state.");
  return Changed(foundation::set_archive_interval(*workspace_, secs));
}

bool WorkspaceService::QuickStartPending() const {
  return CanMutate() && !ephemeral_ &&
         foundation::quick_start_pending(*workspace_);
}

foundation::MutationResult WorkspaceService::ClearQuickStart() {
  if (!CanMutate()) {
    return Failure("Workspace is not loaded. Check storage state.");
  }
  foundation::clear_quick_start(*workspace_);
  return Changed({true, 0, {}});
}

foundation::MutationResult WorkspaceService::SeedQuickStartBasics(
    uint64_t space_id) {
  if (!CanMutate()) {
    return Failure("Workspace is not loaded. Check storage state.");
  }
  auto result = foundation::seed_quick_start_basics(*workspace_, space_id);
  if (result.ok && result.id == 0) {
    return result;
  }
  return Changed(std::move(result));
}

foundation::MutationResult WorkspaceService::ClearArchivedTabs() {
  if (!CanMutate())
    return Failure("Workspace is not loaded. Check storage state.");
  return Changed(foundation::clear_archived_tabs(*workspace_));
}

foundation::MutationResult WorkspaceService::RemoveArchivedTab(uint64_t id) {
  if (!CanMutate())
    return Failure("Workspace is not loaded. Check storage state.");
  return Changed(foundation::remove_archived_tab(*workspace_, id));
}

void WorkspaceService::ForgetArchivedTabs(
    base::span<const std::string> urls,
    std::optional<std::pair<base::Time, base::Time>> range) {
  if (!CanMutate())
    return;
  rust::Vec<rust::String> owned;
  owned.reserve(urls.size());
  for (const auto& url : urls)
    owned.emplace_back(url.data(), url.size());
  // A null end means "until now", the same as no end.
  const uint64_t end =
      range && !range->second.is_null() ? Secs(range->second)
                                        : std::numeric_limits<uint64_t>::max();
  auto result = foundation::forget_archived_tabs(
      *workspace_, std::move(owned), range.has_value(),
      range ? Secs(range->first) : 0, end);
  if (result.id)
    Changed(std::move(result));
}

foundation::MutationResult WorkspaceService::SetPlacement(
    uint64_t item,
    foundation::PlacementKind placement,
    uint64_t owner,
    bool has_url,
    std::string_view canonical_url) {
  if (!CanMutate())
    return Failure("Workspace is not loaded. Check storage state.");
  if (!BoundedText(canonical_url, foundation::bridge_limits().url_bytes))
    return Failure("Invalid UTF-8 or oversized saved URL.");
  auto url = has_url ? CanonicalUrl(canonical_url)
                     : std::optional<std::string>(std::string(canonical_url));
  if (!url)
    return Failure(
        "Use a valid HTTP(S) saved URL without credentials, or about:blank.");
  return Changed(
      foundation::set_placement(*workspace_, item, placement, owner, has_url,
                                rust::Str(url->data(), url->size())));
}

foundation::MutationResult WorkspaceService::SetTitle(uint64_t item,
                                                      std::string_view title) {
  if (!CanMutate())
    return Failure("Workspace is not loaded. Check storage state.");
  if (!base::IsStringUTF8(title))
    return Failure("Invalid UTF-8 page title.");
  auto result = foundation::set_title(*workspace_, item,
                                      rust::Str(title.data(), title.size()));
  // Titles touch no bindings, and live rows show the page's own title, so
  // skip the notify and its rebuilds. The next write or shutdown flush saves it.
  if (result.ok && result.id && !ephemeral_)
    dirty_ = true;
  return result;
}

foundation::MutationResult WorkspaceService::SetItemUnreadBadgeMode(
    uint64_t item, foundation::UnreadBadgeMode mode) {
  if (!CanMutate())
    return Failure("Workspace is not loaded. Check storage state.");
  return Changed(foundation::set_item_unread_badge_mode(*workspace_, item, mode));
}

foundation::MutationResult WorkspaceService::RenameItem(uint64_t item,
                                                        std::string_view name) {
  if (!CanMutate())
    return Failure("Workspace is not loaded. Check storage state.");
  if (!base::IsStringUTF8(name))
    return Failure("Invalid UTF-8 tab name.");
  return Changed(foundation::rename_item(*workspace_, item,
                                         rust::Str(name.data(), name.size())));
}

foundation::MutationResult WorkspaceService::SetCanonicalUrl(
    uint64_t item,
    std::string_view url) {
  if (!CanMutate())
    return Failure("Workspace is not loaded. Check storage state.");
  const auto canonical = CanonicalUrl(url);
  if (!canonical)
    return Failure(
        "Save a page with a valid HTTP(S) URL without credentials, or "
        "about:blank.");
  return Changed(foundation::set_canonical_url(
      *workspace_, item, rust::Str(canonical->data(), canonical->size())));
}

foundation::MutationResult WorkspaceService::SetPinsCollapsed(uint64_t window,
                                                              bool collapsed) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!CanMutate())
    return Failure("Workspace is not loaded. Check storage state.");
  auto result = foundation::set_pins_collapsed(*workspace_, window, collapsed);
  if (result.ok)
    changed_.Notify();
  return result;
}

bool WorkspaceService::DiffersFromCanonical(uint64_t item,
                                            std::string_view url) const {
  if (!CanMutate() || url.size() > foundation::bridge_limits().url_bytes)
    return false;
  const auto result = foundation::differs_from_canonical(
      *workspace_, item, rust::Str(url.data(), url.size()));
  return result.ok && result.id == 1;
}

foundation::MutationResult WorkspaceService::DropItem(
    uint64_t window,
    uint64_t item,
    foundation::DropTargetKind target,
    uint64_t folder,
    uint64_t before,
    std::optional<std::string_view> page_url) {
  if (!CanMutate())
    return Failure("Workspace is not loaded. Check storage state.");
  std::optional<std::string> url;
  if (page_url) {
    url = CanonicalUrl(*page_url);
    if (!url)
      return Failure(
          "Pin a page with a valid HTTP(S) URL without credentials, or "
          "about:blank.");
  }
  const std::string_view text = url ? std::string_view(*url) : "";
  return Changed(foundation::drop_item(*workspace_, window, item, target,
                                       folder, before, url.has_value(),
                                       rust::Str(text.data(), text.size())));
}

foundation::MutationResult WorkspaceService::AddPinUrl(
    uint64_t window,
    foundation::DropTargetKind target,
    uint64_t folder,
    uint64_t before,
    std::string_view url,
    std::string_view title) {
  if (!CanMutate())
    return Failure("Workspace is not loaded. Check storage state.");
  const auto canonical = CanonicalPinUrl(url);
  if (!canonical)
    return Failure(
        "Drop a valid HTTP(S) link or javascript: bookmarklet into Pins or a "
        "Folder.");
  const std::string_view safe_title = base::IsStringUTF8(title) ? title : "";
  return Changed(foundation::add_pin_url(
      *workspace_, window, target, folder, before,
      rust::Str(canonical->data(), canonical->size()),
      rust::Str(safe_title.data(), safe_title.size())));
}

foundation::MutationResult WorkspaceService::SetTemporaryPage(
    uint64_t item,
    std::string_view url,
    std::string_view title) {
  if (!CanMutate())
    return Failure("Workspace is not loaded. Check storage state.");
  const auto canonical = CanonicalUrl(url);
  if (!canonical || !base::IsStringUTF8(title))
    return {true, 0, rust::String()};
  auto result = foundation::set_temporary_page(
      *workspace_, item, rust::Str(canonical->data(), canonical->size()),
      rust::Str(title.data(), title.size()));
  // Like titles, a page touches no bindings, so skip the notify. It is written
  // now so a crash keeps the row reopenable.
  if (result.ok && result.id && !ephemeral_) {
    dirty_ = true;
    if (!SaveSoon()) {
      return Failure(storage_error_);
    }
  }
  return result;
}

uint64_t WorkspaceService::DormantTemporaryItem(
    uint64_t space,
    std::string_view url,
    base::span<const uint64_t> live) const {
  const auto canonical = CanonicalUrl(url);
  if (!CanMutate() || !canonical)
    return 0;
  return foundation::dormant_temporary_item(
      *workspace_, space, rust::Str(canonical->data(), canonical->size()),
      rust::Slice<const uint64_t>(live.data(), live.size()));
}

foundation::MutationResult WorkspaceService::RemoveSavedItem(uint64_t item) {
  if (!CanMutate())
    return Failure("Workspace is not loaded. Check storage state.");
  return Changed(foundation::remove_saved_item(*workspace_, item));
}

foundation::MutationResult WorkspaceService::RevealItem(uint64_t window,
                                                        uint64_t item) {
  if (!CanMutate())
    return Failure("Workspace is not loaded. Check storage state.");
  return Changed(foundation::reveal_item(*workspace_, window, item));
}

foundation::MutationResult WorkspaceService::SelectItemInItsSpace(
    uint64_t window,
    uint64_t item) {
  if (!CanMutate())
    return Failure("Workspace is not loaded. Check storage state.");
  return Changed(
      foundation::select_item_in_its_space(*workspace_, window, item));
}

foundation::MutationResult WorkspaceService::UnsaveItem(uint64_t item,
                                                        uint64_t live_space) {
  if (!CanMutate())
    return Failure("Workspace is not loaded. Check storage state.");
  return Changed(foundation::unsave_item(*workspace_, item, live_space));
}

foundation::MutationResult WorkspaceService::MoveItemBefore(uint64_t item,
                                                            uint64_t before) {
  if (!CanMutate())
    return Failure("Workspace is not loaded. Check storage state.");
  return Changed(foundation::move_item_before(*workspace_, item, before));
}

foundation::MutationResult WorkspaceService::CreateFolder(
    uint64_t space,
    std::string_view name) {
  return CreateFolderIn(space, 0, name);
}

foundation::MutationResult WorkspaceService::CreateFolderIn(
    uint64_t space,
    uint64_t parent,
    std::string_view name) {
  if (!CanMutate())
    return Failure("Workspace is not loaded. Check storage state.");
  if (!BoundedText(name, foundation::bridge_limits().name_bytes))
    return Failure("Invalid UTF-8 or oversized folder name.");
  return Changed(foundation::create_folder_in(
      *workspace_, space, parent, rust::Str(name.data(), name.size())));
}

foundation::MutationResult WorkspaceService::ExportSpaceIntoFolder(
    uint64_t source_space,
    uint64_t target_space) {
  if (!CanMutate()) {
    return Failure("Workspace is not loaded. Check storage state.");
  }
  return Changed(foundation::export_space_into_folder(*workspace_, source_space,
                                                      target_space));
}

foundation::MutationResult WorkspaceService::RenameFolder(
    uint64_t folder,
    std::string_view name) {
  if (!CanMutate())
    return Failure("Workspace is not loaded. Check storage state.");
  if (!BoundedText(name, foundation::bridge_limits().name_bytes))
    return Failure("Invalid UTF-8 or oversized folder name.");
  return Changed(foundation::rename_folder(
      *workspace_, folder, rust::Str(name.data(), name.size())));
}

foundation::MutationResult WorkspaceService::SetFolderOpen(uint64_t folder,
                                                           bool open) {
  if (!CanMutate())
    return Failure("Workspace is not loaded. Check storage state.");
  auto result = foundation::set_folder_open(*workspace_, folder, open);
  return result.ok && !result.id ? result : Changed(std::move(result));
}

foundation::MutationResult WorkspaceService::MoveFolderBefore(uint64_t folder,
                                                              uint64_t before) {
  if (!CanMutate())
    return Failure("Workspace is not loaded. Check storage state.");
  return Changed(foundation::move_folder_before(*workspace_, folder, before));
}

foundation::MutationResult WorkspaceService::MoveFolder(uint64_t folder,
                                                        uint64_t parent,
                                                        uint64_t before) {
  if (!CanMutate())
    return Failure("Workspace is not loaded. Check storage state.");
  return Changed(foundation::move_folder(*workspace_, folder, parent, before));
}

foundation::MutationResult WorkspaceService::MovePinToFolder(uint64_t item,
                                                             uint64_t folder,
                                                             uint64_t before) {
  if (!CanMutate())
    return Failure("Workspace is not loaded. Check storage state.");
  return Changed(
      foundation::move_pin_to_folder(*workspace_, item, folder, before));
}

foundation::MutationResult WorkspaceService::DeleteSpace(uint64_t space,
                                                         bool archive) {
  if (!CanMutate())
    return Failure("Workspace is not loaded. Check storage state.");
  // Private browsing keeps no history, so it archives nothing.
  return SpacesChanged(foundation::delete_space(
      *workspace_, space, archive && !ephemeral_, NowSecs()));
}

foundation::MutationResult WorkspaceService::DeleteFolder(uint64_t folder,
                                                          bool archive) {
  if (!CanMutate())
    return Failure("Workspace is not loaded. Check storage state.");
  // Private browsing keeps no history, so it archives nothing.
  return Changed(foundation::delete_folder(*workspace_, folder,
                                           archive && !ephemeral_, NowSecs()));
}

namespace {

// Canonical page URLs for the FFI, empty where there is none, or nullopt when
// one can't be pinned.
std::optional<rust::Vec<rust::String>> PageUrls(
    const std::vector<std::string>& page_urls) {
  rust::Vec<rust::String> out;
  out.reserve(page_urls.size());
  for (const std::string& page_url : page_urls) {
    if (page_url.empty()) {
      out.push_back(rust::String());
      continue;
    }
    const std::optional<std::string> url = CanonicalUrl(page_url);
    if (!url) {
      return std::nullopt;
    }
    out.push_back(rust::String(*url));
  }
  return out;
}

constexpr char kUnpinnableUrl[] =
    "Pin a page with a valid HTTP(S) URL without credentials, or "
    "about:blank.";

}  // namespace

foundation::MutationResult WorkspaceService::NewFolderWithItems(
    uint64_t space,
    std::string_view name,
    const std::vector<uint64_t>& items,
    const std::vector<std::string>& page_urls) {
  if (!CanMutate())
    return Failure("Workspace is not loaded. Check storage state.");
  auto urls = PageUrls(page_urls);
  if (!urls)
    return Failure(kUnpinnableUrl);
  return Changed(foundation::new_folder_with_items(
      *workspace_, space, rust::Str(name.data(), name.size()),
      rust::Slice<const uint64_t>(items.data(), items.size()),
      std::move(*urls)));
}

foundation::MutationResult WorkspaceService::MoveItemsToFolder(
    uint64_t folder,
    const std::vector<uint64_t>& items,
    const std::vector<std::string>& page_urls) {
  if (!CanMutate())
    return Failure("Workspace is not loaded. Check storage state.");
  auto urls = PageUrls(page_urls);
  if (!urls)
    return Failure(kUnpinnableUrl);
  return Changed(foundation::move_items_to_folder(
      *workspace_, folder,
      rust::Slice<const uint64_t>(items.data(), items.size()),
      std::move(*urls)));
}

foundation::TidyTodayResult WorkspaceService::TidyTodayTabs(
    uint64_t space,
    const std::vector<uint64_t>& items,
    const std::vector<std::string>& page_urls) {
  if (!CanMutate()) {
    return foundation::TidyTodayResult{
        false, rust::String("Workspace is not loaded. Check storage state."),
        0, 0, 0};
  }
  rust::Vec<rust::String> urls;
  urls.reserve(page_urls.size());
  for (const auto& url : page_urls) {
    urls.push_back(rust::String(url));
  }
  auto result = foundation::tidy_today_tabs(
      *workspace_, space,
      rust::Slice<const uint64_t>(items.data(), items.size()),
      std::move(urls));
  if (result.ok && result.tabs_grouped > 0) {
    auto saved = Changed(foundation::MutationResult{true, 0, rust::String()});
    if (!saved.ok) {
      result.ok = false;
      result.error = saved.error;
    }
  }
  return result;
}

foundation::MutationResult WorkspaceService::MoveItemsToPlacement(
    foundation::PlacementKind placement,
    uint64_t owner,
    size_t index,
    const std::vector<uint64_t>& items,
    const std::vector<std::string>& page_urls) {
  if (!CanMutate())
    return Failure("Workspace is not loaded. Check storage state.");
  auto urls = PageUrls(page_urls);
  if (!urls)
    return Failure(kUnpinnableUrl);
  return Changed(foundation::move_items_to_placement(
      *workspace_, placement, owner, index,
      rust::Slice<const uint64_t>(items.data(), items.size()),
      std::move(*urls)));
}

foundation::MutationResult WorkspaceService::MoveItemsToFolderAt(
    uint64_t folder,
    size_t index,
    const std::vector<uint64_t>& items,
    const std::vector<std::string>& page_urls) {
  if (!CanMutate())
    return Failure("Workspace is not loaded. Check storage state.");
  auto urls = PageUrls(page_urls);
  if (!urls)
    return Failure(kUnpinnableUrl);
  return Changed(foundation::move_items_to_folder_at(
      *workspace_, folder, index,
      rust::Slice<const uint64_t>(items.data(), items.size()),
      std::move(*urls)));
}

foundation::MutationResult WorkspaceService::MoveItemsToSpace(
    uint64_t space,
    const std::vector<uint64_t>& items) {
  if (!CanMutate())
    return Failure("Workspace is not loaded. Check storage state.");
  return Changed(foundation::move_items_to_space(
      *workspace_, space,
      rust::Slice<const uint64_t>(items.data(), items.size())));
}

foundation::MutationResult WorkspaceService::CreateSplit(uint64_t left,
                                                         uint64_t right) {
  if (!CanMutate())
    return Failure("Workspace is not loaded. Check storage state.");
  auto result = foundation::create_split(*workspace_, left, right);
  return result.ok && !result.id ? result : Changed(std::move(result));
}

foundation::MutationResult WorkspaceService::SeparateSplit(uint64_t item) {
  if (!CanMutate())
    return Failure("Workspace is not loaded. Check storage state.");
  auto result = foundation::separate_split(*workspace_, item);
  return result.ok && !result.id ? result : Changed(std::move(result));
}

foundation::MutationResult WorkspaceService::ReopenSplit(uint64_t item,
                                                         uint64_t partner,
                                                         bool left) {
  if (!CanMutate())
    return Failure("Workspace is not loaded. Check storage state.");
  auto result = foundation::reopen_split(*workspace_, item, partner, left);
  return result.ok && !result.id ? result : Changed(std::move(result));
}

foundation::MutationResult WorkspaceService::SwapSplit(uint64_t item) {
  if (!CanMutate())
    return Failure("Workspace is not loaded. Check storage state.");
  auto result = foundation::swap_split(*workspace_, item);
  return result.ok && !result.id ? result : Changed(std::move(result));
}

foundation::MutationResult WorkspaceService::MoveSpaceBefore(uint64_t space,
                                                             uint64_t before) {
  if (!CanMutate()) {
    return Failure("Workspace is not loaded. Check storage state.");
  }
  return SpacesChanged(
      foundation::move_space_before(*workspace_, space, before));
}

foundation::MutationResult WorkspaceService::ReconcileLiveItems(
    base::span<const uint64_t> live) {
  if (!CanMutate())
    return Failure("Workspace is not loaded. Check storage state.");
  return Changed(foundation::reconcile_live_items(
      *workspace_, rust::Slice<const uint64_t>(live.data(), live.size())));
}

foundation::SidebarResult WorkspaceService::Sidebar(uint64_t window) const {
  if (!CanMutate()) {
    foundation::SidebarResult result;
    result.ok = false;
    result.error = "Workspace is not loaded. Check storage state.";
    return result;
  }
  return foundation::sidebar_snapshot(*workspace_, window);
}

std::optional<foundation::StateSnapshot> WorkspaceService::ExportSnapshot()
    const {
  if (!CanMutate())
    return std::nullopt;
  return foundation::export_snapshot(*workspace_);
}

foundation::MutationResult WorkspaceService::RestoreSnapshot(
    foundation::StateSnapshot snapshot) {
  if (!CanMutate())
    return Failure("Workspace is not loaded. Check storage state.");
  if (!internal::CanonicalizeUrls(snapshot))
    return Failure("Workspace snapshot exceeds limits or has an invalid URL.");
  auto result = foundation::restore_snapshot(*workspace_, std::move(snapshot));
  if (result.ok)
    foundation::prune_archived_tabs(*workspace_, NowSecs());
  return SpacesChanged(std::move(result));
}

// static
void WorkspaceService::CanonicalizeArcExport(
    foundation::ArcExport& export_data) {
  rust::Vec<rust::String> canonical;
  for (const auto& url : foundation::arc_export_urls(export_data)) {
    const auto spec = CanonicalUrl(std::string_view(url.data(), url.size()));
    // about:blank passes the saved-URL gate but is no Arc tab.
    canonical.push_back(spec && *spec != "about:blank" ? rust::String(*spec)
                                                       : rust::String());
  }
  foundation::set_arc_export_canonical_urls(export_data, std::move(canonical));
}

// static
rust::Box<foundation::ArcExport> WorkspaceService::ParseArcExport(
    base::span<const uint8_t> bytes,
    bool sidebar,
    base::span<const uint8_t> local_state,
    bool dia) {
  const rust::Slice<const uint8_t> slice(bytes.data(), bytes.size());
  auto export_data =
      dia       ? foundation::parse_dia_bookmarks(slice)
      : sidebar ? foundation::parse_arc_sidebar(
                      slice, rust::Slice<const uint8_t>(local_state.data(),
                                                        local_state.size()))
                : foundation::parse_arc_export(slice);
  CanonicalizeArcExport(*export_data);
  return export_data;
}

foundation::ArcImportPreview WorkspaceService::PreviewArcImport(
    const foundation::ArcExport& export_data,
    size_t part,
    bool dia) const {
  auto preview =
      foundation::preview_arc_import(*workspace_, export_data, part);
  if (!CanMutate()) {
    preview.ok = false;
    preview.error = "Workspace is not loaded. Check storage state.";
    return preview;
  }
  return preview;
}

foundation::ArcImportPreview WorkspaceService::ApplyArcImport(
    foundation::ArcExport& export_data,
    size_t part,
    bool new_profile,
    bool dia) {
  if (!CanMutate())
    return PreviewArcImport(export_data, part, dia);
  auto result = foundation::apply_arc_import(*workspace_, export_data, part,
                                             new_profile);
  if (result.ok &&
      (result.new_spaces || result.new_pins || result.new_favorites ||
       result.new_folders || result.moved_pins)) {
    auto saved = SpacesChanged({true, 0, rust::String()});
    if (!saved.ok) {
      result.ok = false;
      result.error = std::move(saved.error);
    }
  }
  return result;
}

}  // namespace myarc
