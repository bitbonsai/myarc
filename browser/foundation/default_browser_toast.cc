#include "myarc/default_browser_toast.h"

#include <memory>
#include <string>
#include <utility>

#include "base/functional/bind.h"
#include "base/time/time.h"
#include "cc/paint/paint_flags.h"
#include "components/vector_icons/vector_icons.h"
#include "myarc/glass_mac.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/accessibility/ax_enums.mojom.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/base/models/image_model.h"
#include "ui/compositor/layer.h"
#include "ui/compositor/scoped_layer_animation_settings.h"
#include "ui/gfx/animation/animation.h"
#include "ui/gfx/canvas.h"
#include "ui/gfx/font.h"
#include "ui/gfx/font_list.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/skia_paint_util.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/background.h"
#include "ui/views/controls/button/image_button.h"
#include "ui/views/controls/button/label_button.h"
#include "ui/views/controls/highlight_path_generator.h"
#include "ui/views/controls/label.h"
#include "ui/views/layout/box_layout.h"
#include "ui/views/layout/box_layout_view.h"
#include "ui/views/view.h"
#include "ui/views/widget/widget.h"

namespace myarc {
namespace {

// The copied URL toast's pill (copied_url_toast.cc), with room for buttons.
constexpr int kHeight = 46;
constexpr float kRadius = 10;
constexpr int kInset = 14;
constexpr int kGap = 10;
constexpr int kLabelSize = 14;
constexpr int kButtonHeight = 28;
constexpr int kCloseSize = 24;
constexpr int kTopMargin = 19;
constexpr int kRightMargin = 17;
constexpr SkColor kFillTop = SkColorSetRGB(0x29, 0x13, 0x52);
constexpr SkColor kFillBottom = SkColorSetRGB(0x20, 0x0F, 0x40);
constexpr SkColor kGlassTop = SkColorSetARGB(0xA1, 0x29, 0x13, 0x52);
constexpr SkColor kGlassBottom = SkColorSetARGB(0xA1, 0x20, 0x0F, 0x40);
constexpr SkColor kRimTop = SkColorSetA(SK_ColorWHITE, 0x3D);
constexpr SkColor kRimBottom = SkColorSetA(SK_ColorWHITE, 0x14);
// Settings > General's "Make myArc your default" blue.
constexpr SkColor kBlue = SkColorSetRGB(0x00, 0x7A, 0xFF);
constexpr base::TimeDelta kFadeIn = base::Milliseconds(150);
constexpr base::TimeDelta kHold = base::Seconds(15);
constexpr base::TimeDelta kFadeOut = base::Milliseconds(200);
constexpr char16_t kText[] = u"Make myArc your default browser?";

gfx::FontList Font(gfx::Font::Weight weight) {
  const gfx::FontList base;
  return base.Derive(kLabelSize - base.GetFontSize(), gfx::Font::NORMAL,
                     weight);
}

class ToastView : public views::BoxLayoutView {
  METADATA_HEADER(ToastView, views::BoxLayoutView)

 public:
  ToastView(views::Button::PressedCallback make_default,
            views::Button::PressedCallback close) {
    SetInsideBorderInsets(gfx::Insets::TLBR(0, kInset, 0, 8));
    SetBetweenChildSpacing(kGap);
    SetCrossAxisAlignment(views::BoxLayout::CrossAxisAlignment::kCenter);
    GetViewAccessibility().SetRole(ax::mojom::Role::kAlert);
    GetViewAccessibility().SetName(std::u16string(kText));

    auto* label = AddChildView(std::make_unique<views::Label>(kText));
    label->SetFontList(Font(gfx::Font::Weight::SEMIBOLD));
    label->SetEnabledColor(SK_ColorWHITE);
    label->SetAutoColorReadabilityEnabled(false);
    label->SetSubpixelRenderingEnabled(false);

    auto* button = AddChildView(std::make_unique<views::LabelButton>(
        std::move(make_default), u"Make Default"));
    button->SetEnabledTextColors(SK_ColorWHITE);
    button->SetTextColor(views::Button::STATE_HOVERED, SK_ColorWHITE);
    button->SetTextColor(views::Button::STATE_PRESSED, SK_ColorWHITE);
    button->SetBorder(nullptr);
    button->SetHorizontalAlignment(gfx::ALIGN_CENTER);
    // Sized from its text, so a larger system text size never elides it.
    const int width = button->GetPreferredSize().width() + 24;
    button->SetPreferredSize(gfx::Size(width, kButtonHeight));
    button->SetBackground(
        views::CreateRoundedRectBackground(kBlue, kButtonHeight / 2));
    views::InstallPillHighlightPathGenerator(button);

    auto* close_button =
        AddChildView(std::make_unique<views::ImageButton>(std::move(close)));
    close_button->SetImageModel(
        views::Button::STATE_NORMAL,
        ui::ImageModel::FromVectorIcon(vector_icons::kCloseIcon,
                                       SkColorSetA(SK_ColorWHITE, 0xB3), 16));
    close_button->SetImageHorizontalAlignment(views::ImageButton::ALIGN_CENTER);
    close_button->SetImageVerticalAlignment(views::ImageButton::ALIGN_MIDDLE);
    close_button->SetPreferredSize(gfx::Size(kCloseSize, kCloseSize));
    close_button->GetViewAccessibility().SetName(u"Not now");
    close_button->SetTooltipText(u"Not now");
    views::InstallCircleHighlightPathGenerator(close_button);

    SetPaintToLayer();
    layer()->SetFillsBoundsOpaquely(false);
  }

