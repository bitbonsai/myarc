#include "myarc/browser_workspace_adapter.h"
#include "myarc/feed_viewer.h"
#include "myarc/feeds_service.h"

#include "build/build_config.h"
#if BUILDFLAG(IS_POSIX)
#include <signal.h>
#include <unistd.h>
#endif

#include <algorithm>
#include <cstdlib>
#include <memory>
#include <ranges>
#include <set>
#include <utility>
#include <vector>

#include "base/auto_reset.h"
#include "base/command_line.h"
#include "base/containers/span.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/logging.h"
#include "base/scoped_observation.h"
#include "base/strings/utf_string_conversions.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_split.h"
#include "base/task/single_thread_task_runner.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/favicon/favicon_service_factory.h"
#include "chrome/browser/history/history_service_factory.h"
#include "chrome/browser/lifetime/browser_shutdown.h"
#include "chrome/browser/notifications/notification_display_service.h"
#include "chrome/browser/notifications/notification_display_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/sessions/session_restore.h"
#include "chrome/browser/sessions/session_service.h"
#include "chrome/browser/sessions/session_service_factory.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface_iterator.h"
#include "chrome/browser/ui/browser_window/public/desktop_browser_window_capabilities.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "chrome/browser/ui/navigator/browser_navigator.h"
#include "chrome/browser/ui/navigator/browser_navigator_params.h"
#include "chrome/browser/ui/tabs/split_tab_metrics.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/common/chrome_isolated_world_ids.h"
#include "components/split_tabs/split_tab_visual_data.h"
#include "components/tabs/public/split_tab_data.h"
#include "components/favicon/core/favicon_service.h"
#include "components/favicon_base/favicon_types.h"
#include "components/history/core/browser/history_service.h"
#include "components/history/core/browser/history_service_observer.h"
#include "components/history/core/browser/history_types.h"
#include "components/history/core/common/pref_names.h"
#include "components/performance_manager/public/decorators/page_live_state_decorator.h"
#include "components/keyed_service/core/service_access_type.h"
#include "components/prefs/pref_service.h"
#include "components/sessions/content/session_tab_helper.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/browsing_data_filter_builder.h"
#include "content/public/browser/browsing_data_remover.h"
#include "content/public/browser/favicon_status.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/reload_type.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/common/page_type.h"
#include "content/public/common/url_constants.h"
#include "url/url_constants.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "myarc/app_activation.h"
#include "myarc/agent_profile.h"
#include "myarc/arc_import.h"
#include "myarc/command_ids.h"
#include "myarc/control_host.h"
#include "myarc/control_tabs.h"
#include "myarc/direct_sync_manager.h"
#include "myarc/iroh_sync_client.h"
#include "myarc/mini_player_controller.h"
#include "myarc/settings_window.h"
#include "myarc/site_icon_fetcher.h"
#include "myarc/tab_switcher.h"
#include "myarc/test_buildflags.h"
#include "myarc/toast.h"
#include "myarc/undo_close.h"
#if !BUILDFLAG(IS_MAC)
#include "myarc/update_check_linux.h"
#endif
#include "myarc/welcome_mark.h"
#include "myarc/workspace_lifecycle.h"
#include "net/base/registry_controlled_domains/registry_controlled_domain.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "ui/base/base_window.h"
#include "ui/message_center/public/cpp/notification.h"
#include "url/origin.h"
#include "ui/gfx/codec/png_codec.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/image/image_skia.h"
#include "ui/gfx/image/image_skia_operations.h"
#include "ui/views/widget/widget.h"
#include "url/origin.h"

namespace myarc {

class WorkspaceLifecycleBridge final : public WorkspaceLifecycle {
 public:
  explicit WorkspaceLifecycleBridge(Profile& profile)
      : WorkspaceLifecycle(&profile), profile_(&profile) {}
  void OnLifecycleEvent(Event event) override;
  void RestoreTab(BrowserWindowInterface& browser,
                  content::WebContents& contents,
                  const ExtraData& data) override;
  void RestoreWindow(BrowserWindowInterface& browser,
                     const ExtraData& data) override;
  ExtraData TabData(BrowserWindowInterface& browser,
                    content::WebContents& contents) override;
  ExtraData WindowData(BrowserWindowInterface& browser) override;
  void Retry();

 private:
  friend class BrowserWorkspaceAdapter;
  BrowserWorkspaceAdapter* Find(BrowserWindowInterface& browser);
  void Resume();
  void NativeReady();
  // Runs an Auto Archive pass now and then every few minutes.
  void StartAutoArchive();
  void AutoArchive();
  const raw_ptr<Profile> profile_;
  bool native_ready_ = false;
  bool finishing_ = false;
  base::RepeatingTimer auto_archive_;
  base::WeakPtrFactory<WorkspaceLifecycleBridge> weak_factory_{this};
};

namespace {

#if BUILDFLAG(MYARC_TEST_HOOKS)
// Creates the agent Space once the first window's workspace is ready, for
// tests and captures; "select" also shows it in that window. No user-facing
// UI creates it yet.
constexpr char kMyarcTestAgentSpace[] = "myarc-test-agent-space";
bool g_agent_space_hook_done = false;
// Previews the Arc export at this path once the first window's workspace is
// ready, as Settings' Import from Arc… does after the file picker. With
// --myarc-test-import-arc-confirm it then presses Import and shows the
// export's first Space in that window.
constexpr char kMyarcTestImportArc[] = "myarc-test-import-arc";
constexpr char kMyarcTestImportArcConfirm[] = "myarc-test-import-arc-confirm";
bool g_import_arc_hook_done = false;
// Closes every folder of the first window's Space once its workspace is
// ready, through the same path as pressing each folder row, for captures of
// the closed state and of it surviving a relaunch.
constexpr char kMyarcTestCloseFolders[] = "myarc-test-close-folders";
bool g_close_folders_hook_done = false;
// --myarc-test-rename-item=<item ID>:<name> renames that saved item once the
// first window's workspace is ready, through the same path as Rename… in its
// menu. An empty name clears it, for captures of a rename surviving a relaunch.
constexpr char kMyarcTestRenameItem[] = "myarc-test-rename-item";
bool g_rename_item_hook_done = false;
// --myarc-test-split splits the first window's first two Today tabs once its
// workspace is ready, through the same path as Open in Split View in the
// second one's menu. A value of a ratio between 0 and 1 then sets the left
// pane's share, as dragging the divider does; "separate" then separates the
// split, as Separate All Tabs does. "left" and "right" focus that pane, as
// Ctrl+Shift+1 and 2 do. "close" focuses the right pane and closes it as
// Cmd+W does, and "close-row" closes the left one as Close in its sidebar
// menu does. "new" instead runs New Split on the first tab, as Ctrl+Shift+=
// does, once that tab's page is open; "new-pick" then picks the command bar's
// first tab and "new-esc" dismisses it.
constexpr char kMyarcTestSplit[] = "myarc-test-split";
bool g_split_hook_done = false;
// --myarc-test-ctrl-tab=<presses> shows the first window's first three Today
// tabs in turn once they are open, then presses Ctrl+Tab that many times with
// Ctrl held, or Ctrl+Shift+Tab for a negative count, and lets go. "command"
// instead runs Ctrl+Tab's browser command once, as the key does, which ends
// the cycle when it finds Ctrl up.
constexpr char kMyarcTestCtrlTab[] = "myarc-test-ctrl-tab";
bool g_ctrl_tab_hook_done = false;
// --myarc-test-durability=<change>:<ID>[:<value>] makes one change once the
// first window's workspace is ready, through the same path as the UI, then
// kills the browser with SIGKILL --myarc-test-kill-after-ms later (0, the
// default, kills it in the same task, as soon as the change returns). The
// change is "pin" (a Today tab), "rename" (a saved item, to <value>), "move"
// (an item, before item <value> or 0 for the end) or "delete-space". For
// tools/check_durability.sh.
constexpr char kMyarcTestDurability[] = "myarc-test-durability";

// --myarc-test-private-window=<url>[,<url>…] opens a private window beside
// the first regular workspace window once it is ready, with each URL as a
// tab, and pins the first one in the private Space three seconds later. For
// tools/check_private_windows.sh.
constexpr char kMyarcTestPrivateWindow[] = "myarc-test-private-window";
bool g_private_window_hook_done = false;
constexpr char kMyarcTestKillAfterMs[] = "myarc-test-kill-after-ms";
bool g_durability_hook_done = false;

void KillForTesting() {
  LOG(WARNING) << "Test durability: SIGKILL";
#if BUILDFLAG(IS_POSIX)
  kill(getpid(), SIGKILL);
#else
  std::quick_exit(9);
#endif
}
#endif  // BUILDFLAG(MYARC_TEST_HOOKS)

const char kRuntimeKey = 0;
const char kBindingKey = 0;
const char kHistoricalDataKey = 0;

// Keep foreign keys across restore/UndoClose. Current upstream metadata wins
// when BrowserLiveTabContext merges this historical data into its result.
struct HistoricalData : base::SupportsUserData::Data {
  explicit HistoricalData(const WorkspaceLifecycle::ExtraData& data)
      : extra(WorkspaceLifecycle::PreserveUnknownData(data)) {}
  WorkspaceLifecycle::ExtraData extra;
};

// Undo close: the split a reopened tab held, which SyncSplits puts back once
// the tab is bound. Session restore brings its own splits back instead.
constexpr char kSplitPartnerKey[] = "myarc.split_partner.v1";
constexpr char kSplitSideKey[] = "myarc.split_side.v1";
const char kPendingSplitKey = 0;

struct PendingSplit : base::SupportsUserData::Data {
  PendingSplit(uint64_t partner, bool left) : partner(partner), left(left) {}
  uint64_t partner;
  bool left;
};

foundation::MutationResult Ok(uint64_t id = 0) {
  return {true, id, {}};
}
foundation::MutationResult Fail(std::string_view error) {
  return {false, 0, rust::String(error.data(), error.size())};
}

// Failures the user can't act on: logged, and the toast stays generic.
bool IsInternalActionError(std::string_view error) {
  static constexpr std::string_view kInternal[] = {
      "Window binding already finalized.",
      "Native item reservations exhausted. Retry binding.",
      "Conflicting native item binding.",
      "Native session insertion has not completed.",
      "Native navigation did not open in the owning window/Profile.",
      "Workspace metadata became unavailable during binding.",
      "Workspace item does not exist. Retry native session binding.",
  };
  return std::ranges::find(kInternal, error) != std::end(kInternal);
}

// Tells each of `profile`'s windows its history lost entries.
void NotifyAdaptersHistoryDeleted(Profile& profile);
void NotifyAdaptersNotification(Profile& profile, const GURL& origin_url);

// Drops Archived Tabs the user deletes from history: all of them when all
// history goes, entries in a deleted time range, and entries for deleted URLs.
// Also tells the windows, whose folder panels show last visits from history.
class HistoryWatcher final : public history::HistoryServiceObserver {
 public:
  explicit HistoryWatcher(Profile& profile) : profile_(&profile) {
    if (auto* history = HistoryServiceFactory::GetForProfile(
            &profile, ServiceAccessType::EXPLICIT_ACCESS)) {
      observation_.Observe(history);
    }
  }
  void OnHistoryDeletions(history::HistoryService*,
                          const history::DeletionInfo& info) override {
    NotifyAdaptersHistoryDeleted(*profile_);
    // History keeps visits longer than the archive's 30 days.
    if (info.is_from_expiration())
      return;
    std::optional<std::pair<base::Time, base::Time>> range;
    if (info.time_range().IsValid()) {
      // A range restricted to some URLs still drops every entry in it.
      range.emplace(info.time_range().begin(), info.time_range().end());
    }
    std::vector<std::string> urls;
    if (!info.IsAllHistory()) {
      urls.reserve(info.deleted_rows().size());
      for (const auto& row : info.deleted_rows())
        urls.push_back(row.url().spec());
    }
    WorkspaceService::ForProfile(*profile_).ForgetArchivedTabs(urls, range);
  }
  void HistoryServiceBeingDeleted(history::HistoryService*) override {
    observation_.Reset();
  }

 private:
  const raw_ptr<Profile> profile_;
  base::ScopedObservation<history::HistoryService,
                          history::HistoryServiceObserver>
      observation_{this};
};

class NotificationWatcher final : public NotificationDisplayService::Observer {
 public:
  explicit NotificationWatcher(Profile& profile) : profile_(&profile) {
    if (auto* service =
            NotificationDisplayServiceFactory::GetForProfile(&profile)) {
      observation_.Observe(service);
    }
  }
  void OnNotificationDisplayed(
      const message_center::Notification& notification,
      const NotificationCommon::Metadata*) override {
    if (notification.origin_url().SchemeIsHTTPOrHTTPS()) {
      NotifyAdaptersNotification(*profile_, notification.origin_url());
    }
  }
  void OnNotificationClosed(const std::string&) override {}
  void OnNotificationDisplayServiceDestroyed(
      NotificationDisplayService*) override {
    observation_.Reset();
  }

 private:
  const raw_ptr<Profile> profile_;
  base::ScopedObservation<NotificationDisplayService,
                          NotificationDisplayService::Observer>
      observation_{this};
};

void OpenPairRequest(base::WeakPtr<BrowserWindowInterface> browser) {
  if (!browser) {
    return;
  }
  // The open Settings window may belong to another window of this Profile.
  if (!SettingsWindow::ActivateOpen(browser->GetProfile()->GetOriginalProfile(),
                                    /*inactive=*/false)) {
    // Opens on Advanced, for the next line to change. IDC_OPTIONS would open
    // chrome://settings on macOS, where only the app menu knows this window.
    chrome::ExecuteCommand(browser.get(), IDC_MYARC_HELP_RESTORE_DATA);
  }
  SettingsWindow::ShowPairRequestInOpen();
}

// Says in a toast that another device asks to pair for Direct Sync, unless
// Settings > General is in front and shows it already. The answer is given
// there, beside the code to compare, and never from the toast. One for the
// whole browser, since a pairing is.
class PairRequestWatcher final {
 public:
  static void Start() {
    static base::NoDestructor<PairRequestWatcher> watcher;
  }

  PairRequestWatcher()
      : subscription_(DirectSyncManager::Get().Subscribe(
            base::BindRepeating(&PairRequestWatcher::Update,
                                base::Unretained(this)))) {}

 private:
  static constexpr char kToastId[] = "pair_request";

  void Update() {
    const IrohSyncClient::PairRequest* request =
        DirectSyncManager::Get().pair_request();
    if (!request || !request->incoming || request->accepted) {
      if (!session_.empty()) {
        session_.clear();
        DismissToastById(kToastId);
      }
      return;
    }
    if (request->session_id == session_ ||
        browser_shutdown::IsTryingToQuit()) {
      return;
    }
    session_ = request->session_id;
    if (SettingsWindow::IsGeneralActive()) {
      return;
    }
    // Settings opens from a window of a Profile that syncs. The toast goes to
    // the window in use, which may be a private one: a toast on a window
    // ordered out for another Profile's Space would show it.
    BrowserWindowInterface* owner = nullptr;
    views::Widget* parent = nullptr;
    ForEachCurrentBrowserWindowInterfaceOrderedByActivation(
        [&](BrowserWindowInterface* browser) {
          if (browser->GetType() != BrowserWindowInterface::TYPE_NORMAL ||
              !browser->GetWindow()) {
            return true;
          }
          Profile* profile = browser->GetProfile();
          if (!owner && !profile->IsOffTheRecord() &&
              DirectSyncManager::Get().IsSyncing(
                  profile->GetBaseName().AsUTF8Unsafe())) {
            owner = browser;
          }
          if (!parent) {
            views::Widget* widget = views::Widget::GetWidgetForNativeWindow(
                browser->GetWindow()->GetNativeWindow());
            if (widget && widget->IsVisible() && !widget->IsClosed()) {
              parent = widget;
            }
          }
          return !owner || !parent;
        });
    if (!owner || !parent) {
      return;
    }
    ToastSpec spec;
    spec.id = kToastId;
    spec.title = base::UTF8ToUTF16(request->peer_name) + u" wants to pair";
    spec.primary_label = u"Review";
    spec.on_primary = base::BindOnce(&OpenPairRequest, owner->GetWeakPtr());
    spec.show_close = true;
    // Until the request is answered or runs out.
    spec.duration = base::TimeDelta::Max();
    ShowToast(parent, std::move(spec));
  }

  // The request last seen, or empty.
  std::string session_;
  const base::CallbackListSubscription subscription_;
};

// Closes the windows of Profiles that Direct Sync is about to archive, once a
// Profile that stays has a window.
class ArchivedWindowCloser final {
 public:
  static void Start() {
    static base::NoDestructor<ArchivedWindowCloser> closer;
  }

  ArchivedWindowCloser()
      : subscription_(DirectSyncManager::Get().Subscribe(
            base::BindRepeating(&ArchivedWindowCloser::Update,
                                base::Unretained(this)))) {}

 private:
  void Update() {
    const std::set<std::string>& archiving =
        DirectSyncManager::Get().archiving();
    if (archiving == seen_) {
      return;
    }
    seen_ = archiving;
    if (seen_.empty() || browser_shutdown::IsTryingToQuit() ||
        Windows(/*archived=*/true).empty()) {
      return;
    }
    if (!Windows(/*archived=*/false).empty()) {
      Close();
      return;
    }
    const base::FilePath path = DirectSyncManager::Get().ProfileToShow();
    if (!path.empty()) {
      g_browser_process->profile_manager()->LoadProfileByPath(
          path, /*incognito=*/false,
          base::BindOnce(
              [](ArchivedWindowCloser* closer, Profile* profile) {
                if (profile) {
                  chrome::NewEmptyWindow(profile);
                  closer->Close();
                }
              },
              base::Unretained(this)));
    }
  }

  // Normal windows of the Profiles to archive, or visible ones of the rest.
  std::vector<base::WeakPtr<BrowserWindowInterface>> Windows(bool archived) {
    std::vector<base::WeakPtr<BrowserWindowInterface>> windows;
    ForEachCurrentBrowserWindowInterfaceOrderedByActivation(
        [&](BrowserWindowInterface* browser) {
          Profile* profile = browser->GetProfile();
          const std::string dir = profile->GetBaseName().AsUTF8Unsafe();
          if (browser->GetType() == BrowserWindowInterface::TYPE_NORMAL &&
              browser->GetWindow() && !profile->IsOffTheRecord() &&
              seen_.contains(dir) == archived &&
              (archived || (DirectSyncManager::Get().IsSyncing(dir) &&
                            browser->GetWindow()->IsVisible()))) {
            windows.push_back(browser->GetWeakPtr());
          }
          return true;
        });
    return windows;
  }

  void Close() {
    for (const auto& window : Windows(/*archived=*/true)) {
      if (window) {
        window->GetWindow()->Close();
      }
    }
  }

