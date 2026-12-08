#ifndef MYARC_FOLDER_POPOVER_H_
#define MYARC_FOLDER_POPOVER_H_

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/base/models/image_model.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/views/widget/widget_observer.h"
#include "url/gurl.h"

namespace views {
class View;
class Widget;
}  // namespace views

namespace myarc {

class FolderPopoverPanel;

// One link in a folder's panel.
struct FolderPopoverLink {
  FolderPopoverLink();
  FolderPopoverLink(FolderPopoverLink&&);
  FolderPopoverLink& operator=(FolderPopoverLink&&);
  ~FolderPopoverLink();

  // The Pin the row activates.
  uint64_t item_id = 0;
  // The Pin's own name, if it has one; searched but not shown.
  std::u16string name;
  // The row's title.
  std::u16string title;
  // The canonical URL: the history lookup and the muted fallback line.
  GURL url;
  ui::ImageModel icon;
  // The Pin has a live page: its line reads "Open now".
  bool live = false;
};

// What the panel shows for one folder.
struct FolderPopoverContent {
  FolderPopoverContent();
  FolderPopoverContent(FolderPopoverContent&&);
  FolderPopoverContent& operator=(FolderPopoverContent&&);
  ~FolderPopoverContent();

  std::u16string folder_title;
  // The folder's whole subtree, flat, in tree order.
  std::vector<FolderPopoverLink> links;
};

// The sidebar's colors, so the panel follows a light or dark Space.
struct FolderPopoverStyle {
  bool dark = true;
  SkColor title = SK_ColorWHITE;
  SkColor muted = SK_ColorGRAY;
  // The highlighted row's fill, the same as a hovered folder row.
  SkColor row_fill = SK_ColorTRANSPARENT;
};

// The floating panel a closed folder row opens on hover: a search field and
// the folder's links, to the right of the sidebar. It is keyed by folder id,
// not by row view, because the sidebar rebuilds its rows on title and load
// ticks. The panel never takes focus on hover; its search field takes it on a
// click or a keyboard open.
class FolderPopover final : public views::WidgetObserver {
 public:
  using LastVisits = std::vector<std::optional<base::Time>>;

  class Delegate {
   public:
    // The folder's panel content, or nullopt when it gets no panel (an open
    // folder, an RSS folder, an empty folder or one that is gone).
    virtual std::optional<FolderPopoverContent> PanelContent(uint64_t folder_id) = 0;
    virtual FolderPopoverStyle PanelStyle() = 0;
    // Looks up each URL's last visit in history, same order as `urls`, and
    // runs `done` once. `done` is safe to run after the panel is gone.
    virtual void LookUpLastVisits(
        const std::vector<GURL>& urls,
        base::OnceCallback<void(LastVisits)> done) = 0;
    // A row was clicked or entered: activate the Pin, leave the folder closed.
    virtual void OpenLink(uint64_t item_id) = 0;
    // Escape or Tab in the panel: put focus back on the folder's row.
    virtual void RestoreFocus(uint64_t folder_id) = 0;

   protected:
    ~Delegate() = default;
  };

  // `sidebar` places the panel on its right edge and parents it.
  FolderPopover(views::View* sidebar, Delegate* delegate);
  ~FolderPopover() override;

  // The pointer entered or left the closed folder `folder_id`'s `row`. Entering
  // opens the panel after kOpenDelay, or swaps an open one at once; leaving
  // closes it after kCloseGrace unless the pointer reaches the panel.
  void RowHovered(uint64_t folder_id, views::View* row, bool inside);

  // Opens the panel for `row` now. `focus_search` puts focus in its search
  // field (the keyboard route).
  void Open(uint64_t folder_id, views::View* row, bool focus_search);

  // Closes the panel and any pending open at once.
  void Close();

  // Clears the open panel's last-visit lines and looks them up again, after
  // the history lost entries.
  void RefreshLastVisits();

  bool IsOpen() const { return widget_ != nullptr; }
  // The open panel's folder, 0 when none.
  uint64_t folder_id() const { return widget_ ? folder_id_ : 0; }

  // views::WidgetObserver:
  void OnWidgetActivationChanged(views::Widget* widget, bool active) override;
  void OnWidgetDestroying(views::Widget* widget) override;

 private:
  void OpenPending();
  void ScheduleClose();
  void Release();
  void RequestLastVisits();
  void ApplyLastVisits(uint64_t generation, LastVisits visits);
  void CloseIfInactive();
  gfx::Rect PanelBounds(int height) const;
  void PlacePanel();

  const raw_ptr<views::View> sidebar_;
  const raw_ptr<Delegate> delegate_;

  std::unique_ptr<views::Widget> widget_;
  raw_ptr<FolderPopoverPanel> panel_ = nullptr;
  uint64_t folder_id_ = 0;
  // Counts openings, closes and lookups, so a lookup that answers after the
  // panel closed, swapped or reopened is dropped, even for the same folder.
  uint64_t generation_ = 0;
  // The user has been in the panel, so losing it again closes the panel.
  bool panel_activated_ = false;
  // The pointer is on the panel, so the grace timer stays off.
  bool pointer_in_panel_ = false;
  // The folder row's bounds on screen when it was last hovered; the panel
  // centers on it.
  gfx::Rect anchor_;

  uint64_t pending_folder_ = 0;
  gfx::Rect pending_anchor_;
  base::OneShotTimer open_timer_;
  base::OneShotTimer close_timer_;

  base::ScopedObservation<views::Widget, views::WidgetObserver>
      parent_observation_{this};
  base::ScopedObservation<views::Widget, views::WidgetObserver>
      widget_observation_{this};
  base::WeakPtrFactory<FolderPopover> weak_factory_{this};
};

}  // namespace myarc

#endif  // MYARC_FOLDER_POPOVER_H_
