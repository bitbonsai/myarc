#ifndef MYARC_BROWSER_WORKSPACE_ADAPTER_H_
#define MYARC_BROWSER_WORKSPACE_ADAPTER_H_

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/callback_list.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/sequence_checker.h"
#include "base/task/cancelable_task_tracker.h"
#include "base/timer/timer.h"
#include "chrome/browser/ui/tabs/tab_strip_model_observer.h"
#include "components/split_tabs/split_tab_id.h"
#include "myarc/mini_player.h"
#include "myarc/workspace_service.h"
#include "ui/gfx/image/image.h"
#include "ui/gfx/native_ui_types.h"
#include "url/gurl.h"

class BrowserWindowInterface;
class Profile;

namespace favicon {
class FaviconService;
}
namespace favicon_base {
struct FaviconImageResult;
}

namespace myarc {

class MiniPlayerController;
class TabSwitcherOverlay;
class UndoCloseToast;
struct TabSwitcherItem;

// One owner per normal browser window, destroyed before its TabStripModel and
// Profile. UI-sequence only. Browser owns every WebContents; Rust owns all IDs,
// sections and visibility. Parent retains native UI/body when !ready(). Only
// ready() && !DisplayedContents() means an intentional empty workspace surface.
class BrowserWorkspaceAdapter final : public TabStripModelObserver {
 public:
  static constexpr char kItemKey[] = "myarc.item.v1";
  static constexpr char kWindowKey[] = "myarc.window.v1";
  static constexpr char kSpaceKey[] = "myarc.space.v1";
  // The window's Profile window group, and "1" while the window is ordered
  // out in it. BrowserView owns both.
  static constexpr char kGroupKey[] = "myarc.group.v1";
  static constexpr char kGroupHiddenKey[] = "myarc.group_hidden.v1";

  explicit BrowserWorkspaceAdapter(BrowserWindowInterface& browser);
  ~BrowserWorkspaceAdapter() override;

  // Parent restore hooks, before FinishSessionRestore and before tab insertion
  // where possible. Pass SessionTab/SessionWindow.extra_data unchanged.
  // Upstream does not generically retain arbitrary window/tab extra_data on
  // live objects.
  static foundation::MutationResult RestoreTabBinding(
      content::WebContents& contents,
      const std::map<std::string, std::string>& extra_data);
  foundation::MutationResult RestoreWindowBinding(
      const std::map<std::string, std::string>& extra_data);
  // Call once per exact Profile only after all native windows/tabs have been
  // restored, their hooks applied and adapters constructed. Also call on fresh
  // startup with zero restored windows. Returns loading/error until service is
  // ready, and rejects in-flight async session restore. Retry via Subscribe().
  // After successful reconciliation, allocation failures gate only affected
  // windows: retain native UI when !ready(), show error() and allow retry.
  static foundation::MutationResult FinishSessionRestore(Profile& profile);
  // Parent calls before every later async restore, before applying any hints.
  static void BeginSessionRestore(Profile& profile);
  // Call before application shutdown starts closing tabs; independent of order
  // of upstream IsTryingToQuit and close notifications. No persistence for OTR.
  static void BeginShutdown(Profile& profile);
  // Parent calls after SetTryingToQuit(false), including cancelled
  // quit/restart. Reconciles pages actually destroyed while shutdown was
  // pending.
  static foundation::MutationResult ResumeAfterCancelledShutdown(
      Profile& profile);
  // Merge into BrowserLiveTabContext's historical-tab/window extra_data.
  static std::map<std::string, std::string> TabExtraData(
      content::WebContents& contents);
  // Native menu commands use this ID with explicit Unsave, never SetTabPinned.
  static uint64_t ItemIdForContents(content::WebContents& contents);
  std::map<std::string, std::string> WindowExtraData() const;
  // Parent calls after SessionService::ScheduleResetCommands rebuilds its log,
  // since upstream only preserves its own known extra-data keys during rebuild.
  // Forces emission even when bindings equal the adapter's last-write cache.
  static void PersistSessionBindings(Profile& profile);

