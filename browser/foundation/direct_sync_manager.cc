#include "myarc/direct_sync_manager.h"

#include <algorithm>
#include <utility>

#include "base/auto_reset.h"
#include "base/files/file_util.h"
#include "base/files/important_file_writer.h"
#include "base/functional/bind.h"
#include "base/hash/hash.h"
#include "base/location.h"
#include "base/logging.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/thread_pool.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/profiles/keep_alive/profile_keep_alive_types.h"
#include "chrome/browser/profiles/keep_alive/scoped_profile_keep_alive.h"
#include "chrome/browser/profiles/nuke_profile_directory_utils.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_attributes_entry.h"
#include "chrome/browser/profiles/profile_attributes_storage.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/common/pref_names.h"
#include "components/prefs/pref_service.h"
#include "myarc/agent_profile.h"
#include "myarc/icloud_sync_prefs.h"
#include "myarc/settings_sync.h"
#include "myarc/spaces_index.h"
#include "myarc/workspace_service.h"

namespace myarc {

namespace {

// Unmerged documents held for one Profile, each up to 8 MiB.
constexpr size_t kMaxRemotes = 16;
// Profiles loaded at once only to sync.
constexpr size_t kMaxLoading = 4;
constexpr size_t kMaxDeletedKeys = 64;
// Long enough for a burst of clicks.
constexpr base::TimeDelta kGlobalDebounce = base::Seconds(1);
// How long a device that just joined waits for the others' settings.
constexpr base::TimeDelta kJoinSettingsWait = base::Seconds(20);
// How long after the last thing a main device replaced here it counts as done.
constexpr base::TimeDelta kMainQuiet = base::Seconds(10);
constexpr base::TimeDelta kArchiveDelay = base::Seconds(3);
// Next to a workspace file: what was there before a main device's replaced it.
constexpr char kWorkspaceFile[] = "myarc-workspace-v1.json";
constexpr char kBackupSuffix[] = ".pre-sync.bak";
// After a Profile's directory in awaiting_. No directory name has a "/".
constexpr char kSettingsSlot[] = "/settings";

std::string SettingsSlot(const std::string& dir) {
  return dir + kSettingsSlot;
}

bool IsQuitting() {
  return !g_browser_process || g_browser_process->IsShuttingDown();
}

// Blocking. Copies the workspace file of each Profile in `profiles`, if any.
bool BackUpFiles(const std::vector<base::FilePath>& profiles) {
  for (const base::FilePath& profile : profiles) {
    const base::FilePath file = profile.AppendASCII(kWorkspaceFile);
    if (!base::PathExists(file)) {
      continue;
    }
    std::string content;
    if (!base::ReadFileToString(file, &content) ||
        !base::ImportantFileWriter::WriteFileAtomically(
            base::FilePath(file.value() + kBackupSuffix), content)) {
      return false;
    }
  }
  return true;
}

template <typename T>
void AddBounded(std::vector<T>& list, T value) {
  if (list.size() >= kMaxRemotes) {
    // The newest matter most; an older one is usually part of them.
    list.erase(list.begin());
  }
  list.push_back(std::move(value));
}

}  // namespace

// static
DirectSyncManager& DirectSyncManager::Get() {
  static base::NoDestructor<DirectSyncManager> manager;
  manager->Init();
  return *manager;
}

DirectSyncManager::DirectSyncManager() = default;
DirectSyncManager::~DirectSyncManager() = default;

void DirectSyncManager::Init() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (profile_manager_ || shut_down_ || !g_browser_process) {
    return;
  }
  ProfileManager* manager = g_browser_process->profile_manager();
  PrefService* local_state = g_browser_process->local_state();
  if (!manager || !local_state ||
      !local_state->FindPreference(kDirectSyncStatePref)) {
    return;
  }
  profile_manager_ = manager;
  local_state_ = local_state;
  user_data_dir_ = manager->user_data_dir();
  io_runner_ = base::ThreadPool::CreateSequencedTaskRunner(
      {base::MayBlock(), base::TaskPriority::USER_VISIBLE,
       base::TaskShutdownBehavior::BLOCK_SHUTDOWN});
  manager->AddObserver(this);
  manager->GetProfileAttributesStorage().AddObserver(this);
  LoadState();
  // Unretained: the registrar goes with the Profile manager.
  registrar_.Init(local_state);
  registrar_.Add(kDirectSyncEnabled,
                 base::BindRepeating(&DirectSyncManager::OnEnabledChanged,
                                     base::Unretained(this)));
  const auto changed = base::BindRepeating(
      &DirectSyncManager::OnGlobalSettingsChanged, base::Unretained(this));
  for (const std::string& pref : SyncedAppPrefs(*local_state)) {
    registrar_.Add(pref, changed);
  }
  // A rule may name a Space that only now exists.
  if (local_state->FindPreference(kSpacesIndexPref)) {
    registrar_.Add(kSpacesIndexPref, changed);
  }
}

void DirectSyncManager::OnProfileManagerDestroying() {
  shut_down_ = true;
  // Destroying the client stops the helper, so no socket stays open.
  client_.reset();
  ++generation_;
  main_timer_.Stop();
  archive_timer_.Stop();
  global_timer_.Stop();
  registrar_.Reset();
  keep_alives_.clear();
  profile_manager_->GetProfileAttributesStorage().RemoveObserver(this);
  profile_manager_->RemoveObserver(this);
  profile_manager_ = nullptr;
  local_state_ = nullptr;
}

// ---- The switch ----

bool DirectSyncManager::enabled() const {
  return local_state_ && local_state_->GetBoolean(kDirectSyncEnabled);
}

void DirectSyncManager::SetEnabled(bool enabled) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!local_state_ || enabled == this->enabled()) {
    return;
  }
  if (enabled) {
    check_all_ = true;
    SaveState();
  }
  local_state_->SetBoolean(kDirectSyncEnabled, enabled);
}