  std::set<std::string> seen_;
  const base::CallbackListSubscription subscription_;
};

// Runtime pointers locate live projections only, never persisted identities.
struct Runtime : base::SupportsUserData::Data {
  std::unique_ptr<WorkspaceLifecycleBridge> lifecycle;
  std::unique_ptr<HistoryWatcher> history;
  std::unique_ptr<NotificationWatcher> notifications;
  std::vector<raw_ptr<BrowserWorkspaceAdapter>> adapters;
  std::map<content::WebContents*, uint64_t> pages;
  std::set<url::Origin> notified_origins;
  std::map<uint64_t, uint32_t> dom_unread_counts;
  std::set<uint64_t> warmed_favorites;
  // Session-only item IDs in this Profile explicitly shared with external
  // agents by the user. Never persisted and never grantable by CLI/MCP.
  std::set<uint64_t> shared_agent_tabs;
  // Pages this runtime marked not auto-discardable, so only those are marked
  // discardable again (an extension may have set the others).
  std::set<content::WebContents*> kept_live;
  uint64_t warming_favorite_id = 0;
  bool favorites_warm_scheduled = false;
  bool complete = false;
  bool shutting_down = false;
  // Whether natively pinned tabs without a row become Favorites, as in a Profile
  // from before myArc. Set when its tabs are first bound: one with Favorites has
  // its own, and such a tab only lost track of the one it shows.
  std::optional<bool> migrates_pins;
};

Runtime& ForProfile(Profile& profile) {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  auto* runtime = static_cast<Runtime*>(profile.GetUserData(&kRuntimeKey));
  if (!runtime) {
    auto owned = std::make_unique<Runtime>();
    runtime = owned.get();
    profile.SetUserData(&kRuntimeKey, std::move(owned));
  }
  return *runtime;
}

void NotifyAdaptersHistoryDeleted(Profile& profile) {
  // A callback can close a window, so walk a copy.
  const auto adapters = ForProfile(profile).adapters;
  for (const auto& adapter : adapters) {
    adapter->NotifyHistoryDeleted();
  }
}

// app.hey.com shows an unread count read from its DOM in the sidebar.
bool PollsDomUnread(const GURL& url) {
  return url.SchemeIs("https") && url.host() == "app.hey.com";
}

// Memory Saver leaves live the pages an agent was given and the pages whose
// DOM feeds a sidebar badge. Sharing ends: the page is discardable again.
void UpdateAutoDiscardable(Profile& profile,
                           content::WebContents& page,
                           uint64_t item) {
  auto& runtime = ForProfile(profile);
  const bool keep = (item && runtime.shared_agent_tabs.contains(item)) ||
                    PollsDomUnread(page.GetLastCommittedURL());
  if (keep == runtime.kept_live.contains(&page)) {
    return;
  }
  if (keep) {
    runtime.kept_live.insert(&page);
  } else {
    runtime.kept_live.erase(&page);
  }
  performance_manager::PageLiveStateDecorator::SetIsAutoDiscardable(&page,
                                                                    !keep);
}

void NotifyAdaptersControlChanged(Profile& profile) {
  for (const auto& [page, item] : ForProfile(profile).pages) {
    UpdateAutoDiscardable(profile, *page, item);
  }
  const auto adapters = ForProfile(profile).adapters;
  for (const auto& adapter : adapters) {
    adapter->NotifyControlChanged();
  }
}

// Takes the pages of `items` in every window of `profile` from agents, which
// dismisses a dialog held for one. Each window has its own page for an item,
// so one item may have several.
void ReleaseSharedPages(Profile& profile, const std::set<uint64_t>& items) {
  // Dismissing a dialog lets the page's script go on, so walk a copy.
  std::vector<base::WeakPtr<content::WebContents>> pages;
  for (const auto& [page, item] : ForProfile(profile).pages) {
    if (items.contains(item)) {
      pages.push_back(page->GetWeakPtr());
    }
  }
  for (const auto& page : pages) {
    if (page) {
      RemoveControlPageObserver(*page);
    }
  }
}

void PruneSharedAgentTabs(Profile& profile) {
  auto& shared = ForProfile(profile).shared_agent_tabs;
  if (shared.empty()) {
    return;
  }
  auto state = WorkspaceService::ForProfile(profile).ExportSnapshot();
  if (!state) {
    return;
  }
  std::set<uint64_t> live_ids;
  for (const auto& item : state->items) {
    live_ids.insert(item.id);
  }
  const size_t before = shared.size();
  std::erase_if(shared,
                [&live_ids](uint64_t id) { return !live_ids.contains(id); });
  if (shared.size() != before) {
    NotifyAdaptersControlChanged(profile);
  }
}

void NotifyAdaptersNotification(Profile& profile, const GURL& origin_url) {
  auto& runtime = ForProfile(profile);
  const auto adapters = runtime.adapters;
  for (const auto& adapter : adapters) {
    if (adapter->WindowActive() && adapter->IsViewingUrlOrigin(origin_url)) {
      return;
    }
  }
  if (runtime.notified_origins.size() >= 64) {
    return;
  }
  if (!runtime.notified_origins.insert(url::Origin::Create(origin_url)).second) {
    return;
  }
  for (const auto& adapter : adapters) {
    adapter->RefreshNotificationBadges();
  }
}

size_t Count(Profile& profile, uint64_t id) {
  return std::ranges::count_if(
      ForProfile(profile).pages,
      [id](const auto& page) { return page.second == id; });
}

// Survives detach/reinsert. Replacements explicitly transfer the binding before
// old contents dies. Actual destruction, not temporary detach, is last-close.
class Binding final : public base::SupportsUserData::Data,
                      public content::WebContentsObserver {
 public:
  Binding(content::WebContents& contents,
          uint64_t item,
          uint64_t space,
          bool legacy)
      : content::WebContentsObserver(&contents),
        profile_(Profile::FromBrowserContext(contents.GetBrowserContext())),
        item_(item),
        space_(space),
        legacy_(legacy) {
    ForProfile(*profile_).pages[&contents] = item;
  }
  static Binding* Get(content::WebContents& contents) {
    return static_cast<Binding*>(contents.GetUserData(&kBindingKey));
  }
  static foundation::MutationResult Set(content::WebContents& contents,
                                        uint64_t item,
                                        uint64_t space = 0,
                                        bool legacy = false) {
    if (auto* old = Get(contents)) {
      if (old->item_ != item)
        return Fail("Conflicting native item binding.");
      old->legacy_ = legacy;
      if (space)
        old->space_ = space;
      return Ok(item);
    }
    contents.SetUserData(
        &kBindingKey, std::make_unique<Binding>(contents, item, space, legacy));
    return Ok(item);
  }
  uint64_t item() const { return item_; }
  uint64_t space() const { return space_; }
  bool legacy() const { return legacy_; }
  void SetSpace(uint64_t space) { space_ = space; }
  void Rebind(uint64_t item, uint64_t space) {
    DCHECK_NE(item, 0u);
    DCHECK_NE(space, 0u);
    item_ = item;
    space_ = space;
    ForProfile(*profile_).pages[web_contents()] = item;
  }
  void Adopted() { legacy_ = false; }
  // Arc archives tabs closed one by one, not the tabs of a closing window.
  void SkipArchive() { archive_ = false; }
  // The page goes away with the Profile's last window, which session restore
  // brings back, so its item stays in the workspace.
  void KeepItem() { keep_item_ = true; }
  // The item is gone from the workspace, so closing the page records nothing.
  void Forget() {
    item_ = 0;
    ForProfile(*profile_).pages.erase(web_contents());
  }
  void DidStopLoading() override;
  void WebContentsDestroyed() override {
    auto& runtime = ForProfile(*profile_);
    runtime.pages.erase(web_contents());
    runtime.kept_live.erase(web_contents());
    if (item_ && !keep_item_ && runtime.complete && !runtime.shutting_down &&
        !browser_shutdown::IsTryingToQuit() &&
        !SessionRestore::IsRestoring(profile_)) {
      std::vector<BrowserWorkspaceAdapter*> showing;
      for (const auto& adapter : runtime.adapters) {
        adapter->RemoveRecentIfNoLocalPage(item_);
        if (adapter->IsShowingItem(item_))
          showing.push_back(adapter.get());
      }
      if (Count(*profile_, item_) == 0) {
        runtime.shared_agent_tabs.erase(item_);
        // Unknown IDs can occur only before rejected restore binding finishes.
        // Rust archives the item only when it is temporary. A Profile that
        // saves no history archives nothing either.
        auto& service = WorkspaceService::ForProfile(*profile_);
        auto& contents = *web_contents();
        if (archive_ && !profile_->GetPrefs()->GetBoolean(
                            prefs::kSavingBrowserHistoryDisabled)) {
          service.ArchiveClosedTab(item_, contents.GetLastCommittedURL().spec(),
                                   base::UTF16ToUTF8(contents.GetTitle()));
        } else {
          service.LiveTabClosed(item_);
        }
        for (auto* adapter : showing)
          adapter->SelectRecentLiveItem();
      } else {
        for (auto* adapter : showing)
          adapter->SelectRecentLiveItem(item_);
      }
    }
  }

 private:
  const raw_ptr<Profile> profile_;
  uint64_t item_;
  uint64_t space_;
  bool legacy_;
  bool archive_ = true;
  bool keep_item_ = false;
};

std::optional<uint64_t> ReadBinding(
    const std::map<std::string, std::string>& extra_data,
    const char* key) {
  auto it = extra_data.find(key);
  if (it == extra_data.end())
    return uint64_t{0};
  uint64_t id = 0;
  if (it->second.size() > 20 || !base::StringToUint64(it->second, &id) ||
      id == 0 || base::NumberToString(id) != it->second)
    return std::nullopt;
  return id;
}

content::WebContents* LocalPage(TabStripModel& tabs, uint64_t item) {
  if (!item)
    return nullptr;
  for (int i = 0; i < tabs.count(); ++i) {
    auto* contents = tabs.GetWebContentsAt(i);
    auto* binding = Binding::Get(*contents);
    if (binding && binding->item() == item)
      return contents;
  }
  return nullptr;
}

// Temporary rows are per Space, so their page may live in another window.
content::WebContents* AnyPage(Profile& profile, uint64_t item) {
  for (const auto& [contents, id] : ForProfile(profile).pages) {
    if (id == item)
      return contents;
  }
  return nullptr;
}

// Like Arc, a window's untouched New Tab Page is an empty Space, not a row.
// Matches the virtual chrome://newtab URL and its committed WebUI host.
bool IsUntouchedNewTabPage(content::WebContents& page) {
  const GURL& url = page.GetVisibleURL();
  return page.GetController().GetEntryCount() <= 1 &&
         url.SchemeIs(content::kChromeUIScheme) &&
         (url.host() == "newtab" || url.host() == "new-tab-page");
}

const foundation::ItemRecord* FindItem(const foundation::StateSnapshot& state,
                                       uint64_t item) {
  for (const auto& row : state.items) {
    if (row.id == item)
      return &row;
  }
  return nullptr;
}

bool IsReady(WorkspaceService& service) {
  using State = WorkspaceService::StorageState;
  return service.storage_state() != State::kLoading &&
         service.storage_state() != State::kLoadError;
}

// Remembers a saved item's title once its page has loaded the saved URL, for
// the dormant row. Error pages, non-2xx responses and redirects to another
// origin, such as a login page, keep the last good title.
void SaveTitle(Profile& profile, content::WebContents& page, uint64_t item) {
  if (page.IsLoading())
    return;
  auto& service = WorkspaceService::ForProfile(profile);
  auto state = service.ExportSnapshot();
  const auto* row = state ? FindItem(*state, item) : nullptr;
  const auto* entry = page.GetController().GetLastCommittedEntry();
  // A temporary row remembers its page, so it stays in the sidebar, dormant,
  // when its tab is not restored. A Profile that saves no history keeps none.
  if (row && row->placement == foundation::PlacementKind::Temporary) {
    if (entry && entry->GetPageType() != content::PAGE_TYPE_ERROR &&
        !profile.GetPrefs()->GetBoolean(prefs::kSavingBrowserHistoryDisabled)) {
      service.SetTemporaryPage(item, entry->GetURL().spec(),
                               base::UTF16ToUTF8(entry->GetTitle()));
    }
    return;
  }
  if (!row || !row->has_url || !entry ||
      entry->GetPageType() == content::PAGE_TYPE_ERROR) {
    return;
  }
  const GURL& url = entry->GetURL();
  if (url.SchemeIsHTTPOrHTTPS() && entry->GetHttpStatusCode() / 100 != 2)
    return;
  const GURL saved(std::string(row->canonical_url));
  if (url != saved && (entry->GetOriginalRequestURL() != saved ||
                       !url::IsSameOriginWith(url, saved))) {
    return;
  }
  // GetTitle() is empty when the page set none; WebContents would substitute
  // the URL.
  const std::string title = base::UTF16ToUTF8(entry->GetTitle());
  if (!title.empty() && title != std::string(row->title))
    service.SetTitle(item, title);
}

void MaybePollDomUnread(Profile& profile,
                        content::WebContents& contents,
                        uint64_t item) {
  auto* frame = contents.GetPrimaryMainFrame();
  if (!frame || !frame->IsRenderFrameLive() || !frame->IsActive()) {
    return;
  }
  if (!PollsDomUnread(frame->GetLastCommittedURL())) {
    return;
  }
  base::WeakPtr<Profile> weak_profile = profile.GetWeakPtr();
  frame->ExecuteJavaScriptInIsolatedWorld(
      u"document.querySelectorAll('.posting__body .posting__status--unseen').length",
      base::BindOnce(
          [](base::WeakPtr<Profile> prof, uint64_t id, base::Value result) {
            if (!prof || !result.is_int()) {
              return;
            }
            const uint32_t count = static_cast<uint32_t>(
                std::clamp(result.GetInt(), 0, 999));
            auto& runtime = ForProfile(*prof);
            auto it = runtime.dom_unread_counts.find(id);
            const uint32_t prev =
                it != runtime.dom_unread_counts.end() ? it->second : 0;
            if (count == prev) {
              return;
            }
            if (count == 0) {
              runtime.dom_unread_counts.erase(id);
            } else {
              runtime.dom_unread_counts[id] = count;
            }
            const auto adapters = runtime.adapters;
            for (const auto& adapter : adapters) {
              adapter->RefreshNotificationBadges();
            }
          },
          weak_profile, item),
      ISOLATED_WORLD_ID_CHROME_INTERNAL);
}

void Binding::DidStopLoading() {
  if (item_) {
    SaveTitle(*profile_, *web_contents(), item_);
    UpdateAutoDiscardable(*profile_, *web_contents(), item_);
    MaybePollDomUnread(*profile_, *web_contents(), item_);
    auto& runtime = ForProfile(*profile_);
    if (runtime.warming_favorite_id == item_) {
      runtime.warming_favorite_id = 0;
      if (!runtime.adapters.empty()) {
        runtime.adapters.front()->OnWarmedFavoriteLoaded();
      }
    }
  }
}

}  // namespace

BrowserWorkspaceAdapter* WorkspaceLifecycleBridge::Find(
    BrowserWindowInterface& browser) {
  for (const auto& adapter : ForProfile(*profile_).adapters) {
    if (adapter->browser_ == &browser) {
      return adapter;
    }
  }
  return nullptr;
}

void WorkspaceLifecycleBridge::RestoreTab(BrowserWindowInterface& browser,
                                          content::WebContents& contents,
                                          const ExtraData& data) {
  if (auto* adapter = Find(browser)) {
    auto result = BrowserWorkspaceAdapter::RestoreTabBinding(contents, data);
    if (!result.ok) {
      adapter->binding_warning_ = std::string(result.error);
      adapter->OnServiceChanged();
    }
  }
}

void WorkspaceLifecycleBridge::RestoreWindow(BrowserWindowInterface& browser,
                                             const ExtraData& data) {
  if (auto* adapter = Find(browser)) {
    auto result = adapter->RestoreWindowBinding(data);
    if (!result.ok) {
      adapter->binding_warning_ = std::string(result.error);
      adapter->OnServiceChanged();
    }
  }
}

WorkspaceLifecycle::ExtraData WorkspaceLifecycleBridge::TabData(
    BrowserWindowInterface& browser,
    content::WebContents& contents) {
  if (!Find(browser)) {
    return {};
  }
  ExtraData data;
  if (auto* historical = static_cast<HistoricalData*>(
          contents.GetUserData(&kHistoricalDataKey))) {
    data = historical->extra;
  }
  data.merge(BrowserWorkspaceAdapter::TabExtraData(contents));
  return data;
}

WorkspaceLifecycle::ExtraData WorkspaceLifecycleBridge::WindowData(
    BrowserWindowInterface& browser) {
  auto* adapter = Find(browser);
  if (!adapter) {
    return {};
  }
  auto data = adapter->restored_extra_data_;
  data.merge(adapter->WindowExtraData());
  return data;
}

void WorkspaceLifecycleBridge::Retry() {
  auto& runtime = ForProfile(*profile_);
  if (!native_ready_ || finishing_ || runtime.complete ||
      runtime.shutting_down || browser_shutdown::IsTryingToQuit() ||
      HasPendingSessionRestore(profile_) ||
      SessionRestore::IsRestoring(profile_) ||
      !IsReady(WorkspaceService::ForProfile(*profile_))) {
    return;
  }
  base::AutoReset<bool> finishing(&finishing_, true);
  auto result = BrowserWorkspaceAdapter::FinishSessionRestore(*profile_);
  if (runtime.complete)
    StartAutoArchive();
  // Global reconciliation errors keep every window on native fallback. Later
  // per-window allocation errors are already reported by FinishSessionRestore.
  if (!result.ok && !runtime.complete) {
    for (const auto& adapter : runtime.adapters) {
      const std::string error(result.error);
      if (adapter->binding_error_ != error) {
        adapter->binding_error_ = error;
        adapter->OnServiceChanged();
      }
    }
  }
}

void WorkspaceLifecycleBridge::StartAutoArchive() {
  // Off-the-record Profiles archive nothing.
  if (profile_->IsOffTheRecord())
    return;
  if (!auto_archive_.IsRunning()) {
    auto_archive_.Start(FROM_HERE, base::Minutes(5), this,
                        &WorkspaceLifecycleBridge::AutoArchive);
  }
  // Startup and restore get a pass too, once bindings settle.
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostNonNestableTask(
      FROM_HERE, base::BindOnce(&WorkspaceLifecycleBridge::AutoArchive,
                                weak_factory_.GetWeakPtr()));
}

void WorkspaceLifecycleBridge::AutoArchive() {
  BrowserWorkspaceAdapter::AutoArchive(*profile_);
}

void WorkspaceLifecycleBridge::NativeReady() {
  if (HasPendingSessionRestore(profile_) ||
      SessionRestore::IsRestoring(profile_)) {
    return;
  }
  native_ready_ = true;
  Retry();
}

void WorkspaceLifecycleBridge::Resume() {
  if (browser_shutdown::IsTryingToQuit()) {
    return;
  }
  // Clears the shutdown latch even if metadata/another restorer is not ready.
  // Retry still requires an actual native-completion notification.
  BrowserWorkspaceAdapter::ResumeAfterCancelledShutdown(*profile_);
}

void WorkspaceLifecycleBridge::OnLifecycleEvent(Event event) {
  switch (event) {
    case Event::kStartupStarted:
    case Event::kRecoveryChoiceStarted:
    case Event::kRestoreStarted:
    case Event::kSessionRestoreStarted:
      native_ready_ = false;
      BrowserWorkspaceAdapter::BeginSessionRestore(*profile_);
      break;
    case Event::kStartupFinished:
    case Event::kRecoveryChoiceFinished:
    case Event::kNativeReady:
    case Event::kSessionRestoreFinished:
      // Reconcile after native constructors/destructors and nested UI loops.
      base::SingleThreadTaskRunner::GetCurrentDefault()->PostNonNestableTask(
          FROM_HERE, base::BindOnce(&WorkspaceLifecycleBridge::NativeReady,
                                    weak_factory_.GetWeakPtr()));
      break;
    case Event::kSessionReset:
      BrowserWorkspaceAdapter::PersistSessionBindings(*profile_);
      break;
    case Event::kShutdownStarted:
      BrowserWorkspaceAdapter::BeginShutdown(*profile_);
      break;
    case Event::kShutdownCancelled:
      // Run after caller unload/confirmation cleanup, even in nested UI loops.
      base::SingleThreadTaskRunner::GetCurrentDefault()->PostNonNestableTask(
          FROM_HERE, base::BindOnce(&WorkspaceLifecycleBridge::Resume,
                                    weak_factory_.GetWeakPtr()));
      break;
  }
}

BrowserWorkspaceAdapter::BrowserWorkspaceAdapter(
    BrowserWindowInterface& browser)
    : browser_(&browser),
      profile_(browser.GetProfile()),
      service_(&WorkspaceService::ForProfile(*profile_)),
      tabs_(browser.GetTabStripModel()),
      seen_reload_generation_(service_->reload_generation()),
      seen_replace_generation_(service_->replace_generation()) {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  DCHECK_EQ(browser.GetType(), BrowserWindowInterface::TYPE_NORMAL);
  auto& runtime = ForProfile(*profile_);
  runtime.adapters.push_back(this);
  if (!runtime.lifecycle) {
    runtime.lifecycle = std::make_unique<WorkspaceLifecycleBridge>(*profile_);
  }
  // Off-the-record Profiles archive nothing, so they watch no history.
  if (!runtime.history && !profile_->IsOffTheRecord())
    runtime.history = std::make_unique<HistoryWatcher>(*profile_);
  if (!runtime.notifications)
    runtime.notifications = std::make_unique<NotificationWatcher>(*profile_);
  PairRequestWatcher::Start();
  ArchivedWindowCloser::Start();
  if (browser_shutdown::IsTryingToQuit()) {
    BeginShutdown(*profile_);
  }
  tabs_->AddObserver(this);
  if (!IsAgentProfileDir(profile_->GetBaseName().AsUTF8Unsafe())) {
    mini_player_ = std::make_unique<MiniPlayerController>(*this, *tabs_);
  }
  undo_close_ = std::make_unique<UndoCloseToast>(browser);
  if (auto* fetcher = SiteIconFetcher::ForProfile(*profile_)) {
    site_icon_subscription_ = fetcher->AddStoredCallback(base::BindRepeating(
        &BrowserWorkspaceAdapter::OnSiteIconStored, base::Unretained(this)));
  }
  service_subscription_ = service_->Subscribe(base::BindRepeating(
      [](BrowserWorkspaceAdapter* adapter) {
        adapter->bindings_dirty_ = true;
        adapter->OnServiceChanged();
      },
      base::Unretained(this)));
  active_subscription_ = browser.RegisterDidBecomeActive(base::BindRepeating(
      &BrowserWorkspaceAdapter::OnWindowDidBecomeActive,
      base::Unretained(this)));
  OnServiceChanged();
  if (!browser_shutdown::IsTryingToQuit())
    MaybeStartControlHost();
#if !BUILDFLAG(IS_MAC)
  // Once per run, well after launch: Linux has no Sparkle.
  if (!browser_shutdown::IsTryingToQuit())
    MaybeCheckForUpdate(*browser_);
#endif
}

BrowserWorkspaceAdapter::~BrowserWorkspaceAdapter() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (tabs_)
    tabs_->RemoveObserver(this);
  std::erase(ForProfile(*profile_).adapters, this);
  // Preserve windows/temporary organization for session restore. Ordinary page
  // close is handled by Binding; startup reconciliation removes stale rows.
}

foundation::MutationResult BrowserWorkspaceAdapter::RestoreTabBinding(
    content::WebContents& contents,
    const std::map<std::string, std::string>& extra_data) {
  contents.SetUserData(&kHistoricalDataKey,
                       std::make_unique<HistoricalData>(extra_data));
  const auto id = ReadBinding(extra_data, kItemKey);
  const auto space = ReadBinding(extra_data, kSpaceKey);
  const uint64_t partner =
      ReadBinding(extra_data, kSplitPartnerKey).value_or(0);
  const auto side = extra_data.find(kSplitSideKey);
  if (partner && side != extra_data.end() &&
      (side->second == "left" || side->second == "right")) {
    contents.SetUserData(
        &kPendingSplitKey,
        std::make_unique<PendingSplit>(partner, side->second == "left"));
  }
  // Even malformed/stale metadata marks this as a restore, not legacy pin
  // migration. BindTabs allocates a fresh Temporary after the model loads.
  return Binding::Set(
      contents, id.value_or(0), space.value_or(0),
      !extra_data.contains(kItemKey) && !extra_data.contains(kSpaceKey));
}

foundation::MutationResult BrowserWorkspaceAdapter::RestoreWindowBinding(
    const std::map<std::string, std::string>& extra_data) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (bound_)
    return Fail("Window binding already finalized.");
  restored_extra_data_ = HistoricalData(extra_data).extra;
  const auto id = ReadBinding(extra_data, kWindowKey);
  restored_window_id_ = id.value_or(0);
  restored_space_id_ = ReadBinding(extra_data, kSpaceKey).value_or(0);
  restored_group_ = ReadBinding(extra_data, kGroupKey).value_or(0);
  const auto hidden = extra_data.find(kGroupHiddenKey);
  restored_group_hidden_ =
      hidden != extra_data.end() && hidden->second == "1";
  if (!id)
    binding_warning_ = "Invalid native window identity. Rebinding this window.";
  return Ok();
}

foundation::MutationResult BrowserWorkspaceAdapter::BindWindow() {
  if (window_id_)
    return Ok(window_id_);
  auto state = service_->ExportSnapshot();
  if (!state)
    return Fail("Your Spaces are still loading.");
  // A rolled-back metadata file can generate an ID still present in native
  // restore data. Consume those IDs through Rust, never alias another window.
  auto allocate = [this](uint64_t space) {
    const auto& adapters = ForProfile(*profile_).adapters;
    for (size_t attempt = 0; attempt <= adapters.size(); ++attempt) {
      auto result = service_->CreateWindow(space);
      if (!result.ok ||
          std::ranges::none_of(adapters, [&result](const auto& a) {
            return a->restored_window_id_ == result.id;
          }))
        return result;
      auto closed = service_->CloseWindow(result.id);
      if (!closed.ok)
        return closed;
    }
    return Fail(
        "Native window identities could not be rebound. Retry binding.");
  };
  if (restored_window_id_) {
    const bool exists = std::ranges::any_of(
        state->windows,
        [this](const auto& w) { return w.id == restored_window_id_; });
    const bool claimed = std::ranges::any_of(
        ForProfile(*profile_).adapters, [this](const auto& adapter) {
          return adapter != this && adapter->window_id_ == restored_window_id_;
        });
    if (exists && !claimed) {
      window_id_ = restored_window_id_;
      return Ok(window_id_);
    }
    binding_warning_ =
        "Missing or duplicate native window identity. Rebinding this window.";
    if (exists) {
      for (const auto& window : state->windows) {
        if (window.id == restored_window_id_) {
          auto result = allocate(window.space_id);
          if (result.ok)
            window_id_ = result.id;
          return result;
        }
      }
    }
  }
  if (restored_space_id_ &&
      std::ranges::any_of(state->spaces, [this](const auto& space) {
        return space.id == restored_space_id_;
      })) {
    auto result = allocate(restored_space_id_);
    if (result.ok)
      window_id_ = result.id;
    return result;
  }
  // Rebind an unclaimed model window, reserving IDs named by restore hooks
  // even if those adapters have not been processed yet. Never assume Window 1.
  for (const auto& window : state->windows) {
    if (std::ranges::none_of(ForProfile(*profile_).adapters,
                             [&window](const auto& adapter) {
                               return adapter->window_id_ == window.id ||
                                      adapter->restored_window_id_ == window.id;
                             })) {
      window_id_ = window.id;
      return Ok(window_id_);
    }
  }
  // Zero model windows is valid; allocation uses the model's existing Space.
  if (state->spaces.empty())
    return Fail("Your Spaces couldn't load.");
  auto result = allocate(state->spaces[0].id);
  if (result.ok)
    window_id_ = result.id;
  return result;
}

foundation::MutationResult BrowserWorkspaceAdapter::ReconcileBindings(
    Profile& profile) {
  auto& runtime = ForProfile(profile);
  auto& service = WorkspaceService::ForProfile(profile);
  // Phase one records hints only. Allocating here can deadlock at MAX_ITEMS
  // while stale Temporary rows occupy the slots reconciliation would release.
  for (const auto& adapter : runtime.adapters) {
    if (!adapter->tabs_)
      continue;
    for (int i = 0; i < adapter->tabs_->count(); ++i) {
      auto* page = adapter->tabs_->GetWebContentsAt(i);
      if (page->GetBrowserContext() != &profile)
        return Fail("That page belongs to another Profile.");
      if (!Binding::Get(*page)) {
        auto result = Binding::Set(*page, 0, 0, true);
        if (!result.ok)
          return result;
      }
    }
  }
  auto state = service.ExportSnapshot();
  if (!state)
    return Fail("Your Spaces are still loading.");
  std::set<uint64_t> existing;
  for (const auto& row : state->items)
    existing.insert(row.id);
  // Include detached pages and shared saved projections, once per valid ID.
  std::set<uint64_t> live;
  for (const auto& [page, item] : runtime.pages) {
    if (item && existing.contains(item))
      live.insert(item);
  }
  const bool stale =
      std::ranges::any_of(state->items, [&live](const auto& row) {
        return row.placement == foundation::PlacementKind::Temporary &&
               !row.has_url && !live.contains(row.id);
      });
  if (!stale)
    return Ok();
  return service.ReconcileLiveItems(
      std::vector<uint64_t>(live.begin(), live.end()));
}

foundation::MutationResult BrowserWorkspaceAdapter::BindTabs() {
  if (tabs_->count() > 4096)
    return Fail(
        "This window exceeds 4096 workspace projections. Use native "
        "tabs to close or move pages, then retry binding.");
  auto sidebar = service_->Sidebar(window_id_);
  auto state = service_->ExportSnapshot();
  if (!sidebar.ok || !state)
    return Fail("This window is still opening. Try again in a moment.");
  legacy_pending_ = false;
  binding_warning_.clear();
  std::optional<bool>& migrates_pins = ForProfile(*profile_).migrates_pins;
  if (!migrates_pins) {
    migrates_pins = std::ranges::none_of(state->items, [](const auto& row) {
      return row.placement == foundation::PlacementKind::Favorite;
    });
  }
  for (int i = 0; i < tabs_->count(); ++i) {
    auto* contents = tabs_->GetWebContentsAt(i);
    if (contents->GetBrowserContext() != profile_)
      return Fail("That page belongs to another Profile.");
    auto* binding = Binding::Get(*contents);
    if (!binding) {
      auto result = Binding::Set(*contents, 0, 0, true);
      if (!result.ok)
        return result;
      binding = Binding::Get(*contents);
    }
    if (!FindItem(*state, binding->item())) {
      uint64_t space = sidebar.current_space.id;
      if (std::ranges::any_of(state->spaces, [binding](const auto& row) {
            return row.id == binding->space();
          }))
        space = binding->space();
      // A restored tab whose binding the workspace lost takes over the
      // dormant row of its page rather than showing twice.
      std::vector<uint64_t> live;
      for (const auto& [page, item] : ForProfile(*profile_).pages) {
        if (item)
          live.push_back(item);
      }
      const auto& url = contents->GetLastCommittedURL();
      const auto favorite =
          binding->legacy() && tabs_->IsTabPinned(i) && !*migrates_pins
              ? std::ranges::find_if(
                    state->items,
                    [&](const auto& row) {
                      return row.placement ==
                                 foundation::PlacementKind::Favorite &&
                             row.has_url && !std::ranges::contains(live, row.id) &&
                             GURL(std::string(row.canonical_url)) == url;
                    })
              : state->items.end();
      if (favorite != state->items.end()) {
        binding->Rebind(favorite->id, space);
      } else if (const uint64_t dormant = service_->DormantTemporaryItem(
                     space, url.spec(), live)) {
        binding->Rebind(dormant, space);
        SaveTitle(*profile_, *contents, dormant);
      } else {
        // Native and workspace files can disagree after an interrupted write.
        // Skip generated IDs still claimed by restored pages, including this
        // stale binding, so unrelated histories cannot collapse into one item.
        auto result = service_->AddTemporaryItem(space);
        const size_t reservations = ForProfile(*profile_).pages.size();
        for (size_t attempt = 0;
             result.ok && Count(*profile_, result.id) && attempt < reservations;
             ++attempt) {
          auto closed = service_->LiveTabClosed(result.id);
          if (!closed.ok)
            return closed;
          result = service_->AddTemporaryItem(space);
        }
        if (!result.ok)
          return Fail("Could not bind this window's native pages: " +
                      std::string(result.error) +
                      " Close unused native tabs or unsave unused items, then "
                      "retry. Native pages remain intact.");
        if (Count(*profile_, result.id)) {
          auto closed = service_->LiveTabClosed(result.id);
          if (!closed.ok)
            return closed;
          return Fail("Native item reservations exhausted. Retry binding.");
        }
        DCHECK_NE(result.id, 0u);
        DCHECK_EQ(Count(*profile_, result.id), 0u);
        binding->Rebind(result.id, space);
        SaveTitle(*profile_, *contents, result.id);
        state = service_->ExportSnapshot();
        if (!state)
          return Fail("Workspace metadata became unavailable during binding.");
      }
    }
    if (binding->legacy() && tabs_->IsTabPinned(i) && *migrates_pins) {
      // Failed/lazy legacy saves retain their native pin and retry on page
      // changes. Stale saved IDs never enter this migration path.
      auto result = service_->SetPlacement(
          binding->item(), foundation::PlacementKind::Favorite,
          sidebar.current_space.profile_id, true,
          contents->GetLastCommittedURL().spec());
      if (!result.ok) {
        DCHECK(binding->legacy());
        DCHECK(tabs_->IsTabPinned(i));
        legacy_pending_ = true;
        binding_warning_ =
            "Native pin retained. Open a supported page to finish migration: " +
            std::string(result.error);
        continue;
      }
      SaveTitle(*profile_, *contents, binding->item());
      Remember(Ok(binding->item()));
    }
    binding->Adopted();
  }
  return Ok();
}