  // The Profile window group restored with this window, or 0, and whether
  // the window was ordered out in it.
  uint64_t restored_group() const { return restored_group_; }
  bool restored_group_hidden() const { return restored_group_hidden_; }
  // Saves the window's Profile window group with its session binding.
  void SetWindowGroup(uint64_t group, bool hidden);
  void SetPlayerUpdate(PlayerUpdate update);

  bool ready() const;
  std::string error() const;
  // Whether the user is looking at this window right now: it is the active
  // window and on screen. Control uses it to type at human speed when the
  // user is watching and to fill in one step when nobody is.
  // Returns true when `url`'s origin fired a Web Notification while no active
  // tab in this Profile was viewing it, and the user has not visited it since.
  bool HasUnreadNotification(const GURL& url) const;
  uint32_t DomUnreadCount(uint64_t item_id) const;
  bool IsViewingUrlOrigin(const GURL& url) const;
  void RefreshNotificationBadges();
  void OnWarmedFavoriteLoaded();
  bool WindowActive() const;
  // The window or browser is shutting down, so its sidebar shows nothing.
  bool closing() const;
  // Binding this window's tabs to the workspace failed.
  bool failed() const { return !binding_error_.empty(); }
  std::string binding_warning() const { return binding_warning_; }
  // Shows an action's failure as a toast; hidden, closing or shutting-down
  // windows get a log line instead.
  void ShowActionError(std::string error);
  uint64_t window_id() const { return window_id_; }
  WorkspaceService& service() const { return *service_; }
  foundation::SidebarResult Sidebar() const;
  base::CallbackListSubscription Subscribe(base::RepeatingClosure callback);
  // Browser control's active client changed; subscribers redraw.
  void NotifyControlChanged() { changed_.Notify(); }
  // The Profile's history lost entries (a deletion, an expiry or a clear).
  base::CallbackListSubscription SubscribeHistoryDeleted(
      base::RepeatingClosure callback);
  void NotifyHistoryDeleted() { history_deleted_.Notify(); }