void DirectSyncManager::OnEnabledChanged() {
  if (!enabled()) {
    if (client_) {
      Reset();
      for (const auto& [dir, service] : services_) {
        service->OnDirectSyncSwitched(false);
      }
    }
    NotifyChanged();
    return;
  }
  // Nothing runs before a Profile that syncs is open.
  if (client_ || services_.empty()) {
    return;
  }
  for (const auto& [dir, service] : services_) {
    service->OnDirectSyncSwitched(true);
  }
  client_ = std::make_unique<IrohSyncClient>(
      user_data_dir_.AppendASCII("myarc-iroh-sync"));
  client_->AddObserver(this);
  client_->Start(local_state_->GetString(kDirectSyncRelayUrl));
}

void DirectSyncManager::Reset() {
  client_.reset();
  ++generation_;
  // What came and wasn't merged comes again.
  queue_.clear();
  new_profiles_.clear();
  loading_.clear();
  restarted_.clear();
  failed_.clear();
  keep_alives_.clear();
  main_timer_.Stop();
  archiving_.clear();
  archive_timer_.Stop();
  global_timer_.Stop();
  global_replacement_.clear();
  global_remotes_.clear();
  global_joining_ = false;
  global_in_flight_ = false;
  global_again_ = false;
  global_push_in_flight_ = false;
  global_mirror_.clear();
  global_error_.clear();
  global_push_error_.clear();
}

std::string DirectSyncManager::error() const {
  if (!global_error_.empty()) {
    return global_error_;
  }
  for (const auto& [dir, service] : services_) {
    if (std::string error = service->DirectSyncError(); !error.empty()) {
      return error;
    }
  }
  return global_push_error_;
}

base::CallbackListSubscription DirectSyncManager::Subscribe(
    base::RepeatingClosure callback) {
  return changed_.Add(std::move(callback));
}

void DirectSyncManager::NotifyChanged() {
  changed_.Notify();
}

void DirectSyncManager::SyncNow() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!client_) {
    return;
  }
  failed_.clear();
  global_error_.clear();
  global_push_error_.clear();
  client_->SyncNow();
  if (!awaiting_.empty() && !backed_up_) {
    BackUpWorkspaces();
  }
  for (const auto& [dir, service] : services_) {
    if (CanSync(dir)) {
      service->DirectSyncNow();
    }
  }
  ScheduleGlobalSync();
  Pump();
  NotifyChanged();
}

// ---- State ----

void DirectSyncManager::LoadState() {
  const base::DictValue& state = local_state_->GetDict(kDirectSyncStatePref);
  const auto epoch = [](const base::Value* value) {
    int64_t number = 0;
    return value && value->is_string() &&
                   base::StringToInt64(value->GetString(), &number)
               ? std::max<int64_t>(number, 0)
               : 0;
  };
  epoch_ = epoch(state.Find("epoch"));
  if (const base::DictValue* awaiting = state.FindDict("awaiting")) {
    for (const auto [slot, value] : *awaiting) {
      awaiting_[slot] = epoch(&value);
    }
  }
  if (const base::DictValue* restart = state.FindDict("restart")) {
    for (const auto [dir, joined] : *restart) {
      restart_[dir] = joined.GetIfBool().value_or(false);
    }
  }
  if (const base::ListValue* deleted = state.FindList("deleted")) {
    for (const base::Value& key : *deleted) {
      if (key.is_string()) {
        deleted_.insert(key.GetString());
      }
    }
  }
  if (const base::DictValue* keys = state.FindDict("keys")) {
    for (const auto [dir, value] : *keys) {
      const base::DictValue* dict = value.GetIfDict();
      const std::string* name = dict ? dict->FindString("name") : nullptr;
      const std::string* key = dict ? dict->FindString("key") : nullptr;
      if (name && key && IsProfileKey(*key)) {
        remembered_[dir] = {*name, *key};
      }
    }
  }
  if (const base::ListValue* archived = state.FindList("archived")) {
    for (const base::Value& dir : *archived) {
      if (dir.is_string()) {
        archived_.insert(dir.GetString());
      }
    }
  }
  backed_up_ = state.FindBool("backed_up").value_or(false);
  check_all_ = state.FindBool("check_all").value_or(false);
}

void DirectSyncManager::SaveState() {
  if (!local_state_) {
    return;
  }
  base::DictValue awaiting;
  for (const auto& [slot, epoch] : awaiting_) {
    awaiting.Set(slot, base::NumberToString(epoch));
  }
  base::DictValue restart;
  for (const auto& [dir, joined] : restart_) {
    restart.Set(dir, joined);
  }
  base::ListValue deleted;
  for (const std::string& key : deleted_) {
    deleted.Append(key);
  }
  base::ListValue archived;
  for (const std::string& dir : archived_) {
    archived.Append(dir);
  }
  base::DictValue keys;
  for (const auto& [dir, remembered] : remembered_) {
    keys.Set(dir, base::DictValue()
                      .Set("name", remembered.name)
                      .Set("key", remembered.key));
  }
  local_state_->SetDict(kDirectSyncStatePref,
                        base::DictValue()
                            .Set("epoch", base::NumberToString(epoch_))
                            .Set("awaiting", std::move(awaiting))
                            .Set("restart", std::move(restart))
                            .Set("deleted", std::move(deleted))
                            .Set("keys", std::move(keys))
                            .Set("archived", std::move(archived))
                            .Set("backed_up", backed_up_)
                            .Set("check_all", check_all_));
}

// ---- Profiles ----

