#ifndef MYARC_WORKSPACE_SERVICE_H_
#define MYARC_WORKSPACE_SERVICE_H_

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/callback_list.h"
#include "base/containers/span.h"
#include "base/files/file_path.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "base/sequence_checker.h"
#include "base/supports_user_data.h"
#include "base/threading/sequence_bound.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_observer.h"
#include "components/prefs/pref_change_registrar.h"
#include "myarc/bridge.rs.h"
#include "myarc/direct_sync_files.h"
#include "myarc/iroh_sync_client.h"

namespace base {
class SequencedTaskRunner;
}

namespace myarc {

// Wire-format helpers, shared with bridge_check. Decode bounds owned Cxx
// buffers; Rust restore remains authoritative for version, identities and model
// validation.
namespace internal {
struct MetadataResult {
  std::optional<foundation::StateSnapshot> snapshot;
  std::string error;
  // The file failed to decode, as a torn or hand-damaged one does. A file
  // from a newer build is not damaged, only unsupported.
  bool damaged = false;
  // The snapshot came from the backup because the file was damaged or gone.
  bool from_backup = false;
};
std::optional<std::string> EncodeWorkspaceMetadata(
    const foundation::StateSnapshot& snapshot);
MetadataResult DecodeWorkspaceMetadata(std::string_view json);
// Blocking. Reads and decodes the workspace file at `path`. When it is damaged
// or gone and its backup decodes, sets the damaged file aside, logs that, and
// returns the backup's snapshot. Otherwise the file is left untouched.
MetadataResult ReadWorkspaceMetadata(const base::FilePath& path);
bool CanonicalizeUrls(foundation::StateSnapshot& snapshot);
}  // namespace internal

// UI-sequence only. Exact Profile owns this service and its Rust workspace.
// Never redirect OTR windows to GetOriginalProfile(); only Settings edits the
// original Profile's service on purpose. Controls retain subscriptions,
// not independent workspaces; callers must stop using the service before
// Profile dies. Native window/tab pointers and session IDs stay in the browser
// projection layer.
class WorkspaceService final : public base::SupportsUserData::Data,
                               public ProfileObserver {
 public:
  enum class StorageState {
    kLoading,
    kLoadError,  // Read-only until RetryLoad succeeds; file is left untouched.
    kReady,
    // Not entered since saves write synchronously; kept for callers' switches.
    kWritePending,
    kWriteError,
    // In the file: survives a process kill. The flush to the disk follows off
    // the UI thread, so a power loss can still lose it.
    kWritten,
    kEphemeral,
  };
  static WorkspaceService& ForProfile(Profile& profile);
  ~WorkspaceService() override;

  StorageState storage_state() const;
  std::string storage_error() const;
  base::CallbackListSubscription Subscribe(base::RepeatingClosure callback);
  // Runs `done` once loading ends, ready or failed, or now when it has.
  // Dropped if the service dies first.
  void WhenLoaded(base::OnceClosure done);
  void RetryLoad();
  void RetrySave();
  // Writes pending changes now; false means they remain only in memory.
  bool Save();
  // Saves a change not saved yet, such as one a write error held back.
  void FlushForShutdown();
  // Monotonic counter incremented whenever the workspace is reloaded from disk
  // after an external merge (such as Direct Sync or Folder Sync).
  uint64_t reload_generation() const;
  // The same, only for reloads where another device's workspace took the place
  // of this one. Pages left without a row should close.
  uint64_t replace_generation() const;
  // The workspace of a Profile never used, as another device would send it.
  static std::string EmptyWorkspace();

  struct FolderSyncResult {
    bool ok = false;
    bool changed = false;
    std::string summary;
    std::string error;
  };
  using FolderSyncCallback =
      base::OnceCallback<void(const FolderSyncResult&)>;

  // Whether this Profile opted into Folder Sync, which Direct Sync replaces.
  bool IsFolderSyncEnabled() const;
  bool IsFolderSyncInFlight() const;
  const std::optional<FolderSyncResult>& last_folder_sync_result() const;
  // Syncs the workspace, then the settings, with the folder in
  // kSyncFolderPref: merges off the UI thread, installs and saves the result
  // here unless something changed meanwhile, and only then writes the folder.
  // Notifies observers when it installed changes to the workspace. Runs again
  // by itself after a change here or in the folder.
  void SyncFolderNow(FolderSyncCallback callback = base::NullCallback());
  // Makes the next sync look for this Profile's mirror by name again. Call it
  // when the user turns sync on.
  void RelinkFolderSync();
  // Stops syncing and watching until the next SyncFolderNow.
  void CancelScheduledFolderSync();

  // Direct Sync, with the user's other devices over iroh. DirectSyncManager
  // owns the connection and calls everything here; this syncs one Profile. It
  // runs the same merge as Folder Sync, against a mirror of its own in the
  // Profile's directory that takes the place of the folder: what another device
  // sends goes into the mirror first, and what the merge leaves there is sent
  // back.
  bool IsDirectSyncEnabled() const;
  // Turning it on turns Folder Sync off, since both keep the last merge in one
  // file.
  void OnDirectSyncSwitched(bool enabled);
  // Whether an older build had this Profile sync by itself. Clears that, and
  // sets `relay_url` to its relay, if any.
  bool TakeOldDirectSyncPrefs(std::string& relay_url);
  // Why the last merge or push failed, for the user; empty when it did not.
  std::string DirectSyncError() const;
  void DirectSyncNow();
  // What another device sent. With `authoritative`, it is the main device's
  // and replaces what is here. The manager backed the workspace up before.
  void TakeRemoteWorkspace(std::string json, bool authoritative);
  void TakeRemoteSettings(std::string json, bool authoritative);
  // Sends everything again after a pairing. With `joined`, waits a moment for
  // the other devices' settings first, which win over this one's.
  void RestartDirectSync(bool joined);
  // Drops what was sent and received, for a main device's or none.
  void ForgetDirectSync();
  // Nothing is left to merge or push for now.
  bool IsDirectSyncIdle();

  // Holds back saves and change notifications while it lives, then saves
  // once and notifies once, so a task making many changes writes the file
  // once. Nothing outside the batch hears of a change before it is written.
  // Batches nest; the outermost one saves.
  class ScopedBatch {
   public:
    explicit ScopedBatch(WorkspaceService& service);
    ScopedBatch(const ScopedBatch&) = delete;
    ScopedBatch& operator=(const ScopedBatch&) = delete;
    ~ScopedBatch();

   private:
    base::WeakPtr<WorkspaceService> service_;
  };

  // A successful mutation is saved to the file before it returns, or at the
  // end of the ScopedBatch around it. Outside a batch, write failure returns
  // an error; after a batch, check Save() before destructive follow-up. All IDs
  // here are Rust model IDs. Profile 1 is local to each service, not a native
  // ID.
  foundation::MutationResult CreateSpace(std::string_view name);
  // `icon` is one emoji or a bundled icon name, per `icon_kind`; empty for
  // Unset, the default glyph. An unset `theme` keeps the default tint.
  foundation::MutationResult CreateSpace(
      std::string_view name,
      foundation::SpaceIconKind icon_kind,
      std::string_view icon,
      const foundation::SpaceThemeRecord& theme);
  // The same, except that in a workspace still in its untouched default
  // state the new Space replaces the default Space and keeps its ID.
  foundation::MutationResult CreateFirstSpace(
      std::string_view name,
      foundation::SpaceIconKind icon_kind,
      std::string_view icon,
      const foundation::SpaceThemeRecord& theme);
  // The agent Space's ID, created when missing. Leaves every window's
  // selected Space alone.
  foundation::MutationResult EnsureAgentSpace();
  foundation::MutationResult RenameSpace(uint64_t space, std::string_view name);
  // `id` is 1 when the icon changed, else 0. Unset restores the default glyph.
  foundation::MutationResult SetSpaceIcon(uint64_t space,
                                          foundation::SpaceIconKind icon_kind,
                                          std::string_view icon);
  // `id` is 1 when the theme changed, else 0. Unset restores the default tint.
  foundation::MutationResult SetSpaceTheme(
      uint64_t space,
      const foundation::SpaceThemeRecord& theme);
  // Deletes the Space with its Pins and Today tabs; the last Space of the
  // Profile stays. With `archive`, their pages go to Archived Tabs first.
  // `id` is the Space its windows show now. The caller confirms first and
  // closes the deleted items' pages.
  foundation::MutationResult DeleteSpace(uint64_t space, bool archive);
  foundation::MutationResult CreateWindow(uint64_t space);
  foundation::MutationResult CloseWindow(uint64_t window);
  foundation::MutationResult SelectSpace(uint64_t window, uint64_t space);
  foundation::MutationResult AddTemporaryItem(uint64_t space);
  foundation::MutationResult SelectItem(uint64_t window, uint64_t item);
  // Call only when the LAST live projection closes. Saved identity survives.
  foundation::MutationResult LiveTabClosed(uint64_t item);
  // LiveTabClosed that also archives a temporary item with the page's URL and
  // title for the Library. Off-the-record Profiles archive nothing.
  foundation::MutationResult ArchiveClosedTab(uint64_t item,
                                              std::string_view url,
                                              std::string_view title);
  foundation::MutationResult ArchiveStandaloneUrl(uint64_t space_id,
                                                  std::string_view url,
                                                  std::string_view title);
  // One Auto Archive pass on the browser-open clock, which advances by the
  // monotonic time since the previous pass: records views of `viewed`
  // (visible tabs), selected and new temporary items, then returns the idle
  // items among `closable` that are due. The caller closes their pages, which
  // archives them. `media` lists items playing or capturing media. Pass empty
  // `closable` to only record views. Off-the-record Profiles get nothing.
  rust::Vec<uint64_t> AutoArchive(base::span<const uint64_t> viewed,
                                  base::span<const uint64_t> closable,
                                  base::span<const uint64_t> media);
  // Unexpired Archived Tabs, newest first. Empty while not loaded.
  rust::Vec<foundation::ArchivedTabRecord> ArchivedTabs() const;
  // Call after the entry has been reopened.
  foundation::MutationResult RemoveArchivedTab(uint64_t id);
  // Clear Archive: drops every Archived Tab and saves.
  foundation::MutationResult ClearArchivedTabs();
  // This Profile's "Archive tabs after" in seconds (12 hours, 24 hours, 7 days
  // or 30 days); 0 while not loaded. Set rejects any other value. The next
  // Auto Archive pass uses the new interval.
  uint64_t ArchiveIntervalSecs() const;
  foundation::MutationResult SetArchiveInterval(uint64_t secs);
  // A fresh workspace whose welcome tour hasn't ended (quick start page).
  bool QuickStartPending() const;
  // The tour ended: the quick start page never opens for this Profile.
  foundation::MutationResult ClearQuickStart();
  // Seeds the `myArc Basics` starter folder in `space_id` (falling back to the
  // first Space when 0 or unknown) and clears `quick_start_pending`.
  foundation::MutationResult SeedQuickStartBasics(uint64_t space_id);
  // History deletion: drops Archived Tabs whose URL is in `urls`, and with
  // `range` those closed between its begin and end, inclusive. A null end
  // means no end. Writes only when an entry went.
  void ForgetArchivedTabs(
      base::span<const std::string> urls,
      std::optional<std::pair<base::Time, base::Time>> range);
  // has_url=false preserves existing saved URL; first save requires explicit
  // URL.
  foundation::MutationResult SetPlacement(uint64_t item,
                                          foundation::PlacementKind placement,
                                          uint64_t owner,
                                          bool has_url,
                                          std::string_view canonical_url);
  // Saved items only. Pass the live page title while it shows the saved URL;
  // Rust bounds it. Never notifies or writes by itself: a changed title is
  // saved with the next metadata write or the shutdown flush.
  foundation::MutationResult SetTitle(uint64_t item, std::string_view title);
  foundation::MutationResult SetItemUnreadBadgeMode(
      uint64_t item, foundation::UnreadBadgeMode mode);
  // Saved items only: the name the row shows instead of the page title. An
  // empty name clears it.
  foundation::MutationResult RenameItem(uint64_t item, std::string_view name);
  // Saved items only (BC-003): Replace Pinned URL with Current saves `url`,
  // the live page's, as the item's saved URL. Only URLs a Pin can save pass.
  foundation::MutationResult SetCanonicalUrl(uint64_t item,
                                             std::string_view url);
  // Collapse Pinned Tabs in `window`, or expand them. Runtime only, so it
  // notifies without a write.
  foundation::MutationResult SetPinsCollapsed(uint64_t window, bool collapsed);
  // Whether a saved item's live page at `url` is away from its saved URL,
  // which shows Arc's slash and back control. False for Today tabs and while
  // the workspace isn't loaded.
  bool DiffersFromCanonical(uint64_t item, std::string_view url) const;
  // Drops a Pin or Today tab of `window`'s Space on a folder (`folder`), the
  // ungrouped Pins or Today, above `before` or at the end with zero. Pinning a
  // live Today tab saves `page_url`. Nothing changes on failure.
  foundation::MutationResult DropItem(uint64_t window,
                                      uint64_t item,
                                      foundation::DropTargetKind target,
                                      uint64_t folder,
                                      uint64_t before,
                                      std::optional<std::string_view> page_url);
  // Creates a Pin (including a bookmarklet) at `target` (Pins or Folder) in
  // `window`'s Space.
  foundation::MutationResult AddPinUrl(uint64_t window,
                                       foundation::DropTargetKind target,
                                       uint64_t folder,
                                       uint64_t before,
                                       std::string_view url,
                                       std::string_view title);
  // Temporary items only. Remembers the page a dormant row reopens when its tab
  // is not restored, with its full URL; URLs outside the saved-URL gate are
  // ignored. Writes when the URL changes, without a notify. Callers skip it
  // when the Profile saves no history.
  foundation::MutationResult SetTemporaryPage(uint64_t item,
                                              std::string_view url,
                                              std::string_view title);
  // A dormant temporary row of `space` remembering the page at `url` and not
  // in `live`, or zero.
  uint64_t DormantTemporaryItem(uint64_t space,
                                std::string_view url,
                                base::span<const uint64_t> live) const;
  foundation::MutationResult RemoveSavedItem(uint64_t item);
  foundation::MutationResult RevealItem(uint64_t window, uint64_t item);
  // Selects `item` now when `window` shows its Space, else when `window`
  // next selects that Space. Never switches Space.
  foundation::MutationResult SelectItemInItsSpace(uint64_t window,
                                                  uint64_t item);
  foundation::MutationResult UnsaveItem(uint64_t item, uint64_t live_space);
  foundation::MutationResult MoveItemBefore(uint64_t item, uint64_t before);
  // Zero before moves the Space to the end.
  foundation::MutationResult MoveSpaceBefore(uint64_t space, uint64_t before);
  foundation::MutationResult ReconcileLiveItems(
      base::span<const uint64_t> live);
  // Folders of a Space's Pins. Create returns the folder's ID and opens it.
  foundation::MutationResult CreateFolder(uint64_t space, std::string_view name);
  // Zero `parent` creates a top-level folder; nonzero nests inside `parent`.
  foundation::MutationResult CreateFolderIn(uint64_t space,
                                            uint64_t parent,
                                            std::string_view name);
  // Creates a new open folder named after `source_space` inside `target_space`
  // and copies all of `source_space`'s Pins (loose and folder items) into it.
  foundation::MutationResult ExportSpaceIntoFolder(uint64_t source_space,
                                                   uint64_t target_space);
  foundation::MutationResult RenameFolder(uint64_t folder,
                                          std::string_view name);
  // `id` is 1 when the state changed, else 0. Saved like any change, so the
  // state survives a relaunch.
  foundation::MutationResult SetFolderOpen(uint64_t folder, bool open);
  // Zero before moves the folder to the end of its Space's folders.
  foundation::MutationResult MoveFolderBefore(uint64_t folder, uint64_t before);
  // Moves `folder` under `parent` (0 = top-level) before `before` (0 = end).
  foundation::MutationResult MoveFolder(uint64_t folder,
                                        uint64_t parent,
                                        uint64_t before);
  // Zero folder takes the Pin out of its folder; zero before appends.
  foundation::MutationResult MovePinToFolder(uint64_t item,
                                             uint64_t folder,
                                             uint64_t before);
  // Deletes the folder and its Pins, archiving them with `archive` unless
  // this Profile is off the record. `id` is how many were archived. The
  // caller confirms first and closes the Pins' live pages.
  foundation::MutationResult DeleteFolder(uint64_t folder, bool archive);
  // Arc's multi-selection folder moves. `page_urls` pairs with `items`: a
  // Today tab's live page URL, which it pins, or empty for none. New's `id`
  // is the folder. An error changes nothing.
  foundation::MutationResult NewFolderWithItems(
      uint64_t space,
      std::string_view name,
      const std::vector<uint64_t>& items,
      const std::vector<std::string>& page_urls);
  foundation::MutationResult MoveItemsToFolder(
      uint64_t folder,
      const std::vector<uint64_t>& items,
      const std::vector<std::string>& page_urls);
  foundation::TidyTodayResult TidyTodayTabs(
      uint64_t space,
      const std::vector<uint64_t>& items,
      const std::vector<std::string>& page_urls);
  foundation::MutationResult MoveItemsToPlacement(
      foundation::PlacementKind placement,
      uint64_t owner,
      size_t index,
      const std::vector<uint64_t>& items,
      const std::vector<std::string>& page_urls);
  foundation::MutationResult MoveItemsToFolderAt(
      uint64_t folder,
      size_t index,
      const std::vector<uint64_t>& items,
      const std::vector<std::string>& page_urls);
  // Moves Today tabs and Pins into `space` of the same Profile in one step.
  foundation::MutationResult MoveItemsToSpace(
      uint64_t space,
      const std::vector<uint64_t>& items);
  // Split View pairs of Today tabs. Create's `id` is 1 when the split
  // changed; Separate's is the other pane, or 0 when the item was in no
  // split. Neither saves when nothing changed.
  foundation::MutationResult CreateSplit(uint64_t left, uint64_t right);
  foundation::MutationResult SeparateSplit(uint64_t item);
  // Undo close: puts reopened `item` back into its split with `partner`, on
  // the left when `left`. `id` is 1 when the split came back.
  foundation::MutationResult ReopenSplit(uint64_t item,
                                         uint64_t partner,
                                         bool left);
  foundation::MutationResult SwapSplit(uint64_t item);
  foundation::SidebarResult Sidebar(uint64_t window) const;
  std::optional<foundation::StateSnapshot> ExportSnapshot() const;
  foundation::MutationResult RestoreSnapshot(
      foundation::StateSnapshot snapshot);
  // Parses an Arc Markdown export, or with `sidebar` Arc's sidebar file
  // (StorableSidebar.json), and canonicalizes its URLs with the same rules
  // as saved URLs. `local_state`, Arc's `User Data/Local State` or empty,
  // names a sidebar file's Arc profiles. Pure: callable on any sequence,
  // never fails. With `dia`, parses Dia bookmarks through the same URL gate
  // and ignores `sidebar` and `local_state`.
  static rust::Box<foundation::ArcExport> ParseArcExport(
      base::span<const uint8_t> bytes,
      bool sidebar,
      base::span<const uint8_t> local_state,
      bool dia = false);
  // Canonicalizes every entry URL in `export_data` through Chromium's URL gate.
  static void CanonicalizeArcExport(foundation::ArcExport& export_data);
  // What importing part `part` of `export` (one Arc profile, see
  // foundation::arc_export_profiles) would add to this workspace, without
  // changing it.
  foundation::ArcImportPreview PreviewArcImport(
      const foundation::ArcExport& export_data,
      size_t part,
      bool dia = false) const;
  // Adds that part's missing Spaces and Pins, all or nothing, then saves.
  // `new_profile` marks a Profile made for this import. Opens no tabs and
  // fetches nothing.
  foundation::ArcImportPreview ApplyArcImport(
      foundation::ArcExport& export_data,
      size_t part,
      bool new_profile,
      bool dia = false);
  // Runs a browser control request as seen from `window`, saving and
  // notifying like the UI commands when it changes the workspace. Refused
  // while the workspace is not loaded. A tab command that passed the core's
  // checks stays in `reply`, and the plan names what to run.
  foundation::ControlPlan AnswerControlRequest(
      uint64_t window,
      foundation::ControlReply& reply,
      const std::vector<foundation::SharedTabRecord>& shared = {});

 private:
  explicit WorkspaceService(Profile& profile);

  // ProfileObserver:
  void OnProfileWillBeDestroyed(Profile* profile) override;

  bool CanMutate() const;
  foundation::MutationResult Changed(foundation::MutationResult result);
  // Changed, then rewrites this Profile's entry in the Spaces index.
  foundation::MutationResult SpacesChanged(foundation::MutationResult result);
  void UpdateSpacesIndex();
  void StartLoad();
  void OnLoaded(internal::MetadataResult result);
  // Writes the workspace file now, on the UI thread, so nothing shows a change
  // a process kill could lose, then flushes it to the disk off the UI thread.
  // Save, unless a write error holds saves back or a ScopedBatch defers it.
  bool SaveSoon();
  void EndBatch();
  void Sync();
  void OnSynced();
  // Folder Sync and Direct Sync, in the order a sync runs. Each reply runs on
  // the UI thread.
  struct FolderSyncRequest;
  struct FolderPrepared;
  struct SettingsRequest;
  struct SettingsPrepared;
  class FolderWatcher;
  static FolderPrepared PrepareFolderSync(FolderSyncRequest request);
  static FolderPrepared PrepareDirectSync(FolderSyncRequest request);
  static SettingsPrepared PrepareSettingsSync(SettingsRequest request);
  static foundation::FolderSyncCommit CommitSettingsSync(
      SettingsRequest request,
      SettingsPrepared prepared);
  void ScheduleFolderSync();
  void StartFolderSyncTask();
  void OnFolderPrepared(uint64_t started_gen, FolderPrepared prepared);
  // `mirror` is what Direct Sync now has to push, unless `took_remote`: then
  // another device sent it.
  // `replaced`: the main device's workspace took the place of this one's.
  void OnFolderCommitted(FolderSyncResult result,
                         std::string mirror,
                         bool took_remote,
                         bool replaced,
                         foundation::FolderSyncCommit commit);
  // Settings as they are now, for the folder and ID the workspace just used.
  SettingsRequest MakeSettingsRequest() const;
  void OnSettingsPrepared(FolderSyncResult result,
                          SettingsRequest request,
                          SettingsPrepared prepared);
  void OnSettingsCommitted(FolderSyncResult result,
                           foundation::FolderSyncCommit commit);
  // The same for Direct Sync, which sends the app's settings on their own.
  void StartDirectSettings(FolderSyncResult result);
  void OnDirectSettingsPrepared(FolderSyncResult result,
                                DirectSettingsRequest request,
                                DirectSettingsPrepared prepared);
  void OnDirectSettingsCommitted(FolderSyncResult result,
                                 bool replaced,
                                 bool took_remote,
                                 std::string mirror,
                                 foundation::FolderSyncCommit commit);
  void FinishFolderSync(const FolderSyncResult& result);
  void CompleteFolderSyncCallbacks(const FolderSyncResult& result);
  // Watches the synced prefs and files, once a sync has settled on a folder.
  void WatchFolderSync();
  void OnSyncedPrefChanged();
  void OnSyncedAppPrefChanged();
  void OnSyncFolderPrefChanged();
  void WatchSyncedPrefs();
  // Whether the kind of sync that is running is still on.
  bool IsRunningSyncEnabled() const;
  base::FilePath DirectSyncDir() const;
  // Forgets what the document has, so the next sync sends everything.
  void ForgetDirectSyncPushes();
  void PushDirectSync();
  void OnDirectSyncYielded();
  void OnDirectSyncPushed(const char* pref,
                          std::string hash,
                          const std::string& error);
  // What the document lacks of the last merge and may have now.
  std::optional<IrohSyncClient::Document> UnsentWorkspace();
  std::optional<IrohSyncClient::Document> UnsentSettings();
  void ReportDirectSync(bool failed);
  void SetDirectSyncError(std::string error);

  // Copies only, destructor/background work never dereference the dead Profile.
  const bool ephemeral_;
  // Only read while `!ephemeral_ && !shutting_down_` on the UI sequence. Null
  // once the Profile is about to go.
  raw_ptr<Profile> profile_;
  bool shutting_down_ = false;
  // The Profile's directory name, its key in the Spaces index.
  const std::string profile_dir_;
  const base::FilePath metadata_path_;
  const scoped_refptr<base::SequencedTaskRunner> io_runner_;
  rust::Box<foundation::Workspace> workspace_;
  StorageState storage_state_;
  std::string storage_error_;
  bool dirty_ = false;
  uint64_t reload_generation_ = 0;
  uint64_t replace_generation_ = 0;
  // Whether the Spaces index last saw this Profile unused.
  bool indexed_unused_ = false;
  // Open ScopedBatches, and whether one held back a save or a notification.
  int batch_depth_ = 0;
  bool batch_save_ = false;
  bool batch_notify_ = false;
  // A flush to the disk runs; another follows it when a save came meanwhile.
  bool sync_in_flight_ = false;
  bool sync_again_ = false;
  bool file_exists_ = false;
  uint64_t save_generation_ = 0;
  bool folder_sync_in_flight_ = false;
  bool folder_sync_again_ = false;
  bool relink_ = false;
  // Holds while a sync's own changes go into prefs.
  bool applying_settings_ = false;
  base::OneShotTimer folder_sync_timer_;
  // Direct Sync. The running sync is a direct one, not with the folder.
  bool syncing_direct_ = false;
  // What other devices sent, not merged yet.
  std::vector<std::string> remote_workspaces_;
  std::vector<std::string> remote_settings_;
  // What the main device sent to replace this Profile's; empty for none.
  std::string main_workspace_;
  std::string main_settings_;
  // Whether the mirror holds nothing unmerged, so another device's may take
  // its place.
  bool workspace_settled_ = false;
  bool settings_settled_ = false;
  // The mirrors as last committed, to push. Empty before the first commit.
  std::string direct_workspace_;
  std::string direct_settings_;
  // Just joined other devices: drop the last settings sync, and wait until
  // then for theirs, which win over this device's.
  bool settings_joining_ = false;
  base::TimeTicks settings_wait_until_;
  // Runs while a push waits for another device's merge of the same changes.
  base::OneShotTimer direct_yield_timer_;
  bool direct_push_in_flight_ = false;
  bool direct_push_again_ = false;
  bool direct_push_stale_ = false;
  std::string direct_merge_error_;
  std::string direct_push_error_;
  // What the last successful prepare used, and what the watcher watches.
  std::string synced_folder_;
  std::string synced_id_;
  std::string watched_;
  base::SequenceBound<FolderWatcher> folder_watcher_;
  PrefChangeRegistrar local_state_registrar_;
  PrefChangeRegistrar profile_registrar_;
  base::ScopedObservation<Profile, ProfileObserver> profile_observation_{this};
  std::optional<FolderSyncResult> last_folder_sync_result_;
  std::vector<FolderSyncCallback> folder_sync_callbacks_;
  std::vector<FolderSyncCallback> folder_sync_pending_callbacks_;
  // When the last Auto Archive pass advanced the clock; null before the first.
  base::TimeTicks last_pass_;
  base::RepeatingClosureList changed_;
  std::vector<base::OnceClosure> when_loaded_;
  SEQUENCE_CHECKER(sequence_checker_);
  // Invalidates replies on destruction. Queued loads and flushes own their
  // path and block normal shutdown. Ephemeral Profiles queue none.
  base::WeakPtrFactory<WorkspaceService> weak_factory_{this};
};

}  // namespace myarc

#endif  // MYARC_WORKSPACE_SERVICE_H_