  struct LiveMetadata {
    std::u16string title;
    GURL current_url;  // Never written back to saved canonical_url.
    gfx::Image icon;
    bool loading = false;
    bool audible = false;
    bool muted = false;
    size_t projections = 0;  // Exact Profile, including detached live pages.
  };
  std::optional<LiveMetadata> Metadata(uint64_t item) const;
  // Favicon the Profile's history cached for a saved row's URL, for rows with
  // no live page. Empty until the lookup Refresh starts has answered, or when
  // nothing is cached. Never fetches from the network.
  gfx::Image SavedIcon(const foundation::ItemRecord& item) const;
  // The same cache by canonical URL spec, which also covers Archived Tabs.
  gfx::Image CachedIcon(std::string_view url) const;
  // The last visit the Profile's history has to each of `urls`, in order, and
  // nullopt for one it has not seen, or for all of them in a private window,
  // whose history is off. `done` runs once, later, and not at all if the
  // window closes first.
  void LookUpLastVisits(
      const std::vector<GURL>& urls,
      base::OnceCallback<void(std::vector<std::optional<base::Time>>)> done);
  // Starts favicon lookups for Archived Tabs not looked up yet. Call only
  // while the Library shows them; Refresh then reports found icons.
  void RequestArchivedIcons(
      const rust::Vec<foundation::ArchivedTabRecord>& tabs);
  // Reopens an Archived Tab as a temporary item in its Space (or the current
  // one if that Space is gone), selects it, then drops the archive entry.
  foundation::MutationResult RestoreArchivedTab(uint64_t id);
  content::WebContents* DisplayedContents() const;
  bool HasDisplayedContents() const { return DisplayedContents() != nullptr; }
  // Use for an explicit URL commit when no page is displayed. Native navigation
  // keeps upstream policy; hidden active pages are never navigated.
  foundation::MutationResult OpenInCurrentSpace(const GURL& url);
  // Opens `url` as a temporary item of `space`, switching this window to that
  // Space once the page is open. Sets `opened` (if given) once the page is
  // open and bound, even when selecting it fails.
  foundation::MutationResult OpenInSpace(const GURL& url,
                                         uint64_t space,
                                         bool* opened);
  // Like OpenInSpace, but a window showing another Space stays there: the
  // page opens behind and becomes the item the window shows when it next
  // selects `space`.
  foundation::MutationResult OpenWithoutSwitching(const GURL& url,
                                                  uint64_t space);
  // The agent Space whose tab `page` is, or 0. Navigate opens the tabs and
  // popups such a page opens as background tabs there.
  uint64_t AgentSpaceOf(content::WebContents& page) const;
  // Binds `contents`, a tab an agent Space page opened, to that Space before
  // it is inserted, so binding gives it an item there rather than in the
  // Space the window shows.
  void AdoptAgentTab(content::WebContents& contents, uint64_t space);
  foundation::MutationResult ActivateItem(uint64_t item);
  // ActivateItem when this window shows the item's Space; otherwise makes
  // it the item the window shows when it next selects that Space.
  foundation::MutationResult ActivateInItsSpace(uint64_t item);
  // The live page of `item` in this window's Profile, or null. Sets `owner`
  // to the window whose tab strip holds it, or null while it is detached.
  content::WebContents* FindPage(uint64_t item,
                                 BrowserWorkspaceAdapter** owner) const;
  // Close this window's projection only. Dormant saved rows remain unchanged.
  foundation::MutationResult CloseItem(uint64_t item);
  // Before the window's last tab closes, opens the untouched New Tab behind
  // the empty Space canvas, so the window stays open.
  void KeepWindowOpen();
  // Closes pages whose rows went when another device's workspace took the place
  // of this one.
  void CloseReplacedPages(
      std::vector<base::WeakPtr<content::WebContents>> pages);
  // True once after a selection ended in the Space on screen, such as its
  // tab closing, and left the empty Space canvas.
  bool TakeClosedToBlank() { return std::exchange(closed_to_blank_, false); }
  // True once after the window's first pass showed the empty Space canvas,
  // with no restored selection.
  bool TakeLaunchedBlank() { return std::exchange(launched_blank_, false); }
  // Before `items` close together, shows the newest live tab in this Space's
  // MRU history that stays open when the row on screen is one of them, so the
  // pages' close order can't change what shows next.
  foundation::MutationResult ShowRowAfterClosing(
      const std::vector<uint64_t>& items);
  // Removes `item` from this window's MRU history when its page is gone here.
  void RemoveRecentIfNoLocalPage(uint64_t item);
  bool IsShowingItem(uint64_t item) const;
  // Selects the newest live tab in this Space's MRU history after a close,
  // leaving selection empty when none exists.
  void SelectRecentLiveItem(uint64_t closed_item = 0);
  foundation::MutationResult CreateSpace(std::string_view name);
  foundation::MutationResult CreateSpace(
      std::string_view name,
      foundation::SpaceIconKind icon_kind,
      std::string_view icon,
      const foundation::SpaceThemeRecord& theme);
  // The agent Space's ID, created when missing. The window stays in its
  // Space.
  foundation::MutationResult EnsureAgentSpace();
  foundation::MutationResult RenameSpace(uint64_t space, std::string_view name);
  foundation::MutationResult SetSpaceIcon(uint64_t space,
                                          foundation::SpaceIconKind icon_kind,
                                          std::string_view icon);
  foundation::MutationResult SetSpaceTheme(
      uint64_t space,
      const foundation::SpaceThemeRecord& theme);
  foundation::MutationResult SelectSpace(uint64_t space);
  // Deletes a Space of this Profile and closes its pages in every window.
  // Its Pins and Today tabs go to Archived Tabs unless the Profile saves no
  // history. Windows showing it move to a neighbor; the last Space stays.
  foundation::MutationResult DeleteSpace(uint64_t space);
  // Runs a browser control request against this window's workspace, and
  // shows the newly selected Space when the request changed it. Tab commands
  // run in this window and may answer later.
  void AnswerControlRequest(rust::Box<foundation::ControlReply> reply);
  // True once after a space.show_agent request: the caller then brings this
  // window forward with its sidebar showing, so the user can sign in there.
  bool TakeShowAgentRequest() { return std::exchange(show_agent_request_, false); }
  // Session-only "Share this tab with Agent" consent (in-memory per Profile,
  // never persisted, never grantable by CLI/MCP).
  bool CanShareTabsWithAgent() const;
  bool IsTabSharedWithAgent(uint64_t item) const;
  void SetTabSharedWithAgent(uint64_t item, bool shared);
  void ToggleTabSharedWithAgent(uint64_t item);
  // Revokes every shared tab across all Profiles and refreshes their sidebars.
  static void RevokeAllSharedAgentTabs();
  // Stops observing every Agent Profile tab and dismisses the dialogs held
  // for an agent there. The next control command on a tab observes it again.
  static void ReleaseAgentTabs();
  // Collects all currently shared tabs across open user Profiles for control
  // routing, pruning any item that no longer exists in its workspace.
  static std::vector<foundation::SharedTabRecord> CollectSharedAgentTabs();
  // Finds the live page for a shared tab in `profile_dir`, verifying that
  // session-only sharing consent is still active for it.
  static content::WebContents* FindSharedPage(
      std::string_view profile_dir,
      uint64_t item,
      BrowserWorkspaceAdapter** owner);
  foundation::MutationResult Pin(uint64_t item);
  foundation::MutationResult Favorite(uint64_t item);
  foundation::MutationResult Unsave(uint64_t item);
  foundation::MutationResult MoveItemBefore(uint64_t item, uint64_t before);
  foundation::MutationResult MoveSpaceBefore(uint64_t space, uint64_t before);
  // Copies all of `source_space`'s Pins and folder items into a new open
  // folder named after it inside `target_space`. `id` is the new folder.
  foundation::MutationResult ExportSpaceIntoFolder(uint64_t source_space,
                                                   uint64_t target_space);
  // Folders of this window's current Space. `id` is the new folder.
  // Nonzero `parent` nests the new folder inside `parent` and opens `parent`.
  foundation::MutationResult CreateFolder(std::string_view name,
                                          uint64_t parent = 0);
  foundation::MutationResult RenameFolder(uint64_t folder,
                                          std::string_view name);
  foundation::MutationResult SetFolderOpen(uint64_t folder, bool open);
  // Moves `folder` under `parent` (0 = top-level) before `before` (0 = end).
  foundation::MutationResult MoveFolder(uint64_t folder,
                                        uint64_t parent,
                                        uint64_t before = 0);
  // Pins a temporary item here first. Zero folder takes a Pin out of its
  // folder.
  foundation::MutationResult MovePinToFolder(uint64_t item, uint64_t folder);
  // Creates a saved Pin for `url` (with optional `title`) directly inside
  // `folder` of the current Space without opening a live tab.
  foundation::MutationResult PinUrlToFolder(const GURL& url,
                                            std::string_view title,
                                            uint64_t folder);
  // BC-003. Whether a Pin's or Favorite's live page has left its saved URL,
  // which shows Arc's slash and back control.
  bool NavigatedAway(uint64_t item) const;
  // Arc's reset: the item's page goes back to its saved URL and shows here.
  // A dormant item opens at its saved URL, as a click does.
  foundation::MutationResult ResetToSavedUrl(uint64_t item);
  // Replace Pinned URL with Current: the page the item shows now becomes its
  // saved URL.
  foundation::MutationResult ReplaceSavedUrl(uint64_t item);
  // Arc's View menu. Collapse Pinned Tabs, or Expand Pinned Tabs while
  // they are collapsed, in this window.
  foundation::MutationResult TogglePinsCollapsed();
  // Expand Current Split: the focused pane of the active split takes most of
  // the window, and a second run goes back to halves.
  foundation::MutationResult ExpandCurrentSplit();
  // Arms Cmd+Z (Ctrl+Z on Linux) to reopen a recently closed Peek card.
  void ArmUndoPeek(base::OnceCallback<bool()> on_undo);
  // Clear Cookies and Refresh, or Clear Cache and Refresh: clears the active
  // page's site, its registrable domain or its host for an IP address, then
  // reloads the page once the data is gone. Only http(s) pages have a site.
  foundation::MutationResult ClearSiteDataAndReload(bool cookies,
                                                     bool reload = true);
  // Arc's Tabs > Clear Today: closes all temporary tabs in the current Space.
  foundation::MutationResult ClearTodayTabs();
  // Closes Today tabs in the current Space that show the same page as an
  // earlier one, keeping the first, or the active tab when it is a copy.
  foundation::MutationResult CloseDuplicateTodayTabs();
  bool HasDuplicateTodayTabs() const;
  foundation::MutationResult TidyTodayTabs();
  // Arc's Tabs > Reset all tabs in this Space: returns every navigated-away
  // Pin in the current Space to its saved URL.
  foundation::MutationResult ResetSpaceTabs();
  // Returns the active Pin or Favorite to its saved URL.
  foundation::MutationResult ResetActiveTab();
  // Opens or closes every folder in the current Space.
  foundation::MutationResult SetAllFoldersOpen(bool open);
  // Opens the active item's enclosing folder if it is collapsed.
  foundation::MutationResult RevealActiveTabFolder();
  foundation::MutationResult SetItemUnreadBadgeMode(
      uint64_t item, foundation::UnreadBadgeMode mode);
  // A Pin's own name, shown instead of its page title; empty clears it.
  foundation::MutationResult RenameItem(uint64_t item, std::string_view name);
  // Toggles audio mute on `item`'s live page, if any.
  void ToggleMute(uint64_t item);
  // Opens a copy of `item`'s current or saved URL as a new Today tab in the
  // current Space.
  foundation::MutationResult DuplicateItem(uint64_t item);
  // Moves a Today tab or Pin into `space` of the same Profile.
  foundation::MutationResult MoveItemToSpace(uint64_t item, uint64_t space);
  // Moves Today tabs and Pins into `space` of another Profile. Each is added
  // to `target` with its saved URL, title and placement first; only once every
  // one was added are this Profile's rows and pages removed. A failure leaves
  // this Profile's items untouched.
  foundation::MutationResult MoveItemsToOtherSpace(
      const std::vector<uint64_t>& items,
      WorkspaceService& target,
      uint64_t space);
  // Arc's multi-selection menu. New Folder with Items files `items` into a
  // new open folder of the current Space; `id` is the folder. Move to Folder
  // files them into `folder`. Both pin Today tabs at the page they show, or
  // the one a dormant tab remembers. Move to moves them into `space` of the
  // same Profile. Each is one step: an error changes nothing.
  foundation::MutationResult NewFolderWithItems(
      std::string_view name,
      const std::vector<uint64_t>& items);
  foundation::MutationResult MoveItemsToFolder(
      uint64_t folder,
      const std::vector<uint64_t>& items);
  foundation::MutationResult MoveItemsToSpace(
      uint64_t space,
      const std::vector<uint64_t>& items);
  // A sidebar drag's drop in this window's Space; see WorkspaceService. A
  // live Today tab pins the page it shows now.
  foundation::MutationResult DropItems(const std::vector<uint64_t>& items,
                                       foundation::PlacementKind placement,
                                       uint64_t folder,
                                       size_t index);
  foundation::MutationResult DropItem(uint64_t item,
                                      foundation::DropTargetKind target,
                                      uint64_t folder,
                                      uint64_t before);
  // A link or bookmarklet dragged from a webpage into Pins or a Folder.
  foundation::MutationResult DropUrl(const GURL& url,
                                     std::u16string_view title,
                                     foundation::DropTargetKind target,
                                     uint64_t folder,
                                     uint64_t before);
  // Deletes the folder and archives its dormant Pins. A Pin with a live page
  // keeps it open as a temporary tab of its Space instead, so no page loses
  // its row. `id` is how many Pins were archived.
  foundation::MutationResult DeleteFolder(uint64_t folder);