std::map<std::string, SyncedProfile> DirectSyncManager::Profiles() const {
  if (!profile_manager_) {
    return {};
  }
  std::map<std::string, std::string> first_spaces;
  for (const IndexedSpace& space : ReadSpacesIndex(*local_state_)) {
    if (!space.agent) {
      // In order within each Profile, so the first one stays.
      first_spaces.try_emplace(space.profile_dir, space.name);
    }
  }
  ProfileAttributesStorage& storage =
      profile_manager_->GetProfileAttributesStorage();
  std::vector<ProfileKeyInput> profiles;
  for (const ProfileAttributesEntry* entry :
       storage.GetAllProfilesAttributes()) {
    const std::string dir = entry->GetPath().BaseName().AsUTF8Unsafe();
    if (entry->IsOmitted() || entry->IsEphemeral() || IsAgentProfileDir(dir) ||
        IsProfileDirectoryMarkedForDeletion(entry->GetPath())) {
      continue;
    }
    const std::u16string name = entry->GetName();
    ProfileKeyInput input{.dir = dir, .name = base::UTF16ToUTF8(name)};
    // "Your Chromium" is how the first Profile is called until renamed.
    input.generic_name =
        entry->IsUsingDefaultName() || name == u"Your Chromium" ||
        storage.IsDefaultProfileName(
            name, /*include_check_for_legacy_profile_name=*/true);
    if (const auto space = first_spaces.find(dir);
        space != first_spaces.end()) {
      input.first_space = space->second;
    }
    if (const auto known = remembered_.find(dir);
        known != remembered_.end() && known->second.name == input.name) {
      input.remembered = known->second.key;
    }
    profiles.push_back(std::move(input));
  }
  return AssignProfileKeys(std::move(profiles));
}

bool DirectSyncManager::IsArchived(const std::string& dir) const {
  return archived_.contains(dir);
}

bool DirectSyncManager::CanSync(const std::string& dir) const {
  return IsRegular(dir) && !IsArchived(dir);
}

bool DirectSyncManager::IsRegular(const std::string& dir) const {
  if (!profile_manager_ || IsAgentProfileDir(dir)) {
    return false;
  }
  const base::FilePath path = ProfilePath(dir);
  const ProfileAttributesEntry* entry =
      profile_manager_->GetProfileAttributesStorage()
          .GetProfileAttributesWithPath(path);
  return entry && !entry->IsOmitted() && !entry->IsEphemeral() &&
         !IsProfileDirectoryMarkedForDeletion(path);
}

base::FilePath DirectSyncManager::ProfilePath(const std::string& dir) const {
  return user_data_dir_.Append(base::FilePath::FromUTF8Unsafe(dir));
}

void DirectSyncManager::RememberKey(const std::string& dir,
                                    const std::string& key) {
  const ProfileAttributesEntry* entry =
      profile_manager_->GetProfileAttributesStorage()
          .GetProfileAttributesWithPath(ProfilePath(dir));
  if (entry) {
    remembered_[dir] = {base::UTF16ToUTF8(entry->GetName()), key};
    SaveState();
  }
}

void DirectSyncManager::OnProfileWillBeRemoved(const base::FilePath& path) {
  if (!enabled()) {
    return;
  }
  const std::string dir = path.BaseName().AsUTF8Unsafe();
  // It is marked for deletion by now, so Profiles() leaves it out.
  const ProfileAttributesEntry* entry =
      profile_manager_->GetProfileAttributesStorage()
          .GetProfileAttributesWithPath(path);
  if (!entry || entry->IsOmitted() || entry->IsEphemeral() ||
      IsAgentProfileDir(dir)) {
    return;
  }
  const auto known = remembered_.find(dir);
  if (deleted_.size() < kMaxDeletedKeys) {
    deleted_.insert(known != remembered_.end()
                        ? known->second.key
                        : NormalizeProfileKey(
                              base::UTF16ToUTF8(entry->GetName())));
  }
  remembered_.erase(dir);
  archived_.erase(dir);
  awaiting_.erase(dir);
  awaiting_.erase(SettingsSlot(dir));
  restart_.erase(dir);
  queue_.erase(dir);
  SaveState();
}

rust::Vec<foundation::SyncSpaceRef> DirectSyncManager::SpaceRefs() const {
  rust::Vec<foundation::SyncSpaceRef> refs;
  if (!local_state_) {
    return refs;
  }
  const std::map<std::string, SyncedProfile> profiles = Profiles();
  for (const IndexedSpace& space : ReadSpacesIndex(*local_state_)) {
    const auto profile = profiles.find(space.profile_dir);
    if (!space.agent && profile != profiles.end()) {
      refs.push_back({.profile_dir = rust::String::lossy(space.profile_dir),
                      .profile_name = rust::String::lossy(profile->second.key),
                      .space_id = space.space_id,
                      .space_name = rust::String::lossy(space.name)});
    }
  }
  return refs;
}

void DirectSyncManager::AddService(WorkspaceService& service,
                                   const std::string& dir) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!IsRegular(dir)) {
    return;
  }
  services_[dir] = &service;
  std::string relay_url;
  if (service.TakeOldDirectSyncPrefs(relay_url) &&
      !local_state_->HasPrefPath(kDirectSyncEnabled)) {
    // It synced by itself with an older build. Its pairing doesn't carry over.
    if (!relay_url.empty()) {
      local_state_->SetString(kDirectSyncRelayUrl, relay_url);
    }
    SetEnabled(true);
  }
  if (client_) {
    service.OnDirectSyncSwitched(true);
    Pump();
  } else {
    OnEnabledChanged();
  }
}

void DirectSyncManager::RemoveService(const std::string& dir) {
  services_.erase(dir);
  keep_alives_.erase(dir);
  loading_.erase(dir);
  restarted_.erase(dir);
}

bool DirectSyncManager::IsSyncing(const std::string& dir) const {
  return enabled() && CanSync(dir);
}

// ---- Pairing ----

const IrohSyncClient::PairRequest* DirectSyncManager::pair_request() const {
  return client_ ? client_->pair_request() : nullptr;
}

void DirectSyncManager::PairNearbyDevice(
    std::string_view node_id,
    IrohSyncClient::DoneCallback callback) {
  if (!client_) {
    std::move(callback).Run("Direct Sync is off.");
    return;
  }
  client_->PairNearbyDevice(node_id, IrohSyncClient::PairMode::kPreferSelf,
                            std::move(callback));
}

