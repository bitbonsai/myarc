#include "myarc/split_pane_header.h"

#include <algorithm>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

#include "base/command_line.h"
#include "base/functional/bind.h"
#include "base/task/sequenced_task_runner.h"
#include "base/time/time.h"
#include "cc/paint/paint_flags.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/color/chrome_color_id.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "components/split_tabs/split_tab_visual_data.h"
#include "components/tabs/public/split_tab_data.h"
#include "components/tabs/public/tab_interface.h"
#include "components/url_formatter/url_formatter.h"
#include "components/vector_icons/vector_icons.h"
#include "components/viz/common/frame_sinks/copy_output_result.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/reload_type.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/web_contents.h"
#include "myarc/browser_workspace_adapter.h"
#include "myarc/command_ids.h"
#include "myarc/icons.h"
#include "myarc/site_control_center_view.h"
#include "myarc/test_buildflags.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/base/models/image_model.h"
#include "ui/base/mojom/menu_source_type.mojom.h"
#include "ui/color/color_id.h"
#include "ui/color/color_provider.h"
#include "ui/compositor/layer.h"
#include "ui/events/event.h"
#include "ui/gfx/canvas.h"
#include "ui/gfx/color_utils.h"
#include "ui/gfx/font_list.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/rounded_corners_f.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/geometry/vector2d.h"
#include "ui/gfx/image/image_skia.h"
#include "ui/gfx/paint_vector_icon.h"
#include "ui/gfx/text_elider.h"
#include "ui/gfx/text_utils.h"
#include "ui/menus/simple_menu_model.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/controls/button/image_button.h"
#include "ui/views/controls/button/image_button_factory.h"
#include "ui/views/controls/highlight_path_generator.h"
#include "ui/views/animation/ink_drop.h"
#include "ui/views/controls/menu/menu_runner.h"
#include "ui/views/controls/webview/webview.h"
#include "url/gurl.h"

namespace myarc {

namespace {

constexpr int kButtonSize = 24;
constexpr int kIconSize = 14;
constexpr int kLinkIconSize = 12;
constexpr int kLinkGap = 5;
constexpr int kEdgePadding = 6;
constexpr int kButtonGap = 2;
constexpr int kDomainMaxWidth = 260;
constexpr int kMenuIconSize = 16;
constexpr float kPillRadius = 6;
constexpr SkAlpha kPillAlpha = 0x24;
// An inactive pane's controls fade to this alpha; the focused pane's sit at
// the page text's full strength.
constexpr SkAlpha kActiveAlpha = 0xD9;
constexpr SkAlpha kInactiveAlpha = 0x73;
constexpr int kTopSampleStripHeight = 4;
constexpr int kTopSampleWidth = 16;
constexpr base::TimeDelta kTopSampleTimeout = base::Milliseconds(500);

// Capture and test switches drive the browser without the user: they hold UI
// open, run commands and change the workspace. Only builds with test hooks
// read them.
bool HasMyarcTestSwitch(std::string_view name) {
#if BUILDFLAG(MYARC_TEST_HOOKS)
  return base::CommandLine::ForCurrentProcess()->HasSwitch(name);
#else
  return false;
#endif
}

// Runs one split menu row (left, right, separate or layout) on the first
// focused pane a few seconds in, once, for background captures.
constexpr char kCaptureSplitMenu[] = "myarc-capture-split-menu";

uint8_t MedianChannel(std::vector<uint8_t>& values) {
  const size_t mid = values.size() / 2;
  std::nth_element(values.begin(), values.begin() + mid, values.end());
  return values[mid];
}

std::optional<SkColor> ExtractTopStripColor(const SkBitmap& bitmap) {
  if (bitmap.drawsNothing() || bitmap.width() <= 0 || bitmap.height() <= 0) {
    return std::nullopt;
  }
  std::vector<uint8_t> reds;
  std::vector<uint8_t> greens;
  std::vector<uint8_t> blues;
  reds.reserve(bitmap.width() * bitmap.height());
  greens.reserve(bitmap.width() * bitmap.height());
  blues.reserve(bitmap.width() * bitmap.height());
  for (int y = 0; y < bitmap.height(); ++y) {
    for (int x = 0; x < bitmap.width(); ++x) {
      const SkColor c = bitmap.getColor(x, y);
      if (SkColorGetA(c) < 0x80) {
        continue;
      }
      reds.push_back(SkColorGetR(c));
      greens.push_back(SkColorGetG(c));
      blues.push_back(SkColorGetB(c));
    }
  }
  if (reds.empty()) {
    return std::nullopt;
  }
  return SkColorSetRGB(MedianChannel(reds), MedianChannel(greens),
                       MedianChannel(blues));
}

}  // namespace

// The link icon and domain in the middle of the bar. It paints both itself
// with the colours UpdateColors picks for the glass, so nothing in a stock
// label recolours them, and elides a long domain from the front.
class SplitPaneDomainButton : public views::Button {
  METADATA_HEADER(SplitPaneDomainButton, views::Button)