  // Split View (VIEW-01). Chromium's TabStripModel owns the panes, their
  // sizes and focus, and session restore brings them back; Rust owns which
  // Today tabs form a split. Arc's Open in Split View: splits the active tab
  // with `item`'s page. For the active tab itself the parent runs Chromium's
  // New Split command instead, which opens a pane beside it.
  foundation::MutationResult OpenInSplitView(uint64_t item);
  // Arc's Separate All Tabs: ends the split holding `item`, keeping both
  // tabs open as normal rows.
  foundation::MutationResult SeparateSplit(uint64_t item);
  // Arc's Move Left and Move Right: swaps the panes of the active split, in
  // the window and in the sidebar row.
  foundation::MutationResult SwapSplitPanes();
  // A Today tab dropped onto another or onto a page edge: shows `left`, then
  // splits it with `right` beside it. Both must be Today tabs of this
  // window's Space in no split; a dormant one opens its remembered page.
  foundation::MutationResult CreateSplit(uint64_t left, uint64_t right);
  // The Feed Viewer's article split: `feed`, usually a Pin in the RSS
  // folder, on the left and `article`, a Today tab, on the right. Rust takes
  // such a pair, so the sidebar draws one row in the RSS folder and a restart
  // keeps it; a feed Rust refuses, such as one open in a Today tab, pairs in
  // Chromium only and ends when either tab closes or leaves the split.
  foundation::MutationResult OpenFeedSplit(content::WebContents& feed,
                                           content::WebContents& article);
  // Ctrl+Shift+1 and Ctrl+Shift+2 focus the active split's panes.
  foundation::MutationResult FocusSplitPane(int index);
  // Today tabs of this window's Space in no split, which New Split's blank
  // pane can take, as Rust allows. `page` is null for a dormant row, whose
  // remembered page OpenInSplitView opens.
  struct SplitCandidate {
    uint64_t item = 0;
    raw_ptr<content::WebContents> page = nullptr;
    std::u16string title;
    GURL url;
  };
  std::vector<SplitCandidate> SplitCandidates() const;