void BrowserWorkspaceAdapter::BeginSessionRestore(Profile& profile) {
  ForProfile(profile).complete = false;
  for (const auto& adapter : ForProfile(profile).adapters) {
    adapter->reveal_active_ = false;
    adapter->OnServiceChanged();
  }
}

foundation::MutationResult BrowserWorkspaceAdapter::FinishSessionRestore(
    Profile& profile) {
  auto& runtime = ForProfile(profile);
  auto& service = WorkspaceService::ForProfile(profile);
  if (runtime.shutting_down || browser_shutdown::IsTryingToQuit() ||
      WorkspaceLifecycle::HasPendingSessionRestore(&profile) ||
      SessionRestore::IsRestoring(&profile)) {
    return Fail(
        "Native session restore is in flight or browser is shutting down.");
  }
  if (!IsReady(service))
    return Fail("Your Spaces are still loading.");
  // Only the parent may release the native-restore/hints barrier. After
  // reconciliation, allocation failures are per-window native fallback, not
  // a Profile-wide failure and never grounds for discarding native pages.
  auto reconciled = ReconcileBindings(profile);
  if (!reconciled.ok)
    return reconciled;
  const bool released = !runtime.complete;
  runtime.complete = true;
  auto failure = Ok();
  for (const auto& adapter : runtime.adapters) {
    if (!adapter->tabs_)
      continue;
    base::AutoReset<bool> changing(&adapter->changing_, true);
    auto result = adapter->BindWindow();
    if (result.ok)
      result = adapter->BindTabs();
    const std::string error(result.error);
    const bool changed = released || adapter->binding_error_ != error ||
                         adapter->bound_ != result.ok;
    adapter->binding_error_ = error;
    adapter->bound_ = result.ok;
    adapter->bindings_dirty_ = false;
    if (changed)
      adapter->OnServiceChanged();
    if (!result.ok && failure.ok)
      failure = std::move(result);
  }
  // Preserve completed bindings even if retiring an obsolete model window fails.
  for (const auto& adapter : runtime.adapters) {
    if (adapter->bound_)
      adapter->PersistBindings();
  }
  auto result = Ok();
  // Retire windows not rebound by this complete native restoration. In
  // particular, the default Window 1 is not assumed to have a native peer.
  auto state = service.ExportSnapshot();
  if (!state)
    return Fail("Workspace metadata became unavailable during binding.");
  for (const auto& window : state->windows) {
    if (std::ranges::none_of(runtime.adapters, [&window](const auto& adapter) {
          return adapter->tabs_ && adapter->window_id_ == window.id;
        })) {
      result = service.CloseWindow(window.id);
      if (!result.ok)
        return result;
    }
  }
  return failure;
}

void BrowserWorkspaceAdapter::AutoArchive(Profile& profile) {
  auto& runtime = ForProfile(profile);
  if (profile.IsOffTheRecord() || runtime.shutting_down ||
      browser_shutdown::IsTryingToQuit()) {
    return;
  }
  // Every pass records views and keeps the idle clock running. It closes
  // pages only once restore is over, every window is bound (an unbound one may
  // hold stale bindings) and the Profile saves history.
  bool can_close =
      runtime.complete && !SessionRestore::IsRestoring(&profile) &&
      !profile.GetPrefs()->GetBoolean(prefs::kSavingBrowserHistoryDisabled);
  // Foreground pages count as viewed: the active tab and, in a split view,
  // the tabs beside it.
  std::map<content::WebContents*, TabStripModel*> strips;
  std::set<content::WebContents*> foreground;
  for (const auto& adapter : runtime.adapters) {
    if (!adapter->tabs_)
      continue;
    can_close = can_close && adapter->ready();
    for (int i = 0; i < adapter->tabs_->count(); ++i) {
      auto* page = adapter->tabs_->GetWebContentsAt(i);
      strips[page] = adapter->tabs_;
      if (adapter->tabs_->IsTabInForeground(i))
        foreground.insert(page);
    }
  }
  // An item may close only when every page of it can: it sits in a myArc
  // window, is not in that window's foreground, shows a URL the archive keeps
  // (no Chrome or blank pages) and would not prompt before unloading. Pages
  // playing media, being captured or in Picture-in-Picture hold their item.
  const size_t url_bytes = foundation::bridge_limits().url_bytes;
  std::map<uint64_t, bool> closable;
  std::set<uint64_t> viewed;
  std::set<uint64_t> media;
  for (const auto& [page, item] : runtime.pages) {
    if (!item)
      continue;
    const bool shown = foreground.contains(page);
    if (shown)
      viewed.insert(item);
    const GURL& url = page->GetLastCommittedURL();
    const bool ok = strips.contains(page) && !shown &&
                    url.SchemeIsHTTPOrHTTPS() && !url.has_username() &&
                    !url.has_password() && url.spec().size() <= url_bytes &&
                    !page->NeedToFireBeforeUnload();
    auto [it, inserted] = closable.emplace(item, ok);
    if (!inserted)
      it->second = it->second && ok;
    if (page->IsCurrentlyAudible() || page->IsBeingCaptured() ||
        page->HasPictureInPictureVideo() ||
        page->HasPictureInPictureDocument()) {
      media.insert(item);
    }
  }
  std::vector<uint64_t> ids;
  for (const auto& [item, ok] : closable) {
    if (ok && can_close)
      ids.push_back(item);
  }
  // A dormant temporary row has no page to close. It idles like any other
  // and archives directly with the page it remembers.
  auto& service = WorkspaceService::ForProfile(profile);
  auto state = can_close ? service.ExportSnapshot() : std::nullopt;
  std::set<uint64_t> dormant;
  if (state) {
    for (const auto& row : state->items) {
      if (row.placement == foundation::PlacementKind::Temporary &&
          row.has_url && !closable.contains(row.id)) {
        dormant.insert(row.id);
        ids.push_back(row.id);
      }
    }
  }
  const auto due = service.AutoArchive(
      std::vector<uint64_t>(viewed.begin(), viewed.end()), ids,
      std::vector<uint64_t>(media.begin(), media.end()));
  if (due.empty())
    return;
  for (uint64_t item : due) {
    runtime.shared_agent_tabs.erase(item);
    const auto* row = dormant.contains(item) ? FindItem(*state, item) : nullptr;
    if (row) {
      service.ArchiveClosedTab(item, std::string(row->canonical_url),
                               std::string(row->title));
    }
  }
  const std::set<uint64_t> doomed(due.begin(), due.end());
  std::vector<base::WeakPtr<content::WebContents>> pages;
  for (const auto& [page, item] : runtime.pages) {
    if (doomed.contains(item))
      pages.push_back(page->GetWeakPtr());
  }
  // The ordinary close path archives each item once its last page goes.
  // Auto-archived tabs stay out of the recently closed list, so reopening a
  // closed tab does not bring them back. One close can run observers that
  // destroy other pages, so each is checked again first.
  for (const auto& page : pages) {
    if (!page)
      continue;
    for (const auto& adapter : runtime.adapters) {
      if (adapter->tabs_ &&
          adapter->tabs_->GetIndexOfWebContents(page.get()) >= 0) {
        adapter->tabs_->CloseWebContents(page.get(), CLOSE_NONE);
        break;
      }
    }
  }
}

void BrowserWorkspaceAdapter::BeginShutdown(Profile& profile) {
  StopControlHost();
  ForProfile(profile).shutting_down = true;
  WorkspaceService::ForProfile(profile).FlushForShutdown();
  for (const auto& adapter : ForProfile(profile).adapters)
    adapter->OnServiceChanged();
}

foundation::MutationResult
BrowserWorkspaceAdapter::ResumeAfterCancelledShutdown(Profile& profile) {
  if (browser_shutdown::IsTryingToQuit())
    return Fail(
        "Quit is still pending. Resume only after SetTryingToQuit(false).");
  auto& runtime = ForProfile(profile);
  if (!runtime.shutting_down)
    return Ok();
  runtime.shutting_down = false;
  MaybeStartControlHost();
  // Pages may have closed while quit was pending. Gate commands until the
  // surviving projections reconcile, including after a metadata-load retry.
  runtime.complete = false;
  for (const auto& adapter : runtime.adapters) {
    adapter->OnServiceChanged();
  }
  if (runtime.lifecycle && !runtime.lifecycle->native_ready_) {
    return Fail("Native session insertion has not completed.");
  }
  return FinishSessionRestore(profile);
}

void BrowserWorkspaceAdapter::PersistSessionBindings(Profile& profile) {
  auto& runtime = ForProfile(profile);
  // Invalidate now; the completed binding pass must re-emit after a reset
  // that arrived before its restore barrier opened.
  for (const auto& adapter : runtime.adapters) {
    adapter->persisted_window_.clear();
    adapter->persisted_tabs_.clear();
  }
  if (!runtime.complete || runtime.shutting_down ||
      browser_shutdown::IsTryingToQuit() ||
      WorkspaceLifecycle::HasPendingSessionRestore(&profile) ||
      SessionRestore::IsRestoring(&profile)) {
    return;
  }
  for (const auto& adapter : runtime.adapters) {
    // A partial allocation failure still has valid existing native bindings.
    if (adapter->window_id_)
      adapter->PersistBindings(true);
  }
}

bool BrowserWorkspaceAdapter::ready() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  const auto& runtime = ForProfile(*profile_);
  return tabs_ && !tabs_->closing_all() && bound_ && runtime.complete &&
         !runtime.shutting_down && !browser_shutdown::IsTryingToQuit() &&
         !browser_->IsDeleteScheduled() && binding_error_.empty() &&
         IsReady(*service_) && !SessionRestore::IsRestoring(profile_);
}

bool BrowserWorkspaceAdapter::WindowActive() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  ui::BaseWindow* window = browser_->GetWindow();
  return window && window->IsVisible() && window->IsActive();
}

std::string BrowserWorkspaceAdapter::error() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!binding_error_.empty())
    return binding_error_;
  if (!IsReady(*service_))
    return service_->storage_error().empty() ? "Loading workspace metadata."
                                             : service_->storage_error();
  if (closing())
    return "Browser window is closing.";
  if (SessionRestore::IsRestoring(profile_))
    return "Native session restoration is still in flight.";
  return bound_ && ForProfile(*profile_).complete
             ? std::string()
             : "Waiting for native session binding.";
}

bool BrowserWorkspaceAdapter::closing() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return ForProfile(*profile_).shutting_down ||
         browser_shutdown::IsTryingToQuit() || browser_->IsDeleteScheduled() ||
         !tabs_ || tabs_->closing_all();
}

foundation::SidebarResult BrowserWorkspaceAdapter::Sidebar() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (ready()) {
    auto sidebar = service_->Sidebar(window_id_);
    if (!sidebar.ok)
      return sidebar;
    rust::Vec<foundation::ItemRecord> temporary;
    for (const auto& row : sidebar.temporary) {
      auto* page = LocalPage(*tabs_, row.id);
      if (!page)
        page = AnyPage(*profile_, row.id);
      if (!page || !IsUntouchedNewTabPage(*page)) {
        temporary.push_back(row);
      } else if (row.id == sidebar.selected_item_id) {
        sidebar.selected_item_id = 0;
        // A feed's post that went blank hands the screen back to its feed,
        // not to the first Pin the window would pick.
        for (const auto& split : sidebar.splits) {
          const uint64_t other = split.left == row.id    ? split.right
                                 : split.right == row.id ? split.left
                                                         : 0;
          if (other && std::ranges::any_of(sidebar.pins,
                                           [other](const auto& pin) {
                                             return pin.id == other;
                                           })) {
            sidebar.selected_item_id = other;
          }
        }
      }
    }
    sidebar.temporary = std::move(temporary);
    return sidebar;
  }
  foundation::SidebarResult result;
  result.ok = false;
  result.error = error();
  return result;
}

base::CallbackListSubscription BrowserWorkspaceAdapter::Subscribe(
    base::RepeatingClosure callback) {
  return changed_.Add(std::move(callback));
}

std::optional<BrowserWorkspaceAdapter::LiveMetadata>
BrowserWorkspaceAdapter::Metadata(uint64_t item) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!item)
    return std::nullopt;
  content::WebContents* page = tabs_ ? LocalPage(*tabs_, item) : nullptr;
  if (!page)
    page = AnyPage(*profile_, item);
  if (!page)
    return std::nullopt;
  LiveMetadata metadata;
  metadata.title = page->GetTitle();
  metadata.current_url = page->GetLastCommittedURL();
  metadata.loading = page->IsLoading();
  metadata.audible = page->IsCurrentlyAudible();
  metadata.muted = page->IsAudioMuted();
  metadata.projections = Count(*profile_, item);
  // A tab that hasn't loaded holds Chromium's default globe, marked not
  // valid; leave the icon empty so the saved favicon shows instead.
  if (auto* entry = page->GetController().GetVisibleEntry();
      entry && entry->GetFavicon().valid)
    metadata.icon = entry->GetFavicon().image;
  return metadata;
}

content::WebContents* BrowserWorkspaceAdapter::DisplayedContents() const {
  if (!ready())
    return nullptr;
  auto sidebar = Sidebar();
  return sidebar.ok && sidebar.selected_item_id
             ? LocalPage(*tabs_, sidebar.selected_item_id)
             : nullptr;
}

std::map<std::string, std::string> BrowserWorkspaceAdapter::TabExtraData(
    content::WebContents& contents) {
  auto* profile = Profile::FromBrowserContext(contents.GetBrowserContext());
  auto state = WorkspaceService::ForProfile(*profile).ExportSnapshot();
  if (!state) {
    // UndoClose may capture a restored tab before metadata loads. Keep only
    // already bounded hints; reconciliation will validate them when ready.
    const auto* binding = Binding::Get(contents);
    if (!binding || !binding->item() || binding->legacy()) {
      return {};
    }
    std::map<std::string, std::string> data = {
        {kItemKey, base::NumberToString(binding->item())}};
    if (binding->space()) {
      data[kSpaceKey] = base::NumberToString(binding->space());
    }
    return data;
  }
  uint64_t space = 0;
  BrowserWorkspaceAdapter* split_owner = nullptr;
  for (const auto& adapter : ForProfile(*profile).adapters) {
    if (adapter->tabs_ &&
        adapter->tabs_->GetIndexOfWebContents(&contents) >= 0) {
      split_owner = adapter;
      auto sidebar = adapter->service_->Sidebar(adapter->window_id_);
      if (sidebar.ok)
        space = sidebar.current_space.id;
      break;
    }
  }
  const auto* binding = Binding::Get(contents);
  auto data = TabBindingExtraData(
      contents, binding ? FindItem(*state, binding->item()) : nullptr, space);
  // Undo close puts a split pane back on its side. Upstream records a closing
  // tab before it leaves its split, so the pair is still known here.
  if (const uint64_t item = data.empty() ? 0 : binding->item()) {
    uint64_t partner = 0;
    bool left = false;
    if (split_owner && split_owner->tabs_) {
      const int index = split_owner->tabs_->GetIndexOfWebContents(&contents);
      const auto split = split_owner->tabs_->GetSplitForTab(index);
      const auto* split_data =
          split ? split_owner->tabs_->GetSplitData(*split) : nullptr;
      const auto panes = split_data ? split_data->ListTabs()
                                    : std::vector<tabs::TabInterface*>();
      if (panes.size() == 2) {
        left = panes[0]->GetContents() == &contents;
        partner = ItemIdForContents(*panes[left ? 1 : 0]->GetContents());
      }
    }
    for (const auto& split : state->splits) {
      if (partner)
        break;
      if (split.left == item || split.right == item) {
        left = split.left == item;
        partner = left ? split.right : split.left;
      }
    }
    if (partner && partner != item) {
      data[kSplitPartnerKey] = base::NumberToString(partner);
      data[kSplitSideKey] = left ? "left" : "right";
    }
  }
  return data;
}

uint64_t BrowserWorkspaceAdapter::ItemIdForContents(
    content::WebContents& contents) {
  auto* binding = Binding::Get(contents);
  return binding ? binding->item() : 0;
}

std::map<std::string, std::string> BrowserWorkspaceAdapter::TabBindingExtraData(
    content::WebContents& contents,
    const foundation::ItemRecord* row,
    uint64_t window_space) {
  auto* binding = Binding::Get(contents);
  // Unresolved legacy pins need migration again after restart. Writing their
  // provisional Temporary identity would classify them as deliberately unsaved.
  if (!binding || !binding->item() || binding->legacy())
    return {};
  if (!row)
    return {};
  DCHECK_EQ(row->id, binding->item());
  DCHECK_NE(binding->item(), 0u);
  if (row->placement != foundation::PlacementKind::Favorite)
    binding->SetSpace(row->owner_id);
  else if (window_space)
    binding->SetSpace(window_space);
  std::map<std::string, std::string> data = {
      {kItemKey, base::NumberToString(binding->item())}};
  if (binding->space())
    data[kSpaceKey] = base::NumberToString(binding->space());
  return data;
}

std::map<std::string, std::string> BrowserWorkspaceAdapter::WindowExtraData()
    const {
  const uint64_t id = window_id_ ? window_id_ : restored_window_id_;
  if (!id)
    return {};
  std::map<std::string, std::string> data = {
      {kWindowKey, base::NumberToString(id)}};
  auto sidebar = service_->Sidebar(window_id_);
  const uint64_t space =
      sidebar.ok ? sidebar.current_space.id : restored_space_id_;
  if (space)
    data[kSpaceKey] = base::NumberToString(space);
  if (group_) {
    data[kGroupKey] = base::NumberToString(group_);
    data[kGroupHiddenKey] = group_hidden_ ? "1" : "0";
  }
  return data;
}

void BrowserWorkspaceAdapter::SetWindowGroup(uint64_t group, bool hidden) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  group_ = group;
  group_hidden_ = hidden;
  if (mini_player_) {
    mini_player_->WorkspaceChanged(hidden);
  }
  PersistBindings();
}

void BrowserWorkspaceAdapter::PersistBindings(bool force) {
  if (profile_->IsOffTheRecord() || !tabs_ || !window_id_)
    return;
  auto* session = SessionServiceFactory::GetForProfile(profile_);
  if (!session)
    return;
  auto state = service_->ExportSnapshot();
  if (!state)
    return;
  auto window = WindowExtraData();
  window.insert(restored_extra_data_.begin(), restored_extra_data_.end());
  for (const auto& [key, value] : window) {
    if (force || !persisted_window_.contains(key) ||
        persisted_window_.at(key) != value)
      session->AddWindowExtraData(browser_->GetSessionID(), key.c_str(), value);
  }
  persisted_window_ = window;
  uint64_t space = 0;
  for (const auto& row : state->windows) {
    if (row.id == window_id_) {
      space = row.space_id;
      break;
    }
  }
  std::map<uint64_t, const foundation::ItemRecord*> items;
  for (const auto& row : state->items)
    items.emplace(row.id, &row);
  std::set<int> live;
  for (int i = 0; i < tabs_->count(); ++i) {
    auto* contents = tabs_->GetWebContentsAt(i);
    const auto session_id = sessions::SessionTabHelper::IdForTab(contents);
    live.insert(session_id.id());
    const uint64_t item = ItemIdForContents(*contents);
    const auto row = items.find(item);
    auto data = TabBindingExtraData(
        *contents, row == items.end() ? nullptr : row->second, space);
    if (auto* historical = static_cast<HistoricalData*>(
            contents->GetUserData(&kHistoricalDataKey))) {
      data.insert(historical->extra.begin(), historical->extra.end());
    }
    auto& previous = persisted_tabs_[session_id.id()];
    for (const auto& [key, value] : data) {
      if (force || !previous.contains(key) || previous.at(key) != value)
        session->AddTabExtraData(browser_->GetSessionID(), session_id,
                                 key.c_str(), value);
    }
    previous = std::move(data);
  }
  std::erase_if(persisted_tabs_, [&live](const auto& entry) {
    return !live.contains(entry.first);
  });
}

void BrowserWorkspaceAdapter::SyncNativePins() {
  if (!ready() || changing_)
    return;
  base::AutoReset<bool> changing(&changing_, true);
  auto state = service_->ExportSnapshot();
  if (!state)
    return;
  // Pinning reorders the native strip. Keep contents pointers, not indices.
  std::vector<content::WebContents*> pages;
  for (int i = 0; i < tabs_->count(); ++i)
    pages.push_back(tabs_->GetWebContentsAt(i));
  for (auto* page : pages) {
    const auto* binding = Binding::Get(*page);
    const auto* row = binding ? FindItem(*state, binding->item()) : nullptr;
    if (!row || binding->legacy())
      continue;
    const bool favorite = row->placement == foundation::PlacementKind::Favorite;
    const int index = tabs_->GetIndexOfWebContents(page);
    if (tabs_->IsTabPinned(index) != favorite)
      tabs_->SetTabPinned(index, favorite);
  }
}

void BrowserWorkspaceAdapter::SyncSplits() {
  if (!ready() || changing_ || !tabs_ || tabs_->closing_all())
    return;
  base::AutoReset<bool> changing(&changing_, true);
  // Splits Chromium made, from its own menus, New Split or session
  // restore, join the workspace once both tabs are bound. A pair the
  // workspace refuses, such as a Favorite or a tab of another Space, is
  // unsplit, so no split crosses Spaces or Profiles.
  const std::set<split_tabs::SplitTabId> splits = tabs_->ListSplits();
  std::erase_if(feed_splits_, [&](const split_tabs::SplitTabId& id) {
    return !splits.contains(id);
  });
  for (const split_tabs::SplitTabId& id : splits) {
    if (std::ranges::contains(feed_splits_, id))
      continue;
    const auto* data = tabs_->GetSplitData(id);
    const auto panes = data ? data->ListTabs()
                            : std::vector<tabs::TabInterface*>();
    uint64_t left = 0;
    uint64_t right = 0;
    if (panes.size() == 2) {
      left = ItemIdForContents(*panes[0]->GetContents());
      right = ItemIdForContents(*panes[1]->GetContents());
    }
    if (panes.size() == 2 && (!left || !right))
      continue;
    auto state = service_->ExportSnapshot();
    if (!state)
      return;
    // A pane that moved into this split leaves the split Rust remembers.
    for (const auto& split : state->splits) {
      const bool has_left = split.left == left || split.right == left;
      const bool has_right = split.left == right || split.right == right;
      if (has_left != has_right) {
        Remember(service_->SeparateSplit(has_left ? left : right));
      }
    }
    auto result = panes.size() == 2
                      ? service_->CreateSplit(left, right)
                      : Fail("A split holds two tabs.");
    if (!result.ok) {
      tabs_->RemoveSplit(id);
      Remember(std::move(result));
    }
  }
  // Undo close: a reopened pane rejoins its split on the side it held. A
  // dormant partner opens its remembered page so the pair shows together; a
  // partner open in another window leaves the reopened tab alone.
  for (int i = 0; i < tabs_->count(); ++i) {
    content::WebContents* page = tabs_->GetWebContentsAt(i);
    auto* pending =
        static_cast<PendingSplit*>(page->GetUserData(&kPendingSplitKey));
    const uint64_t item = ItemIdForContents(*page);
    if (!pending || !item)
      continue;
    const PendingSplit hint = *pending;
    page->RemoveUserData(&kPendingSplitKey);
    BrowserWorkspaceAdapter* owner = nullptr;
    content::WebContents* partner = FindPage(hint.partner, &owner);
    if (partner && owner != this)
      continue;
    auto result = service_->ReopenSplit(item, hint.partner, hint.left);
    if (!result.ok) {
      LOG(WARNING) << "Undo close kept the tab out of its split: "
                   << std::string(result.error);
      continue;
    }
    if (!result.id || partner)
      continue;
    auto reopened = service_->ExportSnapshot();
    const auto* row = reopened ? FindItem(*reopened, hint.partner) : nullptr;
    content::WebContents* opened = nullptr;
    auto open = row ? OpenDormantPage(*row, &opened)
                    : Fail("That tab no longer exists.");
    if (!open.ok) {
      LOG(WARNING) << "Undo close could not open the split's other pane: "
                   << std::string(open.error);
    }
  }
  // Pairs the workspace remembers, such as dormant rows that reopened, come
  // back side by side once both pages are open in this window.
  auto state = service_->ExportSnapshot();
  if (!state)
    return;
  for (const auto& split : state->splits) {
    auto* left = LocalPage(*tabs_, split.left);
    auto* right = LocalPage(*tabs_, split.right);
    if (!left || !right)
      continue;
    const int left_index = tabs_->GetIndexOfWebContents(left);
    const int right_index = tabs_->GetIndexOfWebContents(right);
    const auto left_split = tabs_->GetSplitForTab(left_index);
    if (left_split && left_split == tabs_->GetSplitForTab(right_index))
      continue;
    if (left_split || tabs_->GetSplitForTab(right_index))
      continue;
    const auto id = tabs_->AddToNewSplit(
        {left_index, right_index},
        split_tabs::SplitTabVisualData(split_tabs::SplitTabLayout::kSideBySide),
        split_tabs::SplitTabCreatedSource::kTabContextMenu);
    const auto* data = tabs_->GetSplitData(id);
    const auto panes = data ? data->ListTabs()
                            : std::vector<tabs::TabInterface*>();
    if (panes.size() == 2 && panes[0]->GetContents() != left)
      tabs_->ReverseTabsInSplit(id);
  }
}

