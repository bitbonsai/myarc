#ifndef MYARC_SPLIT_PANE_HEADER_H_
#define MYARC_SPLIT_PANE_HEADER_H_

#include <cstdint>
#include <memory>
#include <optional>

#include "base/callback_list.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/timer/timer.h"
#include "content/public/browser/web_contents_observer.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/menus/simple_menu_model.h"
#include "ui/views/view.h"

class BrowserWindowInterface;

namespace views {
class ImageButton;
class MenuRunner;
class WebView;
}  // namespace views

namespace myarc {

class SplitPaneDomainButton;

// Arc's per-pane header in Split View: a slim bar at the top of each pane's
// page card. Back, Forward and Reload sit on the left, the pane's domain in
// the middle (a click copies its URL), and Site Controls, the split menu and
// Close on the right. Site Controls and the split menu show on the focused
// pane only, on a soft pill while hovered or open; Reload shows on the
// focused or hovered pane. An inactive pane's controls are dimmed. The bar sits above the page, tinted from the page's
// background, so it never covers page content. One per ContentsContainerView,
// on the UI sequence.
class SplitPaneHeader : public views::View,
                        public content::WebContentsObserver,
                        public ui::SimpleMenuModel::Delegate {
  METADATA_HEADER(SplitPaneHeader, views::View)

 public:
  static constexpr int kHeight = 34;

  // `browser` owns the window that holds `web_view`; both outlive this.
  SplitPaneHeader(BrowserWindowInterface* browser, views::WebView* web_view);
  SplitPaneHeader(const SplitPaneHeader&) = delete;
  SplitPaneHeader& operator=(const SplitPaneHeader&) = delete;
  ~SplitPaneHeader() override;

  void SetActive(bool active);
  // The page card's top corner radius, so the header fills the card's top.
  void SetTopRadius(float radius);

  // views::View:
  void Layout(PassKey) override;
  gfx::Size CalculatePreferredSize(
      const views::SizeBounds& available_size) const override;
  void OnThemeChanged() override;
  void VisibilityChanged(views::View* starting_from, bool is_visible) override;
  void OnPaint(gfx::Canvas* canvas) override;
  void OnMouseEntered(const ui::MouseEvent& event) override;
  void OnMouseExited(const ui::MouseEvent& event) override;
  bool OnMousePressed(const ui::MouseEvent& event) override;

  // content::WebContentsObserver:
  void DidFinishNavigation(content::NavigationHandle* handle) override;
  void NavigationEntryChanged(
      const content::EntryChangedDetails& details) override;
  void DidFirstVisuallyNonEmptyPaint() override;
  void DidStopLoading() override;
  void DidChangeThemeColor() override;
  void OnBackgroundColorChanged() override;

  // ui::SimpleMenuModel::Delegate:
  bool IsCommandIdEnabled(int command_id) const override;
  void ExecuteCommand(int command_id, int event_flags) override;

 private:
  void OnWebContentsAttached(views::WebView* web_view);
  void OnWebContentsDetached(views::WebView* web_view);
  // Makes this pane the split's focused pane, so window commands act on it.
  void Focus();
  void GoBack();
  void GoForward();
  void Reload();
  void CopyUrl();
  void ShowSiteControls();
  void ShowSplitMenu();
  void OnSplitMenuClosed();
  // Repaints the Site Controls pill until its popover closes.
  void WatchSiteControls();
  // This pane's place in its split, 0 first, or -1 outside a split.
  int PaneIndex() const;
  void ClosePane();
  void Update();
  void UpdateColors();
  void ResetSampledColor();
  void SampleTopColor();
  void OnTopColorSampled(uint64_t generation, std::optional<SkColor> color);

  raw_ptr<BrowserWindowInterface> browser_;
  bool active_ = false;
  bool hovered_ = false;
  float top_radius_ = 0;
  // The bar colour UpdateColors last picked.
  SkColor tint_ = SK_ColorTRANSPARENT;
  // The icons' full-strength colour on `tint_`, which the pills fade.
  SkColor ink_ = SK_ColorBLACK;
  bool split_menu_open_ = false;
  base::RepeatingTimer site_controls_watch_;
  // Colour sampled from the top edge of the rendered page when no theme-color
  // is set, so hero photos, gradients and navbars blend into the bar.
  std::optional<SkColor> sampled_top_color_;
  uint64_t sample_generation_ = 0;

  raw_ptr<views::ImageButton> back_ = nullptr;
  raw_ptr<views::ImageButton> forward_ = nullptr;
  raw_ptr<views::ImageButton> reload_ = nullptr;
  raw_ptr<SplitPaneDomainButton> domain_ = nullptr;
  raw_ptr<views::ImageButton> site_controls_ = nullptr;
  raw_ptr<views::ImageButton> split_menu_ = nullptr;
  raw_ptr<views::ImageButton> close_ = nullptr;

  std::unique_ptr<ui::SimpleMenuModel> menu_model_;
  std::unique_ptr<views::MenuRunner> menu_runner_;
  base::CallbackListSubscription attached_subscription_;
  base::CallbackListSubscription detached_subscription_;
  base::CallbackListSubscription site_controls_state_;
  base::CallbackListSubscription split_menu_state_;
  base::WeakPtrFactory<SplitPaneHeader> weak_factory_{this};
};

}  // namespace myarc

#endif  // MYARC_SPLIT_PANE_HEADER_H_