void DirectSyncManager::RespondToPairRequest(
    std::string_view session_id,
    bool accept,
    IrohSyncClient::DoneCallback callback) {
  if (!client_) {
    std::move(callback).Run("Direct Sync is off.");
    return;
  }
  client_->RespondToPairRequest(session_id, accept, std::move(callback));
}

void DirectSyncManager::StartCodePair(
    IrohSyncClient::PairCodeCallback callback) {
  if (!client_) {
    std::move(callback).Run(
        base::unexpected(std::string("Direct Sync is off.")));
    return;
  }
  client_->StartCodePair(std::move(callback));
}

void DirectSyncManager::CancelCodePair() {
  if (client_) {
    client_->CancelCodePair();
  }
}

void DirectSyncManager::JoinWithCode(std::string_view code,
                                     IrohSyncClient::DoneCallback callback) {
  if (!client_) {
    std::move(callback).Run("Direct Sync is off.");
    return;
  }
  client_->JoinWithCode(code, IrohSyncClient::PairMode::kPreferPeer,
                        std::move(callback));
}

void DirectSyncManager::Leave(IrohSyncClient::DoneCallback callback) {
  if (!client_) {
    std::move(callback).Run("Direct Sync is off.");
    return;
  }
  client_->Leave(base::BindOnce(
      [](base::WeakPtr<DirectSyncManager> manager,
         IrohSyncClient::DoneCallback callback, const std::string& error) {
        if (manager && manager->client_ && error.empty()) {
          manager->epoch_ = 0;
          manager->awaiting_.clear();
          manager->restart_.clear();
          manager->deleted_.clear();
          manager->remembered_.clear();
          manager->queue_.clear();
          manager->new_profiles_.clear();
          manager->main_timer_.Stop();
          manager->archiving_.clear();
          manager->archive_timer_.Stop();
          manager->archived_.clear();
          manager->global_replacement_.clear();
          manager->global_remotes_.clear();
          manager->global_joining_ = false;
          manager->global_error_.clear();
          manager->global_push_error_.clear();
          manager->local_state_->ClearPref(kDirectSyncPushedGlobal);
          manager->SaveState();
          for (const auto& [dir, service] : manager->services_) {
            service->ForgetDirectSync();
          }
          manager->NotifyChanged();
        }
        std::move(callback).Run(error);
      },
      weak_factory_.GetWeakPtr(), std::move(callback)));
}

void DirectSyncManager::OnPaired(const IrohSyncClient::Paired& paired) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!client_) {
    return;
  }
  using InitialSync = IrohSyncClient::Paired::InitialSync;
  // The user just decided anew, so nothing of an earlier pairing counts.
  epoch_ = 0;
  awaiting_.clear();
  restart_.clear();
  restarted_.clear();
  failed_.clear();
  deleted_.clear();
  queue_.clear();
  new_profiles_.clear();
  check_all_ = false;
  main_timer_.Stop();
  archiving_.clear();
  archive_timer_.Stop();
  global_replacement_.clear();
  global_remotes_.clear();
  if (paired.initial_sync == InitialSync::kReceiveAuthoritative) {
    for (const auto& [dir, profile] : Profiles()) {
      if (!IsArchived(dir)) {
        awaiting_[dir] = paired.replace_epoch;
        awaiting_[SettingsSlot(dir)] = paired.replace_epoch;
      }
    }
    backed_up_ = false;
    awaiting_[kGlobalSyncKey] = paired.replace_epoch;
    global_joining_ = false;
    SaveState();
    for (const auto& [dir, service] : services_) {
      service->ForgetDirectSync();
    }
    BackUpWorkspaces();
    return;
  }
  if (paired.initial_sync == InitialSync::kSendAuthoritative) {
    epoch_ = std::max<int64_t>(paired.replace_epoch, 1);
  }
  RestartAll(paired.initial_sync == InitialSync::kMerge && paired.joined);
}

void DirectSyncManager::RestartAll(bool joined) {
  for (const auto& [dir, profile] : Profiles()) {
    if (!IsArchived(dir)) {
      restart_[dir] = joined;
    }
  }
  SaveState();
  local_state_->ClearPref(kDirectSyncPushedGlobal);
  global_joining_ = joined;
  global_wait_until_ = base::TimeTicks::Now() + kJoinSettingsWait;
  SyncGlobal();
  Pump();
}

void DirectSyncManager::OnSyncStatusChanged() {
  if (check_all_ && client_ && client_->ready() &&
      std::ranges::any_of(client_->status().devices,
                          [](const auto& device) { return !device.is_self; })) {
    check_all_ = false;
    for (const auto& [dir, profile] : Profiles()) {
      if (!services_.contains(dir) && !awaiting_.contains(dir) &&
          !IsArchived(dir)) {
        restart_.try_emplace(dir, false);
      }
    }
    SaveState();
    Pump();
  }
  NotifyChanged();
}

void DirectSyncManager::OnSyncReady() {
  // Sends what changed while the helper was not running.
  for (const auto& [dir, service] : services_) {
    if (CanSync(dir)) {
      service->SyncFolderNow();
    }
  }
  failed_.clear();
  ScheduleGlobalSync();
  if (!awaiting_.empty() && !backed_up_) {
    BackUpWorkspaces();
  }
  if (!awaiting_.empty() && !awaiting_.contains(kGlobalSyncKey)) {
    main_timer_.Start(FROM_HERE, kMainQuiet, this,
                      &DirectSyncManager::OnMainQuiet);
  }
  Pump();
}

bool DirectSyncManager::HasPeerOnThisOs() const {
#if BUILDFLAG(IS_MAC)
  constexpr std::string_view kOs = "macos";
#else
  constexpr std::string_view kOs = "linux";
#endif
  return client_ && std::ranges::any_of(
                        client_->status().devices, [&](const auto& device) {
                          return !device.is_self && device.os == kOs;
                        });
}

// ---- The main device ----

bool DirectSyncManager::AwaitsWorkspace(const std::string& dir) const {
  return awaiting_.contains(dir);
}

bool DirectSyncManager::AwaitsSettings(const std::string& dir) const {
  return awaiting_.contains(SettingsSlot(dir));
}