void BrowserWorkspaceAdapter::ShowSelected() {
  if (!ready() || changing_)
    return;
  base::AutoReset<bool> changing(&changing_, true);
  auto sidebar = Sidebar();
  if (!sidebar.ok)
    return;
  // With nothing selected the window shows the empty Space canvas, as in
  // Arc: on launch, on a Space switch, and when a selection ends in the
  // Space on screen, such as its tab closing. Pins and Favorites stay
  // dormant until clicked; a restored selection still opens.
  // Exception: when launched with an explicit HTTP(S) URL on the command line
  // (e.g. `open -a myArc https://...`), select that live Today tab so it
  // renders visibly instead of staying detached behind the blank canvas.
  const bool first_pass = !shown_space_;
  if (first_pass) {
    if (content::WebContents* active = tabs_->GetActiveWebContents()) {
      const GURL active_url = active->GetVisibleURL();
      if (active_url.SchemeIsHTTPOrHTTPS()) {
        for (const auto& item : sidebar.temporary) {
          if (LocalPage(*tabs_, item.id) == active) {
            if (item.id != sidebar.selected_item_id &&
                Remember(service_->SelectItem(window_id_, item.id)).ok) {
              sidebar = Sidebar();
              if (!sidebar.ok)
                return;
            }
            break;
          }
        }
      }
    }
  }
  const bool same_space =
      std::exchange(shown_space_, sidebar.current_space.id) ==
      sidebar.current_space.id;
  const bool had_selection =
      std::exchange(shown_selection_, sidebar.selected_item_id != 0);
  const bool was_blank = blank_;
  blank_ = !sidebar.selected_item_id;
  closed_to_blank_ = blank_ && (closed_to_blank_ ||
                                (!was_blank && same_space && had_selection));
  launched_blank_ = blank_ && (launched_blank_ || first_pass);
  content::WebContents* page = LocalPage(*tabs_, sidebar.selected_item_id);
  // Selection is UI policy over Rust's supplied rows, never native tab order
  // or independently computed placement/Profile visibility. A dormant
  // temporary row stays selected and opens its remembered page, as on launch
  // with a restored selection; a saved row whose page closed hands selection
  // on.
  const auto dormant =
      page || !sidebar.selected_item_id ||
              AnyPage(*profile_, sidebar.selected_item_id)
          ? sidebar.temporary.end()
          : std::ranges::find(sidebar.temporary, sidebar.selected_item_id,
                              &foundation::ItemRecord::id);
  if (dormant != sidebar.temporary.end() &&
      dormant->id != dormant_opened_) {
    // Once per row, so a page that can't open doesn't retry every refresh.
    dormant_opened_ = dormant->id;
    if (!dormant->has_url) {
      // A dormant temporary row with no restorable URL (e.g. a file:// tab
      // after restart) cannot be reopened; drop it cleanly instead of showing
      // an error banner.
      service_->LiveTabClosed(dormant->id);
      return;
    }
    if (Remember(OpenDormantPage(*dormant, &page)).ok)
      PersistBindings();
  }
  uint64_t shown_id = sidebar.selected_item_id;
  if (!page && dormant == sidebar.temporary.end() && !blank_ &&
      !closing_in_progress_) {
    if (const uint64_t next =
            LatestRecentLiveItem(sidebar, {sidebar.selected_item_id})) {
      auto result = service_->SelectItem(window_id_, next);
      Remember(result);
      if (!result.ok)
        return;
      shown_id = next;
      page = LocalPage(*tabs_, next);
    }
  }
  if (page) {
    TouchRecent(shown_id);
    const int index = tabs_->GetIndexOfWebContents(page);
    if (index != tabs_->active_index())
      tabs_->ActivateTabAt(index);
  }
}

foundation::MutationResult BrowserWorkspaceAdapter::Remember(
    foundation::MutationResult result) {
  if (!result.ok)
    ShowActionError(std::string(result.error));
  return result;
}

base::CallbackListSubscription BrowserWorkspaceAdapter::SubscribeHistoryDeleted(
    base::RepeatingClosure callback) {
  return history_deleted_.Add(std::move(callback));
}

void BrowserWorkspaceAdapter::ShowActionError(std::string error) {
  // This is the one place an action error is presented. Remember() presents a
  // failure where it happens, and BrowserView reports the same result again
  // when the call returns to it, so one turn shows an error once.
  if (presented_error_ == error) {
    return;
  }
  presented_error_ = error;
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(
                     [](base::WeakPtr<BrowserWorkspaceAdapter> adapter) {
                       if (adapter) {
                         adapter->presented_error_.clear();
                       }
                     },
                     weak_factory_.GetWeakPtr()));
  const bool internal = IsInternalActionError(error);
  if (internal)
    LOG(ERROR) << error;
  ui::BaseWindow* window = browser_->GetWindow();
  views::Widget* parent =
      window
          ? views::Widget::GetWidgetForNativeWindow(window->GetNativeWindow())
          : nullptr;
  // A toast on an ordered-out window would show it (ShowInactive).
  if (!parent || !parent->IsVisible() || parent->IsClosed() || closing()) {
    if (!internal)
      LOG(WARNING) << "Action error not shown: " << error;
    return;
  }
  if (internal)
    error = "That didn't work. Try again.";
  ToastSpec spec;
  spec.id = "action_error";
  spec.title = base::UTF8ToUTF16(error);
  spec.show_close = true;
  spec.duration = base::Seconds(5);
  ShowToast(parent, std::move(spec));
}

void BrowserWorkspaceAdapter::SetPlayerUpdate(PlayerUpdate update) {
  if (mini_player_) {
    mini_player_->SetUpdate(std::move(update));
  }
}

void BrowserWorkspaceAdapter::OnServiceChanged() {
  if (refresh_pending_)
    return;
  refresh_pending_ = true;
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(&BrowserWorkspaceAdapter::Refresh,
                                weak_factory_.GetWeakPtr()));
}

void BrowserWorkspaceAdapter::Refresh() {
  refresh_pending_ = false;
  // Navigate can run a nested UI loop before returning its exact contents.
  if (changing_)
    return;
  // Metadata readiness retries a pending native completion; it never releases
  // the restore barrier by itself.
  ForProfile(*profile_).lifecycle->Retry();
  base::AutoReset<bool> refreshing(&refreshing_, true);
  auto& runtime = ForProfile(*profile_);
  if (service_->reload_generation() != seen_reload_generation_) {
    seen_reload_generation_ = service_->reload_generation();
    if (window_id_) {
      auto state = service_->ExportSnapshot();
      if (state &&
          std::ranges::none_of(state->windows, [this](const auto& w) {
            return w.id == window_id_;
          })) {
        window_id_ = 0;
      }
    }
    if (service_->replace_generation() != seen_replace_generation_) {
      seen_replace_generation_ = service_->replace_generation();
      // Later: closing a page here would change the rows being bound.
      std::vector<base::WeakPtr<content::WebContents>> pages;
      const auto state = service_->ExportSnapshot();
      for (int i = 0; state && tabs_ && i < tabs_->count(); ++i) {
        content::WebContents* page = tabs_->GetWebContentsAt(i);
        const uint64_t item = ItemIdForContents(*page);
        if (item && !FindItem(*state, item)) {
          pages.push_back(page->GetWeakPtr());
        }
      }
      if (!pages.empty()) {
        base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
            FROM_HERE,
            base::BindOnce(&BrowserWorkspaceAdapter::CloseReplacedPages,
                           weak_factory_.GetWeakPtr(), std::move(pages)));
      }
    }
    bindings_dirty_ = true;
  }
  const bool dirty = bindings_dirty_;
  bindings_dirty_ = false;
  if ((dirty || !bound_ || legacy_pending_) && runtime.complete && tabs_ &&
      !runtime.shutting_down && !browser_shutdown::IsTryingToQuit() &&
      !browser_->IsDeleteScheduled() && !tabs_->closing_all() &&
      IsReady(*service_) && !SessionRestore::IsRestoring(profile_)) {
    base::AutoReset<bool> changing(&changing_, true);
    // Binding a restored window adds or moves a row per tab; write the file
    // once for all of them.
    WorkspaceService::ScopedBatch batch(*service_);
    // Late inserts and recovery use the same known-ID-first reconciliation.
    auto result = ReconcileBindings(*profile_);
    if (result.ok)
      result = BindWindow();
    if (result.ok)
      result = BindTabs();
    binding_error_ = std::string(result.error);
    bound_ = result.ok;
    if (bound_)
      PersistBindings();
  }
  if (ready() && reveal_active_) {
    reveal_active_ = false;
    if (auto* page = tabs_->GetActiveWebContents()) {
      const uint64_t item = ItemIdForContents(*page);
      if (item)
        Remember(service_->RevealItem(window_id_, item));
    }
  }
  SyncNativePins();
  SyncSplits();
  ShowSelected();
  if (mini_player_) {
    mini_player_->WorkspaceChanged(group_hidden_);
  }
  if (ready()) {
    const auto sidebar = Sidebar();
    if (sidebar.ok)
      RequestSavedIcons(sidebar);
    ScheduleWarmFavorites();
  }
#if BUILDFLAG(MYARC_TEST_HOOKS)
  const auto* command_line = base::CommandLine::ForCurrentProcess();
  // Only the Agent Profile has an agent Space; a user Profile's load clears
  // the mark again.
  if (ready() && !g_agent_space_hook_done &&
      IsAgentProfileDir(profile_->GetBaseName().AsUTF8Unsafe()) &&
      command_line->HasSwitch(kMyarcTestAgentSpace)) {
    g_agent_space_hook_done = true;
    const bool select =
        command_line->GetSwitchValueASCII(kMyarcTestAgentSpace) == "select";
    // Mutating mid-refresh would skip this pass's notification; run after it.
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(
                       [](base::WeakPtr<BrowserWorkspaceAdapter> adapter,
                          bool select) {
                         if (!adapter)
                           return;
                         auto result = adapter->EnsureAgentSpace();
                         if (result.ok && select)
                           adapter->SelectSpace(result.id);
                       },
                       weak_factory_.GetWeakPtr(), select));
  }
  if (ready() && !g_import_arc_hook_done &&
      command_line->HasSwitch(kMyarcTestImportArc)) {
    g_import_arc_hook_done = true;
    base::OnceCallback<void(uint64_t)> confirmed;
    if (command_line->HasSwitch(kMyarcTestImportArcConfirm)) {
      confirmed = base::BindOnce(
          [](base::WeakPtr<BrowserWorkspaceAdapter> adapter, uint64_t space) {
            if (adapter && space)
              adapter->SelectSpace(space);
          },
          weak_factory_.GetWeakPtr());
    }
    ImportArcFileForCapture(*profile_, browser_->GetWindow()->GetNativeWindow(),
                            command_line->GetSwitchValuePath(kMyarcTestImportArc),
                            std::move(confirmed));
  }
  if (ready() && !g_close_folders_hook_done &&
      command_line->HasSwitch(kMyarcTestCloseFolders)) {
    g_close_folders_hook_done = true;
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(
                       [](base::WeakPtr<BrowserWorkspaceAdapter> adapter) {
                         if (!adapter || !adapter->ready())
                           return;
                         const auto sidebar = adapter->Sidebar();
                         for (const auto& folder : sidebar.folders)
                           adapter->SetFolderOpen(folder.id, false);
                       },
                       weak_factory_.GetWeakPtr()));
  }
  if (ready() && !g_rename_item_hook_done &&
      command_line->HasSwitch(kMyarcTestRenameItem)) {
    g_rename_item_hook_done = true;
    const std::string value =
        command_line->GetSwitchValueASCII(kMyarcTestRenameItem);
    const size_t colon = value.find(':');
    uint64_t item = 0;
    if (colon != std::string::npos &&
        base::StringToUint64(value.substr(0, colon), &item)) {
      base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
          FROM_HERE,
          base::BindOnce(
              [](base::WeakPtr<BrowserWorkspaceAdapter> adapter, uint64_t item,
                 std::string name) {
                if (adapter && adapter->ready()) {
                  auto result = adapter->RenameItem(item, name);
                  LOG_IF(ERROR, !result.ok)
                      << "Test rename failed: " << std::string(result.error);
                }
              },
              weak_factory_.GetWeakPtr(), item, value.substr(colon + 1)));
    }
  }
  if (ready() && !g_split_hook_done &&
      command_line->HasSwitch(kMyarcTestSplit)) {
    const auto sidebar = Sidebar();
    // New Split's bar lists Today tabs that haven't loaded too, so "new"
    // waits only for the first tab's page.
    const bool new_split = command_line->GetSwitchValueASCII(kMyarcTestSplit)
                               .starts_with("new");
    if (sidebar.ok && sidebar.temporary.size() >= 2 &&
        LocalPage(*tabs_, sidebar.temporary[0].id) &&
        (new_split || LocalPage(*tabs_, sidebar.temporary[1].id))) {
      g_split_hook_done = true;
      base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
          FROM_HERE,
          base::BindOnce(
              [](base::WeakPtr<BrowserWorkspaceAdapter> adapter,
                 uint64_t first, uint64_t second, std::string value) {
                if (!adapter || !adapter->ready())
                  return;
                auto result = adapter->ActivateItem(first);
                if (result.ok && value.starts_with("new")) {
                  // Once the other tabs' pages have committed, so the
                  // command bar can list them.
                  auto new_split =
                      [](base::WeakPtr<BrowserWorkspaceAdapter> adapter) {
                        if (adapter && adapter->ready())
                          chrome::ExecuteCommand(adapter->browser_,
                                                 IDC_NEW_SPLIT_TAB);
                      };
                  base::SingleThreadTaskRunner::GetCurrentDefault()
                      ->PostDelayedTask(FROM_HERE,
                                        base::BindOnce(new_split, adapter),
                                        base::Seconds(3));
                  return;
                }
                if (result.ok)
                  result = adapter->OpenInSplitView(second);
                double ratio = 0;
                if (result.ok && value == "separate") {
                  result = adapter->SeparateSplit(second);
                } else if (result.ok && (value == "left" || value == "right")) {
                  result = adapter->FocusSplitPane(value == "left" ? 0 : 1);
                } else if (result.ok && value == "close") {
                  result = adapter->FocusSplitPane(1);
                  if (result.ok)
                    chrome::CloseTab(adapter->browser_);
                } else if (result.ok && value == "close-row") {
                  result = adapter->CloseItem(first);
                } else if (result.ok && base::StringToDouble(value, &ratio) &&
                           ratio > 0 && ratio < 1) {
                  auto& tabs = *adapter->tabs_;
                  const int index = tabs.active_index();
                  if (const auto split = tabs.GetSplitForTab(index))
                    tabs.UpdateSplitRatio(*split, ratio);
                }
                LOG_IF(ERROR, !result.ok)
                    << "Test split failed: " << std::string(result.error);
              },
              weak_factory_.GetWeakPtr(), sidebar.temporary[0].id,
              sidebar.temporary[1].id,
              command_line->GetSwitchValueASCII(kMyarcTestSplit)));
    }
  }
  if (ready() && !g_private_window_hook_done && !profile_->IsOffTheRecord() &&
      command_line->HasSwitch(kMyarcTestPrivateWindow)) {
    g_private_window_hook_done = true;
    Profile* private_profile =
        profile_->GetPrimaryOTRProfile(/*create_if_needed=*/true);
    BrowserWindowInterface* window = nullptr;
    for (const std::string& spec : base::SplitString(
             command_line->GetSwitchValueASCII(kMyarcTestPrivateWindow), ",",
             base::TRIM_WHITESPACE, base::SPLIT_WANT_NONEMPTY)) {
      const GURL url(spec);
      NavigateParams params =
          window
              ? NavigateParams(window, url, ui::PAGE_TRANSITION_TYPED)
              : NavigateParams(private_profile, url, ui::PAGE_TRANSITION_TYPED);
      params.disposition = window ? WindowOpenDisposition::kNewForegroundTab
                                  : WindowOpenDisposition::kNewWindow;
      params.window_action = NavigateParams::WindowAction::kShowWindowInactive;
      Navigate(&params);
      window = params.browser;
    }
    LOG_IF(ERROR, !window) << "Test private window: none opened";
    if (window) {
      base::SingleThreadTaskRunner::GetCurrentDefault()->PostDelayedTask(
          FROM_HERE,
          base::BindOnce(
              [](base::WeakPtr<BrowserWindowInterface> window) {
                auto* adapter =
                    window ? BrowserWorkspaceAdapter::ForBrowser(*window)
                           : nullptr;
                if (!adapter) {
                  LOG(ERROR) << "Test private window: no workspace";
                  return;
                }
                window->GetTabStripModel()->ActivateTabAt(0);
                const auto result = adapter->TogglePin();
                LOG(WARNING) << "Test private window: pin "
                             << (result.ok ? "ok" : std::string(result.error));
              },
              window->GetWeakPtr()),
          base::Seconds(3));
    }
  }
  if (ready() && !g_durability_hook_done &&
      command_line->HasSwitch(kMyarcTestDurability)) {
    g_durability_hook_done = true;
    int kill_after_ms = 0;
    if (command_line->HasSwitch(kMyarcTestKillAfterMs) &&
        !base::StringToInt(
            command_line->GetSwitchValueASCII(kMyarcTestKillAfterMs),
            &kill_after_ms)) {
      kill_after_ms = -1;
    }
    // Mutating mid-refresh would skip this pass's notification; run after it.
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(
            [](base::WeakPtr<BrowserWorkspaceAdapter> adapter,
               std::string value, int kill_after_ms) {
              if (!adapter || !adapter->ready())
                return;
              const auto parts = base::SplitString(
                  value, ":", base::KEEP_WHITESPACE, base::SPLIT_WANT_ALL);
              uint64_t id = 0;
              uint64_t other = 0;
              const std::string change =
                  kill_after_ms >= 0 && parts.size() >= 2 &&
                          base::StringToUint64(parts[1], &id)
                      ? parts[0]
                      : std::string();
              foundation::MutationResult result{false, 0,
                                                "Unknown durability change."};
              if (change == "pin") {
                result = adapter->Pin(id);
              } else if (change == "rename" && parts.size() == 3) {
                result = adapter->RenameItem(id, parts[2]);
              } else if (change == "move" && parts.size() == 3 &&
                         base::StringToUint64(parts[2], &other)) {
                result = adapter->MoveItemBefore(id, other);
              } else if (change == "delete-space") {
                result = adapter->DeleteSpace(id);
              }
              if (!result.ok) {
                // The browser stays up, which the check reports.
                LOG(ERROR) << "Test durability change failed: "
                           << std::string(result.error);
                return;
              }
              LOG(WARNING) << "Test durability: " << value << " returned";
              if (!kill_after_ms) {
                KillForTesting();
              }
              base::SingleThreadTaskRunner::GetCurrentDefault()
                  ->PostDelayedTask(FROM_HERE, base::BindOnce(&KillForTesting),
                                    base::Milliseconds(kill_after_ms));
            },
            weak_factory_.GetWeakPtr(),
            command_line->GetSwitchValueASCII(kMyarcTestDurability),
            kill_after_ms));
  }
  if (ready() && !g_ctrl_tab_hook_done &&
      command_line->HasSwitch(kMyarcTestCtrlTab)) {
    const auto sidebar = Sidebar();
    const std::string value =
        command_line->GetSwitchValueASCII(kMyarcTestCtrlTab);
    // 0 runs the browser command; "overlay" keeps the visual switcher open.
    int presses = 0;
    const bool hold_overlay = value == "overlay";
    if (sidebar.ok && sidebar.temporary.size() >= 3 &&
        (value == "command" || hold_overlay ||
         (base::StringToInt(value, &presses) && presses != 0)) &&
        LocalPage(*tabs_, sidebar.temporary[0].id) &&
        LocalPage(*tabs_, sidebar.temporary[1].id) &&
        LocalPage(*tabs_, sidebar.temporary[2].id)) {
      g_ctrl_tab_hook_done = true;
      std::vector<uint64_t> rows = {sidebar.temporary[0].id,
                                    sidebar.temporary[1].id,
                                    sidebar.temporary[2].id};
      // Once the pages have titles, so the rows read apart.
      base::SingleThreadTaskRunner::GetCurrentDefault()->PostDelayedTask(
          FROM_HERE,
          base::BindOnce(
              [](base::WeakPtr<BrowserWorkspaceAdapter> adapter,
                 std::vector<uint64_t> rows, int presses, bool hold_overlay) {
                if (!adapter || !adapter->ready())
                  return;
                for (uint64_t row : rows) {
                  auto result = adapter->ActivateItem(row);
                  LOG_IF(ERROR, !result.ok) << "Test Ctrl+Tab show failed: "
                                            << std::string(result.error);
                }
                auto log = [](base::WeakPtr<BrowserWorkspaceAdapter> adapter) {
                  if (!adapter || !adapter->ready())
                    return;
                  const auto after = adapter->Sidebar();
                  for (const auto& row : after.temporary) {
                    if (row.id == after.selected_item_id) {
                      LOG(WARNING) << "Test Ctrl+Tab shows: "
                                   << std::string(row.title)
                                   << (adapter->cycling_ ? " (cycling)" : "");
                    }
                  }
                };
                if (hold_overlay) {
                  auto result = adapter->CycleRecentTab(1, false);
                  LOG_IF(ERROR, !result.ok) << "Test Ctrl+Tab overlay failed: "
                                            << std::string(result.error);
                  log(adapter);
                  return;
                }
                if (!presses) {
                  chrome::ExecuteCommand(adapter->browser_,
                                         IDC_CYCLE_TO_NEXT_TAB);
                  // After the release check has run.
                  base::SingleThreadTaskRunner::GetCurrentDefault()
                      ->PostDelayedTask(FROM_HERE,
                                        base::BindOnce(log, adapter),
                                        base::Milliseconds(500));
                  return;
                }
                for (int i = 0; i < std::abs(presses); ++i) {
                  auto result =
                      adapter->CycleRecentTab(presses > 0 ? 1 : -1, false);
                  LOG_IF(ERROR, !result.ok) << "Test Ctrl+Tab failed: "
                                            << std::string(result.error);
                }
                adapter->EndRecentTabCycle();
                log(adapter);
              },
              weak_factory_.GetWeakPtr(), std::move(rows), presses,
              hold_overlay),
          base::Seconds(2));
    }
  }
#endif  // BUILDFLAG(MYARC_TEST_HOOKS)
  changed_.Notify();
}

favicon::FaviconService* BrowserWorkspaceAdapter::Favicons() const {
  // Implicit access to an off-the-record Profile's favicons is fatal.
  if (profile_->IsOffTheRecord())
    return nullptr;
  return FaviconServiceFactory::GetForProfile(
      profile_, ServiceAccessType::IMPLICIT_ACCESS);
}

namespace {

bool IsMyArcSite(std::string_view url) {
  const GURL parsed(url);
  return parsed.is_valid() && parsed.SchemeIsHTTPOrHTTPS() &&
         parsed.host() == "myarc.dev";
}

// Bundled myArc mark at 16 DIP (retina-aware from the 512 px PNG), used for
// dormant myarc.dev links before they are visited so myArc Basics shows crisp
// icons immediately without network fetches.
const gfx::Image& BundledMyArcIcon() {
  static const gfx::Image* const icon = [] {
    constexpr int kIconSize = 16;
    const SkBitmap bitmap = gfx::PNGCodec::Decode(base::span(kWelcomeMarkPng));
    if (bitmap.isNull()) {
      return new gfx::Image();
    }
    gfx::ImageSkia resized = gfx::ImageSkiaOperations::CreateResizedImage(
        gfx::ImageSkia::CreateFromBitmap(
            bitmap, static_cast<float>(bitmap.width()) / kIconSize),
        skia::ImageOperations::RESIZE_BEST, gfx::Size(kIconSize, kIconSize));
    return new gfx::Image(resized);
  }();
  return *icon;
}

}  // namespace

void BrowserWorkspaceAdapter::RequestIcon(favicon::FaviconService& favicons,
                                          std::string_view url,
                                          bool fetch) {
  if (IsMyArcSite(url) || saved_icons_.contains(url))
    return;
  saved_icons_.emplace(url, gfx::Image());
  ++pending_icons_;
  favicons.GetFaviconImageForPageURL(
      GURL(url),
      base::BindOnce(&BrowserWorkspaceAdapter::OnSavedIcon,
                     weak_factory_.GetWeakPtr(), std::string(url), fetch),
      &icon_tracker_);
}

void BrowserWorkspaceAdapter::RequestSavedIcons(
    const foundation::SidebarResult& sidebar) {
  auto* favicons = Favicons();
  if (!favicons)
    return;
  for (const auto* rows :
       {&sidebar.favorites, &sidebar.pins, &sidebar.temporary}) {
    // Only saved rows fetch a missing icon from their site.
    const bool fetch = rows != &sidebar.temporary;
    for (const auto& row : *rows) {
      if (!row.has_url)
        continue;
      const std::string_view url(row.canonical_url.data(),
                                 row.canonical_url.size());
      if (auto* page = AnyPage(*profile_, row.id)) {
        auto* entry = page->GetController().GetVisibleEntry();
        if (entry && entry->GetFavicon().valid) {
          // The live page may store a new favicon; look again once it closes.
          auto cached = saved_icons_.find(url);
          if (cached != saved_icons_.end() && cached->second.IsEmpty())
            saved_icons_.erase(cached);
          continue;
        }
        // A restored tab that hasn't loaded has no favicon yet: show the one
        // history saved until the page brings its own.
        RequestIcon(*favicons, url, /*fetch=*/false);
        continue;
      }
      RequestIcon(*favicons, url, fetch);
    }
  }
}

