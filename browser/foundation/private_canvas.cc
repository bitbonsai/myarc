#include "myarc/private_canvas.h"

#include <cmath>
#include <memory>
#include <numbers>

#include "base/scoped_observation.h"
#include "base/time/time.h"
#include "cc/paint/paint_flags.h"
#include "cc/paint/paint_shader.h"
#include "third_party/skia/include/core/SkColor.h"
#include "third_party/skia/include/core/SkPath.h"
#include "third_party/skia/include/core/SkPathBuilder.h"
#include "ui/accessibility/ax_enums.mojom.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/color/color_id.h"
#include "ui/compositor/layer.h"
#include "ui/gfx/animation/animation.h"
#include "ui/gfx/animation/linear_animation.h"
#include "ui/gfx/canvas.h"
#include "ui/gfx/font.h"
#include "ui/gfx/shadow_value.h"
#include "ui/gfx/skia_paint_util.h"
#include "ui/gfx/vector_icon_types.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/animation/animation_delegate_views.h"
#include "ui/views/controls/label.h"
#include "ui/views/layout/box_layout.h"
#include "ui/views/view.h"
#include "ui/views/view_class_properties.h"
#include "ui/views/view_observer.h"
#include "ui/views/view_utils.h"

namespace myarc {
namespace {

// The icon's box, with room around the glyph for its shadow and the float.
constexpr int kIconBox = 112;
constexpr float kTube = 9.5f;  // The tubes' thickness.
// One slow breath: the light drifts along the tubes and the icon floats.
constexpr base::TimeDelta kAmbientCycle = base::Seconds(7);

SkColor4f Rgba(SkColor color, float alpha) {
  SkColor4f result = SkColor4f::FromColor(color);
  result.fA = alpha;
  return result;
}

// The incognito hat and glasses as one path in a 96 unit box: the crown, the
// brim, two lenses and the bridge between them.
SkPath GlyphPath(float x, float y) {
  return SkPathBuilder()
      .moveTo(x + 29, y + 41)
      .lineTo(x + 35, y + 21)
      .quadTo(x + 48, y + 16, x + 61, y + 21)
      .lineTo(x + 67, y + 41)
      .moveTo(x + 16, y + 44)
      .lineTo(x + 80, y + 44)
      .addCircle({x + 31, y + 66}, 11.5f)
      .addCircle({x + 65, y + 66}, 11.5f)
      .moveTo(x + 43, y + 65)
      .quadTo(x + 48, y + 60, x + 53, y + 65)
      .detach();
}

// The glyph drawn as frosted glass tubes in the RSS logo's palette: a soft
// shadow, a darker underside, the pink to blue body, then a broad highlight
// and a thin specular line along the tops. Without Reduce Motion the light
// sways and the icon floats a pixel or two.
class PrivateIcon final : public views::View,
                          public views::AnimationDelegateViews {
  METADATA_HEADER(PrivateIcon, views::View)

 public:
  PrivateIcon() : views::AnimationDelegateViews(this) {
    SetPreferredSize(gfx::Size(kIconBox, kIconBox));
    GetViewAccessibility().SetIsIgnored(true);
    if (!gfx::Animation::PrefersReducedMotion()) {
      ambient_.Start();
    }
  }

  // views::View:
  void OnPaint(gfx::Canvas* canvas) override {
    const double turn = ambient_.GetCurrentValue() * 2 * std::numbers::pi;
    const bool moving = ambient_.is_animating();
    const float bob = moving ? 1.5f * std::sin(turn) : 0;
    const float sway = moving ? 0.35f * std::sin(turn) : 0;
    const float x = (kIconBox - 96) / 2.f;
    const float y = (kIconBox - 96) / 2.f - 2 + bob;
    const SkPath glyph = GlyphPath(x, y);
    cc::PaintFlags flags;
    flags.setAntiAlias(true);
    flags.setStyle(cc::PaintFlags::kStroke_Style);
    flags.setStrokeCap(cc::PaintFlags::kRound_Cap);
    flags.setStrokeJoin(cc::PaintFlags::kRound_Join);
    const auto stroke = [&](float width, float dx, float dy) {
      flags.setStrokeWidth(width);
      canvas->sk_canvas()->save();
      canvas->sk_canvas()->translate(dx, dy);
      canvas->sk_canvas()->drawPath(glyph, flags);
      canvas->sk_canvas()->restore();
    };

    // A soft glow-shadow under the tubes.
    flags.setColor(SkColorSetARGB(0x60, 0x12, 0x0E, 0x26));
    flags.setLooper(gfx::CreateShadowDrawLooper({gfx::ShadowValue(
        gfx::Vector2d(0, 5), 14, SkColorSetA(SK_ColorBLACK, 120))}));
    stroke(kTube, 0, 0);
    flags.setLooper(nullptr);

    // The underside, a shade darker, peeks below the body.
    const float cx = kIconBox / 2.f, cy = kIconBox / 2.f;
    const float angle = std::numbers::pi_v<float> / 4 + sway;
    const SkPoint axis[] = {
        {cx - 48 * std::cos(angle), cy - 48 * std::sin(angle)},
        {cx + 48 * std::cos(angle), cy + 48 * std::sin(angle)}};
    const SkColor4f under[] = {Rgba(SkColorSetRGB(0x8E, 0x2E, 0x6A), 0.95f),
                               Rgba(SkColorSetRGB(0x4E, 0x2A, 0x9C), 0.95f),
                               Rgba(SkColorSetRGB(0x1C, 0x48, 0x9E), 0.95f)};
    flags.setColor(SK_ColorBLACK);
    flags.setShader(cc::PaintShader::MakeLinearGradient(axis, under, nullptr, 3,
                                                        SkTileMode::kClamp));
    stroke(kTube, 0, 1.2f);

    // The frosted body: pink through violet and blue to a pale cyan.
    const SkColor4f body[] = {Rgba(SkColorSetRGB(0xFF, 0x7A, 0xC0), 0.86f),
                              Rgba(SkColorSetRGB(0xB4, 0x6E, 0xF8), 0.86f),
                              Rgba(SkColorSetRGB(0x5C, 0x8E, 0xFF), 0.86f),
                              Rgba(SkColorSetRGB(0x7F, 0xD8, 0xFF), 0.86f)};
    flags.setShader(cc::PaintShader::MakeLinearGradient(axis, body, nullptr, 4,
                                                        SkTileMode::kClamp));
    stroke(kTube - 1, 0, 0);
    flags.setShader(nullptr);

    // Light from the top left: a broad sheen, then a thin bright line.
    const float lx = -0.5f + 0.4f * std::cos(turn);
    flags.setColor(SkColorSetA(SK_ColorWHITE, 0x66));
    stroke(kTube * 0.45f, lx, -1.4f);
    flags.setColor(SkColorSetA(SK_ColorWHITE, 0xB0));
    stroke(kTube * 0.16f, lx - 0.3f, -2.1f);
  }

  // views::AnimationDelegateViews:
  void AnimationProgressed(const gfx::Animation* animation) override {
    SchedulePaint();
  }
  void AnimationEnded(const gfx::Animation* animation) override {
    if (!gfx::Animation::PrefersReducedMotion()) {
      ambient_.Start();
    }
  }

 private:
  gfx::LinearAnimation ambient_{kAmbientCycle,
                                gfx::LinearAnimation::kDefaultFrameRate, this};
};

BEGIN_METADATA(PrivateIcon)
END_METADATA

class PrivateCanvas final : public views::View, public views::ViewObserver {
  METADATA_HEADER(PrivateCanvas, views::View)