void DirectSyncManager::OnWorkspaceReplaced(const std::string& dir) {
  if (archiving_.erase(dir)) {
    archived_.insert(dir);
    awaiting_.erase(dir);
    awaiting_.erase(SettingsSlot(dir));
    SaveState();
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(&DirectSyncManager::Release,
                                  weak_factory_.GetWeakPtr(), dir));
    return;
  }
  StopWaiting(dir);
}

void DirectSyncManager::OnSettingsReplaced(const std::string& dir) {
  StopWaiting(SettingsSlot(dir));
}

void DirectSyncManager::StopWaiting(const std::string& slot) {
  if (!awaiting_.erase(slot)) {
    return;
  }
  SaveState();
  if (awaiting_.empty()) {
    main_timer_.Stop();
  } else {
    main_timer_.Start(FROM_HERE, kMainQuiet, this,
                      &DirectSyncManager::OnMainQuiet);
  }
}

void DirectSyncManager::OnMainQuiet() {
  // The main device sends the browser's settings last. Without them, it isn't
  // done, however long it takes.
  if (awaiting_.empty() || awaiting_.contains(kGlobalSyncKey)) {
    return;
  }
  bool busy = false;
  std::set<std::string> extra;
  for (auto it = awaiting_.begin(); it != awaiting_.end();) {
    const std::string dir = it->first.substr(0, it->first.find('/'));
    if (queue_.contains(dir) || keep_alives_.contains(dir)) {
      busy = true;
    } else if (awaiting_.contains(dir)) {
      extra.insert(dir);
    } else {
      // Its workspace came without settings, so its own go on.
      restart_[dir] = false;
      it = awaiting_.erase(it);
      continue;
    }
    ++it;
  }
  if (busy) {
    // Nothing is archived before everything the main device has is here.
    main_timer_.Start(FROM_HERE, kMainQuiet, this,
                      &DirectSyncManager::OnMainQuiet);
  } else if (!extra.empty() && ProfileToShow().empty()) {
    // The main device has no Profile in use, and one must stay.
    for (const std::string& dir : extra) {
      awaiting_.erase(dir);
      awaiting_.erase(SettingsSlot(dir));
      restart_[dir] = false;
    }
  } else if (!extra.empty()) {
    archiving_ = std::move(extra);
    archive_timer_.Start(FROM_HERE, kArchiveDelay, this,
                         &DirectSyncManager::ArchiveProfiles);
    NotifyChanged();
  }
  SaveState();
  Pump();
}

base::FilePath DirectSyncManager::ProfileToShow() const {
  for (const auto& [dir, profile] : Profiles()) {
    if (!IsArchived(dir) && !awaiting_.contains(dir)) {
      return ProfilePath(dir);
    }
  }
  return base::FilePath();
}

void DirectSyncManager::ArchiveProfiles() {
  const std::string empty = WorkspaceService::EmptyWorkspace();
  for (const std::string& dir : archiving_) {
    queue_[dir] = {Remote{.authoritative = true, .json = empty}};
  }
  Pump();
}

void DirectSyncManager::Unarchive(const std::string& dir) {
  if (!archived_.erase(dir)) {
    return;
  }
  restart_[dir] = false;
  SaveState();
  Pump();
}

void DirectSyncManager::BackUpWorkspaces() {
  std::vector<base::FilePath> profiles;
  for (const auto& [dir, profile] : Profiles()) {
    if (IsArchived(dir)) {
      continue;  // Its backup is what it had before.
    }
    if (const auto service = services_.find(dir); service != services_.end()) {
      service->second->Save();
    }
    profiles.push_back(ProfilePath(dir));
  }
  io_runner_->PostTaskAndReplyWithResult(
      FROM_HERE, base::BindOnce(&BackUpFiles, std::move(profiles)),
      base::BindOnce(&DirectSyncManager::OnBackedUp,
                     weak_factory_.GetWeakPtr(), generation_));
}

void DirectSyncManager::OnBackedUp(int generation, bool ok) {
  if (generation != generation_ || !local_state_) {
    return;
  }
  if (!ok) {
    // Nothing is replaced until this works; Sync tries again.
    SetGlobalError(
        "Direct Sync can’t back up your Spaces, so it changed nothing. Check "
        "disk space, then press Sync.");
    return;
  }
  backed_up_ = true;
  SaveState();
  SyncGlobal();
  Pump();
}

// ---- Documents ----

IrohSyncClient::Document DirectSyncManager::Address(const std::string& dir,
                                                    std::string json) {
  IrohSyncClient::Document document{.replace_epoch = epoch_,
                                    .json = std::move(json)};
  const std::map<std::string, SyncedProfile> profiles = Profiles();
  if (const auto profile = profiles.find(dir); profile != profiles.end()) {
    document.profile_key = profile->second.key;
    document.profile_name = profile->second.name;
    if (profile->second.from_space) {
      RememberKey(dir, profile->second.key);
    }
  }
  return document;
}

// static
std::string DirectSyncManager::Hash(const IrohSyncClient::Document& document) {
  return base::NumberToString(base::PersistentHash(base::StrCat(
      {document.profile_key, "\n",
       base::NumberToString(document.replace_epoch), "\n", document.json})));
}

void DirectSyncManager::PushWorkspace(const IrohSyncClient::Document& document,
                                      IrohSyncClient::DoneCallback callback) {
  if (!client_ || document.profile_key.empty()) {
    std::move(callback).Run("Direct Sync is off.");
    return;
  }
  client_->PushWorkspace(document, std::move(callback));
}

void DirectSyncManager::PushSettings(const IrohSyncClient::Document& document,
                                     IrohSyncClient::DoneCallback callback) {
  if (!client_ || document.profile_key.empty()) {
    std::move(callback).Run("Direct Sync is off.");
    return;
  }
  client_->PushSettings(document, std::move(callback));
}

void DirectSyncManager::OnRemoteWorkspace(IrohSyncClient::Document document) {
  OnRemote(std::move(document), /*settings=*/false);
}

