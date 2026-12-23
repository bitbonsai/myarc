#ifndef MYARC_CONTROL_PROMPT_H_
#define MYARC_CONTROL_PROMPT_H_

#include <memory>
#include <string>

#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "ui/base/models/image_model.h"
#include "ui/gfx/native_ui_types.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_observer.h"

namespace myarc {

// A frosted-glass card anchored below the sidebar's location bar (or top-left
// when the sidebar is collapsed) that asks a yes or no question, such as
// whether a control client may use the Agent Space: "<client> wants to control
// your Agent Space", with Allow and Don't allow. It shows without activating
// the window. UI sequence only; `parent` must outlive it or close first.
class ControlPrompt : public views::WidgetObserver {
 public:
  enum class Answer { kAllow, kDecline, kClosed };
  using Done = base::OnceCallback<void(Answer)>;
  // The card's text. `accept` answers kAllow and `decline` kDecline.
  struct Copy {
    std::u16string title;
    std::u16string body;
    std::u16string decline;
    std::u16string accept;
    bool centered = false;
    bool show_close_dot = false;
    // A checkbox above the buttons, such as "Don't ask again", when set.
    std::u16string option;
    bool option_default_checked = false;
    // Takes keyboard focus: Return accepts and Escape declines.
    bool activatable = false;
    // Shown left of the title, such as the app icon, or centered above it when
    // `center_icon` is set.
    ui::ImageModel icon;
    bool center_icon = false;
  };

  // `client` is already cleaned for display. `shared_tabs` says the user
  // shared tabs with agents, which the body then names. `done` runs once,
  // with kClosed when the window goes away first, and never after this object
  // is gone.
  ControlPrompt(views::Widget& parent,
                const std::u16string& client,
                bool show_agent_default,
                bool shared_tabs,
                Done done);
  ControlPrompt(views::Widget& parent, const Copy& copy, Done done);
  ControlPrompt(const ControlPrompt&) = delete;
  ControlPrompt& operator=(const ControlPrompt&) = delete;
  ~ControlPrompt() override;

  // Invalidates pending answers when the host removes this prompt.
  void Cancel();
  // Presses accept (Allow) or decline (Don't allow), for test hooks.
  void PressForTesting(bool allow);
  // Whether the option checkbox was checked when the prompt was answered.
  bool option_checked() const { return option_checked_; }

 private:
  void Finish(Answer answer);
  // views::WidgetObserver:
  void OnWidgetDestroying(views::Widget* widget) override;

  std::unique_ptr<views::Widget> widget_;
  Done done_;
  bool option_checked_ = false;
  base::ScopedObservation<views::Widget, views::WidgetObserver> observation_{
      this};
  base::WeakPtrFactory<ControlPrompt> weak_factory_{this};
};

// Asks "Quit myArc?" centered over `window`, with Cancel, Quit and a "Don't
// ask again" checkbox. `done` gets whether to quit and whether the box was
// checked. Returns false, without running `done`, when `window` has no
// widget. One prompt at a time.
bool ShowQuitPrompt(gfx::NativeWindow window,
                    const ui::ImageModel& icon,
                    base::OnceCallback<void(bool quit, bool dont_ask)> done);
bool IsQuitPromptShowing();

}  // namespace myarc

#endif  // MYARC_CONTROL_PROMPT_H_