void BrowserWorkspaceAdapter::LookUpLastVisits(
    const std::vector<GURL>& urls,
    base::OnceCallback<void(std::vector<std::optional<base::Time>>)> done) {
  using Visits = std::vector<std::optional<base::Time>>;
  history::HistoryService* history =
      profile_->IsOffTheRecord()
          ? nullptr
          : HistoryServiceFactory::GetForProfile(
                profile_, ServiceAccessType::EXPLICIT_ACCESS);
  if (!history || urls.empty()) {
    std::move(done).Run(Visits(urls.size()));
    return;
  }
  // One lookup per URL; the last to answer runs `done`.
  struct Pending {
    Visits visits;
    size_t remaining = 0;
    base::OnceCallback<void(Visits)> done;
  };
  auto pending = std::make_shared<Pending>();
  pending->visits.resize(urls.size());
  pending->remaining = urls.size();
  pending->done = std::move(done);
  for (size_t i = 0; i < urls.size(); ++i) {
    history->QueryURL(
        urls[i],
        base::BindOnce(
            [](std::shared_ptr<Pending> pending, size_t index,
               history::QueryURLResult result) {
              if (result.success && !result.row.last_visit().is_null()) {
                pending->visits[index] = result.row.last_visit();
              }
              if (--pending->remaining == 0) {
                std::move(pending->done).Run(std::move(pending->visits));
              }
            },
            pending, i),
        &visit_tracker_);
  }
}

void BrowserWorkspaceAdapter::RequestArchivedIcons(
    const rust::Vec<foundation::ArchivedTabRecord>& tabs) {
  auto* favicons = Favicons();
  if (!favicons)
    return;
  for (const auto& tab : tabs)
    RequestIcon(*favicons, std::string_view(tab.url.data(), tab.url.size()),
                /*fetch=*/false);
}

void BrowserWorkspaceAdapter::OnSavedIcon(
    const std::string& url,
    bool fetch,
    const favicon_base::FaviconImageResult& result) {
  DCHECK_GT(pending_icons_, 0u);
  --pending_icons_;
  if (!result.image.IsEmpty()) {
    saved_icons_[url] = result.image;
    icons_found_ = true;
    // Postpones eviction of an icon fetched for a page never visited.
    if (fetch && result.icon_url.is_valid()) {
      if (auto* favicons = Favicons())
        favicons->TouchOnDemandFavicon(result.icon_url);
    }
  } else if (fetch) {
    if (auto* fetcher = SiteIconFetcher::ForProfile(*profile_))
      fetcher->Fetch(url);
  }
  // One sidebar rebuild per batch. Refresh notifies the sidebar, which asks
  // SavedIcon again.
  if (!pending_icons_ && icons_found_) {
    icons_found_ = false;
    OnServiceChanged();
  }
}

void BrowserWorkspaceAdapter::OnSiteIconStored(const std::string& url) {
  auto cached = saved_icons_.find(url);
  if (cached == saved_icons_.end() || !cached->second.IsEmpty())
    return;
  saved_icons_.erase(cached);
  if (auto* favicons = Favicons())
    RequestIcon(*favicons, url, /*fetch=*/false);
}

gfx::Image BrowserWorkspaceAdapter::SavedIcon(
    const foundation::ItemRecord& item) const {
  if (!item.has_url)
    return gfx::Image();
  return CachedIcon(
      std::string_view(item.canonical_url.data(), item.canonical_url.size()));
}

gfx::Image BrowserWorkspaceAdapter::CachedIcon(std::string_view url) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  auto cached = saved_icons_.find(url);
  if (cached != saved_icons_.end() && !cached->second.IsEmpty())
    return cached->second;
  if (IsMyArcSite(url))
    return BundledMyArcIcon();
  return gfx::Image();
}

foundation::MutationResult BrowserWorkspaceAdapter::RestoreArchivedTab(
    uint64_t id) {
  if (!ready())
    return Fail(error());
  const auto tabs = service_->ArchivedTabs();
  const auto tab =
      std::ranges::find(tabs, id, &foundation::ArchivedTabRecord::id);
  if (tab == tabs.end())
    return Fail("This archived tab no longer exists.");
  const auto sidebar = Sidebar();
  if (!sidebar.ok)
    return Fail("This window is still opening. Try again in a moment.");
  // A deleted Space's tabs reopen in the current one.
  const bool space_exists = std::ranges::any_of(
      sidebar.spaces, [&](const foundation::SpaceRecord& space) {
        return space.id == tab->space_id;
      });
  bool opened = false;
  auto result =
      OpenInSpace(GURL(std::string(tab->url)),
                  space_exists ? tab->space_id : sidebar.current_space.id,
                  &opened);
  // The page is open again, so drop the entry even if selecting it failed.
  if (opened) {
    if (auto removed = service_->RemoveArchivedTab(id); !removed.ok) {
      LOG(WARNING) << "Reopened archived tab " << id
                   << " stays archived: " << std::string(removed.error);
    }
  }
  return result;
}

foundation::MutationResult BrowserWorkspaceAdapter::OpenDormantPage(
    const foundation::ItemRecord& row,
    content::WebContents** out) {
  const uint64_t item = row.id;
  // A dormant temporary row reopens its remembered page, unless the page is
  // still open in another window.
  if (!row.has_url ||
      (row.placement == foundation::PlacementKind::Temporary &&
       AnyPage(*profile_, item))) {
    return Fail("That tab is open in another window.");
  }
  const GURL url(std::string(row.canonical_url));
  if (!url.is_valid() || url.has_username() || url.has_password() ||
      !(url.SchemeIsHTTPOrHTTPS() || url.spec() == "about:blank"))
    return Fail("This saved URL doesn't work.");
  // Native navigation owns security policy and page lifetime. Background
  // insertion avoids revealing a new item before Rust validates selection.
  NavigateParams params(browser_, url, ui::PAGE_TRANSITION_AUTO_BOOKMARK);
  params.disposition = WindowOpenDisposition::kNewBackgroundTab;
  params.tabstrip_add_types = ADD_NONE;
  Navigate(&params);
  content::WebContents* page = params.navigated_or_inserted_contents;
  if (!page || params.browser != browser_ ||
      page->GetBrowserContext() != profile_ ||
      tabs_->GetIndexOfWebContents(page) < 0)
    return Fail(
        "Native navigation did not open in the owning window/Profile.");
  auto result = Binding::Set(*page, item);
  if (!result.ok)
    return result;
  DCHECK_EQ(ItemIdForContents(*page), item);
  *out = page;
  return Ok(item);
}

foundation::MutationResult BrowserWorkspaceAdapter::ActivateItem(
    uint64_t item) {
  if (!ready())
    return Fail(error());
  base::AutoReset<bool> changing(&changing_, true);
  base::ScopedClosureRunner refresh_on_exit(base::BindOnce(
      &BrowserWorkspaceAdapter::OnServiceChanged, base::Unretained(this)));
  auto state = service_->ExportSnapshot();
  const auto* row = state ? FindItem(*state, item) : nullptr;
  if (!row)
    return Fail("That tab no longer exists.");
  if (row->has_url) {
    const GURL saved_url(std::string(row->canonical_url));
    if (saved_url.SchemeIs(url::kJavaScriptScheme)) {
      if (auto* displayed = DisplayedContents()) {
        content::NavigationController::LoadURLParams params(saved_url);
        params.transition_type = ui::PAGE_TRANSITION_AUTO_BOOKMARK;
        params.has_user_gesture = true;
        displayed->GetController().LoadURLWithParams(params);
        displayed->Focus();
      }
      return Remember(Ok(item));
    }
  }
  auto* page = LocalPage(*tabs_, item);
  if (!page) {
    if (row->placement == foundation::PlacementKind::Temporary) {
      // If this temporary tab is still open in another window of the same
      // Profile, move its page into this window, as Arc does. A page in a
      // split stays with its split, so that window comes forward instead.
      for (const auto& adapter : ForProfile(*profile_).adapters) {
        if (adapter == this || !adapter->tabs_) {
          continue;
        }
        auto* other_page = LocalPage(*adapter->tabs_, item);
        if (!other_page) {
          continue;
        }
        const int index = adapter->tabs_->GetIndexOfWebContents(other_page);
        const auto* tab = adapter->tabs_->GetTabAtIndex(index);
        if (tab && tab->IsSplit()) {
          adapter->tabs_->ActivateTabAt(index);
          if (auto* window = adapter->browser_->GetWindow()) {
            window->Activate();
          }
          other_page->Focus();
          return Remember(Ok(item));
        }
        std::unique_ptr<content::WebContents> moved =
            adapter->tabs_->DetachWebContentsAtForInsertion(index);
        if (!moved) {
          return Fail("That tab couldn't move to this window.");
        }
        moved->SetDelegate(nullptr);
        page = moved.get();
        tabs_->InsertWebContentsAt(tabs_->count(), std::move(moved), ADD_NONE);
        if (tabs_->GetIndexOfWebContents(page) < 0) {
          return Fail("That tab couldn't move to this window.");
        }
        break;
      }
      // A dormant temporary row with no restorable URL (e.g. a file:// tab
      // whose page was closed) cannot be reopened; remove it cleanly from the
      // sidebar instead of leaving a dead row and an error banner.
      if (!page && !row->has_url) {
        service_->LiveTabClosed(item);
        OnServiceChanged();
        return Remember(Ok(0));
      }
    }
    if (!page) {
      auto opened = OpenDormantPage(*row, &page);
      if (!opened.ok)
        return opened;
    }
  }
  auto result = service_->RevealItem(window_id_, item);
  if (!result.ok)
    return result;
  tabs_->ActivateTabAt(tabs_->GetIndexOfWebContents(page));
  page->Focus();
  TouchRecent(item);
  PersistBindings();
  OnServiceChanged();
  return Remember(Ok(item));
}

foundation::MutationResult BrowserWorkspaceAdapter::ActivateInItsSpace(
    uint64_t item) {
  if (!ready())
    return Fail(error());
  const auto sidebar = Sidebar();
  if (!sidebar.ok)
    return Fail("This window is still opening. Try again in a moment.");
  const auto shown = [item](const rust::Vec<foundation::ItemRecord>& rows) {
    return std::ranges::any_of(
        rows, [item](const auto& row) { return row.id == item; });
  };
  if (shown(sidebar.pins) || shown(sidebar.temporary))
    return ActivateItem(item);
  return Remember(service_->SelectItemInItsSpace(window_id_, item));
}

content::WebContents* BrowserWorkspaceAdapter::FindPage(
    uint64_t item,
    BrowserWorkspaceAdapter** owner) const {
  *owner = nullptr;
  if (!item)
    return nullptr;
  for (const auto& adapter : ForProfile(*profile_).adapters) {
    if (!adapter->tabs_)
      continue;
    if (auto* page = LocalPage(*adapter->tabs_, item)) {
      *owner = adapter;
      return page;
    }
  }
  return AnyPage(*profile_, item);
}

foundation::MutationResult BrowserWorkspaceAdapter::OpenInCurrentSpace(
    const GURL& url) {
  if (!ready())
    return Fail(error());
  const auto sidebar = Sidebar();
  if (!sidebar.ok)
    return Fail("This window is still opening. Try again in a moment.");
  return OpenInSpace(url, sidebar.current_space.id, nullptr);
}

foundation::MutationResult BrowserWorkspaceAdapter::OpenInSpace(
    const GURL& url,
    uint64_t space,
    bool* opened) {
  return Open(url, space, opened, /*switch_space=*/true);
}

foundation::MutationResult BrowserWorkspaceAdapter::OpenWithoutSwitching(
    const GURL& url,
    uint64_t space) {
  return Open(url, space, nullptr, /*switch_space=*/false);
}

foundation::MutationResult BrowserWorkspaceAdapter::Open(const GURL& url,
                                                         uint64_t space,
                                                         bool* opened,
                                                         bool switch_space) {
  if (!ready())
    return Fail(error());
  if (!url.is_valid())
    return Fail("Enter a valid URL.");
  auto sidebar = Sidebar();
  if (!sidebar.ok)
    return Fail("This window is still opening. Try again in a moment.");
  base::AutoReset<bool> changing(&changing_, true);
  base::ScopedClosureRunner refresh_on_exit(base::BindOnce(
      &BrowserWorkspaceAdapter::OnServiceChanged, base::Unretained(this)));
  auto result = service_->AddTemporaryItem(space);
  if (!result.ok)
    return result;
  const uint64_t item = result.id;
  NavigateParams params(browser_, url, ui::PAGE_TRANSITION_TYPED);
  params.disposition = WindowOpenDisposition::kNewBackgroundTab;
  params.tabstrip_add_types = ADD_NONE;
  if (!switch_space)
    params.window_action = NavigateParams::WindowAction::kNoAction;
  Navigate(&params);
  auto* page = params.navigated_or_inserted_contents.get();
  if (!page || params.browser != browser_ ||
      page->GetBrowserContext() != profile_ ||
      tabs_->GetIndexOfWebContents(page) < 0) {
    if (!Count(*profile_, item))
      Remember(service_->LiveTabClosed(item));
    return Fail("Native navigation did not open in the owning window/Profile.");
  }
  result = Binding::Set(*page, item, space);
  if (result.ok) {
    DCHECK_EQ(ItemIdForContents(*page), item);
    if (IsAgentProfileDir(profile_->GetBaseName().AsUTF8Unsafe())) {
      EnsureControlPageObserver(*page);
    }
    if (opened)
      *opened = true;
    if (space != sidebar.current_space.id && !switch_space) {
      result = service_->SelectItemInItsSpace(window_id_, item);
      if (result.ok)
        PersistBindings();
      return Remember(result.ok ? Ok(item) : std::move(result));
    }
    // Switch Space only once the page is open in it.
    if (space != sidebar.current_space.id)
      result = service_->SelectSpace(window_id_, space);
    if (result.ok)
      result = service_->SelectItem(window_id_, item);
  }
  if (!result.ok)
    return result;
  tabs_->ActivateTabAt(tabs_->GetIndexOfWebContents(page));
  if (switch_space)
    page->Focus();
  TouchRecent(item);
  PersistBindings();
  OnServiceChanged();
  return Remember(Ok(item));
}

std::optional<foundation::PlacementKind> BrowserWorkspaceAdapter::PlacementOf(
    content::WebContents& page) const {
  const uint64_t item = ItemIdForContents(page);
  if (!item || !ready() || tabs_->GetIndexOfWebContents(&page) < 0)
    return std::nullopt;
  const auto state = service_->ExportSnapshot();
  const auto* row = state ? FindItem(*state, item) : nullptr;
  if (!row)
    return std::nullopt;
  return row->placement;
}

foundation::MutationResult BrowserWorkspaceAdapter::AdoptAsTodayTab(
    std::unique_ptr<content::WebContents>& page) {
  if (!ready())
    return Fail(error());
  if (!page || page->GetBrowserContext() != profile_)
    return Fail("That page belongs to another Profile.");
  auto sidebar = Sidebar();
  if (!sidebar.ok)
    return Fail("This window is still opening. Try again in a moment.");
  const uint64_t space = sidebar.current_space.id;
  base::AutoReset<bool> changing(&changing_, true);
  base::ScopedClosureRunner refresh_on_exit(base::BindOnce(
      &BrowserWorkspaceAdapter::OnServiceChanged, base::Unretained(this)));
  auto result = service_->AddTemporaryItem(space);
  if (!result.ok)
    return result;
  const uint64_t item = result.id;
  result = Binding::Set(*page, item, space);
  if (!result.ok) {
    Remember(service_->LiveTabClosed(item));
    return result;
  }
  content::WebContents* contents = page.get();
  tabs_->InsertWebContentsAt(tabs_->count(), std::move(page), ADD_NONE);
  if (tabs_->GetIndexOfWebContents(contents) < 0)
    return Fail("That page couldn't open in a tab.");
  // The page loaded in Peek, so no later load saves its row's page.
  SaveTitle(*profile_, *contents, item);
  result = service_->SelectItem(window_id_, item);
  if (!result.ok)
    return result;
  tabs_->ActivateTabAt(tabs_->GetIndexOfWebContents(contents));
  contents->Focus();
  TouchRecent(item);
  PersistBindings();
  OnServiceChanged();
  return Remember(Ok(item));
}

uint64_t BrowserWorkspaceAdapter::AgentSpaceOf(
    content::WebContents& page) const {
  const uint64_t item = ItemIdForContents(page);
  if (!item || !ready() || page.GetBrowserContext() != profile_)
    return 0;
  const auto state = service_->ExportSnapshot();
  const auto* row = state ? FindItem(*state, item) : nullptr;
  if (!row || row->placement == foundation::PlacementKind::Favorite)
    return 0;
  const bool agent =
      std::ranges::any_of(state->spaces, [row](const auto& space) {
        return space.agent && space.id == row->owner_id;
      });
  return agent ? row->owner_id : 0;
}

void BrowserWorkspaceAdapter::AdoptAgentTab(content::WebContents& contents,
                                            uint64_t space) {
  if (!space || contents.GetBrowserContext() != profile_ ||
      Binding::Get(contents))
    return;
  Remember(Binding::Set(contents, 0, space));
}

foundation::MutationResult BrowserWorkspaceAdapter::CloseItem(uint64_t item) {
  if (!ready())
    return Fail(error());
  auto* page = LocalPage(*tabs_, item);
  if (!page) {
    // Temporary rows are per Space, so the page may be in another window of
    // this Profile. That window closes it.
    BrowserWorkspaceAdapter* owner = nullptr;
    if (FindPage(item, &owner) && owner && owner != this)
      return owner->CloseItem(item);
    // A dormant temporary row closes like its page would have.
    auto state = service_->ExportSnapshot();
    const auto* row = state ? FindItem(*state, item) : nullptr;
    if (!row || row->placement != foundation::PlacementKind::Temporary ||
        AnyPage(*profile_, item)) {
      return Fail("That tab is open in another window.");
    }
    const bool was_selected = IsShowingItem(item);
    RemoveRecent(item);
    ForProfile(*profile_).shared_agent_tabs.erase(item);
    foundation::MutationResult result;
    if (!row->has_url || profile_->GetPrefs()->GetBoolean(
                             prefs::kSavingBrowserHistoryDisabled)) {
      result = Remember(service_->LiveTabClosed(item));
    } else {
      result = Remember(service_->ArchiveClosedTab(
          item, std::string(row->canonical_url), std::string(row->title)));
    }
    if (was_selected)
      SelectRecentLiveItem();
    return result;
  }
  KeepWindowOpen();
  tabs_->CloseWebContents(page,
                          CLOSE_USER_GESTURE | CLOSE_CREATE_HISTORICAL_TAB);
  // Native beforeunload may cancel. Binding destruction acknowledges actual
  // close.
  return Remember(Ok(item));
}

void BrowserWorkspaceAdapter::CloseReplacedPages(
    std::vector<base::WeakPtr<content::WebContents>> pages) {
  if (!ready())
    return;
  // Until the end, nothing gives a page that is about to close a new row.
  WorkspaceService::ScopedBatch batch(*service_);
  for (const auto& page : pages) {
    if (!page || tabs_->GetIndexOfWebContents(page.get()) < 0)
      continue;
    KeepWindowOpen();
    if (auto* binding = Binding::Get(*page)) {
      const uint64_t item = binding->item();
      binding->Forget();
      // The main device never had it, so Archived Tabs doesn't get it either.
      if (item && !AnyPage(*profile_, item))
        Remember(service_->LiveTabClosed(item));
    }
    tabs_->CloseWebContents(page.get(), CLOSE_NONE);
  }
}

void BrowserWorkspaceAdapter::KeepWindowOpen() {
  // A window whose last tab closes would close too. Like Arc, it stays on
  // its empty Space canvas, an untouched New Tab the sidebar hides.
  if (ready() && tabs_->count() == 1)
    OpenInCurrentSpace(GURL("chrome://newtab/"));
}

foundation::MutationResult BrowserWorkspaceAdapter::ShowRowAfterClosing(
    const std::vector<uint64_t>& items) {
  if (!ready())
    return Fail(error());
  const auto sidebar = Sidebar();
  if (!sidebar.ok || !std::ranges::contains(items, sidebar.selected_item_id))
    return Ok();
  const uint64_t next = LatestRecentLiveItem(sidebar, items);
  return next ? ActivateItem(next) : Ok();
}

foundation::MutationResult BrowserWorkspaceAdapter::CreateSpace(
    std::string_view name) {
  return Remember(ready() ? service_->CreateSpace(name) : Fail(error()));
}
foundation::MutationResult BrowserWorkspaceAdapter::CreateSpace(
    std::string_view name,
    foundation::SpaceIconKind icon_kind,
    std::string_view icon,
    const foundation::SpaceThemeRecord& theme) {
  return Remember(ready() ? service_->CreateSpace(name, icon_kind, icon, theme)
                          : Fail(error()));
}
foundation::MutationResult BrowserWorkspaceAdapter::EnsureAgentSpace() {
  return Remember(ready() ? service_->EnsureAgentSpace() : Fail(error()));
}
foundation::MutationResult BrowserWorkspaceAdapter::RenameSpace(
    uint64_t space,
    std::string_view name) {
  return Remember(ready() ? service_->RenameSpace(space, name) : Fail(error()));
}
foundation::MutationResult BrowserWorkspaceAdapter::SetSpaceIcon(
    uint64_t space,
    foundation::SpaceIconKind icon_kind,
    std::string_view icon) {
  return Remember(ready() ? service_->SetSpaceIcon(space, icon_kind, icon)
                          : Fail(error()));
}
foundation::MutationResult BrowserWorkspaceAdapter::SetSpaceTheme(
    uint64_t space,
    const foundation::SpaceThemeRecord& theme) {
  return Remember(ready() ? service_->SetSpaceTheme(space, theme)
                          : Fail(error()));
}
foundation::MutationResult BrowserWorkspaceAdapter::DeleteSpace(
    uint64_t space) {
  if (!ready())
    return Fail(error());
  auto state = service_->ExportSnapshot();
  if (!state)
    return Fail(error());
  std::set<uint64_t> owned;
  for (const auto& row : state->items) {
    if (row.owner_id == space &&
        row.placement != foundation::PlacementKind::Favorite) {
      owned.insert(row.id);
    }
  }
  const bool archive =
      !profile_->GetPrefs()->GetBoolean(prefs::kSavingBrowserHistoryDisabled);
  auto result = Remember(service_->DeleteSpace(space, archive));
  if (!result.ok)
    return result;
  // Rust archived the pages it remembers, so the pages close without
  // archiving again or adding to the recently closed list.
  auto& runtime = ForProfile(*profile_);
  for (uint64_t id : owned) {
    runtime.shared_agent_tabs.erase(id);
  }
  std::vector<base::WeakPtr<content::WebContents>> pages;
  std::set<content::WebContents*> doomed;
  for (const auto& [page, item] : runtime.pages) {
    if (owned.contains(item)) {
      pages.push_back(page->GetWeakPtr());
      doomed.insert(page);
    }
  }
  // A window whose every tab closes would close too. It now shows the
  // neighbor Space, so it opens that Space's selected or first row first,
  // or a new tab when the Space is empty.
  for (const auto& adapter : runtime.adapters) {
    if (!adapter->tabs_ || !adapter->ready() ||
        std::ranges::any_of(
            std::views::iota(0, adapter->tabs_->count()), [&](int i) {
              return !doomed.contains(adapter->tabs_->GetWebContentsAt(i));
            })) {
      continue;
    }
    const auto sidebar = adapter->Sidebar();
    uint64_t row = sidebar.ok ? sidebar.selected_item_id : 0;
    for (const auto* section :
         {&sidebar.pins, &sidebar.temporary, &sidebar.favorites}) {
      if (!row && !section->empty())
        row = section->front().id;
    }
    if (!row || !adapter->ActivateItem(row).ok)
      adapter->OpenInCurrentSpace(GURL("chrome://newtab/"));
  }
  for (const auto& page : pages) {
    if (!page)
      continue;
    if (auto* binding = Binding::Get(*page))
      binding->Forget();
    for (const auto& adapter : runtime.adapters) {
      if (adapter->tabs_ &&
          adapter->tabs_->GetIndexOfWebContents(page.get()) >= 0) {
        adapter->tabs_->CloseWebContents(page.get(), CLOSE_NONE);
        break;
      }
    }
  }
  return result;
}

foundation::MutationResult BrowserWorkspaceAdapter::SelectSpace(
    uint64_t space) {
  if (!ready())
    return Fail(error());
  auto result = service_->SelectSpace(window_id_, space);
  if (result.ok)
    ShowSelected();
  return Remember(std::move(result));
}
void BrowserWorkspaceAdapter::AnswerControlRequest(
    rust::Box<foundation::ControlReply> reply) {
  if (!ready()) {
    foundation::refuse_control_request(*reply, error());
    return;
  }
  const auto before = Sidebar();
  const auto plan = service_->AnswerControlRequest(window_id_, *reply,
                                                   CollectSharedAgentTabs());
  const auto after = Sidebar();
  if (before.ok && after.ok &&
      before.current_space.id != after.current_space.id)
    ShowSelected();
  if (plan.show_agent)
    show_agent_request_ = true;
  if (plan.action != foundation::TabActionKind::Answered)
    RunTabAction(*this, std::move(reply), plan);
}

bool BrowserWorkspaceAdapter::CanShareTabsWithAgent() const {
  if (profile_->IsOffTheRecord() ||
      IsAgentProfileDir(profile_->GetBaseName().AsUTF8Unsafe())) {
    return false;
  }
  PrefService* local_state =
      g_browser_process ? g_browser_process->local_state() : nullptr;
  return IsControlEnabled(local_state);
}

