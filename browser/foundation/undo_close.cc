#include "myarc/undo_close.h"

#include <utility>

#include "base/functional/bind.h"
#include "base/time/time.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/sessions/tab_restore_service_factory.h"
#include "chrome/browser/ui/browser_live_tab_context.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "components/sessions/core/tab_restore_service.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"
#include "myarc/toast.h"
#include "ui/base/accelerators/accelerator_manager.h"
#include "ui/base/base_window.h"
#include "ui/base/ime/text_input_type.h"
#include "ui/base/window_open_disposition.h"
#include "ui/events/event_constants.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/views/controls/textfield/textfield.h"
#include "ui/views/controls/webview/webview.h"
#include "ui/views/focus/focus_manager.h"
#include "ui/views/view.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/widget.h"

namespace myarc {
namespace {

constexpr base::TimeDelta kToastDuration = base::Seconds(5);

// Cmd+Z on macOS, Ctrl+Z elsewhere.
ui::Accelerator UndoAccelerator() {
  return ui::Accelerator(ui::VKEY_Z, ui::EF_PLATFORM_ACCELERATOR);
}

}  // namespace

UndoCloseToast::UndoCloseToast(BrowserWindowInterface& browser)
    : browser_(&browser) {}

UndoCloseToast::~UndoCloseToast() {
  Disarm(/*hide_toast=*/false);
}

void UndoCloseToast::Show(SessionID entry, bool show_toast) {
  views::Widget* parent = Parent();
  sessions::TabRestoreService* service = Service();
  // A toast on an ordered-out window would show it (ShowInactive).
  if (!parent || !parent->IsVisible() || parent->IsClosed() || !service) {
    return;
  }
  if (parent != widget_) {
    Disarm(/*hide_toast=*/true);
    widget_ = parent;
    widget_observation_.Observe(parent);
  }
  entry_ = entry;
  custom_undo_.Reset();
  if (!service_observation_.IsObserving()) {
    service_observation_.Observe(service);
  }
  if (!focus_manager_) {
    focus_manager_ = parent->GetFocusManager();
    // High priority, so on macOS the window sees Cmd+Z before the page or the
    // Edit menu does. AcceleratorPressed hands it back for editable fields.
    if (focus_manager_) {
      focus_manager_->RegisterAccelerator(
          UndoAccelerator(), ui::AcceleratorManager::kHighPriority, this);
    }
  }

  silent_disarm_timer_.Stop();
  const int generation = ++generation_;
  if (!show_toast) {
    if (IsToastShowing(parent, kToastId)) {
      DismissToast(parent, kToastId);
    }
    silent_disarm_timer_.Start(
        FROM_HERE, kToastDuration,
        base::BindOnce(&UndoCloseToast::OnToastDismissed,
                       weak_factory_.GetWeakPtr(), generation));
    return;
  }

  ToastSpec spec;
  spec.id = kToastId;
  spec.title = u"Tab closed";
  spec.primary_label = u"Undo";
  spec.on_primary = base::BindOnce(&UndoCloseToast::OnUndoPressed,
                                   weak_factory_.GetWeakPtr());
  spec.on_dismiss = base::BindOnce(&UndoCloseToast::OnToastDismissed,
                                   weak_factory_.GetWeakPtr(), generation);
  spec.duration = kToastDuration;
  // ToastView is an alert and announces its title, so VoiceOver reads it.
  ShowToast(parent, std::move(spec));
}

void UndoCloseToast::ShowCustom(base::OnceCallback<bool()> on_undo) {
  views::Widget* parent = Parent();
  if (!parent || !parent->IsVisible() || parent->IsClosed() ||
      on_undo.is_null()) {
    return;
  }
  if (parent != widget_) {
    Disarm(/*hide_toast=*/true);
    widget_ = parent;
    widget_observation_.Observe(parent);
  }
  entry_.reset();
  service_observation_.Reset();
  custom_undo_ = std::move(on_undo);
  if (!focus_manager_) {
    focus_manager_ = parent->GetFocusManager();
    if (focus_manager_) {
      focus_manager_->RegisterAccelerator(
          UndoAccelerator(), ui::AcceleratorManager::kHighPriority, this);
    }
  }
  silent_disarm_timer_.Stop();
  const int generation = ++generation_;
  if (IsToastShowing(parent, kToastId)) {
    DismissToast(parent, kToastId);
  }
  silent_disarm_timer_.Start(
      FROM_HERE, kToastDuration,
      base::BindOnce(&UndoCloseToast::OnToastDismissed,
                     weak_factory_.GetWeakPtr(), generation));
}

bool UndoCloseToast::Undo() {
  if (!custom_undo_.is_null()) {
    base::OnceCallback<bool()> callback = std::move(custom_undo_);
    Disarm(/*hide_toast=*/true);
    return std::move(callback).Run();
  }
  if (!entry_ || !HasEntry()) {
    Disarm(/*hide_toast=*/true);
    return false;
  }
  const SessionID entry = *entry_;
  sessions::TabRestoreService* service = Service();
  sessions::LiveTabContext* context = BrowserLiveTabContext::From(browser_);
  Disarm(/*hide_toast=*/true);
  if (!service || !context) {
    return false;
  }
  // Like Cmd+Shift+T, but for this close exactly. Restoring can close this
  // window, so nothing here runs after it.
  service->RestoreEntryById(context, entry, WindowOpenDisposition::kUnknown);
  return true;
}

bool UndoCloseToast::AcceleratorPressed(const ui::Accelerator& accelerator) {
  if (accelerator != UndoAccelerator() || !armed() || FocusIsEditable()) {
    return false;
  }
  return Undo();
}

bool UndoCloseToast::CanHandleAccelerators() const {
  return armed();
}

void UndoCloseToast::OnWidgetDestroying(views::Widget* widget) {
  // The focus manager goes with the widget.
  silent_disarm_timer_.Stop();
  focus_manager_ = nullptr;
  entry_.reset();
  custom_undo_.Reset();
  service_observation_.Reset();
  widget_observation_.Reset();
  widget_ = nullptr;
}

void UndoCloseToast::TabRestoreServiceChanged(
    sessions::TabRestoreService* service) {
  // Cmd+Shift+T or the History menu reopened the tab: nothing is left to undo.
  if (entry_ && !HasEntry()) {
    Disarm(/*hide_toast=*/true);
  }
}

void UndoCloseToast::TabRestoreServiceDestroyed(
    sessions::TabRestoreService* service) {
  service_observation_.Reset();
  Disarm(/*hide_toast=*/false);
}

views::Widget* UndoCloseToast::Parent() const {
  ui::BaseWindow* window = browser_->GetWindow();
  return window ? views::Widget::GetWidgetForNativeWindow(
                      window->GetNativeWindow())
                : nullptr;
}

sessions::TabRestoreService* UndoCloseToast::Service() const {
  return TabRestoreServiceFactory::GetForProfile(browser_->GetProfile());
}

bool UndoCloseToast::HasEntry() const {
  sessions::TabRestoreService* service = Service();
  if (!service || !entry_) {
    return false;
  }
  for (const auto& entry : service->entries()) {
    if (entry->id == *entry_) {
      return true;
    }
  }
  return false;
}

bool UndoCloseToast::FocusIsEditable() const {
  views::View* focused =
      focus_manager_ ? focus_manager_->GetFocusedView() : nullptr;
  if (!focused) {
    // Nothing native has focus: ask the page on screen.
    content::WebContents* page =
        browser_->GetActiveTabInterface()
            ? browser_->GetActiveTabInterface()->GetContents()
            : nullptr;
    return page && page->IsFocusedElementEditable();
  }
  // A page pane: its focused element decides (input, textarea,
  // contenteditable, in any frame).
  for (views::View* view = focused; view; view = view->parent()) {
    if (auto* web_view = views::AsViewClass<views::WebView>(view)) {
      content::WebContents* page = web_view->web_contents();
      return page && page->IsFocusedElementEditable();
    }
  }
  // Native fields: the omnibox, the command bar, the Boost editor and
  // sidebar rename fields are all text fields. A read-only one has no Undo.
  auto* field = views::AsViewClass<views::Textfield>(focused);
  return field && field->GetTextInputType() != ui::TEXT_INPUT_TYPE_NONE;
}

void UndoCloseToast::OnUndoPressed() {
  // The toast is already fading out; it ran no dismissal.
  Undo();
}

void UndoCloseToast::OnToastDismissed(int generation) {
  // Timed out, replaced by another toast, or its window is going away.
  if (generation == generation_) {
    Disarm(/*hide_toast=*/false);
  }
}

void UndoCloseToast::Disarm(bool hide_toast) {
  silent_disarm_timer_.Stop();
  entry_.reset();
  custom_undo_.Reset();
  ++generation_;
  if (focus_manager_) {
    focus_manager_->UnregisterAccelerator(UndoAccelerator(), this);
    focus_manager_ = nullptr;
  }
  service_observation_.Reset();
  if (hide_toast && widget_ && IsToastShowing(widget_, kToastId)) {
    DismissToast(widget_, kToastId);
  }
}

}  // namespace myarc