void DirectSyncManager::OnRemoteSettings(IrohSyncClient::Document document) {
  OnRemote(std::move(document), /*settings=*/true);
}

void DirectSyncManager::OnRemote(IrohSyncClient::Document document,
                                 bool settings) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!client_ || !profile_manager_) {
    return;
  }
  const std::string& key = document.profile_key;
  if (settings && key == kGlobalSyncKey) {
    const auto awaited = awaiting_.find(kGlobalSyncKey);
    if (awaited == awaiting_.end()) {
      AddBounded(global_remotes_, std::move(document.json));
    } else if (document.replace_epoch >= awaited->second) {
      global_replacement_ = std::move(document.json);
    } else {
      return;
    }
    if (global_error_ == kDirectSyncUnreadable) {
      SetGlobalError(std::string());  // Unless this one can't be read too.
    }
    ScheduleGlobalSync();
    return;
  }
  if (!IsProfileKey(key)) {
    LOG(WARNING) << "Direct Sync skipped a Profile with an invalid key";
    return;
  }
  Remote remote{.settings = settings, .json = std::move(document.json)};
  if (const auto made = new_profiles_.find(key); made != new_profiles_.end()) {
    AddBounded(made->second.remotes, std::move(remote));
    CreateNextProfile();
    return;
  }
  const std::map<std::string, SyncedProfile> profiles = Profiles();
  const auto found = std::ranges::find_if(
      profiles, [&](const auto& entry) { return entry.second.key == key; });
  if (found == profiles.end()) {
    if (deleted_.contains(key)) {
      return;
    }
    if (profiles.size() + new_profiles_.size() >= kMaxIndexedProfiles) {
      LOG(WARNING) << "Direct Sync has no room for another Profile";
      return;
    }
    NewProfile& made = new_profiles_[key];
    made.name = document.profile_name.empty() ? key : document.profile_name;
    made.remotes.push_back(std::move(remote));
    CreateNextProfile();
    return;
  }
  const std::string& dir = found->first;
  if (found->second.from_space) {
    RememberKey(dir, key);
  }
  if (!settings && IsArchived(dir)) {
    // A Profile of that name exists again. This one is empty, so it becomes it.
    Unarchive(dir);
  }
  if (!settings && archiving_.erase(dir) && archiving_.empty()) {
    archive_timer_.Stop();  // Just in time.
  }
  if (const auto awaited =
          awaiting_.find(settings ? SettingsSlot(dir) : dir);
      awaited != awaiting_.end()) {
    if (document.replace_epoch < awaited->second) {
      // From before the pairing. The main device's replaces it anyway.
      return;
    }
    remote.authoritative = true;
  }
  AddBounded(queue_[dir], std::move(remote));
  Pump();
}

void DirectSyncManager::Pump() {
  // Whatever waits here waits in the document too, so it can wait for ready.
  if (!client_ || !client_->ready() || !profile_manager_ || IsQuitting() ||
      (!awaiting_.empty() && !backed_up_)) {
    return;
  }
  std::set<std::string> dirs;
  for (const auto& [dir, remotes] : queue_) {
    dirs.insert(dir);
  }
  for (const auto& [dir, joined] : restart_) {
    if (!restarted_.contains(dir) && !failed_.contains(dir)) {
      dirs.insert(dir);
    }
  }
  for (const std::string& dir : dirs) {
    if (!CanSync(dir)) {
      queue_.erase(dir);
      restart_.erase(dir);
      continue;
    }
    if (const auto service = services_.find(dir); service != services_.end()) {
      Deliver(dir, *service->second);
    } else if (!loading_.contains(dir) && loading_.size() < kMaxLoading) {
      LoadProfile(dir);
    }
  }
}

void DirectSyncManager::Deliver(const std::string& dir,
                                WorkspaceService& service) {
  // Closing the Profile's last window must not cut this short.
  if (!keep_alives_.contains(dir)) {
    Profile* profile = profile_manager_->GetProfileByPath(ProfilePath(dir));
    if (auto keep_alive = profile ? ScopedProfileKeepAlive::TryAcquire(
                                        profile,
                                        ProfileKeepAliveOrigin::kBackgroundSync)
                                  : nullptr) {
      keep_alives_[dir] = std::move(keep_alive);
    }
  }
  std::vector<Remote> remotes;
  if (const auto queued = queue_.find(dir); queued != queue_.end()) {
    remotes = std::move(queued->second);
    queue_.erase(queued);
  }
  if (const auto restart = restart_.find(dir);
      restart != restart_.end() && !failed_.contains(dir) &&
      restarted_.insert(dir).second) {
    service.RestartDirectSync(/*joined=*/restart->second);
  }
  for (Remote& remote : remotes) {
    if (remote.settings) {
      service.TakeRemoteSettings(std::move(remote.json), remote.authoritative);
    } else {
      service.TakeRemoteWorkspace(std::move(remote.json),
                                  remote.authoritative);
    }
  }
}

void DirectSyncManager::LoadProfile(const std::string& dir) {
  loading_.insert(dir);
  auto loaded = base::BindOnce(&DirectSyncManager::OnProfileLoaded,
                               weak_factory_.GetWeakPtr(), dir);
  const base::FilePath path = ProfilePath(dir);
  if (Profile* profile = profile_manager_->GetProfileByPath(path)) {
    std::move(loaded).Run(profile);
  } else if (!profile_manager_->LoadProfileByPath(path, /*incognito=*/false,
                                                  std::move(loaded))) {
    OnProfileLoaded(dir, nullptr);
  }
}

void DirectSyncManager::OnProfileLoaded(const std::string& dir,
                                        Profile* profile) {
  if (!client_) {
    return;
  }
  auto keep_alive = profile
                        ? ScopedProfileKeepAlive::TryAcquire(
                              profile, ProfileKeepAliveOrigin::kBackgroundSync)
                        : nullptr;
  if (!keep_alive) {
    OnWorkspaceLoaded(dir);  // Which finds no service.
    return;
  }
  keep_alives_[dir] = std::move(keep_alive);
  WorkspaceService::ForProfile(*profile).WhenLoaded(
      base::BindOnce(&DirectSyncManager::OnWorkspaceLoaded,
                     weak_factory_.GetWeakPtr(), dir));
}