bool BrowserWorkspaceAdapter::IsTabSharedWithAgent(uint64_t item) const {
  if (!item || !CanShareTabsWithAgent()) {
    return false;
  }
  return ForProfile(*profile_).shared_agent_tabs.contains(item);
}

void BrowserWorkspaceAdapter::SetTabSharedWithAgent(uint64_t item,
                                                    bool shared) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!item) {
    return;
  }
  auto& set = ForProfile(*profile_).shared_agent_tabs;
  if (!shared) {
    if (set.erase(item) > 0) {
      ReleaseSharedPages(*profile_, {item});
      NotifyAdaptersControlChanged(*profile_);
    }
    return;
  }
  if (!ready() || !CanShareTabsWithAgent()) {
    return;
  }
  auto state = service_->ExportSnapshot();
  const auto* row = state ? FindItem(*state, item) : nullptr;
  if (!row) {
    return;
  }
  if (row->placement != foundation::PlacementKind::Favorite) {
    for (const auto& space : state->spaces) {
      if (space.id == row->owner_id && space.agent) {
        return;
      }
    }
  }
  // Wake a dormant Pin or Favorite in the background so agents can observe it
  // right away after the user shares it.
  BrowserWorkspaceAdapter* owner = nullptr;
  content::WebContents* page = FindPage(item, &owner);
  if (!page && row->has_url) {
    // Like a click on the row: the new page binds to this item, not to a new
    // Temporary row the tab strip observer would otherwise make for it.
    base::AutoReset<bool> changing(&changing_, true);
    if (OpenDormantPage(*row, &page).ok) {
      PersistBindings();
    }
  }
  // Share only a tab that has a page an agent can reach.
  if (!page) {
    return;
  }
  EnsureControlPageObserver(*page);
  if (set.insert(item).second) {
    NotifyAdaptersControlChanged(*profile_);
  }
}

void BrowserWorkspaceAdapter::ToggleTabSharedWithAgent(uint64_t item) {
  SetTabSharedWithAgent(item, !IsTabSharedWithAgent(item));
}

void BrowserWorkspaceAdapter::RevokeAllSharedAgentTabs() {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  std::set<Profile*> profiles;
  GlobalBrowserCollection::GetInstance()->ForEach(
      [&](BrowserWindowInterface* browser) {
        Profile* profile = browser->GetProfile();
        if (!profile || profile->IsOffTheRecord()) {
          return true;
        }
        profiles.insert(profile);
        return true;
      });
  for (Profile* profile : profiles) {
    const std::set<uint64_t> shared =
        std::exchange(ForProfile(*profile).shared_agent_tabs, {});
    if (!shared.empty()) {
      ReleaseSharedPages(*profile, shared);
      NotifyAdaptersControlChanged(*profile);
    }
  }
}

void BrowserWorkspaceAdapter::ReleaseAgentTabs() {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  // Dismissing a dialog lets the page's script go on, so walk a copy.
  std::vector<base::WeakPtr<content::WebContents>> pages;
  GlobalBrowserCollection::GetInstance()->ForEach(
      [&](BrowserWindowInterface* browser) {
        if (!IsAgentProfileDir(
                browser->GetProfile()->GetBaseName().AsUTF8Unsafe())) {
          return true;
        }
        const auto* adapter = ForBrowser(*browser);
        if (adapter && adapter->tabs_) {
          for (int i = 0; i < adapter->tabs_->count(); ++i) {
            pages.push_back(adapter->tabs_->GetWebContentsAt(i)->GetWeakPtr());
          }
        }
        return true;
      });
  for (const auto& page : pages) {
    if (page) {
      RemoveControlPageObserver(*page);
    }
  }
}

std::vector<foundation::SharedTabRecord>
BrowserWorkspaceAdapter::CollectSharedAgentTabs() {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  std::vector<foundation::SharedTabRecord> out;
  std::set<Profile*> seen;
  GlobalBrowserCollection::GetInstance()->ForEach(
      [&](BrowserWindowInterface* browser) {
        Profile* profile = browser->GetProfile();
        if (!profile || profile->IsOffTheRecord() || !seen.insert(profile).second) {
          return true;
        }
        const std::string profile_dir =
            profile->GetBaseName().AsUTF8Unsafe();
        if (IsAgentProfileDir(profile_dir)) {
          return true;
        }
        auto& shared = ForProfile(*profile).shared_agent_tabs;
        if (shared.empty()) {
          return true;
        }
        auto state = WorkspaceService::ForProfile(*profile).ExportSnapshot();
        if (!state) {
          return true;
        }
        std::vector<uint64_t> stale;
        for (uint64_t item_id : shared) {
          const auto* row = FindItem(*state, item_id);
          if (!row) {
            stale.push_back(item_id);
            continue;
          }
          std::string space_name;
          if (row->placement == foundation::PlacementKind::Favorite) {
            space_name = "Favorites";
          } else {
            bool is_agent = false;
            for (const auto& space : state->spaces) {
              if (space.id == row->owner_id) {
                is_agent = space.agent;
                space_name = std::string(space.name);
                break;
              }
            }
            if (is_agent) {
              stale.push_back(item_id);
              continue;
            }
          }
          foundation::SharedTabRecord record;
          record.item = item_id;
          record.profile_dir = profile_dir;
          record.space = std::move(space_name);
          out.push_back(std::move(record));
        }
        if (!stale.empty()) {
          for (uint64_t id : stale) {
            shared.erase(id);
          }
          NotifyAdaptersControlChanged(*profile);
        }
        return true;
      });
  return out;
}

content::WebContents* BrowserWorkspaceAdapter::FindSharedPage(
    std::string_view profile_dir,
    uint64_t item,
    BrowserWorkspaceAdapter** owner) {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  *owner = nullptr;
  if (!item || profile_dir.empty() || IsAgentProfileDir(profile_dir)) {
    return nullptr;
  }
  PrefService* local_state =
      g_browser_process ? g_browser_process->local_state() : nullptr;
  if (!IsControlEnabled(local_state)) {
    return nullptr;
  }
  Profile* found = nullptr;
  GlobalBrowserCollection::GetInstance()->ForEach(
      [&](BrowserWindowInterface* browser) {
        Profile* profile = browser->GetProfile();
        if (!profile || profile->IsOffTheRecord() ||
            profile->GetBaseName().AsUTF8Unsafe() != profile_dir) {
          return true;
        }
        found = profile;
        return false;
      });
  if (!found || !ForProfile(*found).shared_agent_tabs.contains(item)) {
    return nullptr;
  }
  // Each window that shows the item has its own page for it. A crashed page
  // stays crashed until it is reloaded, and the user reloads the one in front
  // of them, so prefer a live page, then the one its window shows.
  content::WebContents* best = nullptr;
  int best_rank = -1;
  for (const auto& adapter : ForProfile(*found).adapters) {
    if (!adapter->tabs_) {
      continue;
    }
    for (int i = 0; i < adapter->tabs_->count(); ++i) {
      content::WebContents* page = adapter->tabs_->GetWebContentsAt(i);
      const auto* binding = Binding::Get(*page);
      if (!binding || binding->item() != item) {
        continue;
      }
      const int rank = (page->IsCrashed() ? 0 : 2) +
                       (adapter->tabs_->IsTabInForeground(i) ? 1 : 0);
      if (rank > best_rank) {
        best = page;
        best_rank = rank;
        *owner = adapter;
      }
    }
  }
  return best ? best : AnyPage(*found, item);
}
foundation::MutationResult BrowserWorkspaceAdapter::Save(
    uint64_t item,
    foundation::PlacementKind kind) {
  if (!ready())
    return Fail(error());
  auto state = service_->ExportSnapshot();
  const auto* row = state ? FindItem(*state, item) : nullptr;
  if (!row)
    return Fail("That tab no longer exists.");
  auto sidebar = Sidebar();
  if (!sidebar.ok)
    return Fail("This window is still opening. Try again in a moment.");
  const uint64_t owner = kind == foundation::PlacementKind::Favorite
                             ? sidebar.current_space.profile_id
                             : sidebar.current_space.id;
  auto* page = LocalPage(*tabs_, item);
  // A live temporary page saves where it is now, not the page it remembers.
  if (row->has_url &&
      (row->placement != foundation::PlacementKind::Temporary || !page)) {
    return Remember(service_->SetPlacement(item, kind, owner, false, ""));
  }
  if (!page)
    return Fail("Open the page, then save it.");
  auto result = service_->SetPlacement(item, kind, owner, true,
                                       page->GetLastCommittedURL().spec());
  // A page saved after it loaded has no later DidStopLoading.
  if (result.ok)
    SaveTitle(*profile_, *page, item);
  return Remember(std::move(result));
}
foundation::MutationResult BrowserWorkspaceAdapter::Pin(uint64_t item) {
  return Save(item, foundation::PlacementKind::Pin);
}
foundation::MutationResult BrowserWorkspaceAdapter::Favorite(uint64_t item) {
  return Save(item, foundation::PlacementKind::Favorite);
}
foundation::MutationResult BrowserWorkspaceAdapter::Unsave(uint64_t item) {
  if (!ready())
    return Fail(error());
  auto initial_state = service_->ExportSnapshot();
  const auto* initial_row =
      initial_state ? FindItem(*initial_state, item) : nullptr;
  const std::string unsave_url =
      initial_row && initial_row->has_url
          ? std::string(initial_row->canonical_url)
          : std::string();
  auto maybe_unsubscribe = [&](const foundation::MutationResult& res) {
    if (res.ok && !unsave_url.empty()) {
      FeedsService& feeds = FeedsService::ForProfile(*profile_);
      if (!feeds.IsEphemeral() && feeds.IsSubscribed(unsave_url)) {
        feeds.UnsubscribeByUrl(unsave_url);
      }
    }
  };
  if (!Count(*profile_, item)) {
    ForProfile(*profile_).shared_agent_tabs.erase(item);
    auto res = Remember(service_->UnsaveItem(item, 0));
    maybe_unsubscribe(res);
    return res;
  }
  // Prefer this window's projection. A detached page has no owning window
  // Space yet, so wait for insertion rather than invent a destination.
  BrowserWorkspaceAdapter* owner = nullptr;
  if (LocalPage(*tabs_, item)) {
    owner = this;
  } else {
    for (const auto& adapter : ForProfile(*profile_).adapters) {
      if (adapter->tabs_ && LocalPage(*adapter->tabs_, item)) {
        owner = adapter;
        break;
      }
    }
  }
  if (!owner)
    return Fail(
        "Page is detached. Finish moving it to a window and retry unsave.");
  auto sidebar = owner->service_->Sidebar(owner->window_id_);
  if (!sidebar.ok)
    return Fail(
        "Owning window is not bound. Retry after native session binding.");
  auto state = service_->ExportSnapshot();
  const auto* row = state ? FindItem(*state, item) : nullptr;
  if (!row)
    return Fail("Workspace item does not exist. Retry native session binding.");
  // A hidden Space Pin still belongs to Rust's reported Space. Only a
  // Profile-wide Favorite takes its destination from the projection's window.
  const uint64_t space = row->placement == foundation::PlacementKind::Favorite
                             ? sidebar.current_space.id
                             : row->owner_id;
  auto res = Remember(service_->UnsaveItem(item, space));
  maybe_unsubscribe(res);
  return res;
}
foundation::MutationResult BrowserWorkspaceAdapter::MoveItemBefore(
    uint64_t item,
    uint64_t before) {
  return Remember(ready() ? service_->MoveItemBefore(item, before)
                          : Fail(error()));
}
foundation::MutationResult BrowserWorkspaceAdapter::MoveSpaceBefore(
    uint64_t space,
    uint64_t before) {
  return Remember(ready() ? service_->MoveSpaceBefore(space, before)
                          : Fail(error()));
}

foundation::MutationResult BrowserWorkspaceAdapter::ExportSpaceIntoFolder(
    uint64_t source_space,
    uint64_t target_space) {
  return Remember(ready()
                      ? service_->ExportSpaceIntoFolder(source_space,
                                                        target_space)
                      : Fail(error()));
}

foundation::MutationResult BrowserWorkspaceAdapter::CreateFolder(
    std::string_view name,
    uint64_t parent) {
  if (!ready())
    return Fail(error());
  const auto sidebar = Sidebar();
  if (!sidebar.ok)
    return Fail("This window is still opening. Try again in a moment.");
  if (parent) {
    const auto parent_it = std::ranges::find(sidebar.folders, parent,
                                             &foundation::FolderRecord::id);
    if (parent_it != sidebar.folders.end() && !parent_it->open) {
      auto opened = SetFolderOpen(parent, true);
      if (!opened.ok) {
        return opened;
      }
    }
  }
  return Remember(
      service_->CreateFolderIn(sidebar.current_space.id, parent, name));
}
foundation::MutationResult BrowserWorkspaceAdapter::RenameFolder(
    uint64_t folder,
    std::string_view name) {
  return Remember(ready() ? service_->RenameFolder(folder, name)
                          : Fail(error()));
}
foundation::MutationResult BrowserWorkspaceAdapter::SetFolderOpen(
    uint64_t folder,
    bool open) {
  return Remember(ready() ? service_->SetFolderOpen(folder, open)
                          : Fail(error()));
}
foundation::MutationResult BrowserWorkspaceAdapter::MoveFolder(
    uint64_t folder,
    uint64_t parent,
    uint64_t before) {
  return Remember(ready() ? service_->MoveFolder(folder, parent, before)
                          : Fail(error()));
}
foundation::MutationResult BrowserWorkspaceAdapter::MovePinToFolder(
    uint64_t item,
    uint64_t folder) {
  if (!ready())
    return Fail(error());
  auto state = service_->ExportSnapshot();
  const auto* row = state ? FindItem(*state, item) : nullptr;
  if (!row)
    return Fail("That tab no longer exists.");
  if (folder && row->placement != foundation::PlacementKind::Pin) {
    auto pinned = Pin(item);
    if (!pinned.ok)
      return pinned;
  }
  auto result = service_->MovePinToFolder(item, folder, 0);
  if (result.ok && folder) {
    const auto sidebar = Sidebar();
    if (sidebar.ok) {
      std::vector<uint64_t> to_open;
      uint64_t cur = folder;
      size_t guard = 0;
      while (cur && guard++ <= sidebar.folders.size()) {
        const auto it = std::ranges::find(sidebar.folders, cur,
                                          &foundation::FolderRecord::id);
        if (it == sidebar.folders.end()) {
          break;
        }
        if (!it->open) {
          to_open.push_back(it->id);
        }
        cur = it->parent_id;
      }
      for (auto it = to_open.rbegin(); it != to_open.rend(); ++it) {
        service_->SetFolderOpen(*it, true);
      }
    }
  }
  return Remember(std::move(result));
}

foundation::MutationResult BrowserWorkspaceAdapter::PinUrlToFolder(
    const GURL& url,
    std::string_view title,
    uint64_t folder) {
  if (!ready())
    return Fail(error());
  if (!url.is_valid())
    return Fail("Enter a valid URL.");
  const auto sidebar = Sidebar();
  if (!sidebar.ok)
    return Fail("This window is still opening. Try again in a moment.");
  const uint64_t space_id = sidebar.current_space.id;
  auto added = service_->AddTemporaryItem(space_id);
  if (!added.ok)
    return Remember(std::move(added));
  const uint64_t item = added.id;
  auto pinned = service_->SetPlacement(
      item, foundation::PlacementKind::Pin, space_id, true, url.spec());
  if (!pinned.ok) {
    service_->LiveTabClosed(item);
    return Remember(std::move(pinned));
  }
  if (!title.empty()) {
    service_->SetTitle(item, title);
  }
  if (folder) {
    auto moved = service_->MovePinToFolder(item, folder, 0);
    if (!moved.ok)
      return Remember(std::move(moved));
  }
  return Remember(Ok(item));
}

void BrowserWorkspaceAdapter::ToggleMute(uint64_t item) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!item) {
    return;
  }
  content::WebContents* page = tabs_ ? LocalPage(*tabs_, item) : nullptr;
  if (!page) {
    page = AnyPage(*profile_, item);
  }
  if (!page) {
    return;
  }
  page->SetAudioMuted(!page->IsAudioMuted());
  changed_.Notify();
}

foundation::MutationResult BrowserWorkspaceAdapter::DuplicateItem(
    uint64_t item) {
  if (!ready()) {
    return Fail(error());
  }
  GURL url;
  if (auto metadata = Metadata(item);
      metadata && metadata->current_url.is_valid()) {
    url = metadata->current_url;
  } else {
    auto state = service_->ExportSnapshot();
    const auto* row = state ? FindItem(*state, item) : nullptr;
    if (row && row->has_url) {
      url = GURL(std::string(row->canonical_url));
    }
  }
  if (!url.is_valid()) {
    return Fail("This tab has no page to duplicate.");
  }
  return OpenInCurrentSpace(url);
}

foundation::MutationResult BrowserWorkspaceAdapter::MoveItemToSpace(
    uint64_t item,
    uint64_t space) {
  if (!ready()) {
    return Fail(error());
  }
  auto state = service_->ExportSnapshot();
  const auto* row = state ? FindItem(*state, item) : nullptr;
  if (!row) {
    return Fail("That tab no longer exists.");
  }
  if (row->placement == foundation::PlacementKind::Temporary) {
    return Remember(service_->SetPlacement(
        item, foundation::PlacementKind::Temporary, space, false, ""));
  }
  if (row->placement == foundation::PlacementKind::Pin) {
    return Remember(service_->SetPlacement(
        item, foundation::PlacementKind::Pin, space, row->has_url,
        std::string_view(row->canonical_url.data(),
                         row->canonical_url.size())));
  }
  return Remember(Fail("Favorites belong to the Profile, not one Space."));
}

foundation::MutationResult BrowserWorkspaceAdapter::MoveItemsToOtherSpace(
    const std::vector<uint64_t>& items,
    WorkspaceService& target,
    uint64_t space) {
  if (!ready()) {
    return Fail(error());
  }
  if (items.empty()) {
    return Fail("Choose a tab or Pin to move.");
  }
  if (target.storage_state() == WorkspaceService::StorageState::kLoading ||
      target.storage_state() == WorkspaceService::StorageState::kLoadError) {
    return Fail("That Profile's workspace is still loading.");
  }
  auto state = service_->ExportSnapshot();
  if (!state) {
    return Fail("Workspace metadata became unavailable during the move.");
  }
  // Read every row before touching either workspace.
  struct Copy {
    uint64_t item;
    foundation::PlacementKind placement;
    std::string url;
    std::string title;
    std::string name;
  };
  std::vector<Copy> copies;
  copies.reserve(items.size());
  for (const uint64_t item : items) {
    const auto* row = FindItem(*state, item);
    if (!row) {
      return Fail("That tab no longer exists.");
    }
    if (row->placement == foundation::PlacementKind::Favorite) {
      return Fail("Favorites belong to the Profile, not one Space.");
    }
    if (!row->has_url) {
      return Fail("That tab has no page to move.");
    }
    const std::string url(row->canonical_url.data(), row->canonical_url.size());
    if (!GURL(url).SchemeIsHTTPOrHTTPS()) {
      return Fail("Only web pages can move to another Profile.");
    }
    std::u16string title =
        base::UTF8ToUTF16(std::string(row->title.data(), row->title.size()));
    if (title.empty()) {
      if (const auto metadata = Metadata(item)) {
        title = metadata->title;
      }
    }
    copies.push_back({item, row->placement, url,
                      base::UTF16ToUTF8(std::move(title)),
                      std::string(row->name)});
  }
  // The other Profile takes a copy; this one keeps every row until all did.
  // One batch notifies the other Profile's windows once, with every copy's
  // page and title in place.
  std::vector<std::pair<uint64_t, bool>> added;
  const auto rollback = [&added, &target] {
    for (const auto& [copy_id, as_pin] : added) {
      auto result = as_pin ? target.RemoveSavedItem(copy_id)
                           : target.LiveTabClosed(copy_id);
      LOG_IF(ERROR, !result.ok) << "Move to Profile rollback failed: "
                                << std::string(result.error);
    }
  };
  {
    WorkspaceService::ScopedBatch batch(target);
    for (const Copy& copy : copies) {
      auto result = target.AddTemporaryItem(space);
      if (result.ok) {
        const uint64_t copy_id = result.id;
        bool as_pin = false;
        result = copy.placement == foundation::PlacementKind::Temporary
                     ? target.SetTemporaryPage(copy_id, copy.url, copy.title)
                     : target.SetPlacement(copy_id,
                                           foundation::PlacementKind::Pin,
                                           space, true, copy.url);
        as_pin = result.ok &&
                 copy.placement != foundation::PlacementKind::Temporary;
        if (as_pin && !copy.title.empty()) {
          result = target.SetTitle(copy_id, copy.title);
        }
        if (result.ok && !copy.name.empty()) {
          result = target.RenameItem(copy_id, copy.name);
        }
        added.emplace_back(copy_id, as_pin);
      }
      if (!result.ok) {
        rollback();
        return Fail("Could not add that tab to the other Profile: " +
                    std::string(result.error));
      }
    }
  }
  if (!target.Save()) {
    WorkspaceService::ScopedBatch batch(target);
    rollback();
    return Fail(
        "Could not save the other Profile. Source tabs and Pins "
        "were kept: " +
        target.storage_error());
  }
  for (const Copy& copy : copies) {
    ForProfile(*profile_).shared_agent_tabs.erase(copy.item);
    auto result = copy.placement == foundation::PlacementKind::Temporary
                      ? service_->LiveTabClosed(copy.item)
                      : service_->RemoveSavedItem(copy.item);
    if (!result.ok) {
      return Fail("Moved the tabs to the other Profile but could not remove "
                  "them here: " +
                  std::string(result.error));
    }
  }
  // The other Profile holds copies now, so this one's pages can close. They
  // close without archiving, since the item already lives in the other
  // Profile.
  for (const Copy& copy : copies) {
    BrowserWorkspaceAdapter* owner = nullptr;
    content::WebContents* page = FindPage(copy.item, &owner);
    if (!page || !owner) {
      continue;
    }
    if (auto* binding = Binding::Get(*page)) {
      binding->SkipArchive();
    }
    Remember(owner->CloseItem(copy.item));
  }
  return Ok();
}
bool BrowserWorkspaceAdapter::NavigatedAway(uint64_t item) const {
  const auto metadata = Metadata(item);
  return ready() && metadata &&
         service_->DiffersFromCanonical(item, metadata->current_url.spec());
}

foundation::MutationResult BrowserWorkspaceAdapter::ResetToSavedUrl(
    uint64_t item) {
  if (!ready())
    return Fail(error());
  auto state = service_->ExportSnapshot();
  const auto* row = state ? FindItem(*state, item) : nullptr;
  if (!row || row->placement == foundation::PlacementKind::Temporary ||
      !row->has_url)
    return Remember(Fail("Only a Pin or Favorite goes back to a saved URL."));
  BrowserWorkspaceAdapter* owner = nullptr;
  if (auto* page = FindPage(item, &owner);
      page && owner == this && NavigatedAway(item)) {
    // Same as a click on a dormant row: the saved URL, as a bookmark opens.
    content::NavigationController::LoadURLParams params(
        GURL(std::string(row->canonical_url)));
    params.transition_type = ui::PAGE_TRANSITION_AUTO_BOOKMARK;
    page->GetController().LoadURLWithParams(params);
  }
  return ActivateItem(item);
}

foundation::MutationResult BrowserWorkspaceAdapter::ReplaceSavedUrl(
    uint64_t item) {
  if (!ready())
    return Fail(error());
  const auto metadata = Metadata(item);
  if (!metadata)
    return Remember(Fail("Open the page first, then replace its saved URL."));
  return Remember(
      service_->SetCanonicalUrl(item, metadata->current_url.spec()));
}

foundation::MutationResult BrowserWorkspaceAdapter::TogglePinsCollapsed() {
  if (!ready())
    return Fail(error());
  const auto sidebar = Sidebar();
  if (!sidebar.ok)
    return Fail(std::string(sidebar.error));
  return Remember(
      service_->SetPinsCollapsed(window_id_, !sidebar.pins_collapsed));
}

foundation::MutationResult BrowserWorkspaceAdapter::ExpandCurrentSplit() {
  tabs::TabInterface* tab = tabs_ ? tabs_->GetActiveTab() : nullptr;
  const auto split = tab ? tab->GetSplit() : std::nullopt;
  split_tabs::SplitTabData* data = split ? tabs_->GetSplitData(*split) : nullptr;
  if (!data)
    return Remember(Fail("Open a split first."));
  const std::vector<tabs::TabInterface*> panes = data->ListTabs();
  const size_t focused = !panes.empty() && panes.front() == tab ? 0 : 1;
  tabs_->UpdateSplitRatio(
      *split,
      foundation::expand_split_ratio(data->visual_data()->split_ratio(),
                                     focused));
  return Ok();
}

void BrowserWorkspaceAdapter::ArmUndoPeek(base::OnceCallback<bool()> on_undo) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (undo_close_) {
    undo_close_->ShowCustom(std::move(on_undo));
  }
}

