#ifndef MYARC_TAB_SWITCHER_H_
#define MYARC_TAB_SWITCHER_H_

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "base/timer/timer.h"
#include "build/build_config.h"
#include "ui/base/accelerators/accelerator.h"
#include "ui/gfx/image/image.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_observer.h"

#if defined(USE_AURA)
#include "ui/aura/window.h"
#include "ui/events/event_handler.h"
#endif

namespace views {
class FocusManager;
}  // namespace views

namespace myarc {

struct TabSwitcherItem {
  uint64_t id = 0;
  std::u16string title;
  gfx::Image icon;
};

// Arc's visual Ctrl+Tab recent-tab switcher overlay: a centered frosted-glass
// floating bar listing up to the five most recent tabs in the current Space.
// Clicking an item commits it; Esc or window focus loss cancels without
// changing the active tab; on Aura (Linux) releasing Ctrl commits directly.
class TabSwitcherOverlay : public views::WidgetObserver,
                           public ui::AcceleratorTarget
#if defined(USE_AURA)
    ,
                           public ui::EventHandler
#endif
{
 public:
  struct Callbacks {
    Callbacks();
    Callbacks(Callbacks&&);
    Callbacks& operator=(Callbacks&&);
    ~Callbacks();

    // Invoked when the user commits `item_id` (click, Enter, or Ctrl release on
    // Aura).
    base::RepeatingCallback<void(uint64_t item_id)> on_commit;
    // Invoked when the user cancels (Esc or parent window loses focus).
    base::RepeatingClosure on_cancel;
  };

  TabSwitcherOverlay();
  TabSwitcherOverlay(const TabSwitcherOverlay&) = delete;
  TabSwitcherOverlay& operator=(const TabSwitcherOverlay&) = delete;
  ~TabSwitcherOverlay() override;

  // Shows the overlay centered over `parent` with `items` (up to 5, newest
  // first) and `highlighted_id` selected. Replaces any prior overlay or
  // in-flight fade-out. When `watch_release` is true on Aura, releasing Ctrl
  // commits the highlighted item.
  void Show(views::Widget* parent,
            std::vector<TabSwitcherItem> items,
            uint64_t highlighted_id,
            bool watch_release,
            Callbacks callbacks);

  // Updates the highlighted item while the overlay is open.
  void SetHighlighted(uint64_t item_id);

  // Dismisses the overlay (fading out unless Reduce Motion is enabled or
  // `immediate` is true). Does not invoke callbacks.
  void Dismiss(bool immediate = false);

  bool IsVisible() const;
  uint64_t highlighted_id() const { return highlighted_id_; }

  // views::WidgetObserver:
  void OnWidgetActivationChanged(views::Widget* widget, bool active) override;
  void OnWidgetBoundsChanged(views::Widget* widget,
                             const gfx::Rect& new_bounds) override;
  void OnWidgetDestroying(views::Widget* widget) override;

  // ui::AcceleratorTarget:
  bool AcceleratorPressed(const ui::Accelerator& accelerator) override;
  bool CanHandleAccelerators() const override;

#if defined(USE_AURA)
  // ui::EventHandler:
  void OnKeyEvent(ui::KeyEvent* event) override;
#endif

 private:
  class SwitcherView;

  void LayoutOverParent();
  void UnregisterInputHooks();
  void DestroyWidgetNow();
  void HandleItemClicked(uint64_t item_id);
  void TriggerCommit(uint64_t item_id);
  void TriggerCancel();

  raw_ptr<views::Widget> parent_ = nullptr;
  raw_ptr<views::FocusManager> focus_manager_ = nullptr;
  std::unique_ptr<views::Widget> widget_;
  raw_ptr<SwitcherView> view_ = nullptr;
  base::ScopedObservation<views::Widget, views::WidgetObserver>
      parent_observation_{this};

#if defined(USE_AURA)
  raw_ptr<aura::Window> aura_root_ = nullptr;
#endif

  Callbacks callbacks_;
  uint64_t highlighted_id_ = 0;
  bool watch_release_ = false;
  bool closing_ = false;
  base::OneShotTimer fade_timer_;
  base::WeakPtrFactory<TabSwitcherOverlay> weak_factory_{this};
};

}  // namespace myarc

#endif  // MYARC_TAB_SWITCHER_H_
