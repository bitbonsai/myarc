#include "myarc/split_pane_header.h"

#include <algorithm>
#include <utility>

#include "base/functional/bind.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/color/chrome_color_id.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "components/url_formatter/url_formatter.h"
#include "components/vector_icons/vector_icons.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/reload_type.h"
#include "content/public/browser/web_contents.h"
#include "myarc/command_ids.h"
#include "myarc/icons.h"
#include "myarc/site_control_center_view.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/base/models/image_model.h"
#include "ui/base/mojom/menu_source_type.mojom.h"
#include "ui/color/color_id.h"
#include "ui/color/color_provider.h"
#include "ui/events/event.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/gfx/geometry/rounded_corners_f.h"
#include "ui/menus/simple_menu_model.h"
#include "ui/views/background.h"
#include "ui/views/controls/button/image_button.h"
#include "ui/views/controls/button/image_button_factory.h"
#include "ui/views/controls/button/label_button.h"
#include "ui/views/controls/highlight_path_generator.h"
#include "ui/views/controls/menu/menu_runner.h"
#include "ui/views/controls/webview/webview.h"
#include "url/gurl.h"

namespace myarc {

namespace {

constexpr int kButtonSize = 24;
constexpr int kIconSize = 14;
constexpr int kLinkIconSize = 12;
constexpr int kEdgePadding = 6;
constexpr int kButtonGap = 2;
constexpr int kDomainMaxWidth = 260;
// An inactive pane's controls fade to this alpha; the focused pane's sit at
// the page text's full strength.
constexpr SkAlpha kActiveAlpha = 0xD9;
constexpr SkAlpha kInactiveAlpha = 0x73;

enum MenuCommand { kSeparateAllTabs, kExpandCurrentSplit };

std::unique_ptr<views::ImageButton> MakeButton(
    views::Button::PressedCallback callback,
    const std::u16string& name) {
  auto button = views::CreateVectorImageButton(std::move(callback));
  button->SetPreferredSize(gfx::Size(kButtonSize, kButtonSize));
  button->SetAccessibleName(name);
  button->SetTooltipText(name);
  views::InstallCircleHighlightPathGenerator(button.get());
  return button;
}

std::u16string FormatDomain(const GURL& url) {
  if (!url.is_valid() || url.IsAboutBlank()) {
    return std::u16string();
  }
  return url_formatter::FormatUrl(
      url,
      url_formatter::kFormatUrlOmitDefaults |
          url_formatter::kFormatUrlOmitTrivialSubdomains |
          url_formatter::kFormatUrlOmitHTTPS |
          url_formatter::kFormatUrlTrimAfterHost,
      base::UnescapeRule::SPACES, nullptr, nullptr, nullptr);
}

}  // namespace

SplitPaneHeader::SplitPaneHeader(BrowserWindowInterface* browser,
                                 views::WebView* web_view)
    : browser_(browser) {
  SetNotifyEnterExitOnChild(true);
  SetVisible(false);

  back_ = AddChildView(MakeButton(
      base::BindRepeating(&SplitPaneHeader::GoBack, base::Unretained(this)),
      u"Back"));
  forward_ = AddChildView(MakeButton(
      base::BindRepeating(&SplitPaneHeader::GoForward, base::Unretained(this)),
      u"Forward"));
  reload_ = AddChildView(MakeButton(
      base::BindRepeating(&SplitPaneHeader::Reload, base::Unretained(this)),
      u"Reload"));

  domain_ = AddChildView(std::make_unique<views::LabelButton>(
      base::BindRepeating(&SplitPaneHeader::CopyUrl, base::Unretained(this)),
      std::u16string()));
  domain_->SetTooltipText(u"Copy URL");
  domain_->SetImageLabelSpacing(5);
  domain_->SetBorder(nullptr);
  domain_->SetMaxSize(gfx::Size(kDomainMaxWidth, kButtonSize));
  domain_->SetElideBehavior(gfx::ELIDE_HEAD);
  domain_->SetHorizontalAlignment(gfx::ALIGN_CENTER);

  site_controls_ = AddChildView(
      MakeButton(base::BindRepeating(&SplitPaneHeader::ShowSiteControls,
                                     base::Unretained(this)),
                 u"Site Controls"));
  split_menu_ = AddChildView(
      MakeButton(base::BindRepeating(&SplitPaneHeader::ShowSplitMenu,
                                     base::Unretained(this)),
                 u"Split View"));
  close_ = AddChildView(MakeButton(
      base::BindRepeating(&SplitPaneHeader::ClosePane, base::Unretained(this)),
      u"Close"));

  menu_model_ = std::make_unique<ui::SimpleMenuModel>(this);
  menu_model_->AddItem(kSeparateAllTabs, u"Separate All Tabs");
  menu_model_->AddItem(kExpandCurrentSplit, u"Expand Current Split");

  attached_subscription_ =
      web_view->AddWebContentsAttachedCallback(base::BindRepeating(
          &SplitPaneHeader::OnWebContentsAttached, base::Unretained(this)));
  detached_subscription_ =
      web_view->AddWebContentsDetachedCallback(base::BindRepeating(
          &SplitPaneHeader::OnWebContentsDetached, base::Unretained(this)));
  Observe(web_view->web_contents());
  Update();
}

SplitPaneHeader::~SplitPaneHeader() = default;

void SplitPaneHeader::SetActive(bool active) {
  if (active_ == active) {
    return;
  }
  active_ = active;
  Update();
}

void SplitPaneHeader::SetTopRadius(float radius) {
  if (top_radius_ == radius) {
    return;
  }
  top_radius_ = radius;
  SetBackground(views::CreateRoundedRectBackground(
      kColorToolbar, gfx::RoundedCornersF(radius, radius, 0, 0)));
}

void SplitPaneHeader::Layout(PassKey) {
  const int y = (height() - kButtonSize) / 2;
  int left = kEdgePadding;
  for (views::View* button : {back_.get(), forward_.get(), reload_.get()}) {
    if (button->GetVisible()) {
      button->SetBounds(left, y, kButtonSize, kButtonSize);
      left += kButtonSize + kButtonGap;
    }
  }
  int right = width() - kEdgePadding;
  for (views::View* button :
       {close_.get(), split_menu_.get(), site_controls_.get()}) {
    if (button->GetVisible()) {
      right -= kButtonSize;
      button->SetBounds(right, y, kButtonSize, kButtonSize);
      right -= kButtonGap;
    }
  }
  // Centre the domain on the pane, then keep it clear of both button groups.
  const int room = std::max(0, right - left - 2 * kButtonGap);
  const int domain_width = std::min(domain_->GetPreferredSize().width(), room);
  int x = (width() - domain_width) / 2;
  x = std::clamp(
      x, left + kButtonGap,
      std::max(left + kButtonGap, right - kButtonGap - domain_width));
  domain_->SetBounds(x, y, domain_width, kButtonSize);
}

gfx::Size SplitPaneHeader::CalculatePreferredSize(
    const views::SizeBounds& available_size) const {
  return gfx::Size(0, kHeight);
}

void SplitPaneHeader::OnThemeChanged() {
  views::View::OnThemeChanged();
  UpdateColors();
}

void SplitPaneHeader::OnMouseEntered(const ui::MouseEvent& event) {
  hovered_ = true;
  Update();
}

void SplitPaneHeader::OnMouseExited(const ui::MouseEvent& event) {
  hovered_ = false;
  Update();
}

bool SplitPaneHeader::OnMousePressed(const ui::MouseEvent& event) {
  Focus();
  return true;
}

void SplitPaneHeader::DidFinishNavigation(content::NavigationHandle* handle) {
  if (handle->IsInPrimaryMainFrame()) {
    Update();
  }
}

void SplitPaneHeader::NavigationEntryChanged(
    const content::EntryChangedDetails& details) {
  Update();
}

void SplitPaneHeader::DidStopLoading() {
  Update();
}

void SplitPaneHeader::ExecuteCommand(int command_id, int event_flags) {
  Focus();
  chrome::ExecuteCommand(browser_, command_id == kSeparateAllTabs
                                       ? IDC_MYARC_SEPARATE_SPLIT
                                       : IDC_MYARC_EXPAND_SPLIT);
}

void SplitPaneHeader::OnWebContentsAttached(views::WebView* web_view) {
  Observe(web_view->web_contents());
  Update();
}

void SplitPaneHeader::OnWebContentsDetached(views::WebView* web_view) {
  Observe(nullptr);
  Update();
}

void SplitPaneHeader::Focus() {
  if (!web_contents()) {
    return;
  }
  TabStripModel* const model = browser_->GetTabStripModel();
  const int index = model->GetIndexOfWebContents(web_contents());
  if (index != TabStripModel::kNoTab && index != model->active_index()) {
    model->ActivateTabAt(index);
  }
}

void SplitPaneHeader::GoBack() {
  if (web_contents() && web_contents()->GetController().CanGoBack()) {
    web_contents()->GetController().GoBack();
  }
}

void SplitPaneHeader::GoForward() {
  if (web_contents() && web_contents()->GetController().CanGoForward()) {
    web_contents()->GetController().GoForward();
  }
}

void SplitPaneHeader::Reload() {
  if (web_contents()) {
    web_contents()->GetController().Reload(content::ReloadType::NORMAL, true);
  }
}

void SplitPaneHeader::CopyUrl() {
  Focus();
  chrome::ExecuteCommand(browser_, IDC_COPY_URL);
}

void SplitPaneHeader::ShowSiteControls() {
  Focus();
  ToggleSiteControlCenter(*browser_, site_controls_);
}

void SplitPaneHeader::ShowSplitMenu() {
  Focus();
  menu_runner_ = std::make_unique<views::MenuRunner>(
      menu_model_.get(), views::MenuRunner::HAS_MNEMONICS);
  menu_runner_->RunMenuAt(
      GetWidget(), nullptr, split_menu_->GetAnchorBoundsInScreen(),
      views::MenuAnchorPosition::kTopRight, ui::mojom::MenuSourceType::kMouse);
}

void SplitPaneHeader::ClosePane() {
  if (!web_contents()) {
    return;
  }
  TabStripModel* const model = browser_->GetTabStripModel();
  if (model->GetIndexOfWebContents(web_contents()) == TabStripModel::kNoTab) {
    return;
  }
  model->CloseWebContents(web_contents(),
                          TabCloseTypes::CLOSE_USER_GESTURE |
                              TabCloseTypes::CLOSE_CREATE_HISTORICAL_TAB);
}

void SplitPaneHeader::Update() {
  content::WebContents* const page = web_contents();
  back_->SetEnabled(page && page->GetController().CanGoBack());
  forward_->SetEnabled(page && page->GetController().CanGoForward());
  reload_->SetVisible(active_ || hovered_);
  site_controls_->SetVisible(active_);
  split_menu_->SetVisible(active_);

  const GURL url = page ? page->GetLastCommittedURL() : GURL();
  domain_->SetText(FormatDomain(url.is_valid() ? url
                                : page         ? page->GetVisibleURL()
                                               : GURL()));
  domain_->SetAccessibleName(u"Copy URL " + std::u16string(domain_->GetText()));
  UpdateColors();
  InvalidateLayout();
}

void SplitPaneHeader::UpdateColors() {
  const ui::ColorProvider* const provider = GetColorProvider();
  if (!provider) {
    return;
  }
  const SkColor ink = provider->GetColor(ui::kColorSysOnSurface);
  const SkColor color =
      SkColorSetA(ink, active_ ? kActiveAlpha : kInactiveAlpha);
  const views::IconColors colors(color, SkColorSetA(ink, 0x40),
                                 ui::kColorSysOnSurface);
  views::SetImageFromVectorIconWithColor(back_, vector_icons::kArrowBackIcon,
                                         kIconSize, colors);
  views::SetImageFromVectorIconWithColor(
      forward_, vector_icons::kArrowForwardIcon, kIconSize, colors);
  views::SetImageFromVectorIconWithColor(reload_, vector_icons::kRefreshIcon,
                                         kIconSize, colors);
  views::SetImageFromVectorIconWithColor(site_controls_, kSlidersHorizontalIcon,
                                         kIconSize, colors);
  views::SetImageFromVectorIconWithColor(split_menu_, kSpaceMoreIcon, kIconSize,
                                         colors);
  views::SetImageFromVectorIconWithColor(close_, vector_icons::kCloseIcon,
                                         kIconSize, colors);
  domain_->SetImageModel(views::Button::STATE_NORMAL,
                         ui::ImageModel::FromVectorIcon(vector_icons::kLinkIcon,
                                                        color, kLinkIconSize));
  for (auto state : {views::Button::STATE_NORMAL, views::Button::STATE_HOVERED,
                     views::Button::STATE_PRESSED}) {
    domain_->SetTextColor(state,
                          state == views::Button::STATE_NORMAL ? color : ink);
  }
  if (!background()) {
    SetBackground(views::CreateRoundedRectBackground(
        kColorToolbar, gfx::RoundedCornersF(top_radius_, top_radius_, 0, 0)));
  }
}

BEGIN_METADATA(SplitPaneHeader)
END_METADATA

}  // namespace myarc
