#ifndef MYARC_DEFAULT_BROWSER_TOAST_H_
#define MYARC_DEFAULT_BROWSER_TOAST_H_

#include <memory>

#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/timer/timer.h"

namespace views {
class View;
class Widget;
}  // namespace views

namespace myarc {

// "Make myArc your default browser?" in the copied URL toast's pill, at the
// window's top-right, with Make Default and a close button. The welcome
// shows it once, as the quick start page opens. It fades out after 15 s, on
// either button, or when the window goes. Presentation only: the caller makes
// the request. UI sequence only; `parent` must outlive it.
class DefaultBrowserToast {
 public:
  DefaultBrowserToast(views::Widget* parent, base::OnceClosure make_default);
  DefaultBrowserToast(const DefaultBrowserToast&) = delete;
  DefaultBrowserToast& operator=(const DefaultBrowserToast&) = delete;
  ~DefaultBrowserToast();

  void Show();
  bool IsShowing() const;

 private:
  void MakeDefault();
  void FadeOut();
  void Hide();

  raw_ptr<views::Widget> parent_;
  base::OnceClosure make_default_;
  std::unique_ptr<views::Widget> widget_;
  raw_ptr<views::View> contents_ = nullptr;
  base::OneShotTimer timer_;
};

}  // namespace myarc

#endif  // MYARC_DEFAULT_BROWSER_TOAST_H_