 public:
  explicit SplitPaneDomainButton(PressedCallback callback)
      : views::Button(std::move(callback)) {
    SetFocusBehavior(FocusBehavior::ACCESSIBLE_ONLY);
  }

  void SetDomain(std::u16string domain) {
    domain_ = std::move(domain);
    GetViewAccessibility().SetName(u"Copy URL " + domain_);
    PreferredSizeChanged();
    SchedulePaint();
  }
  const std::u16string& domain() const { return domain_; }

  void SetColors(SkColor normal, SkColor hovered) {
    normal_ = normal;
    hovered_ = hovered;
    SchedulePaint();
  }

  gfx::Size CalculatePreferredSize(
      const views::SizeBounds& available_size) const override {
    const int text = domain_.empty() ? 0 : gfx::GetStringWidth(domain_, font_);
    return gfx::Size(
        std::min(kDomainMaxWidth, kLinkIconSize + kLinkGap + text + 2),
        kButtonSize);
  }

  void PaintButtonContents(gfx::Canvas* canvas) override {
    const SkColor color =
        GetState() == STATE_HOVERED || GetState() == STATE_PRESSED ? hovered_
                                                                   : normal_;
    const gfx::ImageSkia icon =
        gfx::CreateVectorIcon(vector_icons::kLinkIcon, kLinkIconSize, color);
    const int text_room = std::max(0, width() - kLinkIconSize - kLinkGap - 1);
    const std::u16string text =
        gfx::ElideText(domain_, font_, text_room, gfx::ELIDE_HEAD);
    const int content = kLinkIconSize + kLinkGap +
                        (text.empty() ? 0 : gfx::GetStringWidth(text, font_));
    int x = std::max(0, (width() - content) / 2);
    canvas->DrawImageInt(icon, x, (height() - kLinkIconSize) / 2);
    x += kLinkIconSize + kLinkGap;
    canvas->DrawStringRect(text, font_, color,
                           gfx::Rect(x, 0, width() - x, height()));
  }

 private:
  const gfx::FontList font_;
  std::u16string domain_;
  SkColor normal_ = gfx::kPlaceholderColor;
  SkColor hovered_ = gfx::kPlaceholderColor;
};

BEGIN_METADATA(SplitPaneDomainButton)
END_METADATA

namespace {

enum MenuCommand {
  kMoveLeft,
  kMoveRight,
  kAddRightSplit,
  kAddLeftSplit,
  kSeparate,
  kToggleLayout
};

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
  // A layer of its own clips the bar to the card's top corners.
  SetPaintToLayer();
  layer()->SetFillsBoundsOpaquely(false);
  layer()->SetName("MyarcSplitPaneHeader");

  back_ = AddChildView(MakeButton(
      base::BindRepeating(&SplitPaneHeader::GoBack, base::Unretained(this)),
      u"Back"));
  forward_ = AddChildView(MakeButton(
      base::BindRepeating(&SplitPaneHeader::GoForward, base::Unretained(this)),
      u"Forward"));
  reload_ = AddChildView(MakeButton(
      base::BindRepeating(&SplitPaneHeader::Reload, base::Unretained(this)),
      u"Reload"));

  domain_ = AddChildView(std::make_unique<SplitPaneDomainButton>(
      base::BindRepeating(&SplitPaneHeader::CopyUrl, base::Unretained(this))));
  domain_->SetTooltipText(u"Copy URL");
  // The glass is translucent, so the label must keep the ink UpdateColors
  // picks for the page beneath rather than adjust it for an assumed fill.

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