  gfx::Size CalculatePreferredSize(
      const views::SizeBounds& available_size) const override {
    return gfx::Size(
        views::BoxLayoutView::CalculatePreferredSize(available_size).width(),
        kHeight);
  }

  void OnPaint(gfx::Canvas* canvas) override {
    const bool glass = !ShouldReduceTransparency();
    cc::PaintFlags flags;
    flags.setAntiAlias(true);
    flags.setShader(gfx::CreateGradientShader(
        gfx::Point(), gfx::Point(0, height()), glass ? kGlassTop : kFillTop,
        glass ? kGlassBottom : kFillBottom));
    const gfx::RectF bounds(GetLocalBounds());
    canvas->DrawRoundRect(bounds, kRadius, flags);
    if (glass) {
      gfx::RectF rim = bounds;
      rim.Inset(0.5f);
      cc::PaintFlags stroke;
      stroke.setAntiAlias(true);
      stroke.setStyle(cc::PaintFlags::kStroke_Style);
      stroke.setStrokeWidth(1);
      stroke.setShader(gfx::CreateGradientShader(
          gfx::Point(), gfx::Point(0, height()), kRimTop, kRimBottom));
      canvas->DrawRoundRect(rim, kRadius - 0.5f, stroke);
    }
  }
};

BEGIN_METADATA(ToastView)
END_METADATA

}  // namespace

DefaultBrowserToast::DefaultBrowserToast(views::Widget* parent,
                                         base::OnceClosure make_default)
    : parent_(parent), make_default_(std::move(make_default)) {}

DefaultBrowserToast::~DefaultBrowserToast() = default;

void DefaultBrowserToast::Show() {
  if (!widget_) {
    views::Widget::InitParams params(
        views::Widget::InitParams::CLIENT_OWNS_WIDGET,
        views::Widget::InitParams::TYPE_POPUP);
    params.SetParent(parent_);
    params.opacity = views::Widget::InitParams::WindowOpacity::kTranslucent;
    params.activatable = views::Widget::InitParams::Activatable::kNo;
    params.shadow_type = views::Widget::InitParams::ShadowType::kNone;
    params.name = "MyarcDefaultBrowserToast";
    widget_ = std::make_unique<views::Widget>(std::move(params));
    // Either press only hides the widget, so the view stays while it runs.
    contents_ = widget_->SetContentsView(std::make_unique<ToastView>(
        base::BindRepeating(&DefaultBrowserToast::MakeDefault,
                            base::Unretained(this)),
        base::BindRepeating(&DefaultBrowserToast::FadeOut,
                            base::Unretained(this))));
  }
  const gfx::Rect window = parent_->GetClientAreaBoundsInScreen();
  const gfx::Size size = contents_->GetPreferredSize();
  widget_->SetBounds(gfx::Rect(window.right() - kRightMargin - size.width(),
                               window.y() + kTopMargin, size.width(),
                               size.height()));
  ApplyWidgetGlass(*widget_, GlassMaterial::kHud, kRadius, /*dark=*/true);

  ui::Layer* layer = contents_->layer();
  layer->SetOpacity(0);
  widget_->ShowInactive();
  {
    ui::ScopedLayerAnimationSettings fade(layer->GetAnimator());
    fade.SetTransitionDuration(
        gfx::Animation::PrefersReducedMotion() ? base::TimeDelta() : kFadeIn);
    layer->SetOpacity(1);
  }
  contents_->GetViewAccessibility().AnnounceText(std::u16string(kText));
  timer_.Start(
      FROM_HERE, kHold,
      base::BindOnce(&DefaultBrowserToast::FadeOut, base::Unretained(this)));
}

bool DefaultBrowserToast::IsShowing() const {
  return widget_ && widget_->IsVisible();
}

void DefaultBrowserToast::MakeDefault() {
  if (make_default_) {
    std::move(make_default_).Run();
  }
  FadeOut();
}

void DefaultBrowserToast::FadeOut() {
  if (!IsShowing()) {
    return;
  }
  if (gfx::Animation::PrefersReducedMotion()) {
    Hide();
    return;
  }
  ui::Layer* layer = contents_->layer();
  {
    ui::ScopedLayerAnimationSettings fade(layer->GetAnimator());
    fade.SetTransitionDuration(kFadeOut);
    layer->SetOpacity(0);
  }
  timer_.Start(
      FROM_HERE, kFadeOut,
      base::BindOnce(&DefaultBrowserToast::Hide, base::Unretained(this)));
}

void DefaultBrowserToast::Hide() {
  timer_.Stop();
  if (widget_) {
    widget_->Hide();
  }
}

}  // namespace myarc
