#ifndef MYARC_SIDEBAR_VIEW_H_
#define MYARC_SIDEBAR_VIEW_H_

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include "base/functional/callback.h"
#include "base/files/file_path.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "base/sequence_checker.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "myarc/create_space_panel.h"
#include "myarc/folder_popover.h"
#include "myarc/mini_player.h"
#include "myarc/space_icon_catalog.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/base/models/image_model.h"
#include "ui/gfx/animation/linear_animation.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/point_f.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/image/image_skia.h"
#include "ui/menus/simple_menu_model.h"
#include "ui/views/animation/animation_delegate_views.h"
#include "ui/views/context_menu_controller.h"
#include "ui/views/view.h"
#include "ui/views/view_tracker.h"
#include "url/gurl.h"

namespace ui {
class Event;
class EventHandler;
}  // namespace ui

namespace views {
class BubbleDialogDelegate;
class MdTextButton;
class MenuRunner;
class ScrollView;
}  // namespace views

namespace myarc::foundation {
enum class DropTargetKind : std::uint8_t;
enum class PlacementKind : std::uint8_t;
enum class UnreadBadgeMode : std::uint8_t;
struct FolderRecord;
struct ItemRecord;
struct SidebarResult;
}  // namespace myarc::foundation

namespace myarc {

class SidebarPreviewPopover;

// The New Tab row's label, which an empty page's row shows too.
inline constexpr char16_t kNewTabLabel[] = u"New Tab";

class CreateButton;
class CreateMenu;
class DownloadsStack;
class MiniPlayerView;
class FooterTooltip;
class LibraryView;
class SpaceRows;

// Presentation only, on the UI sequence. Delegate outlives this view. The
// parent owns Profile/window scope, Rust mutations, browser tabs, dialogs and
// failures.
class SidebarView final : public views::View,
                          public views::AnimationDelegateViews,
                          public views::ContextMenuController,
                          public ui::SimpleMenuModel::Delegate,
                          private FolderPopover::Delegate {
  METADATA_HEADER(SidebarView, views::View)

 public:
  enum class StorageRetry { kNone, kLoad, kSave };
  // The whole-sidebar states: placeholder rows, a card with the load failure
  // (and Retry when the parent supports one), or nothing for a closing window.
  enum class Unavailable { kLoading, kLoadFailed, kClosing };

  // A post under a feed's row while its Live Folder is open.
  struct FeedEntryPresentation {
    std::string id;  // The feed's own ID for the post.
    std::u16string title;
    GURL url;
    bool unread = false;
    bool operator==(const FeedEntryPresentation&) const = default;
  };

  struct ItemPresentation {
    std::u16string title;
    ui::ImageModel icon;  // Parent supplies a favicon, preferably 16 or 20 DIP.
    GURL current_url;     // Live page URL when loaded; empty for dormant rows.
    bool is_live = false;
    bool audible = false;
    bool muted = false;
    // A Pin's or Favorite's live page has left its saved URL (BC-003).
    bool navigated_away = false;
    // Unread items of the feed a row in the RSS folder subscribes to.
    uint32_t unread_count = 0;
    // Whether a subscribed feed's Live Folder is open, or nullopt for any
    // other row, and its latest posts while it is.
    std::optional<bool> feed_open;
    std::vector<FeedEntryPresentation> feed_entries;
    // Live Favorite title before applying a saved name or navigation prefix.
    std::u16string favorite_title;
    // Unread Web Notification from this Favorite's origin while in background.
    bool has_notification = false;
    // Unread count read from the live DOM for sites without title counts (e.g. HEY).
    uint32_t dom_unread_count = 0;
    // Explicitly shared with external agents for this browser session.
    bool shared_with_agent = false;
    bool operator==(const ItemPresentation&) const = default;
  };

  // Arc's Library rail, top to bottom.
  enum class LibrarySection { kMedia, kDownloads, kSpaces, kBoosts, kArchive };

  struct DownloadPresentation {
    uint32_t id = 0;
    std::u16string name;
    std::u16string detail;  // Source host, or why it can't be opened.
    bool complete = false;  // Finished and still on disk.
    base::Time time;        // When it finished, or started if it hasn't.
    ui::ImageModel icon;    // The file type's icon once loaded, or empty.
    bool operator==(const DownloadPresentation&) const = default;
  };

  struct ArchivedTabPresentation {
    uint64_t id = 0;        // Rust archive ID.
    uint64_t space_id = 0;  // Owning Space ID, or 0 once deleted.
    std::u16string title;
    std::u16string url;    // Display form, without the scheme.
    std::u16string space;  // Owning Space's name; empty once it is deleted.
    ui::ImageModel icon;   // Cached favicon, or empty.
    base::Time archived;
    bool operator==(const ArchivedTabPresentation&) const = default;
  };

  struct BoostPresentation {
    uint64_t id = 0;       // Rust Boost ID.
    std::u16string name;   // e.g. "My Boost"
    std::u16string host;   // Display host, e.g. "fly.io", "www.npmjs.com"
    std::string origin;    // Primary canonical origin, e.g. "https://fly.io"
    ui::ImageModel icon;   // Cached favicon, or empty.
    bool enabled = true;
    bool operator==(const BoostPresentation&) const = default;
  };

  struct MediaItemPresentation {
    uint64_t id = 0;
    std::u16string filename;
    base::FilePath path;
    base::Time modified;
    bool is_video = false;
    ui::ImageModel thumbnail;
    bool operator==(const MediaItemPresentation&) const = default;
  };

  // A Space's card in the Library, with its Pins in sidebar order.
  struct LibraryPin {
    uint64_t id = 0;  // Rust item ID.
    std::u16string title;
    ui::ImageModel icon;  // Favicon, or empty.
    bool operator==(const LibraryPin&) const = default;
  };
  struct LibrarySpace {
    uint64_t id = 0;
    std::u16string name;
    SpaceIconChoice icon;
    bool agent = false;
    std::vector<LibraryPin> pins;
    bool operator==(const LibrarySpace&) const = default;
  };

  // A Space as the footer and title show it.
  struct SpaceEntry {
    uint64_t id = 0;
    std::u16string name;
    SpaceIconChoice icon;
    // The Profile's agent Space, shown after the others in the footer.
    bool agent = false;
    bool operator==(const SpaceEntry&) const = default;
  };

  // A Space in another Profile, from the Spaces index, as the footer shows it
  // after a divider.
  struct OtherSpaceEntry {
    std::string profile_dir;  // The Profile's directory name.
    uint64_t space_id = 0;    // That Profile's Rust ID.
    std::u16string name;
    std::u16string profile_name;
    SpaceIconChoice icon;
    bool agent = false;
    int shortcut_number = 0;  // 1..9 in global Ctrl+number order, or 0.
    size_t order = 0;         // Its place among its Profile's Spaces.
    bool operator==(const OtherSpaceEntry&) const = default;
  };

  // An open Little Arc window as the Little Arc group lists it, most recently
  // used first.
  struct LittleArcEntry {
    uint64_t id = 0;        // Names the window for the Delegate's calls.
    std::u16string title;   // The page's title, or a label of its URL.
    GURL url;               // Copy URL writes this.
    ui::ImageModel icon;    // Favicon, or empty until the page has one.
    // The owning Profile's name, empty for this window's Profile.
    std::u16string profile_name;
    // The Profile whose current Space promoting it opens into: its own, or
    // this window's across Profiles.
    std::string target_profile_dir;
    bool operator==(const LittleArcEntry&) const = default;
  };

  // A Space menu command, for a Space the window may not show yet.
  enum class SpaceCommand {
    kChangeIcon,
    kRename,
    kEditTheme,
    kExport,
    kManageSpaces,
    kDelete,
  };

  class Delegate {
   public:
    virtual ~Delegate() = default;
    // Lookup only: never open a page or fetch a favicon while rendering.
    virtual ItemPresentation GetItemPresentation(
        const foundation::ItemRecord& item) const = 0;
    // IDs are Rust IDs in this view's parent-owned window, not native tab IDs.
    // Resolve the saved canonical URL in the controller for dormant items.
    virtual void ActivateItem(uint64_t item_id) = 0;
    virtual bool OpenItemInLittleArc(const GURL& url) = 0;
    virtual void CloseLiveItem(uint64_t item_id) = 0;
    // Before closing several rows together, shows the row closing the one on
    // screen alone would show next, when it is among them.
    virtual void ShowRowAfterClosing(const std::vector<uint64_t>& item_ids) = 0;
    // Parent resolves the canonical URL and reports errors. Unsave is explicit
    // removal of saved data, distinct from closing a live page.
    virtual void PinItem(uint64_t item_id) = 0;
    virtual void FavoriteItem(uint64_t item_id) = 0;
    // Promotes if needed, then places `item_id` before `before_id` (0 = end).
    // Returns false when the workspace rejected the change.
    virtual bool DropFavorite(uint64_t item_id, uint64_t before_id) = 0;
    virtual void UnsaveItem(uint64_t item_id) = 0;
    // Confirms and unsubscribes a feed row inside the Space's RSS folder.
    virtual void UnsubscribeFeedItem(uint64_t item_id) {}
    // Marks a feed row's subscription read, or every subscription in the RSS
    // folder `folder_id`.
    virtual void MarkFeedItemRead(uint64_t item_id) {}
    virtual void MarkFeedFolderRead(uint64_t folder_id) {}
    // Opens or closes the Live Folder of the feed row `item_id`.
    virtual void SetFeedOpen(uint64_t item_id, bool open) {}
    // Opens a post of the feed row `item_id` in a tab and marks it read.
    virtual void OpenFeedEntry(uint64_t item_id,
                               const std::string& entry_id,
                               const GURL& url) {}
    virtual void SetFeedEntryRead(uint64_t item_id,
                                  const std::string& entry_id,
                                  bool read) {}
    // Folders of the current Space's Pins. The parent names a new folder
    // and lets the user rename it, confirms a delete, and reports errors.
    // Nonzero `parent_folder_id` creates a subfolder inside that folder.
    virtual void CreateFolder(uint64_t parent_folder_id = 0) = 0;
    virtual void RenameFolder(uint64_t folder_id) = 0;
    virtual void DeleteFolder(uint64_t folder_id) = 0;
    virtual void SetFolderOpen(uint64_t folder_id, bool open) = 0;
    // The Profile's history's last visit to each of `urls`, in the same order
    // and nullopt for a URL it has not seen, for the folder hover panel. The
    // default knows none, as a window without history does.
    virtual void LookUpLastVisits(
        const std::vector<GURL>& urls,
        base::OnceCallback<void(std::vector<std::optional<base::Time>>)> done);
    // Moves `folder_id` under `parent_folder_id` (0 = top-level) before
    // `before_folder_id` (0 = end). Returns false if rejected.
    virtual bool MoveFolder(uint64_t folder_id,
                            uint64_t parent_folder_id,
                            uint64_t before_folder_id) = 0;
    // Pins `item_id` first if needed. Zero `folder_id` takes it out of its
    // folder.
    virtual void MovePinToFolder(uint64_t item_id, uint64_t folder_id) = 0;
    // Group drops use the gap in the original section, before removing rows.
    virtual bool DropItems(const std::vector<uint64_t>& items,
                           foundation::PlacementKind placement,
                           uint64_t folder,
                           size_t index) = 0;
    // A dragged Pin or Today tab landed on `target`: a folder (`folder_id`),
    // the ungrouped Pins or Today, above `before_id` or at the end with 0.
    // Returns false when the workspace rejected it; the parent reports why.
    virtual bool DropItem(uint64_t item_id,
                          foundation::DropTargetKind target,
                          uint64_t folder_id,
                          uint64_t before_id) = 0;
    // A link or bookmarklet dragged from a webpage into Pins or a Folder.
    virtual bool DropUrl(const GURL& url,
                         const std::u16string& title,
                         foundation::DropTargetKind target,
                         uint64_t folder_id,
                         uint64_t before_id) = 0;
    // Rename… on a Pin: the parent asks for its name, and an empty one goes
    // back to the page title.
    virtual void RenameItem(uint64_t item_id) = 0;
    // Mute / Unmute on a live tab.
    virtual void ToggleMuteItem(uint64_t item_id) = 0;
    // Duplicate: opens a copy of the tab's URL in the current Space.
    virtual void DuplicateItem(uint64_t item_id) = 0;
    // Move to Space: moves a Today tab or Pin to another Space. An empty
    // `profile_dir` names this Profile's Space; otherwise the parent copies
    // the item into the other Profile and only then drops it here.
    virtual void MoveItemToSpace(uint64_t item_id,
                                 const std::string& profile_dir,
                                 uint64_t space_id) = 0;
    // A selection's Move to Folder, Move to and New Folder with Items: the
    // parent moves every row in one step and reports errors. A new folder
    // starts with a placeholder name the user is asked to type over.
    virtual void MoveItemsToFolder(const std::vector<uint64_t>& item_ids,
                                   uint64_t folder_id) = 0;
    virtual void MoveItemsToSpace(const std::vector<uint64_t>& item_ids,
                                  const std::string& profile_dir,
                                  uint64_t space_id) = 0;
    virtual void NewFolderWithItems(const std::vector<uint64_t>& item_ids) = 0;
    // Groups Today tabs in the active Space into topic/site folders.
    virtual void TidyTodayTabs() {}
    // The Space menu's Browser Layout and Today cleanup entries: runs, checks
    // or enables the window's browser command `command_id`. Running is
    // posted, so the menu's handlers have unwound.
    virtual void RunBrowserCommand(int command_id) {}
    virtual bool IsBrowserCommandChecked(int command_id) const;
    virtual bool IsBrowserCommandEnabled(int command_id) const;
    // BC-003. Arc's back control on a Pin or Favorite that left its saved
    // URL: its page goes back there. Replace Pinned URL with Current saves
    // the page it shows instead. The parent reports errors.
    virtual void ResetItem(uint64_t item_id) = 0;
    virtual void ReplaceItemUrl(uint64_t item_id) = 0;
    // Split View. Open in Split View splits the item with the current tab,
    // or, for the current tab itself, opens a new pane beside it as New
    // Split does. Separate All Tabs ends the item's split and keeps both
    // tabs. The parent validates through Rust and reports errors.
    virtual void OpenInSplitView(uint64_t item_id) = 0;
    virtual void NewSplit() = 0;
    virtual void SeparateSplit(uint64_t item_id) = 0;
    // A Today tab dropped on the middle of another: shows `left_id`, the row
    // it landed on, split with `right_id`, the dragged tab. Returns false when
    // the workspace refused; the parent reports why.
    virtual bool CreateSplit(uint64_t left_id, uint64_t right_id) = 0;
    // A Today tab dragged past the sidebar over the page, at `screen_point`,
    // or nullopt once it leaves or the drag ends: the parent shows a drop card
    // over the half of the page the tab would open in and returns that side,
    // 0 left or 1 right, or -1 when the page can't take a split now.
    virtual int ShowPageSplitDrop(uint64_t item_id,
                                  std::optional<gfx::Point> screen_point) = 0;
    // The tab landed on `side` of the page: the parent splits it with the
    // current tab there. Returns false when that was refused.
    virtual bool DropOnPageSplit(uint64_t item_id, int side) = 0;
    virtual void SelectSpace(uint64_t space_id) = 0;
    // A footer glyph of another Profile's Space was pressed. `direction` is
    // +1 when the Space sits after the current one in the footer and -1 when
    // it sits before: the new Space slides in from that side.
    virtual void SwitchToSpaceInProfile(const std::string& profile_dir,
                                        uint64_t space_id,
                                        int direction) = 0;
    // Moves `profile_dir` before `before_profile_dir` in the footer's Profile
    // order; empty `before_profile_dir` puts it last. Persists the order and
    // refreshes every window.
    virtual void ReorderProfile(const std::string& profile_dir,
                                const std::string& before_profile_dir) = 0;
    // Its menu's `command`: the parent switches to the Space, then runs it
    // there as this window's Space menu would.
    virtual void RunSpaceCommandInProfile(const std::string& profile_dir,
                                          uint64_t space_id,
                                          SpaceCommand command) = 0;
    // Asks the parent to open the Create a Space panel with OpenCreateSpace.
    virtual void CreateSpace() = 0;
    // The panel's Create: adds and selects the Space with `icon` (Kind::kNone
    // for the default glyph) and `theme` (none for the default tint) in the
    // Profile `profile_id`, or returns why it can't.
    virtual std::u16string CreateNamedSpace(
        const std::u16string& name,
        const SpaceIconChoice& icon,
        const std::optional<SpaceTheme>& theme,
        const std::string& profile_id) = 0;
    // The panel's New Profile…: see CreateSpacePanel::CreateProfileCallback.
    virtual void CreateProfile(const std::u16string& name,
                               CreateSpacePanel::ProfileDoneCallback done) = 0;
    // The panel closed; the parent supplies the rows' model with SetModel.
    virtual void CreateSpacePanelClosed() = 0;
    virtual void RenameSpace(uint64_t space_id) = 0;
    // Delete Space: the parent asks for confirmation, then deletes the Space
    // of this Profile, closes its pages and reports errors. Deleting the
    // Profile's last Space leaves it unused and switches the window to a
    // Space of another Profile.
    virtual void DeleteSpace(uint64_t space_id) = 0;
    // Export "<Space>" into Folder: copies `source_space_id`'s Pins and folder
    // items into a new folder named after it in `target_space_id`.
    virtual void ExportSpaceIntoFolder(uint64_t source_space_id,
                                       uint64_t target_space_id) = 0;
    // Export Space…: opens a save panel to export `space_id`'s Pins and
    // folders as Netscape HTML bookmarks or JSON.
    virtual void ExportSpace(uint64_t space_id) = 0;
    // Edit Theme… and Change Icon…: the parent shows the Space, closing the
    // Library, then calls OpenSpacePicker.
    virtual void EditSpaceTheme(uint64_t space_id) = 0;
    virtual void ChangeSpaceIcon(uint64_t space_id) = 0;
    // A picker's choice for an existing Space; the parent saves it and
    // reports errors. A null theme restores the default tint.
    virtual void SetSpaceTheme(uint64_t space_id,
                               const std::optional<SpaceTheme>& theme) = 0;
    virtual void SetSpaceIcon(uint64_t space_id,
                              const SpaceIconChoice& icon) = 0;
    // Places `space_id` before `before_id` (0 = last) in the Space order
    // the footer, Ctrl+1..9 and the Library share. The parent reports errors.
    virtual void MoveSpace(uint64_t space_id, uint64_t before_id) = 0;
    virtual void NewTab() = 0;  // Parent opens its real New Tab/palette flow.
    virtual void OpenDownloads() = 0;  // Exact owning browser's Chrome command.
    // The Little Arc group's rows. Shows the window and raises it; moves its
    // page into the current Space of the Profile `target_profile_dir` names,
    // which closes the Little Arc once that Space has it; or closes it.
    virtual void ActivateLittleArc(uint64_t id) = 0;
    virtual void PromoteLittleArc(uint64_t id,
                                  const std::string& target_profile_dir) = 0;
    virtual void CloseLittleArc(uint64_t id) = 0;
    // Newest first, bounded by the parent. Lookup only, except that the
    // parent may start loading missing file icons and then calls
    // RefreshDownloadsStack.
    virtual std::vector<DownloadPresentation> GetRecentDownloads() const = 0;
    virtual void OpenDownload(uint32_t download_id) = 0;
    // Starts a native file drag of a complete download, from a mouse drag.
    // Can delete the caller before it returns.
    virtual void DragDownload(uint32_t download_id) = 0;
    // The downloads stack started or stopped showing. While it shows, the
    // parent checks for files removed outside the browser and calls
    // RefreshDownloadsStack when downloads change.
    virtual void SetDownloadsStackShown(bool shown) = 0;
    // Newest first. Lookup only.
    virtual std::vector<ArchivedTabPresentation> GetArchivedTabs() const = 0;
    // Reopens the tab in its Space and drops it from the archive. The parent
    // reports errors.
    virtual void RestoreArchivedTab(uint64_t archive_id) = 0;
    // Clear Archive: the parent asks for confirmation, then drops every
    // archived tab and reports errors.
    virtual void ClearArchive() = 0;
    // Boosts in the current Profile, newest/sorted order. Lookup only.
    virtual std::vector<BoostPresentation> GetBoosts() const = 0;
    // Profile-wide Boosts kill switch state and toggle.
    virtual bool AllBoostsEnabled() const = 0;
    virtual void SetAllBoostsEnabled(bool enabled) = 0;
    // Opens/navigates to the Boost's origin and opens the floating Boost editor.
    virtual void OpenBoost(uint64_t boost_id) = 0;
    // Opens the floating Boost editor for the active HTTP(S) tab, or opens the
    // command bar with a hint when no HTTP(S) tab is active.
    virtual void NewBoost() = 0;
    // Activates `item_id` if needed and opens the Boost editor for it (or the
    // empty-tab fallback if it is not an HTTP(S) page).
    virtual void BoostItem(uint64_t item_id) = 0;
    virtual void SetBoostEnabled(uint64_t boost_id, bool enabled) = 0;
    virtual void DeleteBoost(uint64_t boost_id) = 0;
    // Library -> Media: explicit per-Profile opt-in local media discovery.
    virtual bool IsMediaLibraryEnabled() const = 0;
    virtual void SetMediaLibraryEnabled(bool enabled) = 0;
    virtual bool IsMediaLibraryPermissionDenied() const = 0;
    virtual std::vector<MediaItemPresentation> GetMediaItems() const = 0;
    virtual void SetMediaLibraryShown(bool shown) = 0;
    virtual void DragMediaItem(uint64_t id) = 0;
    virtual void OpenMediaInPreview(uint64_t id) = 0;
    virtual void RevealMediaInFinder(uint64_t id) = 0;
    virtual void CopyMediaFile(uint64_t id) = 0;
    virtual void OpenMediaPrivacySettings() = 0;
    virtual void RequestMediaPreview(
        uint64_t id,
        base::OnceCallback<void(gfx::ImageSkia)> callback) = 0;
    // The parent resizes the sidebar region for the Library, and calls
    // RefreshLibraryDownloads while it is open. After closing it supplies a
    // fresh model with SetModel.
    virtual void SetLibraryOpen(bool open) = 0;
    virtual void RetryWorkspaceStorage(StorageRetry retry) = 0;
  };

  explicit SidebarView(Delegate& delegate);
  ~SidebarView() override;
  PlayerUpdate PlayerCallback();

  // Copies display values/IDs, retains no Rust borrows. Sections and order come
  // directly from Rust. Call again when model or native title/favicon changes.
  // Optional status explains storage failures without claiming durable success.
  void SetModel(const foundation::SidebarResult& model,
                const std::u16string& status = {},
                StorageRetry retry = StorageRetry::kNone);
  // Other Profiles' Spaces, grouped by Profile in the order to show. Takes
  // effect with the next SetModel.
  void SetOtherSpaces(std::vector<OtherSpaceEntry> spaces,
                      size_t own_shortcut_offset = 0,
                      size_t total_keyboard_spaces = 0);
  // This window's Profile directory, which names its footer group when drags
  // reorder Profiles.
  void SetProfileDir(std::string profile_dir);
  // Open Little Arc windows, most recently used first. The group shows below
  // Today, with no heading or rows while none is open. Takes effect with the
  // next SetModel.
  void SetLittleArcs(std::vector<LittleArcEntry> arcs);
  // The browser control client using this Profile's agent Space, or empty.
  // While set, the agent Space's footer glyph carries a dot, and its context
  // menu and a Stop button in its title run `stop`. Takes effect with the
  // next SetModel.
  void SetControlClient(std::u16string client, base::RepeatingClosure stop);
  // Drops mutation controls while loading or after a read/snapshot failure.
  // Parent supplies only a retry supported by its current storage state.
  void SetUnavailable(Unavailable state,
                      StorageRetry retry = StorageRetry::kNone);
  // Fills the New Tab row while the parent's New Tab palette is open.
  void SetNewTabIntent(bool intent);
  // A private window's sidebar: flat near-black, its tabs under a Private
  // Tabs label, without Favorites, Pins, folders, the Space switcher or the
  // Library. The footer's "+" opens a new tab. Set before the first SetModel.
  void SetPrivateWindow(bool private_window) {
    private_window_ = private_window;
  }
  // Whether `point`, in this view's coordinates, is empty sidebar that drags
  // the window, as in Arc: not on a row, tile, button, field, card or
  // scroll bar.
  bool IsPositionInWindowCaption(const gfx::Point& point);
  // The current Space's rows in widget coordinates, cut to the part that
  // shows. Empty while the Library or the Create a Space panel shows.
  gfx::Rect GetSpaceRowsBoundsInWidget() const;
  // Scrolls the active item's sidebar row into view without moving focus.
  void RevealCurrentRow();
  // Runs the Space switch slide with `outgoing`, a picture of another
  // window's rows that showed at `origin` in widget coordinates, leaving as
  // the current rows come in. A Profile swap uses it. +1 slides them right.
  void SlideInSpace(const gfx::ImageSkia& outgoing,
                    const gfx::Point& origin,
                    int shift);
  // The welcome's reveal. Hides up to eight of the current Space's rows
  // that show, then settles them in from 12 DIP below, 35 ms apart, each in
  // 300 ms, the first after `delay`. Rows past those eight stay as they are.
  // Returns how long until the last row lands: zero when no row shows, and
  // under Reduce Motion, which leaves every row in place.
  base::TimeDelta SettleRows(base::TimeDelta delay);
  // Replaces the sidebar contents with the Library until back or Esc. Needs a
  // usable model.
  void OpenLibrary(LibrarySection section = LibrarySection::kSpaces);
  // Returns to the sidebar rows. Never call from the Library's own handlers.
  void CloseLibrary();
  // Reloads an open Library's Downloads list if it changed.
  void RefreshLibraryDownloads();
  // Reloads an open Library's Boosts list if it changed.
  void RefreshLibraryBoosts();
  void RefreshLibraryMedia();
  bool library_open() const { return !!library_; }
  // The URLs of the rows selected with Cmd-click or Shift-click, one per
  // line, or empty without a selection. Cmd+Shift+C copies them.
  std::u16string SelectedRowUrls() const;
  // Cmd+W with rows selected closes them all, each as its close button does,
  // so a Pin keeps its row. Returns false without a selection.
  bool CloseSelectedRows();
  // Esc ends the selection. Returns false without one.
  bool ClearRowSelection();
  // Replaces the rows, or the Library, with Arc's Create a Space panel until
  // Create or Cancel. Needs a usable model. `own_profile` is the window's
  // Profile, selected first. Without `profile_menu` the Profile pill only
  // names the selected Profile.
  void OpenCreateSpace(std::vector<ProfileChoice> profiles,
                       ProfileChoice own_profile,
                       bool profile_menu);
  // Refreshes the open panel's Profiles; see CreateSpacePanel::SetProfiles.
  void SetCreateSpaceProfiles(std::vector<ProfileChoice> profiles,
                              const std::string& selected_id);
  bool create_space_open() const { return !!create_panel_; }
  // Shows the footer tooltip of "library", "space" (the current one) or
  // "create" without hover and keeps it up, for background captures.
  void ShowFooterTooltipForCapture(std::string_view target);
  enum class SpacePicker { kTheme, kIcon };
  // Opens Arc's theme or icon popover beside `space`'s title, the same
  // pickers the Create a Space panel uses. When `space` isn't shown yet, or
  // the Library is open or leaving, it opens once the rows show `space`. Theme
  // chips tint the sidebar as a preview, and closing the popover saves the last
  // one; an icon saves when picked. `hold` keeps it open in an inactive window,
  // with a pink theme at 60% picked, for background captures.
  void OpenSpacePicker(uint64_t space, SpacePicker picker, bool hold = false);
  // Closes that popover, which saves a picked theme.
  void CloseSpacePicker();
  // Picks `icon` in the open icon popover as a click on its grid does, for
  // background captures.
  void PickSpaceIconForCapture(SpaceIconChoice icon) {
    PickSpaceIcon(std::move(icon));
  }
  // Opens the current Space's menu from its title, or with `footer` from its
  // footer icon, and reopens it for `tries` beats of 300 ms, for background
  // captures.
  void OpenSpaceMenuForCapture(bool footer, int tries);
  // Reloads the downloads stack above the Library button while it shows.
  void RefreshDownloadsStack();
  // The Profile's history lost entries: the open folder panel looks its last
  // visits up again.
  void RefreshFolderPopoverVisits();
  // Interactions that can take the pointer outside the floating sidebar.
  bool HasPeekInteraction() const;
  // Shows the downloads stack without hover and keeps it up, for captures.
  void ShowDownloadsStackForCapture();

 private:
  friend class SidebarViewTestApi;

  enum class FocusAction {
    kActivate,
    kClose,
    kRename,
    // A folder row; the id is the folder.
    kFolder,
    // A feed row's disclosure arrow; the id is the feed's item.
    kFeedToggle,
    // A post in a Live Folder; the id is a key of feed_entries_.
    kFeedEntry,
    kNewTab,
    kTidyToday,
    kClearToday,
    // A Little Arc row; the id names the window.
    kLittleArc,
    kSpaces,
    // Another Profile's Space; the id indexes footer_other_spaces_.
    kOtherSpace,
    kCreate,
    kLibrary,
    kRetryLoad,
    kRetrySave
  };
  struct ItemMenuState {
    bool is_pin;
    bool is_favorite;
    bool is_live;
    // The saved or current URL Copy Link writes; empty without one.
    std::u16string url;
    // The folder holding the Pin, or 0.
    uint64_t folder = 0;
    // A live Today tab can open in Split View; a split's tab can leave it.
    bool can_split = false;
    bool in_split = false;
    // The live page left the saved URL, so Edit Pinned Page can act.
    bool navigated_away = false;
    bool audible = false;
    bool muted = false;
    std::optional<foundation::UnreadBadgeMode> badge_mode;
    // Whether a feed's Live Folder is open, or nullopt without one.
    std::optional<bool> feed_open;
    bool operator==(const ItemMenuState&) const = default;
  };
  struct FocusTarget {
    FocusAction action;
    uint64_t id;
    raw_ptr<views::View> view;
    std::optional<ItemMenuState> item_menu;
  };
  // A part of the rows a dragged row can land on, in row order.
  struct DropZone {
    raw_ptr<views::View> view;
    foundation::DropTargetKind kind;
    uint64_t folder = 0;
    // The row's item, or 0 for the Space title, a folder row or Today's
    // divider and New Tab row, which drop at `next`.
    uint64_t item = 0;
    // The row after it in its section, or 0 at the section's end.
    uint64_t next = 0;
    // Original section index, including hidden Pins. A split counts once.
    size_t index = 0;
    // A favicon tile, laid out left to right.
    bool tile = false;
    // A split's row, which stands for its left tab and lands in Today only.
    uint64_t split_right = 0;
    // A Favorite's tile. Favorites reorder among themselves, and a row
    // dropped there becomes a Favorite.
    bool favorite = false;
    // A folder row itself, which can be dragged to reorder or nest.
    bool is_folder_row = false;
    uint64_t parent_folder = 0;
    uint64_t next_folder = 0;
    // The part of `view` that starts a drag, or null for all of it. The posts
    // of an open Live Folder move with their feed's row but don't drag it.
    raw_ptr<views::View> handle = nullptr;
  };
  // Where a drag would land now, and the line or outline that shows it, in
  // this view's coordinates.
  struct Drop {
    foundation::DropTargetKind kind;
    uint64_t folder = 0;
    uint64_t before = 0;
    size_t index = 0;
    gfx::Rect mark;
    // `mark` outlines a folder row rather than drawing a line.
    bool outline = false;
    // Among the Favorites, before `before` or at their end with 0.
    bool favorite = false;
    // The Today tab the dragged one splits with, outlined by `mark`.
    uint64_t split_with = 0;
    bool operator==(const Drop&) const = default;
  };
  struct FooterProfileDrag {
    std::string profile_dir;
    raw_ptr<views::View> group;
    raw_ptr<views::View> button;
    gfx::Point press;
    bool lifted = false;
  };
  struct FooterProfileGroup {
    std::string profile_dir;
    raw_ptr<views::View> view;
  };
  struct RowDrag {
    uint64_t item = 0;
    std::vector<uint64_t> group;
    bool split = false;
    bool favorite = false;
    // True when dragging a folder row (`item` is the folder ID).
    bool is_folder = false;
    // A lone unsplit Today tab, which can split with another or with the page.
    bool today = false;
    // The page half it would split into past the sidebar, 0 left or 1
    // right, or -1.
    int page_side = -1;
    raw_ptr<views::View> source;
    gfx::Point press;
    // The pointer's last place, which edge scrolling drops at.
    gfx::Point point;
    bool lifted = false;
    std::optional<Drop> drop;
  };
  // While a lifted row sits near the top or bottom of the rows, scrolls
  // them a step and moves the drop with them.
  void AutoscrollRowDrag();

  // Inserts the storage failure card at `index` and returns the view to focus:
  // its Retry button, or the card without one.
  views::View* AddStorageCard(StorageRetry retry, size_t index);
  void TrackFocus(views::View* view,
                  FocusAction action,
                  uint64_t id = 0,
                  std::optional<ItemMenuState> item_menu = std::nullopt);
  // A click on a row or Favorite tile. Cmd-click and Shift-click change the
  // selection; a plain click ends it and activates the row, or with `back`
  // sends a Pin away from its saved page back there from its icon.
  void ClickItem(uint64_t id, bool back, bool tile, const ui::Event& event);
  // Marks the selected rows after the selection changed.
  void UpdateRowSelection();
  // Arc's menu for several selected rows, acting on menu_targets_, and its
  // commands on `targets`.
  void BuildSelectionMenu();
  void ExecuteSelectionCommand(int command_id, std::vector<uint64_t> targets);
  // Whether a selection's Mute mutes (true) or unmutes (false) the rows of
  // `ids` that play or were muted, or nullopt when none did.
  std::optional<bool> SelectionMutes(const std::vector<uint64_t>& ids) const;
  // The menu state of row `id`, or null when it has none.
  const ItemMenuState* RowMenuState(uint64_t id) const;
  // The URLs of `ids`, one per line, as Copy Link writes each.
  std::u16string RowUrls(const std::vector<uint64_t>& ids) const;
  // Closes each of `ids` after the caller unwinds, since each change rebuilds
  // the rows.
  void CloseRowsLater(std::vector<uint64_t> ids);
  // views::View:
  void Layout(PassKey) override;
  void AddedToWidget() override;
  bool GetDropFormats(
      int* formats,
      std::set<ui::ClipboardFormatType>* format_types) override;
  bool CanDrop(const ui::OSExchangeData& data) override;
  int OnDragUpdated(const ui::DropTargetEvent& event) override;
  void OnDragExited() override;
  DropCallback GetDropCallback(const ui::DropTargetEvent& event) override;
  // views::AnimationDelegateViews:
  void AnimationProgressed(const gfx::Animation* animation) override;
  void AnimationEnded(const gfx::Animation* animation) override;
  void AnimationCanceled(const gfx::Animation* animation) override;
  void OnThemeChanged() override;
  // Applies the scheme's tile and New Tab fills to the current rows.
  void UpdateFills();
  // Places the sliding Space rows for the slide's progress, or settles them
  // once it is `done`.
  void UpdateSpaceSlide(bool done);
  void ShowContextMenuForViewImpl(
      views::View* source,
      const gfx::Point& point,
      ui::mojom::MenuSourceType source_type) override;
  // Removes every child and forgets the rows', footer's and panel's views.
  void DropRows();
  // Row drags, fed every mouse event under this view before its target.
  void OnRowDragEvent(ui::Event& event);
  // Where a row dragged to `point` would land, or nothing outside the rows.
  std::optional<Drop> DropAt(const gfx::Point& point) const;
  // Where a URL/bookmarklet dragged from a webpage to `point` would land.
  std::optional<Drop> UrlDropAt(const gfx::Point& point) const;
  void PerformUrlDrop(
      Drop drop,
      const ui::DropTargetEvent& event,
      ui::mojom::DragOperation& output_drag_op,
      std::unique_ptr<ui::LayerTreeOwner> drag_image_layer_owner);
  void ShowDrop(const std::optional<Drop>& drop);
  void ShowEmptyFavoriteTarget(bool visible);
  // Ends the drag and, with `commit`, drops the row where it shows. Can
  // delete this view.
  void EndRowDrag(bool commit);
  // Starts a footer Profile drag when `target` is a non-agent Space glyph.
  void StartFooterProfileDrag(const gfx::Point& point, views::View* target);
  // The Profile directory the dragged Profile would land before, or empty at
  // the end.
  std::string FooterProfileDropAt(const gfx::Point& point,
                                  const std::string& dragged) const;
  void ShowFooterProfileDrop(const std::optional<gfx::Rect>& mark);
  void UpdateFooterProfileDrop(const gfx::Point& point);
  void EndFooterProfileDrag(bool commit, const gfx::Point& point);
  // --myarc-capture-drag=<item ID>:<folder ID>[:hold]: drags the row onto
  // the folder row with synthetic mouse events, holding it there with hold.
  // r<item ID> in place of the folder drops it above that row (`row`), and
  // m<item ID> on its middle (`middle`), which splits the two. `page_side`
  // 0 or 1 drops it on that half of the page instead.
  void RunCaptureDrag(uint64_t item,
                      uint64_t folder,
                      uint64_t row,
                      bool hold,
                      bool edge = false,
                      bool middle = false,
                      int page_side = -1);
  // Drops the Library view without notifying the parent.
  void ResetLibrary();
  // The Create a Space panel's callbacks.
  std::u16string SubmitCreateSpace(const std::u16string& name,
                                   const SpaceIconChoice& icon,
                                   const std::optional<SpaceTheme>& theme,
                                   const std::string& profile_id);
  void CloseCreateSpace();
  // Checked when the rows replace the Library, not when closing starts.
  bool LibraryHasFocus();
  // Drops the Library and has the parent rebuild the rows.
  void FinishCloseLibrary(bool had_focus);
  void ShowCreateMenu(const ui::Event& event);
  void SetCreateMenuOpen(bool open);
  // Runs the creation menu's choice once its handlers have unwound.
  void ChooseCreateItem(int item);
  void ExecuteCommand(int command_id, int event_flags) override;
  bool IsCommandIdChecked(int command_id) const override;
  bool GetAcceleratorForCommandId(int command_id,
                                  ui::Accelerator* accelerator) const override;
  // Adds the Today cleanup entries and the Browser Layout submenu.
  void AddLayoutCommands();
  // Runs the Stop of the active control client after the caller unwinds.
  void StopControl();
  // Revokes session-only agent sharing for `item_id` after the badge click
  // unwinds so the sidebar rows can rebuild safely.
  void RevokeSharedTab(uint64_t item_id);
  // --myarc-capture-item-menu: opens the first tile's context menu, then
  // reopens it whenever it closed, `tries` more times.
  void OpenCaptureItemMenu(int tries);
  // --myarc-capture-pin: holds `item`'s row or tile hovered, or runs its
  // reset or replace, for background captures (BC-003).
  void RunCapturePin(uint64_t item, std::string step, int tries);
  // --myarc-capture-folder-popover: opens `folder`'s hover panel and keeps it
  // open, looking again for its row `tries` more times.
  void RunCaptureFolderPopover(uint64_t folder, int tries);
  // Builds the footer for spaces_ and current_space_id_, tracking its
  // controls' focus.
  void BuildFooter(const gfx::PointF& spaces_offset, bool space_changed);
  // The Create button's footer tooltip label.
  std::u16string GetCreateTooltipForTesting() const;
  // Populates `library_spaces_` from `model` on demand for LibraryView.
  void RebuildLibrarySpaces(const foundation::SidebarResult& model);
  struct RowsInputs;
  // Updates existing rows/tiles in place when only selection, titles, favicons,
  // loading state, or unread counts changed; avoids full ScrollView rebuilds.
  bool TryUpdateInPlace(const RowsInputs& prev, const RowsInputs& next);
  // The row's title and favicon, with the saved title or URL for dormant rows.
  ItemPresentation Present(const foundation::ItemRecord& item) const;
  std::unique_ptr<views::View> MakeItem(const foundation::ItemRecord& item,
                                        bool tile,
                                        bool selected,
                                        uint64_t folder = 0,
                                        bool in_split = false);
  // A split's one row: both panes' favicons and titles side by side, each
  // activating and closing its own tab. `folder` is the RSS folder of a feed's
  // split, whose Pin keeps its folder row's unread count and Unsubscribe.
  std::unique_ptr<views::View> MakeSplit(const foundation::ItemRecord& left,
                                         const foundation::ItemRecord& right,
                                         uint64_t selected,
                                         uint64_t folder = 0);
  // `row` with the posts of its open Live Folder beneath it.
  std::unique_ptr<views::View> MakeLiveFolder(
      std::unique_ptr<views::View> row,
      uint64_t item_id,
      const std::vector<FeedEntryPresentation>& entries);
  // A post's click. Opens it once the click has unwound, since that rebuilds
  // the rows.
  void ClickFeedEntry(uint64_t key, const ui::Event& event);
  // A folder's row, which opens or closes it. `unread` dots an RSS folder
  // whose subscriptions have unread items.
  std::unique_ptr<views::View> MakeFolder(
      const foundation::FolderRecord& folder,
      bool unread = false);
  // A Little Arc's row: its favicon and title, a window glyph with the owning
  // Profile's name for another Profile's, and a close target while hovered.
  std::unique_ptr<views::View> MakeLittleArc(const LittleArcEntry& arc);
  // Opens or closes a folder from its row, which also closes its hover panel.
  void ToggleFolder(uint64_t folder_id, bool open);
  // The pointer entered or left a closed folder's row.
  void FolderHovered(uint64_t folder_id, views::View* row, bool inside);
  // Right Arrow on a closed folder's row: opens its panel, search focused.
  void OpenFolderPopoverFromKeyboard(uint64_t folder_id, views::View* row);
  void CloseFolderPopover();
  // Closes the open folder panel when the rows scroll, from the first layout
  // after a rebuild, which restores the old scroll offset.
  void WatchRowsScroll(views::ScrollView* scroll);
  // RevealCurrentRow() after the active item changed, unless a row is dragged.
  void RevealActiveRow();
  // After the rows rebuild: keeps the open panel if its folder is still a
  // closed folder under the pointer, else closes it.
  void RefreshFolderPopover();
  // FolderPopover::Delegate:
  std::optional<FolderPopoverContent> PanelContent(uint64_t folder_id) override;
  FolderPopoverStyle PanelStyle() override;
  void LookUpLastVisits(
      const std::vector<GURL>& urls,
      base::OnceCallback<void(FolderPopover::LastVisits)> done) override;
  void OpenLink(uint64_t item_id) override;
  void RestoreFocus(uint64_t folder_id) override;
  // The Space menu of menu_space_id_, with New Folder on the Space title.
  void AddSpaceCommands(bool folder);
  void PickSpaceTheme(std::optional<SpaceTheme> theme);
  void PickSpaceIcon(SpaceIconChoice icon);
  void OnSpacePickerClosed();
  // Runs the menu built in `menu_model_` at `point`.
  void RunMenu(const gfx::Point& point, ui::mojom::MenuSourceType source_type);
  // The divider above Today, with Clear closing `today`.
  std::unique_ptr<views::View> MakeTodayDivider(std::vector<uint64_t> today);

  const raw_ref<Delegate> delegate_;
  // Every control's target, the footer's included.
  std::vector<FocusTarget> focus_targets_;
  std::vector<DropZone> drop_zones_;
  // Sees every mouse event under this view before its target, for row drags.
  std::unique_ptr<ui::EventHandler> row_drag_handler_;
  std::optional<RowDrag> row_drag_;
  std::optional<Drop> url_drop_;
  // The rows' scroll view, which a drag near its edges scrolls.
  raw_ptr<views::ScrollView> rows_scroll_ = nullptr;
  base::RepeatingTimer autoscroll_timer_;
  // The drop's line or outline, above the rows while a drag shows one.
  raw_ptr<views::View> drop_indicator_ = nullptr;
  // A model that arrived mid-drag, applied when the drag ends without a drop.
  std::unique_ptr<foundation::SidebarResult> deferred_model_;
  std::u16string deferred_status_;
  StorageRetry deferred_retry_ = StorageRetry::kNone;
  // What the rows on screen were built from, so SetModel skips a rebuild
  // that would draw the same thing. Only valid while `rows_scroll_` is set.
  std::unique_ptr<RowsInputs> rows_inputs_;
  bool capture_drag_scheduled_ = false;
  bool capture_pin_scheduled_ = false;
  bool capture_folder_popover_scheduled_ = false;
  // The folder a capture holds the panel open for, or 0.
  uint64_t capture_folder_popover_ = 0;
  // The hover panel of a closed folder, and the scroll that closes it.
  std::unique_ptr<FolderPopover> folder_popover_;
  std::unique_ptr<SidebarPreviewPopover> hover_preview_;
  base::CallbackListSubscription rows_scrolled_;
  // The footer kept across row rebuilds, and the Spaces it shows.
  MiniPlayerState player_state_;
  raw_ptr<MiniPlayerView> player_ = nullptr;
  raw_ptr<views::View> footer_region_ = nullptr;
  raw_ptr<views::View> footer_ = nullptr;
  // Float above the footer, outside the layout, and go with it.
  raw_ptr<DownloadsStack> downloads_stack_ = nullptr;
  raw_ptr<CreateMenu> create_menu_ = nullptr;
  raw_ptr<CreateButton> create_button_ = nullptr;
  std::vector<FocusTarget> footer_targets_;
  std::vector<SpaceEntry> footer_spaces_;
  std::vector<OtherSpaceEntry> footer_other_spaces_;
  std::vector<FooterProfileGroup> footer_profile_groups_;
  std::optional<FooterProfileDrag> footer_profile_drag_;
  raw_ptr<views::View> footer_drop_indicator_ = nullptr;
  std::string own_profile_dir_;
  size_t footer_own_shortcut_offset_ = 0;
  size_t footer_total_keyboard_spaces_ = 0;
  uint64_t footer_space_id_ = 0;
  std::u16string footer_control_client_;
  std::u16string control_client_;
  base::RepeatingClosure stop_control_;
  raw_ptr<views::ScrollView> spaces_scroll_ = nullptr;
  raw_ptr<views::MdTextButton> new_tab_ = nullptr;
  // The current Space's title and rows, which slide on a Space switch.
  raw_ptr<SpaceRows> space_rows_ = nullptr;
  // Favorite tiles and whether each is selected.
  std::vector<std::pair<raw_ptr<views::MdTextButton>, bool>> tiles_;
  bool new_tab_intent_ = false;
  bool private_window_ = false;
  bool current_space_agent_ = false;
  uint64_t current_space_id_ = 0;
  // The current Space's theme, which tints the window's sidebar unless the
  // Create a Space panel previews another.
  std::optional<SpaceTheme> space_theme_;
  uint64_t menu_space_id_ = 0;
  // Stable identity of the other Profile's Space when its menu opened.
  std::optional<std::pair<std::string, uint64_t>> menu_other_space_;
  uint64_t menu_item_id_ = 0;
  // The selected rows an open row menu acts on, when it opened on one.
  std::vector<uint64_t> menu_targets_;
  // Rows that take part in multi-select, top to bottom: Pins, folder Pins and
  // Today, with the view that shows each.
  std::vector<std::pair<uint64_t, raw_ptr<views::View>>> selectable_rows_;
  // The rows selected with Cmd-click and Shift-click, in row order, and the
  // row a Shift-click range starts from (0 for none).
  std::vector<uint64_t> selected_rows_;
  uint64_t selection_anchor_ = 0;
  // The row on screen, which the first Cmd-click or Shift-click selects too.
  uint64_t active_item_id_ = 0;
  // The active item changed, so its row scrolls into view once rows are laid
  // out. Kept across rebuilds that come before that layout.
  bool reveal_active_row_ = false;
  // The folder whose row menu is open, or 0.
  uint64_t menu_folder_id_ = 0;
  // The current Space's folders in tree order, for menus and drag checks.
  struct FolderEntry {
    uint64_t id = 0;
    uint64_t parent_id = 0;
    uint32_t depth = 0;
    std::u16string name;
  };
  bool IsFolderDescendant(uint64_t ancestor, uint64_t candidate) const;
  bool IsRssFolderId(uint64_t folder_id) const;
  // Whether another Profile has a Space this window could switch to.
  bool OtherProfilesHaveSpaces() const;
  // Feed rows and RSS folders on screen with unread items, for Mark as Read.
  std::set<uint64_t> unread_feed_items_;
  std::set<uint64_t> unread_feed_folders_;
  // The posts on screen, by a hash of the feed's item and the post's ID, so
  // focus finds a post again after the rows rebuild.
  struct FeedEntryRef {
    uint64_t item_id = 0;
    FeedEntryPresentation entry;
  };
  std::map<uint64_t, FeedEntryRef> feed_entries_;
  // The post whose menu is open, as it was when the menu opened.
  std::optional<FeedEntryRef> menu_feed_entry_;
  std::vector<FolderEntry> folders_;
  std::vector<SpaceEntry> spaces_;
  std::vector<OtherSpaceEntry> other_spaces_;
  std::vector<LittleArcEntry> little_arcs_;
  // The Little Arc an open row menu acts on, or 0.
  uint64_t menu_little_arc_ = 0;
  size_t own_shortcut_offset_ = 0;
  size_t total_keyboard_spaces_ = 0;
  // The same Spaces with their Pins, built lazily for the Library's cards.
  std::vector<LibrarySpace> library_spaces_;
  bool library_spaces_dirty_ = true;
  struct LiveRow {
    raw_ptr<views::View> row = nullptr;
    raw_ptr<views::MdTextButton> tile = nullptr;
    bool is_rss_folder = false;
  };
  // Map of item ID -> live view in the current ScrollView for O(1) in-place
  // updates on selection, title, favicon, and loading ticks.
  std::unordered_map<uint64_t, LiveRow> live_rows_;
  // Scoped cache populated during SetModel so MakeItem/MakeFolder avoid
  // calling Present() more than once per item.
  mutable raw_ptr<const std::unordered_map<uint64_t, const ItemPresentation*>>
      active_presentations_ = nullptr;
  // Last live title with an unread badge per Favorite/Pin, retained while the
  // tab is navigated away from its saved URL and refreshed upon returning.
  mutable std::unordered_map<uint64_t, std::u16string> cached_badge_titles_;
  raw_ptr<LibraryView> library_ = nullptr;
  raw_ptr<CreateSpacePanel> create_panel_ = nullptr;
  ItemMenuState menu_state_ = {};
  // Stable sidebar owns both; no menu callback or anchor retains a child row.
  // Runner must be destroyed before its model and before children.
  // Move to Folder's submenu of `menu_model_`, which outlives it, and the
  // folder each of its entries names.
  std::unique_ptr<ui::SimpleMenuModel> folder_menu_model_;
  std::unique_ptr<ui::SimpleMenuModel> edit_pin_menu_model_;
  // A selection's Move to: every Profile's Spaces.
  std::unique_ptr<ui::SimpleMenuModel> space_menu_model_;
  std::unique_ptr<ui::SimpleMenuModel> export_space_menu_model_;
  // The Space menu's Browser Layout submenu.
  std::unique_ptr<ui::SimpleMenuModel> browser_layout_menu_model_;
  std::vector<uint64_t> menu_folder_ids_;
  // Move to's Spaces, and their Profile directory: empty for this Profile.
  std::vector<uint64_t> menu_space_ids_;
  std::vector<std::string> menu_space_profiles_;
  std::vector<uint64_t> menu_export_space_ids_;
  std::vector<uint64_t> menu_archive_below_ids_;
  std::vector<uint64_t> today_item_ids_;
  std::unique_ptr<ui::SimpleMenuModel> menu_model_;
  std::unique_ptr<views::MenuRunner> menu_runner_;
  bool create_menu_open_ = false;
  // The open Edit Theme… or Change Icon… popover, its Space and the theme
  // picked so far. The delegate outlives its widget.
  std::unique_ptr<views::BubbleDialogDelegate> space_picker_delegate_;
  std::unique_ptr<views::Widget> space_picker_widget_;
  uint64_t space_picker_space_ = 0;
  std::optional<SpaceTheme> space_picker_theme_;
  bool space_picker_theme_changed_ = false;
  struct PendingSpacePicker {
    uint64_t space = 0;
    SpacePicker picker = SpacePicker::kTheme;
    bool hold = false;
  };
  std::optional<PendingSpacePicker> pending_space_picker_;
  // --myarc-capture-create-menu opens the menu once, for captures.
  bool capture_menu_scheduled_ = false;
  // --myarc-capture-activate=<item ID> opens a seeded row once, for captures.
  bool capture_activate_scheduled_ = false;
  bool capture_select_scheduled_ = false;
  // --myarc-capture-item-menu opens the first tile's context menu once.
  bool capture_item_menu_scheduled_ = false;
  // Shared with the Library, so a press there keeps the tooltip quiet here.
  std::unique_ptr<FooterTooltip> footer_tooltip_;
  // The next footer's Library button starts glowing and settles.
  bool library_closed_ = false;
  // Arc's Library exit: it slides out ahead of the narrowing sidebar, then the
  // rows replace it and fade in.
  gfx::LinearAnimation library_exit_{this};
  // Where a click-opened Library hands focus back when it closes, usually the
  // page.
  views::ViewTracker library_return_focus_;
  // The Library opened from the keyboard, so closing it lands on its button.
  bool library_keyboard_ = false;
  // Arc's Space switch: the old Space's title and rows leave sideways as the
  // new ones enter beside them, with no fade. +1 slides them right.
  gfx::LinearAnimation space_slide_{this};
  int space_slide_shift_ = 0;
  // Rows SettleRows gave a layer, which drop it once they land.
  void EndSettle();
  std::vector<std::unique_ptr<views::ViewTracker>> settling_rows_;
  // Horizontal two-finger trackpad swipe across the sidebar switches Spaces
  // (including Spaces belonging to other Profiles), matching Arc.
  enum class SwipeAxis { kNone, kHorizontal, kVertical };
  struct SidebarSwipeState {
    SwipeAxis axis = SwipeAxis::kNone;
    float dx = 0.0f;
    float dy = 0.0f;
    bool triggered = false;
    base::TimeTicks last_time;
    void Reset() {
      axis = SwipeAxis::kNone;
      dx = 0.0f;
      dy = 0.0f;
      triggered = false;
      last_time = base::TimeTicks();
    }
  };
  void OnSidebarSwipeEvent(ui::Event& event);
  void ProcessHorizontalSwipe(ui::Event& event,
                              float dx,
                              float dy,
                              base::TimeTicks timestamp,
                              bool is_wheel);
  void StepVisibleSpace(int delta);
  SidebarSwipeState swipe_state_;
  base::TimeTicks last_swipe_switch_time_;
  SEQUENCE_CHECKER(sequence_checker_);
  base::WeakPtrFactory<SidebarView> weak_factory_{this};
};

}  // namespace myarc

#endif  // MYARC_SIDEBAR_VIEW_H_