 public:
  PrivateCanvas(views::View& card, const gfx::VectorIcon& icon) {
    SetPaintToLayer();
    layer()->SetFillsBoundsOpaquely(false);
    SetCanProcessEventsWithinSubtree(false);
    auto* layout = SetLayoutManager(std::make_unique<views::BoxLayout>(
        views::BoxLayout::Orientation::kVertical, gfx::Insets(), 0));
    layout->set_main_axis_alignment(
        views::BoxLayout::MainAxisAlignment::kCenter);
    layout->set_cross_axis_alignment(
        views::BoxLayout::CrossAxisAlignment::kCenter);
    AddChildView(std::make_unique<PrivateIcon>());
    auto* heading =
        AddChildView(std::make_unique<views::Label>(u"Browsing privately"));
    heading->SetSubpixelRenderingEnabled(false);
    heading->SetFontList(
        heading->font_list().DeriveWithSizeDelta(13).DeriveWithWeight(
            gfx::Font::Weight::SEMIBOLD));
    heading->SetEnabledColor(ui::kColorSysOnSurface);
    heading->SetProperty(views::kMarginsKey, gfx::Insets::TLBR(10, 0, 12, 0));
    heading->GetViewAccessibility().SetRole(ax::mojom::Role::kHeading);
    auto* note = AddChildView(std::make_unique<views::Label>(
        u"Nothing you visit here is saved to your history, cookies, or Spaces "
        u"once you close this window."));
    note->SetSubpixelRenderingEnabled(false);
    note->SetEnabledColor(ui::kColorSysOnSurfaceSubtle);
    note->SetMultiLine(true);
    note->SetHorizontalAlignment(gfx::ALIGN_CENTER);
    note->SetFontList(note->font_list().DeriveWithSizeDelta(4));
    note->SetMaximumWidth(520);
    note->SetLineHeight(24);
    observation_.Observe(&card);
  }

  // views::ViewObserver:
  void OnViewBoundsChanged(views::View* card) override {
    SetBoundsRect(card->GetLocalBounds());
  }

 private:
  base::ScopedObservation<views::View, views::ViewObserver> observation_{this};
};

BEGIN_METADATA(PrivateCanvas)
END_METADATA

}  // namespace

void UpdatePrivateCanvas(views::View& card,
                         bool show,
                         const gfx::VectorIcon& icon) {
  PrivateCanvas* canvas = nullptr;
  for (views::View* child : card.children()) {
    if (auto* found = views::AsViewClass<PrivateCanvas>(child)) {
      canvas = found;
    }
  }
  if (!show) {
    if (canvas) {
      card.RemoveChildViewT(canvas);
    }
    return;
  }
  if (!canvas) {
    canvas = card.AddChildView(std::make_unique<PrivateCanvas>(card, icon));
  }
  canvas->OnViewBoundsChanged(&card);
}

}  // namespace myarc
