#ifndef MYARC_DIRECT_SYNC_MANAGER_H_
#define MYARC_DIRECT_SYNC_MANAGER_H_

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "base/callback_list.h"
#include "base/files/file_path.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/no_destructor.h"
#include "base/sequence_checker.h"
#include "base/task/sequenced_task_runner.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "chrome/browser/profiles/profile_attributes_storage_observer.h"
#include "chrome/browser/profiles/profile_manager_observer.h"
#include "components/prefs/pref_change_registrar.h"
#include "myarc/direct_sync_files.h"
#include "myarc/direct_sync_keys.h"
#include "myarc/iroh_sync_client.h"

class PrefService;
class Profile;
class ProfileManager;
class ScopedProfileKeepAlive;

namespace myarc {

class WorkspaceService;

// Direct Sync for the whole browser: one pairing with another computer syncs
// every regular Profile and the browser's own settings.
//
// It owns the one IrohSyncClient, whose keys and document live in
// <user data dir>/myarc-iroh-sync, and routes what the document holds to the
// WorkspaceService of the Profile it belongs to (direct_sync_keys.h says which),
// loading or creating that Profile when it must. The services merge; this only
// merges the browser's settings. The Agent Profile, Guest, System and
// off-the-record Profiles never sync.
//
// The device where a pairing starts is the source of truth: a nearby device
// asked to pair, or one that enters this one's code, ends up with the same
// Profiles. There, every workspace file is backed up first. Then each Profile
// neither sends nor merges anything until the main device's copy has replaced
// it. A Profile the main device doesn't have is archived once the rest arrived:
// its windows close, its workspace empties, no list shows it and it stops
// syncing, while its logins and history stay on disk. That wait is in Local
// State, so a restart resumes it.
//
// UI sequence only.
class DirectSyncManager final : public IrohSyncClient::Observer,
                                public ProfileManagerObserver,
                                public ProfileAttributesStorageObserver {
 public:
  static DirectSyncManager& Get();
  DirectSyncManager(const DirectSyncManager&) = delete;
  DirectSyncManager& operator=(const DirectSyncManager&) = delete;

  // For Settings. Off by default.
  bool enabled() const;
  void SetEnabled(bool enabled);
  // The helper's state, or null while Direct Sync is off.
  const IrohSyncClient* client() const { return client_.get(); }
  // Why the last merge or push failed, for the user; empty when it did not.
  std::string error() const;
  // Runs `callback` when anything the two above report changes.
  base::CallbackListSubscription Subscribe(base::RepeatingClosure callback);
  void SyncNow();

  // Pairing; see IrohSyncClient. Subscribe hears of every change.
  const IrohSyncClient::PairRequest* pair_request() const;
  // This device is the source of truth.
  void PairNearbyDevice(std::string_view node_id,
                        IrohSyncClient::DoneCallback callback);
  void RespondToPairRequest(std::string_view session_id,
                            bool accept,
                            IrohSyncClient::DoneCallback callback);
  void StartCodePair(IrohSyncClient::PairCodeCallback callback);
  void CancelCodePair();
  // The device that shows the code is.
  void JoinWithCode(std::string_view code,
                    IrohSyncClient::DoneCallback callback);
  // Stops syncing with the other devices and starts over alone. Nothing synced
  // so far is removed on any of them.
  void Leave(IrohSyncClient::DoneCallback callback);

  // Whether the Profile was put aside when a main device's took its place.
  bool IsArchived(const std::string& dir) const;
  // Profiles about to be archived, whose windows should close now, and one to
  // show instead. Subscribe hears of a change.
  const std::set<std::string>& archiving() const { return archiving_; }
  base::FilePath ProfileToShow() const;

  // For WorkspaceService. `dir` is the Profile's directory name.

  // `service` loaded its workspace, and is about to go.
  void AddService(WorkspaceService& service, const std::string& dir);
  void RemoveService(const std::string& dir);
  // Whether Direct Sync is on and the Profile takes part.
  bool IsSyncing(const std::string& dir) const;
  // Whether the main device's workspace or settings have yet to replace the
  // Profile's, so its own must not go out.
  bool AwaitsWorkspace(const std::string& dir) const;
  bool AwaitsSettings(const std::string& dir) const;
  void OnWorkspaceReplaced(const std::string& dir);
  void OnSettingsReplaced(const std::string& dir);
  // Whether a paired device runs this one's OS.
  bool HasPeerOnThisOs() const;
  // The document for `json`, addressed to the Profile's counterparts.
  IrohSyncClient::Document Address(const std::string& dir, std::string json);
  // Tells versions of what the document holds apart.
  static std::string Hash(const IrohSyncClient::Document& document);
  void PushWorkspace(const IrohSyncClient::Document& document,
                     IrohSyncClient::DoneCallback callback);
  void PushSettings(const IrohSyncClient::Document& document,
                    IrohSyncClient::DoneCallback callback);
  // The Profile has nothing left to merge or push for now or, with `failed`,
  // could not finish.
  void OnServiceIdle(const std::string& dir, bool failed);
  void NotifyChanged();

  // Every Space on this device, for rules that name one. Profiles go by key.
  rust::Vec<foundation::SyncSpaceRef> SpaceRefs() const;

 private:
  friend class base::NoDestructor<DirectSyncManager>;

  // Something another device sent for one Profile.
  struct Remote {
    bool settings = false;
    // Replaces what is here: the main device's, or the first of a new Profile.
    bool authoritative = false;
    std::string json;
  };
  struct NewProfile {
    std::string name;
    std::vector<Remote> remotes;
  };
  struct RememberedKey {
    // The Profile's name when its key was picked.
    std::string name;
    std::string key;
  };

  DirectSyncManager();
  ~DirectSyncManager() override;

  // Attaches to the browser process once it is up.
  void Init();
  void OnEnabledChanged();
  void Reset();
  void LoadState();
  void SaveState();

  // Which Profiles sync, by directory, with their keys.
  std::map<std::string, SyncedProfile> Profiles() const;
  bool IsRegular(const std::string& dir) const;
  bool CanSync(const std::string& dir) const;
  base::FilePath ProfilePath(const std::string& dir) const;
  // Keeps `key` for the Profile for as long as its name stays the same.
  void RememberKey(const std::string& dir, const std::string& key);

  void OnRemote(IrohSyncClient::Document document, bool settings);
  // Hands every Profile what waits for it, loading the ones it must.
  void Pump();
  void Deliver(const std::string& dir, WorkspaceService& service);
  void LoadProfile(const std::string& dir);
  void OnProfileLoaded(const std::string& dir, Profile* profile);
  void OnWorkspaceLoaded(const std::string& dir);
  void CreateNextProfile();
  void OnProfileCreated(const std::string& key, Profile* profile);
  void Release(const std::string& dir);
  // Every Profile sends all it has again. `joined`: after the settings of the
  // devices it joined arrived.
  void RestartAll(bool joined);
  void StopWaiting(const std::string& slot);
  void OnMainQuiet();
  // Copies every Profile's workspace file before a main device's replaces any.
  void BackUpWorkspaces();
  void OnBackedUp(int generation, bool ok);
  void ArchiveProfiles();
  // Shows and syncs the Profile again.
  void Unarchive(const std::string& dir);

  // The browser's own settings.
  void OnGlobalSettingsChanged();
  void ScheduleGlobalSync();
  void SyncGlobal();
  void OnGlobalPrepared(int generation,
                        DirectSettingsRequest request,
                        DirectSettingsPrepared prepared);
  void OnGlobalCommitted(int generation,
                         bool replaced,
                         bool took_remote,
                         std::string mirror,
                         foundation::FolderSyncCommit commit);
  // Whether a Profile has yet to send everything, and still might.
  bool IsRestarting() const;
  void PushGlobal();
  void OnGlobalPushed(int generation,
                      std::string hash,
                      const std::string& error);
  void SetGlobalError(std::string error);

  // IrohSyncClient::Observer:
  void OnSyncStatusChanged() override;
  void OnPaired(const IrohSyncClient::Paired& paired) override;
  void OnSyncReady() override;
  void OnRemoteWorkspace(IrohSyncClient::Document document) override;
  void OnRemoteSettings(IrohSyncClient::Document document) override;

  // ProfileManagerObserver:
  void OnProfileManagerDestroying() override;

  // ProfileAttributesStorageObserver:
  void OnProfileWillBeRemoved(const base::FilePath& path) override;

  raw_ptr<ProfileManager> profile_manager_ = nullptr;
  raw_ptr<PrefService> local_state_ = nullptr;
  bool shut_down_ = false;
  base::FilePath user_data_dir_;
  PrefChangeRegistrar registrar_;
  std::unique_ptr<IrohSyncClient> client_;
  std::map<std::string, raw_ptr<WorkspaceService>> services_;
  base::RepeatingClosureList changed_;

  // kDirectSyncStatePref. Profiles are named by directory.
  // Marks what this device sends as the main one, or 0.
  int64_t epoch_ = 0;
  // What the main device has yet to replace, and from which epoch on: a
  // directory for its workspace, one with "/settings" for its settings.
  std::map<std::string, int64_t> awaiting_;
  // Profiles that have yet to send everything again, and whether they joined.
  std::map<std::string, bool> restart_;
  // Keys of Profiles deleted here, which an edit elsewhere must not bring back.
  std::set<std::string> deleted_;
  std::map<std::string, RememberedKey> remembered_;
  std::set<std::string> archived_;
  // Every workspace that `awaiting_` is about has its backup.
  bool backed_up_ = false;
  // Direct Sync was off, so Profiles not open now may have changed since.
  bool check_all_ = false;

  // What waits for a Profile to load, and the Profiles to make, by key.
  std::map<std::string, std::vector<Remote>> queue_;
  std::map<std::string, NewProfile> new_profiles_;
  bool creating_ = false;
  // Profiles loaded or made here, until they finish.
  std::set<std::string> loading_;
  // Profiles told to send everything, until they finish.
  std::set<std::string> restarted_;
  // Profiles that failed to, until Sync or a restart of the helper.
  std::set<std::string> failed_;
  std::map<std::string, std::unique_ptr<ScopedProfileKeepAlive>> keep_alives_;
  // Runs once the main device has gone quiet.
  base::OneShotTimer main_timer_;
  std::set<std::string> archiving_;
  // Gives the windows of those Profiles time to close.
  base::OneShotTimer archive_timer_;

  std::string global_replacement_;
  std::vector<std::string> global_remotes_;
  bool global_joining_ = false;
  base::TimeTicks global_wait_until_;
  bool global_in_flight_ = false;
  bool global_again_ = false;
  bool global_push_in_flight_ = false;
  bool applying_global_ = false;
  std::string global_mirror_;
  std::string global_error_;
  std::string global_push_error_;
  base::OneShotTimer global_timer_;
  // Bumped by Reset, so replies from before it are dropped.
  int generation_ = 0;
  scoped_refptr<base::SequencedTaskRunner> io_runner_;

  SEQUENCE_CHECKER(sequence_checker_);
  base::WeakPtrFactory<DirectSyncManager> weak_factory_{this};
};

}  // namespace myarc

#endif  // MYARC_DIRECT_SYNC_MANAGER_H_