  // Peek (BC-005). The sidebar section of `page`, a tab of this window, or
  // nullopt when it has no row.
  std::optional<foundation::PlacementKind> PlacementOf(
      content::WebContents& page) const;
  // Peek's Open in New Tab and Little Arc's Open in: `page`, which is in no
  // tab strip, becomes one new Today tab of this window's Space with its
  // history, and the window shows it. On a failure before the page moves,
  // `page` stays with the caller.
  foundation::MutationResult AdoptAsTodayTab(
      std::unique_ptr<content::WebContents>& page);

  // Whether `page` is a window's untouched New Tab Page, which stands for the
  // empty Space and has no sidebar row.
  static bool IsHiddenNewTab(content::WebContents& page);

  // Keyboard commands over the rows the sidebar shows, in Rust's row order:
  // Favorites, ungrouped Pins, open folders' Pins, then temporary items, and
  // Spaces in footer order. A closed folder's Pins are skipped, except the
  // selected one. Index -1 means the last row;
  // an index past the end does nothing. Steps wrap around.
  static BrowserWorkspaceAdapter* ForWindow(gfx::NativeWindow window);
  static BrowserWorkspaceAdapter* ForBrowser(BrowserWindowInterface& browser);
  // Pins the selected temporary item or unpins the selected Space Pin.
  foundation::MutationResult TogglePin();
  foundation::MutationResult SelectSpaceAt(int index);
  foundation::MutationResult StepSpace(int delta);
  foundation::MutationResult ActivateSidebarItemAt(int index);
  foundation::MutationResult StepSidebarItem(int delta);
  // Arc's Ctrl+Tab (BC-008): opens or steps the visual recent-tab switcher
  // overlay over the five most recent rows of this Space, newest first (`-1`
  // goes backward). The MRU order stays unchanged until the user commits (Ctrl
  // release, click, or EndRecentTabCycle) or cancels (Esc, focus loss, or
  // CancelRecentTabCycle).
  foundation::MutationResult CycleRecentTab(int step, bool watch_release);
  // Commits the currently highlighted tab in the switcher and dismisses it.
  void EndRecentTabCycle();
  // Cancels an open switcher cycle without changing the active tab or MRU.
  void CancelRecentTabCycle();

