#include "myarc/direct_sync_files.h"

#include <optional>
#include <utility>

#include "base/files/file_util.h"
#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/logging.h"
#include "base/values.h"

namespace myarc {

namespace {

constexpr size_t kMaxMirrorBytes = 20 * 1024 * 1024;
constexpr size_t kMaxSettingsDepth = 16;
// settings_sync.rs's BASE_FILE_NAME.
constexpr char kSettingsSyncBaseFile[] = "myarc-settings-v1.sync-base.json";
// Starts the keys that settings_sync.cc keeps apart for each OS.
constexpr char kShortcutsPrefix[] = "shortcuts.";

base::DictValue ParseSettings(std::string_view json) {
  std::optional<base::DictValue> dict =
      base::JSONReader::ReadDict(json, base::JSON_PARSE_RFC, kMaxSettingsDepth);
  return dict ? std::move(*dict) : base::DictValue();
}

std::string ToJson(const base::DictValue& dict) {
  return base::WriteJson(dict).value_or("{}");
}

foundation::SettingsSyncPlan Prepare(const DirectSettingsRequest& request,
                                     const std::string& json) {
  return foundation::prepare_settings_sync(
      request.target, rust::Str(json.data(), json.size()), request.spaces);
}

// Merges the main device's settings as if this device had none of its own, then
// puts back to its default whatever that leaves out.
foundation::SettingsSyncPlan PrepareAuthoritative(
    const DirectSettingsRequest& request) {
  const base::DictValue ours = ParseSettings(request.json);
  base::DictValue plain;
  base::DictValue changes;
  for (const auto [key, value] : ours) {
    if (key.starts_with(kShortcutsPrefix) && !request.same_os) {
      plain.Set(key, value.Clone());
      continue;
    }
    plain.Set(key, base::Value());
    if (!value.is_none()) {
      changes.Set(key, base::Value());
    }
  }
  foundation::SettingsSyncPlan plan = Prepare(request, ToJson(plain));
  if (plan.ok) {
    changes.Merge(ParseSettings(std::string(plan.local)));
    plan.local =
        changes.empty() ? rust::String() : rust::String(ToJson(changes));
  }
  return plan;
}

}  // namespace

std::string ReadMirrorFile(const base::FilePath& path) {
  std::string content;
  if (!base::ReadFileToStringWithMaxSize(path, &content, kMaxMirrorBytes)) {
    content.clear();
  }
  return content;
}

bool WriteMirrorFile(const base::FilePath& path, std::string_view content) {
  if (content.empty()) {
    return base::DeleteFile(path);
  }
  return base::CreateDirectory(path.DirName()) &&
         base::WriteFile(path, content);
}

DirectSettingsPrepared PrepareDirectSettings(
    const DirectSettingsRequest& request) {
  const auto dir = [](const rust::String& path) {
    return base::FilePath::FromUTF8Unsafe(std::string(path));
  };
  // The merge refuses a missing folder.
  base::CreateDirectory(dir(request.target.folder));
  const base::FilePath base_dir = dir(request.target.base_dir);
  base::CreateDirectory(base_dir);
  if (request.joining || request.authoritative) {
    base::DeleteFile(base_dir.AppendASCII(kSettingsSyncBaseFile));
    base::DeleteFile(request.mirror);
  }
  const std::string before = ReadMirrorFile(request.mirror);
  DirectSettingsPrepared out;
  if (!request.remote.empty()) {
    // Safe to replace the whole file: each setting carries a revision, and the
    // last sync, kept apart, knows those this device has.
    if (WriteMirrorFile(request.mirror, request.remote)) {
      out.plan = request.authoritative ? PrepareAuthoritative(request)
                                       : Prepare(request, request.json);
      if (out.plan.ok) {
        return out;
      }
      LOG(WARNING) << "Direct Sync dropped settings from another device: "
                   << std::string(out.plan.error);
    }
    out.unreadable = true;
    WriteMirrorFile(request.mirror, before);
    if (request.authoritative) {
      // This device's own must not go out in their place.
      out.plan = {};
      out.plan.ok = false;
      out.plan.error = kDirectSyncUnreadable;
      return out;
    }
  }
  out.plan = Prepare(request, request.json);
  if (!out.plan.ok) {
    // As with the workspace, a damaged mirror is only a copy.
    base::DeleteFile(request.mirror);
    out.plan = Prepare(request, request.json);
  }
  return out;
}

foundation::FolderSyncCommit CommitDirectSettings(
    const DirectSettingsRequest& request,
    const std::string& json,
    const foundation::SettingsSyncPlan& plan) {
  return foundation::commit_settings_sync(
      request.target, rust::Str(json.data(), json.size()), request.spaces,
      plan);
}

}  // namespace myarc