namespace {

// Reports removal completion, optionally reloads the original site, then dies.
class ClearSiteDataReloader final
    : public content::BrowsingDataRemover::Observer {
 public:
  ClearSiteDataReloader(content::BrowsingDataRemover& remover,
                        content::WebContents& page,
                        BrowserWindowInterface& browser,
                        std::string site,
                        bool cookies,
                        bool reload)
      : page_(page.GetWeakPtr()),
        browser_(browser.GetWeakPtr()),
        origin_(url::Origin::Create(page.GetLastCommittedURL())),
        site_(std::move(site)),
        cookies_(cookies),
        reload_(reload) {
    observation_.Observe(&remover);
  }

  void OnBrowsingDataRemoverDone(uint64_t failed_data_types) override {
    LOG(WARNING) << "myarc-clear-site-data done failed=" << failed_data_types;
    if (browser_ && browser_->GetWindow()) {
      auto* parent = views::Widget::GetWidgetForNativeWindow(
          browser_->GetWindow()->GetNativeWindow());
      if (parent && parent->IsVisible() && !parent->IsClosed()) {
        ToastSpec spec;
        spec.id = "clear_site_data";
        spec.title = base::UTF8ToUTF16(
            failed_data_types ? "Couldn't clear site data for " + site_
                              : std::string(cookies_ ? "Cleared cookies for "
                                                     : "Cleared cache for ") +
                                    site_);
        ShowToast(parent, std::move(spec));
      }
    }
    if (!failed_data_types && reload_ && page_ &&
        origin_ == url::Origin::Create(page_->GetLastCommittedURL())) {
      page_->GetController().Reload(content::ReloadType::NORMAL,
                                    /*check_for_repost=*/true);
    }
    delete this;
  }

 private:
  base::WeakPtr<content::WebContents> page_;
  base::WeakPtr<BrowserWindowInterface> browser_;
  const url::Origin origin_;
  const std::string site_;
  const bool cookies_;
  const bool reload_;
  base::ScopedObservation<content::BrowsingDataRemover,
                          content::BrowsingDataRemover::Observer>
      observation_{this};
};

}  // namespace

foundation::MutationResult BrowserWorkspaceAdapter::ClearSiteDataAndReload(
    bool cookies, bool reload) {
  content::WebContents* page = tabs_ ? tabs_->GetActiveWebContents() : nullptr;
  const GURL url = page ? page->GetLastCommittedURL() : GURL();
  if (!url.SchemeIsHTTPOrHTTPS() || url.host().empty())
    return Remember(Fail("Only a web page's site has cookies and a cache."));
  // Domain cookies span subdomains; the HTTP cache can be scoped to origin.
  // Use the host for cookies on an IP address or a bare name.
  std::string site = net::registry_controlled_domains::GetDomainAndRegistry(
      url, net::registry_controlled_domains::INCLUDE_PRIVATE_REGISTRIES);
  if (site.empty())
    site = url.host();
  auto filter = content::BrowsingDataFilterBuilder::Create(
      content::BrowsingDataFilterBuilder::Mode::kDelete);
  if (cookies) {
    filter->AddRegisterableDomain(site);
  } else {
    filter->AddOrigin(url::Origin::Create(url));
    site = url.host();
  }
  content::BrowsingDataRemover* remover =
      page->GetBrowserContext()->GetBrowsingDataRemover();
  LOG(WARNING) << "myarc-clear-site-data " << (cookies ? "cookies" : "cache")
               << " " << site;
  // The reloader owns itself until the removal reports back.
  auto* reloader = new ClearSiteDataReloader(*remover, *page, *browser_, site,
                                          cookies, reload);
  remover->RemoveWithFilterAndReply(
      base::Time(), base::Time::Max(),
      cookies ? content::BrowsingDataRemover::DATA_TYPE_COOKIES
              : content::BrowsingDataRemover::DATA_TYPE_CACHE,
      content::BrowsingDataRemover::ORIGIN_TYPE_UNPROTECTED_WEB,
      std::move(filter), reloader);
  return Ok();
}

foundation::MutationResult BrowserWorkspaceAdapter::ClearTodayTabs() {
  if (!ready()) {
    return Fail(error());
  }
  const auto sidebar = Sidebar();
  std::vector<uint64_t> ids;
  ids.reserve(sidebar.temporary.size());
  for (const auto& item : sidebar.temporary) {
    ids.push_back(item.id);
  }
  if (ids.empty()) {
    return Ok();
  }
  ShowRowAfterClosing(ids);
  for (const uint64_t id : ids) {
    CloseItem(id);
  }
  return Ok();
}

std::vector<uint64_t> BrowserWorkspaceAdapter::DuplicateTodayTabs() const {
  std::vector<uint64_t> duplicates;
  if (!ready()) {
    return duplicates;
  }
  const auto sidebar = Sidebar();
  std::vector<uint64_t> ids;
  ids.reserve(sidebar.temporary.size());
  for (const auto& item : sidebar.temporary) {
    ids.push_back(item.id);
  }
  if (ids.size() < 2) {
    return duplicates;
  }
  const std::vector<std::string> urls = FolderPageUrls(ids);
  // Each URL keeps its first tab, unless the active tab is a later copy.
  std::map<std::string_view, size_t> kept;
  for (size_t i = 0; i < ids.size() && i < urls.size(); ++i) {
    if (urls[i].empty()) {
      continue;
    }
    const auto [it, inserted] = kept.try_emplace(urls[i], i);
    if (inserted) {
      continue;
    }
    if (ids[i] == sidebar.selected_item_id) {
      duplicates.push_back(ids[it->second]);
      it->second = i;
    } else {
      duplicates.push_back(ids[i]);
    }
  }
  return duplicates;
}

bool BrowserWorkspaceAdapter::HasDuplicateTodayTabs() const {
  return !DuplicateTodayTabs().empty();
}

foundation::MutationResult BrowserWorkspaceAdapter::CloseDuplicateTodayTabs() {
  if (!ready()) {
    return Fail(error());
  }
  const std::vector<uint64_t> ids = DuplicateTodayTabs();
  if (ids.empty()) {
    return Ok();
  }
  ShowRowAfterClosing(ids);
  for (const uint64_t id : ids) {
    CloseItem(id);
  }
  return Ok();
}

foundation::MutationResult BrowserWorkspaceAdapter::TidyTodayTabs() {
  if (!ready()) {
    return Fail(error());
  }
  const auto sidebar = Sidebar();
  std::vector<uint64_t> ids;
  ids.reserve(sidebar.temporary.size());
  for (const auto& item : sidebar.temporary) {
    ids.push_back(item.id);
  }
  if (ids.size() < 2) {
    return Ok();
  }
  const uint64_t space_id = sidebar.current_space.id;
  auto tidy = service_->TidyTodayTabs(space_id, ids, FolderPageUrls(ids));
  if (!tidy.ok) {
    return Remember(
        foundation::MutationResult{false, 0, tidy.error});
  }
  if (tidy.tabs_grouped > 0) {
    SaveFiledTitles(ids);
  }
  if (ui::BaseWindow* window = browser_->GetWindow()) {
    if (views::Widget* parent =
            views::Widget::GetWidgetForNativeWindow(window->GetNativeWindow());
        parent && parent->IsVisible() && !parent->IsClosed() && !closing()) {
      ToastSpec spec;
      spec.id = "tidy_tabs";
      if (tidy.tabs_grouped > 0) {
        const size_t folders = tidy.folders_created + tidy.folders_reused;
        spec.title = base::UTF8ToUTF16(
            "Tidied " + std::to_string(tidy.tabs_grouped) + " tabs into " +
            std::to_string(folders) + (folders == 1 ? " folder" : " folders"));
      } else {
        spec.title = u"No matching Today tabs to tidy";
      }
      spec.duration = base::Seconds(3);
      ShowToast(parent, std::move(spec));
    }
  }
  return Ok();
}

foundation::MutationResult BrowserWorkspaceAdapter::ResetSpaceTabs() {
  if (!ready()) {
    return Fail(error());
  }
  const auto sidebar = Sidebar();
  for (const auto& row : sidebar.pins) {
    if (!row.has_url) {
      continue;
    }
    const GURL canonical(std::string(row.canonical_url));
    BrowserWorkspaceAdapter* owner = nullptr;
    if (auto* page = FindPage(row.id, &owner);
        page && page->GetLastCommittedURL() != canonical) {
      content::NavigationController::LoadURLParams params(canonical);
      params.transition_type = ui::PAGE_TRANSITION_AUTO_BOOKMARK;
      page->GetController().LoadURLWithParams(params);
    }
  }
  return Ok();
}

foundation::MutationResult BrowserWorkspaceAdapter::ResetActiveTab() {
  if (!ready()) {
    return Fail(error());
  }
  const auto sidebar = Sidebar();
  if (sidebar.selected_item_id == 0) {
    return Ok();
  }
  return ResetToSavedUrl(sidebar.selected_item_id);
}

foundation::MutationResult BrowserWorkspaceAdapter::SetAllFoldersOpen(
    bool open) {
  if (!ready()) {
    return Fail(error());
  }
  const auto sidebar = Sidebar();
  for (const auto& folder : sidebar.folders) {
    if (folder.open != open) {
      SetFolderOpen(folder.id, open);
    }
  }
  return Ok();
}

foundation::MutationResult BrowserWorkspaceAdapter::RevealActiveTabFolder() {
  if (!ready()) {
    return Fail(error());
  }
  const auto sidebar = Sidebar();
  if (sidebar.selected_item_id == 0) {
    return Ok();
  }
  if (sidebar.pins_collapsed &&
      std::ranges::any_of(sidebar.pins, [&](const auto& pin) {
        return pin.id == sidebar.selected_item_id;
      })) {
    auto result = Remember(service_->SetPinsCollapsed(window_id_, false));
    if (!result.ok) {
      return result;
    }
  }
  uint64_t holder = 0;
  for (const auto& folder : sidebar.folders) {
    for (const uint64_t item_id : folder.items) {
      if (item_id == sidebar.selected_item_id) {
        holder = folder.id;
        break;
      }
    }
    if (holder) {
      break;
    }
  }
  if (!holder) {
    return Ok();
  }
  // Open the holding folder and every closed ancestor up to top-level.
  std::vector<uint64_t> to_open;
  uint64_t cur = holder;
  size_t guard = 0;
  while (cur && guard++ <= sidebar.folders.size()) {
    const auto it = std::ranges::find(sidebar.folders, cur,
                                      &foundation::FolderRecord::id);
    if (it == sidebar.folders.end()) {
      break;
    }
    if (!it->open) {
      to_open.push_back(it->id);
    }
    cur = it->parent_id;
  }
  for (auto it = to_open.rbegin(); it != to_open.rend(); ++it) {
    auto res = SetFolderOpen(*it, true);
    if (!res.ok) {
      return res;
    }
  }
  return Ok();
}

foundation::MutationResult BrowserWorkspaceAdapter::SetItemUnreadBadgeMode(
    uint64_t item, foundation::UnreadBadgeMode mode) {
  return Remember(ready() ? service_->SetItemUnreadBadgeMode(item, mode)
                          : Fail(error()));
}

foundation::MutationResult BrowserWorkspaceAdapter::RenameItem(
    uint64_t item,
    std::string_view name) {
  return Remember(ready() ? service_->RenameItem(item, name) : Fail(error()));
}
std::vector<std::string> BrowserWorkspaceAdapter::FolderPageUrls(
    const std::vector<uint64_t>& items) const {
  auto state = service_->ExportSnapshot();
  std::vector<std::string> urls;
  urls.reserve(items.size());
  for (const uint64_t item : items) {
    const auto* row = state ? FindItem(*state, item) : nullptr;
    auto* page = tabs_ ? LocalPage(*tabs_, item) : nullptr;
    if (!row || row->placement != foundation::PlacementKind::Temporary) {
      urls.emplace_back();
    } else if (page) {
      urls.push_back(page->GetLastCommittedURL().spec());
    } else if (row->has_url) {
      urls.emplace_back(row->canonical_url);
    } else {
      urls.emplace_back();
    }
  }
  return urls;
}

void BrowserWorkspaceAdapter::SaveFiledTitles(
    const std::vector<uint64_t>& items) {
  // A page pinned after it loaded has no later DidStopLoading.
  for (const uint64_t item : items) {
    if (auto* page = tabs_ ? LocalPage(*tabs_, item) : nullptr) {
      SaveTitle(*profile_, *page, item);
    }
  }
}

foundation::MutationResult BrowserWorkspaceAdapter::NewFolderWithItems(
    std::string_view name,
    const std::vector<uint64_t>& items) {
  if (!ready())
    return Fail(error());
  const auto sidebar = Sidebar();
  if (!sidebar.ok)
    return Fail("This window is still opening. Try again in a moment.");
  auto result = service_->NewFolderWithItems(sidebar.current_space.id, name,
                                             items, FolderPageUrls(items));
  if (result.ok)
    SaveFiledTitles(items);
  return Remember(std::move(result));
}

foundation::MutationResult BrowserWorkspaceAdapter::MoveItemsToFolder(
    uint64_t folder,
    const std::vector<uint64_t>& items) {
  if (!ready())
    return Fail(error());
  auto result =
      service_->MoveItemsToFolder(folder, items, FolderPageUrls(items));
  if (result.ok)
    SaveFiledTitles(items);
  return Remember(std::move(result));
}

foundation::MutationResult BrowserWorkspaceAdapter::MoveItemsToSpace(
    uint64_t space,
    const std::vector<uint64_t>& items) {
  if (!ready())
    return Fail(error());
  return Remember(service_->MoveItemsToSpace(space, items));
}

foundation::MutationResult BrowserWorkspaceAdapter::DropItems(
    const std::vector<uint64_t>& items,
    foundation::PlacementKind placement,
    uint64_t folder,
    size_t index) {
  if (!ready())
    return Fail(error());
  const auto sidebar = Sidebar();
  if (!sidebar.ok)
    return Fail("This window is still opening. Try again in a moment.");
  const bool pins = placement != foundation::PlacementKind::Temporary;
  const auto urls = pins ? FolderPageUrls(items)
                         : std::vector<std::string>(items.size());
  const auto& space = sidebar.current_space;
  const uint64_t owner = placement == foundation::PlacementKind::Favorite
                             ? space.profile_id
                             : space.id;
  auto result = folder ? service_->MoveItemsToFolderAt(folder, index, items, urls)
                       : service_->MoveItemsToPlacement(placement, owner, index,
                                                        items, urls);
  if (result.ok && pins)
    SaveFiledTitles(items);
  return Remember(std::move(result));
}

foundation::MutationResult BrowserWorkspaceAdapter::DropItem(
    uint64_t item,
    foundation::DropTargetKind target,
    uint64_t folder,
    uint64_t before) {
  if (!ready())
    return Fail(error());
  auto state = service_->ExportSnapshot();
  const auto* row = state ? FindItem(*state, item) : nullptr;
  if (!row)
    return Fail("That tab no longer exists.");
  // As in Save: a live Today tab pins the page it shows now. A drop within
  // Today pins nothing, so any page, such as a file:// one, can reorder.
  const bool pins = target != foundation::DropTargetKind::Today;
  auto* page =
      tabs_ && pins && row->placement == foundation::PlacementKind::Temporary
          ? LocalPage(*tabs_, item)
          : nullptr;
  std::string url;
  if (page)
    url = page->GetLastCommittedURL().spec();
  auto result = service_->DropItem(
      window_id_, item, target, folder, before,
      page ? std::optional<std::string_view>(url) : std::nullopt);
  // A page pinned after it loaded has no later DidStopLoading.
  if (result.ok && page && target != foundation::DropTargetKind::Today)
    SaveTitle(*profile_, *page, item);
  return Remember(std::move(result));
}

foundation::MutationResult BrowserWorkspaceAdapter::DropUrl(
    const GURL& url,
    std::u16string_view title,
    foundation::DropTargetKind target,
    uint64_t folder,
    uint64_t before) {
  if (!ready())
    return Fail(error());
  if (!url.is_valid())
    return Fail("Drop a valid link or bookmarklet.");
  auto result = service_->AddPinUrl(window_id_, target, folder, before,
                                    url.spec(), base::UTF16ToUTF8(title));
  if (result.ok) {
    OnServiceChanged();
  }
  return Remember(std::move(result));
}
foundation::MutationResult BrowserWorkspaceAdapter::DeleteFolder(
    uint64_t folder) {
  if (!ready())
    return Fail(error());
  // Unpinning a live Pin keeps its page as a temporary tab, which also takes
  // it out of the folder. Walk the entire descendant subtree first.
  auto state = service_->ExportSnapshot();
  if (!state)
    return Fail(error());
  const auto record = std::ranges::find(state->folders, folder,
                                        &foundation::FolderRecord::id);
  if (record == state->folders.end())
    return Fail("Folder does not exist.");
  std::vector<uint64_t> subtree = {folder};
  for (size_t i = 0; i < subtree.size(); ++i) {
    const uint64_t parent_id = subtree[i];
    for (const auto& candidate : state->folders) {
      if (candidate.parent_id == parent_id &&
          std::ranges::find(subtree, candidate.id) == subtree.end()) {
        subtree.push_back(candidate.id);
      }
    }
  }
  std::vector<std::string> removed_urls;
  for (const uint64_t fid : subtree) {
    const auto it = std::ranges::find(state->folders, fid,
                                      &foundation::FolderRecord::id);
    if (it == state->folders.end()) {
      continue;
    }
    for (const uint64_t item : it->items) {
      if (const auto* row = FindItem(*state, item); row && row->has_url) {
        removed_urls.emplace_back(row->canonical_url);
      }
      if (Count(*profile_, item)) {
        auto result = Unsave(item);
        if (!result.ok)
          return result;
      }
    }
  }
  const bool archive =
      !profile_->GetPrefs()->GetBoolean(prefs::kSavingBrowserHistoryDisabled);
  auto res = Remember(service_->DeleteFolder(folder, archive));
  if (res.ok) {
    PruneSharedAgentTabs(*profile_);
  }
  if (res.ok && !removed_urls.empty()) {
    FeedsService& feeds = FeedsService::ForProfile(*profile_);
    if (!feeds.IsEphemeral()) {
      for (const std::string& url : removed_urls) {
        if (feeds.IsSubscribed(url)) {
          feeds.UnsubscribeByUrl(url);
        }
      }
    }
  }
  return res;
}

foundation::MutationResult BrowserWorkspaceAdapter::OpenInSplitView(
    uint64_t item) {
  if (!ready())
    return Fail(error());
  auto* active = tabs_->GetActiveWebContents();
  const uint64_t active_item = active ? ItemIdForContents(*active) : 0;
  if (!active_item)
    return Fail("Open a tab first, then split it.");
  if (tabs_->GetActiveTab()->IsSplit())
    return Remember(Fail(
        "This tab is already in a split. Separate it first; myArc splits "
        "two tabs."));
  // The parent runs New Split for the active tab itself.
  if (item == active_item)
    return Remember(Fail("Pick another tab to split this one with."));
  base::AutoReset<bool> changing(&changing_, true);
  auto* page = LocalPage(*tabs_, item);
  if (!page) {
    // A dormant Today row opens its remembered page to take the pane.
    auto state = service_->ExportSnapshot();
    const auto* row = state ? FindItem(*state, item) : nullptr;
    if (!row)
      return Remember(Fail("That tab no longer exists."));
    auto opened = OpenDormantPage(*row, &page);
    if (!opened.ok)
      return Remember(std::move(opened));
    PersistBindings();
  }
  if (page->GetBrowserContext() != active->GetBrowserContext())
    return Remember(Fail("Tabs of different Profiles can't share a split."));
  const int index = tabs_->GetIndexOfWebContents(page);
  if (tabs_->GetSplitForTab(index))
    return Remember(Fail("That tab is already in a split. Separate it first."));
  // Rust validates first: both Today tabs of this Space, neither split.
  auto result = service_->CreateSplit(active_item, item);
  if (!result.ok)
    return Remember(std::move(result));
  {
    const auto id = tabs_->AddToNewSplit(
        {tabs_->active_index(), index},
        split_tabs::SplitTabVisualData(split_tabs::SplitTabLayout::kSideBySide),
        split_tabs::SplitTabCreatedSource::kTabContextMenu);
    const auto* data = tabs_->GetSplitData(id);
    const auto panes = data ? data->ListTabs()
                            : std::vector<tabs::TabInterface*>();
    if (panes.size() == 2 && panes[0]->GetContents() != active)
      tabs_->ReverseTabsInSplit(id);
  }
  OnServiceChanged();
  return Remember(Ok(item));
}

foundation::MutationResult BrowserWorkspaceAdapter::OpenFeedSplit(
    content::WebContents& feed,
    content::WebContents& article) {
  if (!ready())
    return Fail(error());
  const int feed_index = tabs_->GetIndexOfWebContents(&feed);
  const int article_index = tabs_->GetIndexOfWebContents(&article);
  if (feed_index == TabStripModel::kNoTab ||
      article_index == TabStripModel::kNoTab)
    return Fail("Both tabs must be open in this window.");
  if (tabs_->GetSplitForTab(feed_index) || tabs_->GetSplitForTab(article_index))
    return Fail("That tab is already in a split. Separate it first.");
  if (tabs_->IsTabPinned(feed_index) != tabs_->IsTabPinned(article_index))
    return Fail("A Favorite can't share a split.");
  // A subscribed feed in the RSS folder splits with its article in the
  // workspace too, so the sidebar shows one row there and a restart brings
  // the pair back. Any other feed, such as one opened in a Today tab of a
  // Space with no RSS folder, pairs in Chromium only. A feed split left over
  // from an article that is gone ends first.
  const uint64_t feed_item = ItemIdForContents(feed);
  const uint64_t article_item = ItemIdForContents(article);
  bool in_workspace = false;
  if (feed_item && article_item) {
    Remember(service_->SeparateSplit(feed_item));
    in_workspace = service_->CreateSplit(feed_item, article_item).ok;
  }
  {
    base::AutoReset<bool> changing(&changing_, true);
    const auto id = tabs_->AddToNewSplit(
        {feed_index, article_index},
        split_tabs::SplitTabVisualData(split_tabs::SplitTabLayout::kSideBySide),
        split_tabs::SplitTabCreatedSource::kTabContextMenu);
    if (!in_workspace)
      feed_splits_.push_back(id);
    const auto* data = tabs_->GetSplitData(id);
    const auto panes = data ? data->ListTabs()
                            : std::vector<tabs::TabInterface*>();
    if (panes.size() == 2 && panes[0]->GetContents() != &feed)
      tabs_->ReverseTabsInSplit(id);
  }
  OnServiceChanged();
  return Ok(ItemIdForContents(article));
}

foundation::MutationResult BrowserWorkspaceAdapter::SeparateSplit(
    uint64_t item) {
  if (!ready())
    return Fail(error());
  if (auto* page = LocalPage(*tabs_, item)) {
    const int index = tabs_->GetIndexOfWebContents(page);
    if (const auto split = tabs_->GetSplitForTab(index)) {
      // OnSplitTabChanged separates the pair in Rust too.
      tabs_->RemoveSplit(*split);
    }
  }
  return Remember(service_->SeparateSplit(item));
}

foundation::MutationResult BrowserWorkspaceAdapter::SwapSplitPanes() {
  if (!ready())
    return Fail(error());
  tabs::TabInterface* tab = tabs_->GetActiveTab();
  const auto split = tab ? tab->GetSplit() : std::nullopt;
  if (!split)
    return Remember(Fail("Open a split first."));
  // Rust first, so the reversed pair SyncSplits sees is the one it keeps.
  if (const uint64_t item = ItemIdForContents(*tab->GetContents()))
    Remember(service_->SwapSplit(item));
  {
    base::AutoReset<bool> changing(&changing_, true);
    tabs_->ReverseTabsInSplit(*split);
  }
  OnServiceChanged();
  return Ok();
}

foundation::MutationResult BrowserWorkspaceAdapter::CreateSplit(
    uint64_t left,
    uint64_t right) {
  if (!ready())
    return Fail(error());
  if (left == right)
    return Remember(Fail("Pick another tab to split this one with."));
  // Check both before showing `left`, so a refused drop changes nothing.
  const auto sidebar = Sidebar();
  if (!sidebar.ok)
    return Fail(std::string(sidebar.error));
  for (const uint64_t item : {left, right}) {
    if (std::find(sidebar.split_candidates.begin(),
                  sidebar.split_candidates.end(),
                  item) == sidebar.split_candidates.end())
      return Remember(
          Fail("Only Today tabs outside a split can join one."));
  }
  auto shown = ActivateItem(left);
  if (!shown.ok)
    return shown;
  return OpenInSplitView(right);
}

std::vector<BrowserWorkspaceAdapter::SplitCandidate>
BrowserWorkspaceAdapter::SplitCandidates() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  std::vector<SplitCandidate> candidates;
  // Not ready(): New Split's own pane is waiting for its binding, and the
  // other tabs are bound already.
  if (!tabs_ || !IsReady(*service_))
    return candidates;
  const auto sidebar = service_->Sidebar(window_id_);
  if (!sidebar.ok)
    return candidates;
  for (const uint64_t id : sidebar.split_candidates) {
    const auto row = std::ranges::find(sidebar.temporary, id,
                                       &foundation::ItemRecord::id);
    if (row == sidebar.temporary.end())
      continue;
    auto* page = LocalPage(*tabs_, id);
    if (page) {
      // The sidebar hides an untouched New Tab page, so it can't be a pane.
      if (!IsUntouchedNewTabPage(*page))
        candidates.push_back({.item = id, .page = page});
      continue;
    }
    // A dormant row, unless its page is open in another window.
    const GURL url(std::string(row->canonical_url));
    if (!row->has_url || !url.SchemeIsHTTPOrHTTPS() ||
        AnyPage(*profile_, id))
      continue;
    std::u16string title = base::UTF8ToUTF16(std::string(
        row->name.empty() ? row->title : row->name));
    candidates.push_back({.item = id, .title = std::move(title), .url = url});
  }
  return candidates;
}

foundation::MutationResult BrowserWorkspaceAdapter::FocusSplitPane(int index) {
  if (!ready())
    return Fail(error());
  auto* tab = tabs_->GetActiveTab();
  const auto split = tab ? tab->GetSplit() : std::nullopt;
  const auto* data = split ? tabs_->GetSplitData(*split) : nullptr;
  if (!data)
    return Fail("The current tab is not in a split.");
  const auto panes = data->ListTabs();
  if (index < 0 || index >= static_cast<int>(panes.size()))
    return Fail("This split has no such pane.");
  const int target = tabs_->GetIndexOfTab(panes[index]);
  if (target != tabs_->active_index())
    tabs_->ActivateTabAt(target);
  panes[index]->GetContents()->Focus();
  return Ok(ItemIdForContents(*panes[index]->GetContents()));
}

