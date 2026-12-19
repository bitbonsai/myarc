#ifndef MYARC_UNDO_CLOSE_H_
#define MYARC_UNDO_CLOSE_H_

#include <optional>

#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "base/timer/timer.h"
#include "components/sessions/core/session_id.h"
#include "components/sessions/core/tab_restore_service_observer.h"
#include "ui/base/accelerators/accelerator.h"
#include "ui/views/widget/widget_observer.h"

class BrowserWindowInterface;

namespace sessions {
class TabRestoreService;
}  // namespace sessions

namespace views {
class FocusManager;
class Widget;
}  // namespace views

namespace myarc {

// Undo close: after a tab or split pane of one window closes, a "Tab closed"
// toast with an Undo button shows for a few seconds. While it shows, Cmd+Z
// (Ctrl+Z on Linux) reopens that tab, unless focus is in an editable field,
// whose own Undo keeps the key. Cmd+Shift+T is untouched. One per window,
// owned by its BrowserWorkspaceAdapter. UI sequence only.
class UndoCloseToast final : public ui::AcceleratorTarget,
                             public views::WidgetObserver,
                             public sessions::TabRestoreServiceObserver {
 public:
  static constexpr char kToastId[] = "undo_close";

  explicit UndoCloseToast(BrowserWindowInterface& browser);
  UndoCloseToast(const UndoCloseToast&) = delete;
  UndoCloseToast& operator=(const UndoCloseToast&) = delete;
  ~UndoCloseToast() override;

  // A tab of this window closed into TabRestoreService entry `entry`. Always
  // arms Cmd+Z for kToastDuration; when `show_toast` is true (closing the last
  // live tab in a Space), also shows the "Tab closed" toast.
  void Show(SessionID entry, bool show_toast = true);

  // Arms Cmd+Z for a non-TabRestoreService close (such as closing a Peek card)
  // for kToastDuration.
  void ShowCustom(base::OnceCallback<bool()> on_undo);

  // Reopens the closed tab or Peek. False when its entry is gone, for example
  // after Cmd+Shift+T reopened it already.
  bool Undo();

  bool armed() const { return entry_.has_value() || !custom_undo_.is_null(); }

  // ui::AcceleratorTarget:
  bool AcceleratorPressed(const ui::Accelerator& accelerator) override;
  bool CanHandleAccelerators() const override;

  // views::WidgetObserver:
  void OnWidgetDestroying(views::Widget* widget) override;

  // sessions::TabRestoreServiceObserver:
  void TabRestoreServiceChanged(sessions::TabRestoreService* service) override;
  void TabRestoreServiceDestroyed(
      sessions::TabRestoreService* service) override;

 private:
  views::Widget* Parent() const;
  sessions::TabRestoreService* Service() const;
  bool HasEntry() const;
  // Whether Cmd+Z belongs to the focused field: a text field, the omnibox,
  // or an editable element of the focused page.
  bool FocusIsEditable() const;
  void OnUndoPressed();
  void OnToastDismissed(int generation);
  // Stops listening for Cmd+Z and hides the toast if it shows.
  void Disarm(bool hide_toast);

  const raw_ptr<BrowserWindowInterface> browser_;
  std::optional<SessionID> entry_;
  base::OnceCallback<bool()> custom_undo_;
  // Each Show bumps this, so a replaced toast's dismissal leaves the new one.
  int generation_ = 0;
  raw_ptr<views::Widget> widget_ = nullptr;
  raw_ptr<views::FocusManager> focus_manager_ = nullptr;
  base::ScopedObservation<views::Widget, views::WidgetObserver>
      widget_observation_{this};
  base::ScopedObservation<sessions::TabRestoreService,
                          sessions::TabRestoreServiceObserver>
      service_observation_{this};
  base::OneShotTimer silent_disarm_timer_;
  base::WeakPtrFactory<UndoCloseToast> weak_factory_{this};
};

}  // namespace myarc

#endif  // MYARC_UNDO_CLOSE_H_