void DirectSyncManager::OnWorkspaceLoaded(const std::string& dir) {
  if (!client_ || services_.contains(dir)) {
    Pump();
    return;
  }
  LOG(WARNING) << "Direct Sync could not load a Profile";
  queue_.erase(dir);
  failed_.insert(dir);
  Release(dir);
}

void DirectSyncManager::CreateNextProfile() {
  if (creating_ || !client_ || IsQuitting()) {
    return;
  }
  // Settings alone don't make a Profile; its workspace is on its way.
  const auto next = std::ranges::find_if(new_profiles_, [](const auto& entry) {
    return std::ranges::any_of(entry.second.remotes, [](const Remote& remote) {
      return !remote.settings;
    });
  });
  if (next == new_profiles_.end()) {
    return;
  }
  creating_ = true;
  ProfileManager::CreateMultiProfileAsync(
      base::UTF8ToUTF16(next->second.name),
      profile_manager_->GetProfileAttributesStorage()
          .ChooseAvatarIconIndexForNewProfile(),
      /*is_hidden=*/false,
      base::BindOnce(&DirectSyncManager::OnProfileCreated,
                     weak_factory_.GetWeakPtr(), next->first));
}

void DirectSyncManager::OnProfileCreated(const std::string& key,
                                         Profile* profile) {
  creating_ = false;
  auto made = new_profiles_.extract(key);
  if (profile && profile_manager_) {
    const std::string dir = profile->GetBaseName().AsUTF8Unsafe();
    // Two names may give one key here, and what the other device calls it may
    // give another. Either way this Profile is that one's counterpart.
    const std::map<std::string, SyncedProfile> profiles = Profiles();
    const auto found = profiles.find(dir);
    if (found == profiles.end() || found->second.key != key ||
        found->second.from_space) {
      RememberKey(dir, key);
    }
    // As with New Profile…: launch never shows Chromium's Profile picker once
    // there are several Profiles. A value set before stays.
    if (!local_state_->HasPrefPath(
            prefs::kBrowserShowProfilePickerOnStartup)) {
      local_state_->SetBoolean(prefs::kBrowserShowProfilePickerOnStartup,
                               false);
    }
    if (client_ && !made.empty()) {
      // Nothing here is the user's yet. Merged, its empty Space would stay, and
      // go back to the device this came from.
      for (Remote& remote : made.mapped().remotes) {
        remote.authoritative = true;
      }
      std::vector<Remote>& queue = queue_[dir];
      queue.insert(queue.end(),
                   std::make_move_iterator(made.mapped().remotes.begin()),
                   std::make_move_iterator(made.mapped().remotes.end()));
      loading_.insert(dir);
      OnProfileLoaded(dir, profile);
    }
  } else if (!profile) {
    LOG(WARNING) << "Direct Sync could not create a Profile";
  }
  CreateNextProfile();
}

void DirectSyncManager::OnServiceIdle(const std::string& dir, bool failed) {
  if (failed) {
    failed_.insert(dir);
  } else {
    failed_.erase(dir);
    if (restarted_.contains(dir) && restart_.erase(dir)) {
      SaveState();
    }
  }
  if (epoch_) {
    PushGlobal();
  }
  if (keep_alives_.contains(dir) || loading_.contains(dir) ||
      restarted_.contains(dir)) {
    // Later: the service that calls may go with the Profile.
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(&DirectSyncManager::Release,
                                  weak_factory_.GetWeakPtr(), dir));
  }
}

void DirectSyncManager::Release(const std::string& dir) {
  const auto service = services_.find(dir);
  if (queue_.contains(dir) ||
      (service != services_.end() && !failed_.contains(dir) &&
       !IsArchived(dir) &&
       !service->second->IsDirectSyncIdle())) {
    return;
  }
  keep_alives_.erase(dir);
  loading_.erase(dir);
  restarted_.erase(dir);
  Pump();
}

// ---- The browser's settings ----

void DirectSyncManager::OnGlobalSettingsChanged() {
  if (!archived_.empty()) {
    // The user made a Space in an archived Profile, so it is in use again.
    std::set<std::string> used;
    for (const IndexedSpace& space : ReadSpacesIndex(*local_state_)) {
      if (IsArchived(space.profile_dir)) {
        used.insert(space.profile_dir);
      }
    }
    for (const std::string& dir : used) {
      Unarchive(dir);
    }
  }
  if (!applying_global_) {
    ScheduleGlobalSync();
  }
}

void DirectSyncManager::ScheduleGlobalSync() {
  if (client_) {
    global_timer_.Start(FROM_HERE, kGlobalDebounce, this,
                        &DirectSyncManager::SyncGlobal);
  }
}