 private:
  friend class WorkspaceLifecycleBridge;
  static foundation::MutationResult ReconcileBindings(Profile& profile);
  // Auto Archive (BC-006): closes temporary pages left unviewed for 12 hours
  // through the ordinary close path, which archives them. Pages the archive
  // could not keep stay open.
  static void AutoArchive(Profile& profile);
  foundation::MutationResult BindWindow();
  foundation::MutationResult BindTabs();
  // Opens a dormant row's remembered page as a background tab of this window
  // bound to the row, and sets `page` to it.
  foundation::MutationResult OpenDormantPage(
      const foundation::ItemRecord& row,
      content::WebContents** page);
  // The Today tabs CloseDuplicateTodayTabs would close.
  std::vector<uint64_t> DuplicateTodayTabs() const;
  // For filing `items` into a folder: each Today tab's live page URL, or the
  // one a dormant tab remembers; empty for Pins.
  std::vector<std::string> FolderPageUrls(
      const std::vector<uint64_t>& items) const;
  // Saves the titles of the live pages among `items` once they are Pins.
  void SaveFiledTitles(const std::vector<uint64_t>& items);
  foundation::MutationResult Save(uint64_t item,
                                  foundation::PlacementKind kind);
  foundation::MutationResult Open(const GURL& url,
                                  uint64_t space,
                                  bool* opened,
                                  bool switch_space);
  static std::map<std::string, std::string> TabBindingExtraData(
      content::WebContents& contents,
      const foundation::ItemRecord* row,
      uint64_t window_space);
  void PersistBindings(bool force = false);
  void SyncNativePins();
  // Adopts native splits into Rust, unsplitting a pair Rust refuses, and
  // splits live pairs Rust remembers that the window shows apart.
  void SyncSplits();
  void ShowSelected();
  // The window itself is going away, not only one of its tabs.
  bool IsWindowClosing() const;
  void OnServiceChanged();
  void Refresh();
  // Null for off-the-record Profiles.
  favicon::FaviconService* Favicons() const;
  // Looks `url` up once; later calls answer from the cache. With `fetch`, a
  // miss asks SiteIconFetcher for the site's own icon.
  void RequestIcon(favicon::FaviconService& favicons,
                   std::string_view url,
                   bool fetch);
  // Starts favicon lookups for dormant saved rows not looked up yet.
  void RequestSavedIcons(const foundation::SidebarResult& sidebar);
  void OnSavedIcon(const std::string& url,
                   bool fetch,
                   const favicon_base::FaviconImageResult& result);
  // Looks a fetched page up again if its row still shows no icon.
  void OnSiteIconStored(const std::string& url);
  foundation::MutationResult Remember(foundation::MutationResult result);
  foundation::MutationResult StepOrSelectItem(int index, int delta);
  void OnTabStripModelChanged(
      TabStripModel* model,
      const TabStripModelChange& change,
      const TabStripSelectionChange& selection) override;
  void OnTabChangedAt(tabs::TabInterface* tab, TabChangeType type) override;
  void OnTabPinnedStateChanged(tabs::TabInterface* tab, int index) override;
  void OnWindowDidBecomeActive(BrowserWindowInterface* browser);
  void ClearUnreadNotificationForContents(content::WebContents* contents,
                                          bool notify);
  void OnTabStripModelDestroyed(TabStripModel* model) override;
  void OnSplitTabChanged(const SplitTabChange& change) override;
  // Records that this window showed `item`, unless a Ctrl+Tab cycle is on.
  void TouchRecent(uint64_t item);
  void RemoveRecent(uint64_t item);
  uint64_t LatestRecentLiveItem(const foundation::SidebarResult& sidebar,
                                const std::vector<uint64_t>& exclude = {}) const;