  // These two paint a rounded pill of their own instead of the round ink.
  for (views::ImageButton* button : {site_controls_.get(), split_menu_.get()}) {
    views::InkDrop::Get(button)->SetMode(views::InkDropHost::InkDropMode::OFF);
    views::InstallRoundRectHighlightPathGenerator(
        button, gfx::Insets(), static_cast<int>(kPillRadius));
  }
  const auto repaint = base::BindRepeating(
      [](SplitPaneHeader* header) { header->SchedulePaint(); },
      base::Unretained(this));
  site_controls_state_ = site_controls_->AddStateChangedCallback(repaint);
  split_menu_state_ = split_menu_->AddStateChangedCallback(repaint);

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
  static bool capture_ran = false;
  const base::CommandLine& command_line =
      *base::CommandLine::ForCurrentProcess();
  if (active_ && !capture_ran && HasMyarcTestSwitch(kCaptureSplitMenu)) {
    capture_ran = true;
    const std::string row = command_line.GetSwitchValueASCII(kCaptureSplitMenu);
    const int command = row == "left"       ? kMoveLeft
                        : row == "right"    ? kMoveRight
                        : row == "separate" ? kSeparate
                                            : kToggleLayout;
    base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(
        FROM_HERE,
        base::BindOnce(
            [](base::WeakPtr<SplitPaneHeader> header, int command) {
              if (header && header->IsCommandIdEnabled(command)) {
                header->ExecuteCommand(command, 0);
              }
            },
            weak_factory_.GetWeakPtr(), command),
        base::Seconds(3));
  }
}

void SplitPaneHeader::SetTopRadius(float radius) {
  if (top_radius_ == radius) {
    return;
  }
  top_radius_ = radius;
  layer()->SetRoundedCornerRadius(gfx::RoundedCornersF(radius, radius, 0, 0));
  SchedulePaint();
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

void SplitPaneHeader::VisibilityChanged(views::View* starting_from,
                                        bool is_visible) {
  views::View::VisibilityChanged(starting_from, is_visible);
  if (is_visible) {
    UpdateColors();
    SampleTopColor();
  }
}

void SplitPaneHeader::OnPaint(gfx::Canvas* canvas) {
  cc::PaintFlags fill;
  fill.setColor(tint_);
  canvas->DrawRect(gfx::RectF(GetLocalBounds()), fill);
  // A hairline separates the bar from pages of the same colour.
  cc::PaintFlags line;
  line.setColor(SkColorSetA(
      color_utils::IsDark(tint_) ? SK_ColorWHITE : SK_ColorBLACK, 0x1A));
  canvas->DrawRect(gfx::RectF(0, height() - 1, width(), 1), line);
  // A soft pill behind Site Controls and the split menu while hovered or
  // while their popover or menu is open.
  const auto pill = [&](views::ImageButton* button, bool open) {
    const bool lit = open || button->GetState() == views::Button::STATE_HOVERED ||
                     button->GetState() == views::Button::STATE_PRESSED;
    if (!button->GetVisible() || !lit) {
      return;
    }
    cc::PaintFlags flags;
    flags.setAntiAlias(true);
    flags.setColor(SkColorSetA(ink_, kPillAlpha));
    canvas->DrawRoundRect(gfx::RectF(button->bounds()), kPillRadius, flags);
  };
  pill(site_controls_, active_ && IsSiteControlCenterShowing(*browser_));
  pill(split_menu_, split_menu_open_);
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
  if (!handle->IsInPrimaryMainFrame() || !handle->HasCommitted()) {
    return;
  }
  if (!handle->IsSameDocument()) {
    ResetSampledColor();
  }
  Update();
  SampleTopColor();
}

void SplitPaneHeader::NavigationEntryChanged(
    const content::EntryChangedDetails& details) {
  Update();
}

void SplitPaneHeader::DidFirstVisuallyNonEmptyPaint() {
  SampleTopColor();
}

void SplitPaneHeader::DidStopLoading() {
  Update();
  SampleTopColor();
}

void SplitPaneHeader::DidChangeThemeColor() {
  UpdateColors();
  if (web_contents() && !web_contents()->GetThemeColor()) {
    SampleTopColor();
  }
}

void SplitPaneHeader::OnBackgroundColorChanged() {
  UpdateColors();
  SampleTopColor();
}

bool SplitPaneHeader::IsCommandIdEnabled(int command_id) const {
  const int pane = PaneIndex();
  switch (command_id) {
    case kMoveLeft:
      return pane > 0;
    case kMoveRight:
      return pane == 0;
    // A split holds two panes until three- and four-pane splits land.
    case kAddRightSplit:
    case kAddLeftSplit:
      return false;
    default:
      return pane >= 0;
  }
}

void SplitPaneHeader::ExecuteCommand(int command_id, int event_flags) {
  Focus();
  switch (command_id) {
    case kMoveLeft:
    case kMoveRight:
      if (auto* adapter = BrowserWorkspaceAdapter::ForBrowser(*browser_)) {
        adapter->SwapSplitPanes();
      }
      return;
    case kSeparate:
      chrome::ExecuteCommand(browser_, IDC_MYARC_SEPARATE_SPLIT);
      return;
    case kToggleLayout: {
      TabStripModel* const model = browser_->GetTabStripModel();
      const int index =
          web_contents() ? model->GetIndexOfWebContents(web_contents())
                         : TabStripModel::kNoTab;
      const auto split = index != TabStripModel::kNoTab
                             ? model->GetSplitForTab(index)
                             : std::nullopt;
      split_tabs::SplitTabData* const data =
          split ? model->GetSplitData(*split) : nullptr;
      if (!data) {
        return;
      }
      model->UpdateSplitLayout(
          *split, data->visual_data()->split_layout() ==
                          split_tabs::SplitTabLayout::kStacked
                      ? split_tabs::SplitTabLayout::kSideBySide
                      : split_tabs::SplitTabLayout::kStacked);
      return;
    }
  }
}

int SplitPaneHeader::PaneIndex() const {
  if (!web_contents()) {
    return -1;
  }
  TabStripModel* const model = browser_->GetTabStripModel();
  const int index = model->GetIndexOfWebContents(web_contents());
  const auto split = index != TabStripModel::kNoTab
                         ? model->GetSplitForTab(index)
                         : std::nullopt;
  split_tabs::SplitTabData* const data =
      split ? model->GetSplitData(*split) : nullptr;
  if (!data) {
    return -1;
  }
  const std::vector<tabs::TabInterface*> panes = data->ListTabs();
  for (size_t i = 0; i < panes.size(); ++i) {
    if (panes[i]->GetContents() == web_contents()) {
      return static_cast<int>(i);
    }
  }
  return -1;
}

void SplitPaneHeader::OnWebContentsAttached(views::WebView* web_view) {
  ResetSampledColor();
  Observe(web_view->web_contents());
  Update();
  SampleTopColor();
}

void SplitPaneHeader::OnWebContentsDetached(views::WebView* web_view) {
  ResetSampledColor();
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
  WatchSiteControls();
}

void SplitPaneHeader::WatchSiteControls() {
  SchedulePaint();
  if (!IsSiteControlCenterShowing(*browser_)) {
    return;
  }
  // The popover has no close notification for its anchor, so check a few
  // times a second until it goes, then drop the pill.
  site_controls_watch_.Start(
      FROM_HERE, base::Milliseconds(200),
      base::BindRepeating(
          [](SplitPaneHeader* header) {
            if (!IsSiteControlCenterShowing(*header->browser_)) {
              header->site_controls_watch_.Stop();
              header->SchedulePaint();
            }
          },
          base::Unretained(this)));
}

void SplitPaneHeader::ShowSplitMenu() {
  Focus();
  // Built on each open, so Move Left/Right and the layout row match this
  // pane's place and the split's layout now.
  TabStripModel* const model = browser_->GetTabStripModel();
  const int index = web_contents()
                        ? model->GetIndexOfWebContents(web_contents())
                        : TabStripModel::kNoTab;
  const auto split = index != TabStripModel::kNoTab
                         ? model->GetSplitForTab(index)
                         : std::nullopt;
  split_tabs::SplitTabData* const data =
      split ? model->GetSplitData(*split) : nullptr;
  const bool stacked = data && data->visual_data()->split_layout() ==
                                   split_tabs::SplitTabLayout::kStacked;
  // The native context menu drops vector icons, so hand it bitmaps in the
  // colour of the menu's text, as Arc draws them.
  const ui::ColorProvider* const provider = GetColorProvider();
  const SkColor icon_color =
      provider ? provider->GetColor(ui::kColorMenuItemForeground)
               : gfx::kPlaceholderColor;
  const auto icon = [icon_color](const gfx::VectorIcon& vector_icon) {
    return ui::ImageModel::FromImageSkia(
        gfx::CreateVectorIcon(vector_icon, kMenuIconSize, icon_color));
  };
  menu_runner_.reset();
  menu_model_ = std::make_unique<ui::SimpleMenuModel>(this);
  menu_model_->AddItemWithIcon(kMoveLeft, u"Move Left",
                               icon(kMoveSplitLeftIcon));
  menu_model_->AddItemWithIcon(kMoveRight, u"Move Right",
                               icon(kMoveSplitRightIcon));
  menu_model_->AddSeparator(ui::NORMAL_SEPARATOR);
  menu_model_->AddItemWithIcon(kAddRightSplit, u"Add Right Split",
                               icon(kAddRightSplitIcon));
  menu_model_->AddItemWithIcon(kAddLeftSplit, u"Add Left Split",
                               icon(kAddLeftSplitIcon));
  menu_model_->AddSeparator(ui::NORMAL_SEPARATOR);
  menu_model_->AddItemWithIcon(kSeparate, u"Separate Tab from Split",
                               icon(kSeparateSplitIcon));
  menu_model_->AddItemWithIcon(
      kToggleLayout,
      stacked ? u"Convert to Horizontal Split View"
              : u"Convert to Vertical Split View",
      icon(stacked ? kSplitColumnsIcon : kSplitRowsIcon));
  split_menu_open_ = true;
  SchedulePaint();
  // CONTEXT_MENU gets the native, translucent macOS menu, as in Arc. macOS
  // opens it about 6 DIP right of and 8 DIP above the point it gets, so the
  // point sits that far from the button's bottom-left corner.
  menu_runner_ = std::make_unique<views::MenuRunner>(
      menu_model_.get(),
      views::MenuRunner::CONTEXT_MENU | views::MenuRunner::HAS_MNEMONICS,
      base::BindRepeating(&SplitPaneHeader::OnSplitMenuClosed,
                          base::Unretained(this)));
  menu_runner_->RunMenuAt(
      GetWidget(), nullptr,
      gfx::Rect(split_menu_->GetAnchorBoundsInScreen().bottom_left() +
                    gfx::Vector2d(-6, 10),
                gfx::Size()),
      views::MenuAnchorPosition::kTopLeft, ui::mojom::MenuSourceType::kMouse);
}

void SplitPaneHeader::OnSplitMenuClosed() {
  split_menu_open_ = false;
  SchedulePaint();
}

void SplitPaneHeader::ClosePane() {
  content::WebContents* const page = web_contents();
  if (!page) {
    return;
  }
  TabStripModel* const model = browser_->GetTabStripModel();
  const int index = model->GetIndexOfWebContents(page);
  if (index == TabStripModel::kNoTab) {
    return;
  }
  // Keep the remaining pane in view when closing a split pane (for example,
  // an RSS article split beside a pinned feed tab).
  if (const auto split = model->GetSplitForTab(index)) {
    if (split_tabs::SplitTabData* const data = model->GetSplitData(*split)) {
      for (tabs::TabInterface* const pane : data->ListTabs()) {
        if (pane && pane->GetContents() != page) {
          const int other = model->GetIndexOfWebContents(pane->GetContents());
          if (other != TabStripModel::kNoTab) {
            model->ActivateTabAt(other);
          }
          break;
        }
      }
    }
  }
  model->CloseWebContents(page, TabCloseTypes::CLOSE_USER_GESTURE |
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
  domain_->SetDomain(FormatDomain(url.is_valid() ? url
                                  : page         ? page->GetVisibleURL()
                                                 : GURL()));
  UpdateColors();
  InvalidateLayout();
}

void SplitPaneHeader::UpdateColors() {
  const ui::ColorProvider* const provider = GetColorProvider();
  if (!provider) {
    return;
  }
  // Match the page directly like Arc: prefer <meta name="theme-color">, then
  // the top edge sampled from the rendered page (for hero photos, gradients
  // and navbars), then CSS background colour, falling back to the toolbar.
  SkColor bar = provider->GetColor(kColorToolbar);
  if (web_contents()) {
    if (std::optional<SkColor> theme = web_contents()->GetThemeColor()) {
      bar = SkColorSetA(*theme, SK_AlphaOPAQUE);
    } else if (sampled_top_color_) {
      bar = *sampled_top_color_;
    } else if (std::optional<SkColor> bg =
                   web_contents()->GetBackgroundColor()) {
      bar = SkColorSetA(*bg, SK_AlphaOPAQUE);
    }
  }
  tint_ = bar;
  const SkColor light = SK_ColorWHITE;
  const SkColor dark = SkColorSetRGB(0x1F, 0x1F, 0x22);
  const SkColor ink = color_utils::GetContrastRatio(light, bar) >=
                              color_utils::GetContrastRatio(dark, bar)
                          ? light
                          : dark;
  ink_ = ink;
  const SkColor color =
      SkColorSetA(ink, active_ ? kActiveAlpha : kInactiveAlpha);
  const SkColor disabled = SkColorSetA(ink, 0x40);
  const auto set_icon = [&](views::ImageButton* button,
                            const gfx::VectorIcon& icon) {
    button->SetImageModel(
        views::Button::STATE_NORMAL,
        ui::ImageModel::FromVectorIcon(icon, color, kIconSize));
    for (auto state :
         {views::Button::STATE_HOVERED, views::Button::STATE_PRESSED}) {
      button->SetImageModel(
          state, ui::ImageModel::FromVectorIcon(icon, ink, kIconSize));
    }
    button->SetImageModel(
        views::Button::STATE_DISABLED,
        ui::ImageModel::FromVectorIcon(icon, disabled, kIconSize));
  };
  set_icon(back_, vector_icons::kArrowBackIcon);
  set_icon(forward_, vector_icons::kArrowForwardIcon);
  set_icon(reload_, vector_icons::kRefreshIcon);
  set_icon(site_controls_, kSiteControlsIcon);
  set_icon(split_menu_, kPeekSplitIcon);
  set_icon(close_, vector_icons::kCloseIcon);
  // The domain keeps an opaque colour, blended over the bar, so its text
  // reads the same as the icons beside it.
  domain_->SetColors(color_utils::AlphaBlend(
                         ink, bar, static_cast<SkAlpha>(SkColorGetA(color))),
                     ink);
  SchedulePaint();
}

void SplitPaneHeader::ResetSampledColor() {
  ++sample_generation_;
  sampled_top_color_.reset();
}

void SplitPaneHeader::SampleTopColor() {
  if (!GetVisible() || !web_contents() || web_contents()->GetThemeColor()) {
    return;
  }
  content::RenderWidgetHostView* const rwhv =
      web_contents()->GetRenderWidgetHostView();
  if (!rwhv || !rwhv->IsSurfaceAvailableForCopy()) {
    return;
  }
  const gfx::Size view_size = rwhv->GetVisibleViewportSize();
  if (view_size.width() <= 0 || view_size.height() <= 0) {
    return;
  }
  const uint64_t generation = ++sample_generation_;
  const gfx::Rect src_rect(
      0, 0, view_size.width(),
      std::min(kTopSampleStripHeight, view_size.height()));
  auto task_runner = base::SequencedTaskRunner::GetCurrentDefault();
  auto weak_this = weak_factory_.GetWeakPtr();
  rwhv->CopyFromSurface(
      src_rect, gfx::Size(kTopSampleWidth, 1), kTopSampleTimeout,
      base::BindOnce(
          [](scoped_refptr<base::SequencedTaskRunner> runner,
             base::WeakPtr<SplitPaneHeader> header, uint64_t gen,
             const content::CopyFromSurfaceResult& result) {
            std::optional<SkColor> color;
            if (result.has_value()) {
              color = ExtractTopStripColor(result.value().bitmap);
            }
            runner->PostTask(
                FROM_HERE,
                base::BindOnce(&SplitPaneHeader::OnTopColorSampled,
                               std::move(header), gen, color));
          },
          std::move(task_runner), std::move(weak_this), generation));
}

void SplitPaneHeader::OnTopColorSampled(uint64_t generation,
                                        std::optional<SkColor> color) {
  if (generation != sample_generation_ || !color ||
      sampled_top_color_ == color) {
    return;
  }
  sampled_top_color_ = color;
  UpdateColors();
}

BEGIN_METADATA(SplitPaneHeader)
END_METADATA

}  // namespace myarc