void DirectSyncManager::SyncGlobal() {
  global_timer_.Stop();
  if (!client_ || !local_state_) {
    return;
  }
  if (global_in_flight_) {
    global_again_ = true;
    return;
  }
  if (awaiting_.contains(kGlobalSyncKey) &&
      (global_replacement_.empty() || !backed_up_)) {
    return;  // Its arrival, or the backup's end, syncs.
  }
  if (const base::TimeDelta left =
          global_wait_until_ - base::TimeTicks::Now();
      global_joining_ && global_remotes_.empty() && left.is_positive()) {
    global_timer_.Start(FROM_HERE, left, this, &DirectSyncManager::SyncGlobal);
    return;
  }
  const base::FilePath root = user_data_dir_.AppendASCII("myarc-direct-sync");
  const base::FilePath folder = root.AppendASCII("mirror");
  DirectSettingsRequest request;
  request.target = {
      .folder = rust::String::lossy(folder.AsUTF8Unsafe()),
      .base_dir = rust::String::lossy(root.AppendASCII("app").AsUTF8Unsafe()),
      .sync_id = {},
      .profile_name = {}};
  request.mirror = folder.AppendASCII("settings.json");
  request.json = ExportAppSettings(*local_state_);
  request.spaces = SpaceRefs();
  if (!global_replacement_.empty()) {
    request.remote = std::exchange(global_replacement_, {});
    request.authoritative = true;
    request.same_os = HasPeerOnThisOs();
  } else {
    request.joining = std::exchange(global_joining_, false);
    if (!global_remotes_.empty()) {
      request.remote = std::move(global_remotes_.front());
      global_remotes_.erase(global_remotes_.begin());
    }
  }
  global_in_flight_ = true;
  DirectSettingsRequest sent = request;
  io_runner_->PostTaskAndReplyWithResult(
      FROM_HERE, base::BindOnce(&PrepareDirectSettings, std::move(sent)),
      base::BindOnce(&DirectSyncManager::OnGlobalPrepared,
                     weak_factory_.GetWeakPtr(), generation_,
                     std::move(request)));
}

void DirectSyncManager::OnGlobalPrepared(int generation,
                                         DirectSettingsRequest request,
                                         DirectSettingsPrepared prepared) {
  if (generation != generation_ || !local_state_) {
    return;
  }
  if (!prepared.plan.ok) {
    global_in_flight_ = false;
    SetGlobalError(std::string(prepared.plan.error));
    return;
  }
  std::string json = ExportAppSettings(*local_state_);
  if (json != request.json) {
    // The plan lacks an edit made since. Nothing was written, so start over.
    if (request.authoritative) {
      if (global_replacement_.empty()) {
        global_replacement_ = std::move(request.remote);
      }
    } else {
      global_joining_ = global_joining_ || request.joining;
      if (!request.remote.empty()) {
        global_remotes_.insert(global_remotes_.begin(),
                               std::move(request.remote));
      }
    }
    global_in_flight_ = false;
    ScheduleGlobalSync();
    return;
  }
  SetGlobalError(prepared.unreadable ? kDirectSyncUnreadable : std::string());
  if (!prepared.plan.local.empty()) {
    base::AutoReset<bool> applying(&applying_global_, true);
    ApplyAppSettings(*local_state_, std::string(prepared.plan.local));
    json = ExportAppSettings(*local_state_);
  }
  const bool took_remote =
      !request.remote.empty() && !prepared.unreadable &&
      std::ranges::equal(prepared.plan.mirror, prepared.plan.observed);
  const bool replaced = request.authoritative;
  std::string mirror(prepared.plan.mirror.begin(), prepared.plan.mirror.end());
  io_runner_->PostTaskAndReplyWithResult(
      FROM_HERE,
      base::BindOnce(
          [](const DirectSettingsRequest& request, const std::string& json,
             const DirectSettingsPrepared& prepared) {
            return CommitDirectSettings(request, json, prepared.plan);
          },
          std::move(request), std::move(json), std::move(prepared)),
      base::BindOnce(&DirectSyncManager::OnGlobalCommitted,
                     weak_factory_.GetWeakPtr(), generation_, replaced,
                     took_remote, std::move(mirror)));
}

void DirectSyncManager::OnGlobalCommitted(
    int generation,
    bool replaced,
    bool took_remote,
    std::string mirror,
    foundation::FolderSyncCommit commit) {
  if (generation != generation_ || !local_state_) {
    return;
  }
  global_in_flight_ = false;
  if (!commit.error.empty()) {
    SetGlobalError(std::string(commit.error));
    return;
  }
  if (!commit.written) {
    ScheduleGlobalSync();
    return;
  }
  global_mirror_ = std::move(mirror);
  if (took_remote) {
    // The document has it already.
    local_state_->SetString(
        kDirectSyncPushedGlobal,
        Hash({.profile_key = kGlobalSyncKey,
              .replace_epoch = epoch_,
              .json = global_mirror_}));
  }
  if (replaced) {
    StopWaiting(kGlobalSyncKey);
  }
  PushGlobal();
  if (std::exchange(global_again_, false) || !global_remotes_.empty() ||
      !global_replacement_.empty()) {
    ScheduleGlobalSync();
  }
}

bool DirectSyncManager::IsRestarting() const {
  return std::ranges::any_of(restart_, [this](const auto& entry) {
    return !failed_.contains(entry.first);
  });
}

void DirectSyncManager::PushGlobal() {
  // A main device sends these last, which tells the other one it is done.
  if (!client_ || !client_->ready() || global_push_in_flight_ ||
      global_mirror_.empty() || awaiting_.contains(kGlobalSyncKey) ||
      (epoch_ && IsRestarting())) {
    return;
  }
  const IrohSyncClient::Document document{.profile_key = kGlobalSyncKey,
                                          .replace_epoch = epoch_,
                                          .json = global_mirror_};
  const std::string hash = Hash(document);
  if (hash == local_state_->GetString(kDirectSyncPushedGlobal)) {
    return;
  }
  global_push_in_flight_ = true;
  client_->PushSettings(
      document, base::BindOnce(&DirectSyncManager::OnGlobalPushed,
                               weak_factory_.GetWeakPtr(), generation_, hash));
}

void DirectSyncManager::OnGlobalPushed(int generation,
                                       std::string hash,
                                       const std::string& error) {
  if (generation != generation_ || !local_state_) {
    return;
  }
  global_push_in_flight_ = false;
  if (global_push_error_ != error) {
    global_push_error_ = error;
    NotifyChanged();
  }
  if (error.empty()) {
    local_state_->SetString(kDirectSyncPushedGlobal, hash);
    PushGlobal();
  } else {
    // The next change, Sync or restart tries again.
    LOG(WARNING) << "Direct Sync push failed: " << error;
  }
}

void DirectSyncManager::SetGlobalError(std::string error) {
  if (global_error_ != error) {
    global_error_ = std::move(error);
    NotifyChanged();
  }
}

}  // namespace myarc