  const raw_ptr<BrowserWindowInterface> browser_;
  const raw_ptr<Profile> profile_;
  const raw_ptr<WorkspaceService> service_;
  raw_ptr<TabStripModel> tabs_;
  std::unique_ptr<MiniPlayerController> mini_player_;
  uint64_t window_id_ = 0;
  uint64_t restored_window_id_ = 0;
  uint64_t restored_space_id_ = 0;
  uint64_t restored_group_ = 0;
  bool restored_group_hidden_ = false;
  uint64_t group_ = 0;
  bool group_hidden_ = false;
  bool changing_ = false;
  // Chromium splits OpenFeedSplit made for a feed Rust refused, which
  // SyncSplits leaves alone.
  std::vector<split_tabs::SplitTabId> feed_splits_;
  bool bound_ = false;
  bool refresh_pending_ = false;
  // Each item's page, by address only, and whether it was loading at its last
  // loading-only tab change, so ticks that don't start or stop a load skip
  // the refresh.
  std::map<uint64_t, std::pair<uintptr_t, bool>> item_loading_;
  bool refreshing_ = false;
  // The dormant selected row ShowSelected last opened, so a page that fails
  // to open isn't retried on every refresh.
  uint64_t dormant_opened_ = 0;
  // What ShowSelected last saw: the Space on screen, whether a row was
  // selected, and whether the window shows its empty Space canvas on purpose.
  uint64_t shown_space_ = 0;
  bool shown_selection_ = false;
  bool blank_ = false;
  bool closed_to_blank_ = false;
  bool launched_blank_ = false;
  bool show_agent_request_ = false;
  bool bindings_dirty_ = true;
  uint64_t seen_reload_generation_ = 0;
  uint64_t seen_replace_generation_ = 0;
  bool legacy_pending_ = false;
  bool reveal_active_ = false;
  std::map<std::string, std::string> restored_extra_data_;
  std::map<std::string, std::string> persisted_window_;
  std::map<int, std::map<std::string, std::string>> persisted_tabs_;
  std::string binding_error_;
  std::string binding_warning_;
  base::RepeatingClosureList changed_;
  base::RepeatingClosureList history_deleted_;
  // The error ShowActionError showed this turn of the message loop.
  std::string presented_error_;
  base::CallbackListSubscription service_subscription_;
  base::CallbackListSubscription site_icon_subscription_;
  base::CallbackListSubscription active_subscription_;
  // By saved or archived canonical URL spec. An empty image marks a pending
  // lookup or a cache miss.
  std::map<std::string, gfx::Image, std::less<>> saved_icons_;
  // Lookups not answered yet, and whether this batch found any icon.
  size_t pending_icons_ = 0;
  bool icons_found_ = false;
  base::CancelableTaskTracker icon_tracker_;
  base::CancelableTaskTracker visit_tracker_;
  void ScheduleWarmFavorites();
  void WarmNextFavorite();
  void CommitRecentTabCycle(uint64_t target);
  std::vector<TabSwitcherItem> BuildTabSwitcherItems(
      const foundation::SidebarResult& sidebar,
      const std::vector<uint64_t>& ids) const;
  // Rows newest first, for Ctrl+Tab and MRU-on-close. Not persisted.
  rust::Box<foundation::RecentTabs> recent_ = foundation::new_recent_tabs();
  bool cycling_ = false;
  uint64_t pending_cycle_target_ = 0;
  std::vector<uint64_t> cycle_items_;
  bool closing_in_progress_ = false;
  // While cycling on macOS, checks whether Ctrl is still down.
  base::RepeatingTimer ctrl_release_timer_;
  // Staggered background wake-up for dormant Favorites after launch.
  base::OneShotTimer warm_favorites_timer_;
  // Floating frosted-glass Ctrl+Tab switcher overlay.
  std::unique_ptr<TabSwitcherOverlay> tab_switcher_;
  // The "Tab closed" toast and its Cmd+Z, after a tab of this window closes.
  std::unique_ptr<UndoCloseToast> undo_close_;
  SEQUENCE_CHECKER(sequence_checker_);
  base::WeakPtrFactory<BrowserWorkspaceAdapter> weak_factory_{this};
};

}  // namespace myarc

#endif  // MYARC_BROWSER_WORKSPACE_ADAPTER_H_