BrowserWorkspaceAdapter* BrowserWorkspaceAdapter::ForWindow(
    gfx::NativeWindow window) {
  auto* browser = GlobalBrowserCollection::GetInstance()->FindBrowserWithWindow(window);
  return browser ? ForBrowser(*browser) : nullptr;
}

BrowserWorkspaceAdapter* BrowserWorkspaceAdapter::ForBrowser(
    BrowserWindowInterface& browser) {
  // Never create Profile runtime state for windows without myArc adapters.
  auto* runtime = static_cast<Runtime*>(
      browser.GetProfile()->GetUserData(&kRuntimeKey));
  if (!runtime)
    return nullptr;
  for (const auto& adapter : runtime->adapters) {
    if (adapter->browser_ == &browser)
      return adapter;
  }
  return nullptr;
}

foundation::MutationResult BrowserWorkspaceAdapter::TogglePin() {
  const auto sidebar = Sidebar();
  if (!sidebar.ok)
    return Fail(std::string(sidebar.error));
  const uint64_t item = sidebar.selected_item_id;
  const auto contains = [item](const auto& rows) {
    return item && std::ranges::any_of(
                       rows, [item](const auto& row) { return row.id == item; });
  };
  if (contains(sidebar.temporary))
    return Pin(item);
  if (contains(sidebar.pins))
    return Unsave(item);
  return Remember(Fail(contains(sidebar.favorites)
                           ? "Favorites stay saved. Use Remove from Profile "
                             "Favorites to unpin."
                           : "Select a page in this Space to pin it."));
}

namespace {

// Resolves a keyboard index or step against `count` rows. Returns -1 when
// there is nothing to select.
int ResolveRow(int count, int current, int index, int delta) {
  if (count == 0)
    return -1;
  if (delta == 0)
    return index < 0 ? count - 1 : (index < count ? index : -1);
  if (current < 0)
    return delta > 0 ? 0 : count - 1;
  return ((current + delta) % count + count) % count;
}

// The Spaces that Ctrl-number and Space cycling reach: all but the agent
// Space, which only a click or the command bar selects.
std::vector<uint64_t> KeyboardSpaces(const foundation::SidebarResult& sidebar) {
  std::vector<uint64_t> ids;
  for (const auto& space : sidebar.spaces) {
    if (!space.agent) {
      ids.push_back(space.id);
    }
  }
  return ids;
}

}  // namespace

foundation::MutationResult BrowserWorkspaceAdapter::SelectSpaceAt(int index) {
  const auto sidebar = Sidebar();
  if (!sidebar.ok)
    return Fail(std::string(sidebar.error));
  const auto spaces = KeyboardSpaces(sidebar);
  const int row = ResolveRow(static_cast<int>(spaces.size()), -1, index, 0);
  if (row < 0 || spaces[row] == sidebar.current_space.id)
    return Ok(sidebar.current_space.id);
  return SelectSpace(spaces[row]);
}

foundation::MutationResult BrowserWorkspaceAdapter::StepSpace(int delta) {
  const auto sidebar = Sidebar();
  if (!sidebar.ok)
    return Fail(std::string(sidebar.error));
  const auto spaces = KeyboardSpaces(sidebar);
  const auto it = std::ranges::find(spaces, sidebar.current_space.id);
  const int current =
      it == spaces.end() ? -1 : static_cast<int>(it - spaces.begin());
  const int row =
      ResolveRow(static_cast<int>(spaces.size()), current, 0, delta);
  if (row < 0 || row == current)
    return Ok(sidebar.current_space.id);
  return SelectSpace(spaces[row]);
}

foundation::MutationResult BrowserWorkspaceAdapter::ActivateSidebarItemAt(
    int index) {
  return StepOrSelectItem(index, 0);
}

foundation::MutationResult BrowserWorkspaceAdapter::StepSidebarItem(
    int delta) {
  return StepOrSelectItem(0, delta);
}

foundation::MutationResult BrowserWorkspaceAdapter::StepOrSelectItem(
    int index,
    int delta) {
  const auto sidebar = Sidebar();
  if (!sidebar.ok)
    return Fail(std::string(sidebar.error));
  const auto& order = sidebar.row_order;
  const auto it = std::ranges::find(order, sidebar.selected_item_id);
  const int current =
      it == order.end() ? -1 : static_cast<int>(it - order.begin());
  const int row = ResolveRow(static_cast<int>(order.size()), current, index,
                             delta);
  if (row < 0 || row == current)
    return Ok(sidebar.selected_item_id);
  return ActivateItem(order[row]);
}

void BrowserWorkspaceAdapter::TouchRecent(uint64_t item) {
  if (!cycling_ && item)
    foundation::touch_recent_tab(*recent_, item);
}

void BrowserWorkspaceAdapter::RemoveRecent(uint64_t item) {
  if (item) {
    if (cycling_ && std::ranges::contains(cycle_items_, item))
      CancelRecentTabCycle();
    foundation::remove_recent_tab(*recent_, item);
  }
}

void BrowserWorkspaceAdapter::RemoveRecentIfNoLocalPage(uint64_t item) {
  if (!tabs_ || !LocalPage(*tabs_, item))
    RemoveRecent(item);
}

bool BrowserWorkspaceAdapter::IsShowingItem(uint64_t item) const {
  if (!ready() || !item)
    return false;
  const auto sidebar = Sidebar();
  return sidebar.ok && sidebar.selected_item_id == item;
}

uint64_t BrowserWorkspaceAdapter::LatestRecentLiveItem(
    const foundation::SidebarResult& sidebar,
    const std::vector<uint64_t>& exclude) const {
  if (!tabs_)
    return 0;
  std::vector<uint64_t> candidates;
  for (const auto* section :
       {&sidebar.favorites, &sidebar.pins, &sidebar.temporary}) {
    for (const auto& row : *section) {
      if (std::ranges::contains(exclude, row.id))
        continue;
      if (LocalPage(*tabs_, row.id))
        candidates.push_back(row.id);
    }
  }
  if (candidates.empty())
    return 0;
  return foundation::latest_recent_tab(
      *recent_,
      rust::Slice<const uint64_t>(candidates.data(), candidates.size()));
}

void BrowserWorkspaceAdapter::SelectRecentLiveItem(uint64_t closed_item) {
  if (!ready())
    return;
  const auto sidebar = Sidebar();
  if (!sidebar.ok)
    return;
  if (closed_item == 0) {
    if (sidebar.selected_item_id != 0)
      return;
    if (const uint64_t next = LatestRecentLiveItem(sidebar))
      Remember(service_->SelectItem(window_id_, next));
    return;
  }
  if (sidebar.selected_item_id != closed_item ||
      (tabs_ && LocalPage(*tabs_, closed_item))) {
    return;
  }
  if (const uint64_t next = LatestRecentLiveItem(sidebar, {closed_item}))
    Remember(service_->SelectItem(window_id_, next));
}

std::vector<TabSwitcherItem> BrowserWorkspaceAdapter::BuildTabSwitcherItems(
    const foundation::SidebarResult& sidebar,
    const std::vector<uint64_t>& ids) const {
  std::vector<TabSwitcherItem> items;
  items.reserve(ids.size());
  auto find_record =
      [&](uint64_t id) -> const foundation::ItemRecord* {
    for (const auto* section :
         {&sidebar.favorites, &sidebar.pins, &sidebar.temporary}) {
      for (const auto& row : *section) {
        if (row.id == id)
          return &row;
      }
    }
    return nullptr;
  };
  for (uint64_t id : ids) {
    TabSwitcherItem entry;
    entry.id = id;
    const foundation::ItemRecord* record = find_record(id);
    if (auto meta = Metadata(id)) {
      entry.title = std::move(meta->title);
      entry.icon = std::move(meta->icon);
    }
    if (entry.title.empty() && record) {
      entry.title = base::UTF8ToUTF16(std::string(record->title));
      if (entry.title.empty()) {
        const GURL url(std::string(record->canonical_url));
        if (url.is_valid() && !url.host().empty()) {
          entry.title = base::UTF8ToUTF16(url.host());
        } else if (!record->canonical_url.empty()) {
          entry.title = base::UTF8ToUTF16(std::string(record->canonical_url));
        }
      }
    }
    if (entry.icon.IsEmpty() && record) {
      entry.icon = SavedIcon(*record);
    }
    items.push_back(std::move(entry));
  }
  return items;
}

foundation::MutationResult BrowserWorkspaceAdapter::CycleRecentTab(
    int step,
    bool watch_release) {
  const auto sidebar = Sidebar();
  if (!sidebar.ok)
    return Fail(std::string(sidebar.error));

  const bool opening = !cycling_;
  if (opening) {
    // A row can show without a touch, for example after a Space switch, so the
    // shown one leads a new cycle.
    TouchRecent(sidebar.selected_item_id);
    const auto recent_ids = foundation::recent_tabs_in(
        *recent_, rust::Slice<const uint64_t>(sidebar.row_order.data(),
                                              sidebar.row_order.size()));
    if (recent_ids.size() < 2)
      return Ok(sidebar.selected_item_id);
    cycle_items_.assign(recent_ids.begin(), recent_ids.end());
  }

  const uint64_t target = foundation::cycle_recent_tab(
      *recent_,
      rust::Slice<const uint64_t>(cycle_items_.data(), cycle_items_.size()),
      step);
  if (!target) {
    CancelRecentTabCycle();
    return Ok(sidebar.selected_item_id);
  }

  cycling_ = true;
  pending_cycle_target_ = target;

  if (!tab_switcher_) {
    tab_switcher_ = std::make_unique<TabSwitcherOverlay>();
  }

  if (opening) {
    views::Widget* parent =
        browser_ && browser_->GetWindow()
            ? views::Widget::GetWidgetForNativeWindow(
                  browser_->GetWindow()->GetNativeWindow())
            : nullptr;
    if (parent && !parent->IsClosed()) {
      TabSwitcherOverlay::Callbacks callbacks;
      callbacks.on_commit = base::BindRepeating(
          &BrowserWorkspaceAdapter::CommitRecentTabCycle,
          weak_factory_.GetWeakPtr());
      callbacks.on_cancel = base::BindRepeating(
          &BrowserWorkspaceAdapter::CancelRecentTabCycle,
          weak_factory_.GetWeakPtr());
      tab_switcher_->Show(parent, BuildTabSwitcherItems(sidebar, cycle_items_),
                          target, watch_release, std::move(callbacks));
    }
  } else {
    tab_switcher_->SetHighlighted(target);
  }

#if BUILDFLAG(IS_MAC)
  if (watch_release && !ctrl_release_timer_.IsRunning()) {
    // Unretained: the timer is a member, so it stops with this adapter.
    ctrl_release_timer_.Start(
        FROM_HERE, base::Milliseconds(30),
        base::BindRepeating(
            [](BrowserWorkspaceAdapter* adapter) {
              if (!IsControlKeyDown())
                adapter->EndRecentTabCycle();
            },
            base::Unretained(this)));
  }
#endif
  return Ok(target);
}

void BrowserWorkspaceAdapter::EndRecentTabCycle() {
  if (!cycling_) {
    ctrl_release_timer_.Stop();
    return;
  }
  CommitRecentTabCycle(pending_cycle_target_);
}

void BrowserWorkspaceAdapter::CommitRecentTabCycle(uint64_t target) {
  ctrl_release_timer_.Stop();
  if (!cycling_)
    return;
  cycling_ = false;
  pending_cycle_target_ = 0;
  cycle_items_.clear();
  if (tab_switcher_)
    tab_switcher_->Dismiss();
  if (target) {
    auto result = ActivateItem(target);
    if (result.ok) {
      TouchRecent(target);
      return;
    }
  }
  const auto sidebar = Sidebar();
  if (sidebar.ok)
    TouchRecent(sidebar.selected_item_id);
}

void BrowserWorkspaceAdapter::CancelRecentTabCycle() {
  ctrl_release_timer_.Stop();
  if (!cycling_)
    return;
  cycling_ = false;
  pending_cycle_target_ = 0;
  cycle_items_.clear();
  foundation::reset_recent_tab_cycle(*recent_);
  if (tab_switcher_)
    tab_switcher_->Dismiss();
}

bool BrowserWorkspaceAdapter::HasUnreadNotification(const GURL& url) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!url.SchemeIsHTTPOrHTTPS()) {
    return false;
  }
  return ForProfile(*profile_).notified_origins.contains(
      url::Origin::Create(url));
}

uint32_t BrowserWorkspaceAdapter::DomUnreadCount(uint64_t item_id) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  const auto& counts = ForProfile(*profile_).dom_unread_counts;
  const auto it = counts.find(item_id);
  return it != counts.end() ? it->second : 0;
}

bool BrowserWorkspaceAdapter::IsViewingUrlOrigin(const GURL& url) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!tabs_ || !url.SchemeIsHTTPOrHTTPS()) {
    return false;
  }
  auto* contents = tabs_->GetActiveWebContents();
  if (!contents) {
    return false;
  }
  const GURL& active = contents->GetLastCommittedURL();
  return active.SchemeIsHTTPOrHTTPS() &&
         url::Origin::Create(active) == url::Origin::Create(url);
}

void BrowserWorkspaceAdapter::ScheduleWarmFavorites() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  auto& runtime = ForProfile(*profile_);
  if (runtime.favorites_warm_scheduled || !runtime.complete || closing() ||
      runtime.shutting_down || browser_shutdown::IsTryingToQuit() ||
      profile_->IsOffTheRecord() ||
      IsAgentProfileDir(profile_->GetBaseName().AsUTF8Unsafe())) {
    return;
  }
  runtime.favorites_warm_scheduled = true;
  warm_favorites_timer_.Start(
      FROM_HERE, base::Seconds(1),
      base::BindOnce(&BrowserWorkspaceAdapter::WarmNextFavorite,
                     weak_factory_.GetWeakPtr()));
}

void BrowserWorkspaceAdapter::OnWarmedFavoriteLoaded() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  warm_favorites_timer_.Start(
      FROM_HERE, base::Milliseconds(150),
      base::BindOnce(&BrowserWorkspaceAdapter::WarmNextFavorite,
                     weak_factory_.GetWeakPtr()));
}

void BrowserWorkspaceAdapter::WarmNextFavorite() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  auto& runtime = ForProfile(*profile_);
  if (!ready() || closing() || runtime.shutting_down ||
      browser_shutdown::IsTryingToQuit() || changing_) {
    return;
  }
  runtime.warming_favorite_id = 0;
  const auto sidebar = Sidebar();
  if (!sidebar.ok) {
    return;
  }
  for (const auto& fav : sidebar.favorites) {
    if (runtime.warmed_favorites.contains(fav.id)) {
      continue;
    }
    runtime.warmed_favorites.insert(fav.id);
    if (!fav.has_url || AnyPage(*profile_, fav.id)) {
      continue;
    }
    const GURL url(std::string(fav.canonical_url));
    if (!url.is_valid() || !url.SchemeIsHTTPOrHTTPS()) {
      continue;
    }
    content::WebContents* page = nullptr;
    {
      base::AutoReset<bool> changing(&changing_, true);
      OpenDormantPage(fav, &page);
    }
    if (page) {
      runtime.warming_favorite_id = fav.id;
      OnServiceChanged();
      // Move on if this Favorite never finishes loading within 8s.
      warm_favorites_timer_.Start(
          FROM_HERE, base::Seconds(8),
          base::BindOnce(&BrowserWorkspaceAdapter::WarmNextFavorite,
                         weak_factory_.GetWeakPtr()));
    } else {
      warm_favorites_timer_.Start(
          FROM_HERE, base::Milliseconds(150),
          base::BindOnce(&BrowserWorkspaceAdapter::WarmNextFavorite,
                         weak_factory_.GetWeakPtr()));
    }
    return;
  }
}

void BrowserWorkspaceAdapter::RefreshNotificationBadges() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  OnServiceChanged();
}

void BrowserWorkspaceAdapter::OnWindowDidBecomeActive(BrowserWindowInterface*) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!tabs_) {
    return;
  }
  ClearUnreadNotificationForContents(tabs_->GetActiveWebContents(),
                                     /*notify=*/true);
}

void BrowserWorkspaceAdapter::ClearUnreadNotificationForContents(
    content::WebContents* contents,
    bool notify) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!contents) {
    return;
  }
  auto& runtime = ForProfile(*profile_);
  if (runtime.notified_origins.empty()) {
    return;
  }
  bool erased = false;
  const GURL& live_url = contents->GetLastCommittedURL();
  if (live_url.SchemeIsHTTPOrHTTPS()) {
    erased |= runtime.notified_origins.erase(url::Origin::Create(live_url)) > 0;
  }
  if (auto* binding = Binding::Get(*contents);
      binding && binding->item() && service_) {
    if (auto state = service_->ExportSnapshot()) {
      if (const auto* row = FindItem(*state, binding->item())) {
        const GURL saved(std::string(row->canonical_url));
        if (saved.SchemeIsHTTPOrHTTPS()) {
          erased |=
              runtime.notified_origins.erase(url::Origin::Create(saved)) > 0;
        }
      }
    }
  }
  if (erased && notify) {
    const auto adapters = runtime.adapters;
    for (const auto& adapter : adapters) {
      adapter->RefreshNotificationBadges();
    }
  }
}

// static
bool BrowserWorkspaceAdapter::IsHiddenNewTab(content::WebContents& page) {
  return IsUntouchedNewTabPage(page);
}

bool BrowserWorkspaceAdapter::IsWindowClosing() const {
  if (!tabs_) {
    return false;
  }
#if !BUILDFLAG(IS_MAC)
  // Pages with unload handlers can go before the strip closes as a whole.
  if (browser_->capabilities()->IsAttemptingToCloseBrowser()) {
    return true;
  }
#endif
  return tabs_->closing_all() || browser_->IsDeleteScheduled();
}

void BrowserWorkspaceAdapter::OnTabStripModelChanged(
    TabStripModel*,
    const TabStripModelChange& change,
    const TabStripSelectionChange& selection) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (mini_player_) {
    mini_player_->TabsChanged(change);
  }
  if (IsAgentProfileDir(profile_->GetBaseName().AsUTF8Unsafe())) {
    if (change.type() == TabStripModelChange::kInserted) {
      for (const auto& entry : change.GetInsert()->contents) {
        if (entry.contents) {
          EnsureControlPageObserver(*entry.contents);
        }
      }
    } else if (change.type() == TabStripModelChange::kReplaced) {
      if (auto* replacement = change.GetReplace()->new_contents.get()) {
        EnsureControlPageObserver(*replacement);
      }
    }
  }
  if (change.type() == TabStripModelChange::kReplaced) {
    const auto* replace = change.GetReplace();
    if (auto* binding = Binding::Get(*replace->old_contents)) {
      Remember(Binding::Set(*replace->new_contents, binding->item(),
                            binding->space(), binding->legacy()));
      if (bound_)
        PersistBindings();
    }
  }
  // Observers hear of a removal before its contents is destroyed.
  bool deleting_tab = false;
  if (change.type() == TabStripModelChange::kRemoved) {
    const bool closing_window = IsWindowClosing();
#if BUILDFLAG(IS_MAC)
    // myArc keeps running without windows, and Quit is a separate path.
    const bool keep_items = false;
#else
    // Closing the last window ends the session, as Quit does. SessionService
    // keeps that window's tabs for the next start, so their items stay too.
    const bool keep_items =
        closing_window && !profile_->IsOffTheRecord() &&
        std::ranges::none_of(
            ForProfile(*profile_).adapters, [this](const auto& adapter) {
              return adapter != this && adapter->tabs_ &&
                     !adapter->IsWindowClosing();
            });
#endif
    // Undo close: the newest tab the user closed into Recently Closed. Bulk
    // and automatic closes (Clear Today, Auto Archive, a deleted Space) make
    // no historical entry, so they show no toast.
    std::optional<SessionID> closed_entry;
    for (const auto& removed : change.GetRemove()->contents) {
      auto* binding =
          removed.contents ? Binding::Get(*removed.contents) : nullptr;
      if (binding && binding->item())
        RemoveRecent(binding->item());
      if (removed.tab_detach_reason ==
          tabs::TabInterface::DetachReason::kDelete) {
        deleting_tab = true;
        if (binding && closing_window)
          binding->SkipArchive();
        if (binding && keep_items)
          binding->KeepItem();
        if (removed.session_id && !closing_window)
          closed_entry = removed.session_id;
      }
    }
    if (closed_entry && ready() && !closing() &&
        !ForProfile(*profile_).shutting_down &&
        !browser_shutdown::IsTryingToQuit()) {
      const auto sidebar = Sidebar();
      const bool was_last_tab =
          sidebar.ok && LatestRecentLiveItem(sidebar) == 0;
      undo_close_->Show(*closed_entry, /*show_toast=*/was_last_tab);
    }
  }
  // Navigate binds only navigated_or_inserted_contents after it returns.
  // Never assign its pending identity by scanning unrelated unbound tabs.
  bindings_dirty_ = true;
  if (change.type() == TabStripModelChange::kInserted && !changing_)
    bound_ = false;
  if (!changing_ && selection.active_tab_changed() && selection.new_contents &&
      (change.type() == TabStripModelChange::kInserted ||
       change.type() == TabStripModelChange::kSelectionOnly)) {
    if (ready()) {
      if (auto* binding = Binding::Get(*selection.new_contents);
          binding && binding->item()) {
        auto revealed = service_->RevealItem(window_id_, binding->item());
        // Activation is a view of the new tab and the end of one of the tab
        // just left: record both now rather than at the next pass.
        if (revealed.ok) {
          TouchRecent(binding->item());
          std::vector<uint64_t> viewed = {binding->item()};
          if (selection.old_contents) {
            if (const uint64_t left = ItemIdForContents(*selection.old_contents))
              viewed.push_back(left);
          }
          service_->AutoArchive(viewed, {}, {});
        }
        Remember(std::move(revealed));
      }
    } else if ((ForProfile(*profile_).complete || window_id_) &&
               !SessionRestore::IsRestoring(profile_)) {
      // A link from another app briefly starts a new startup pass, so a window
      // that is already bound reveals its new tab without waiting for it.
      reveal_active_ = true;
    }
  }
  if (selection.active_tab_changed() && selection.old_contents) {
    if (auto* binding = Binding::Get(*selection.old_contents);
        binding && binding->item()) {
      MaybePollDomUnread(*profile_, *selection.old_contents, binding->item());
    }
  }
  if (selection.active_tab_changed() && selection.new_contents) {
    ClearUnreadNotificationForContents(selection.new_contents,
                                       /*notify=*/false);
  }
  base::AutoReset<bool> closing(&closing_in_progress_, deleting_tab);
  for (const auto& adapter : ForProfile(*profile_).adapters)
    adapter->OnServiceChanged();
}

void BrowserWorkspaceAdapter::OnTabPinnedStateChanged(tabs::TabInterface*,
                                                      int index) {
  if (changing_ || !ready())
    return;
  auto* binding = Binding::Get(*tabs_->GetWebContentsAt(index));
  if (!binding)
    return;
  if (!binding->item())
    return;
  auto state = service_->ExportSnapshot();
  const auto* row = state ? FindItem(*state, binding->item()) : nullptr;
  if (!row)
    return;
  if (tabs_->IsTabPinned(index)) {
    // Native true is explicit Favorite adoption. Unsupported new pin requests
    // report failure and mirror Rust; existing unresolved legacy pins are kept.
    Remember(Favorite(binding->item()));
  } else if (row->placement == foundation::PlacementKind::Favorite) {
    // Extensions and drag operations call SetTabPinned too. Saved data may
    // only be removed through the explicit Unsave command.
    Remember(
        Fail("Favorite retained. Use explicit sidebar Unsave to remove "
             "saved data."));
  } else {
    binding->Adopted();
    Remember(Ok(binding->item()));
  }
  bindings_dirty_ = true;
  OnServiceChanged();
}

void BrowserWorkspaceAdapter::OnTabChangedAt(tabs::TabInterface* tab,
                                             TabChangeType type) {
  // Loading-only changes matter only when a load starts or stops: the sidebar
  // marks a loading page's title. Other loading ticks change nothing shown.
  if (type == TabChangeType::kLoadingOnly && tab && tab->GetContents()) {
    content::WebContents& page = *tab->GetContents();
    if (const uint64_t item = ItemIdForContents(page)) {
      const std::pair state(reinterpret_cast<uintptr_t>(&page),
                            page.IsLoading());
      const auto [last, added] = item_loading_.try_emplace(item, state);
      if (!added && last->second == state)
        return;
      last->second = state;
    }
  }
  for (const auto& adapter : ForProfile(*profile_).adapters)
    adapter->OnServiceChanged();
}

void BrowserWorkspaceAdapter::OnSplitTabChanged(const SplitTabChange& change) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // A closing window keeps its splits for session restore, and so does the
  // workspace.
  if (change.type == SplitTabChange::Type::kRemoved && ready() && tabs_ &&
      !tabs_->closing_all() && !browser_->IsDeleteScheduled() &&
      !ForProfile(*profile_).shutting_down &&
      !browser_shutdown::IsTryingToQuit()) {
    for (const auto& [tab, index] : change.GetRemovedChange()->tabs()) {
      // A feed beside a closed post is back in view alone.
      if (tab && tab->GetContents()) {
        if (auto* feed = FeedTabHelper::FromWebContents(tab->GetContents()))
          feed->PostPaneClosed();
      }
      if (const uint64_t item =
              tab ? ItemIdForContents(*tab->GetContents()) : 0) {
        Remember(service_->SeparateSplit(item));
      }
    }
  }
  bindings_dirty_ = true;
  OnServiceChanged();
}

void BrowserWorkspaceAdapter::OnTabStripModelDestroyed(TabStripModel*) {
  mini_player_.reset();
  tabs_ = nullptr;
  bound_ = false;
  OnServiceChanged();
}

}  // namespace myarc
