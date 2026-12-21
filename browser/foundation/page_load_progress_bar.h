#ifndef MYARC_PAGE_LOAD_PROGRESS_BAR_H_
#define MYARC_PAGE_LOAD_PROGRESS_BAR_H_

#include "base/callback_list.h"
#include "base/memory/raw_ptr.h"
#include "base/timer/timer.h"
#include "content/public/browser/web_contents_observer.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/views/view.h"

namespace views {
class WebView;
}  // namespace views

namespace myarc {

// Thin animated loading progress bar floating along the top edge of a page
// card. Gives immediate visual feedback on Cmd+R / navigation even on slow
// server responses or when the sidebar is collapsed.
class PageLoadProgressBar : public views::View,
                            public content::WebContentsObserver {
  METADATA_HEADER(PageLoadProgressBar, views::View)

 public:
  // 2px core beam + 5px downward neon glow aura (click-through, zero shift).
  static constexpr int kHeight = 7;

  explicit PageLoadProgressBar(views::WebView* web_view);
  PageLoadProgressBar(const PageLoadProgressBar&) = delete;
  PageLoadProgressBar& operator=(const PageLoadProgressBar&) = delete;
  ~PageLoadProgressBar() override;

  // Match the top corner curvature of the page card so the bar and its glow
  // never overhang rounded corners.
  void SetTopCornerRadii(float top_left, float top_right);

  // views::View:
  void OnPaint(gfx::Canvas* canvas) override;

 private:
  // content::WebContentsObserver:
  void DidStartLoading() override;
  void DidStopLoading() override;
  void LoadProgressChanged(double progress) override;

  void OnWebContentsAttached(views::WebView* web_view);
  void OnWebContentsDetached(views::WebView* web_view);
  void SyncToCurrentWebContents();
  void StartAnimation();
  void OnTick();
  void HideImmediate();

  raw_ptr<views::WebView> web_view_ = nullptr;
  base::CallbackListSubscription attached_subscription_;
  base::CallbackListSubscription detached_subscription_;

  double displayed_progress_ = 0.0;
  double target_progress_ = 0.0;
  float opacity_ = 0.0f;
  float top_left_radius_ = 0.0f;
  float top_right_radius_ = 0.0f;
  bool loading_ = false;
  bool finishing_ = false;
  base::RepeatingTimer timer_;
};

}  // namespace myarc

#endif  // MYARC_PAGE_LOAD_PROGRESS_BAR_H_
