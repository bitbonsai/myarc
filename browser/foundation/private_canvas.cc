#include "myarc/private_canvas.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <numbers>

#include "base/scoped_observation.h"
#include "base/time/time.h"
#include "cc/paint/paint_flags.h"
#include "cc/paint/paint_shader.h"
#include "third_party/skia/include/core/SkBlendMode.h"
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

// The icon's box, with room around the glyph for its glint and the float.
constexpr int kIconBox = 112;
constexpr float kTube = 10.f;  // The tubes' thickness.
// One slow breath: the colour shifts a little and the glyph floats.
constexpr base::TimeDelta kAmbientCycle = base::Seconds(7);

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

// The glyph drawn as glass tubes, after the RSS logo's glass shader: each
// tube is nearly clear through its middle and turns pale and bright toward
// its rims, where glass catches more light, with one small glint from the top
// left. The colour runs along the RSS logo's eight stop palette. Without
// Reduce Motion the palette shifts slightly and the glyph floats a pixel.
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
    const float bob = moving ? std::sin(turn) : 0;
    const float sway = moving ? 0.2f * std::sin(turn) : 0;
    const float x = (kIconBox - 96) / 2.f;
    const float y = (kIconBox - 96) / 2.f - 2 + bob;
    const SkPath glyph = GlyphPath(x, y);
    // The RSS logo's brand palette, pink to pale blue.
    static constexpr std::array<SkColor, 8> kPalette = {
        SkColorSetRGB(0xFF, 0x66, 0xB3), SkColorSetRGB(0xE6, 0x5C, 0xDB),
        SkColorSetRGB(0xB3, 0x5C, 0xFA), SkColorSetRGB(0x75, 0x66, 0xFF),
        SkColorSetRGB(0x47, 0x85, 0xFF), SkColorSetRGB(0x1F, 0xB8, 0xFF),
        SkColorSetRGB(0x59, 0xD6, 0xFA), SkColorSetRGB(0xBF, 0xE6, 0xFF)};
    const float cx = kIconBox / 2.f, cy = kIconBox / 2.f;
    const float angle = std::numbers::pi_v<float> / 4 + sway;
    const SkPoint axis[] = {
        {cx - 46 * std::cos(angle), cy - 46 * std::sin(angle)},
        {cx + 46 * std::cos(angle), cy + 46 * std::sin(angle)}};

    cc::PaintFlags flags;
    flags.setAntiAlias(true);
    flags.setStyle(cc::PaintFlags::kStroke_Style);
    flags.setStrokeCap(cc::PaintFlags::kRound_Cap);
    flags.setStrokeJoin(cc::PaintFlags::kRound_Join);
    flags.setColor(SK_ColorBLACK);

    // Bands from the rim inward, each replacing the one under it, so every
    // pixel takes the glass colour of its distance from the tube's axis.
    canvas->SaveLayerAlpha(0xFF);
    flags.setBlendMode(SkBlendMode::kSrc);
    constexpr int kBands = 12;
    for (int band = 0; band < kBands; ++band) {
      const float outer = 1.f - static_cast<float>(band) / kBands;
      const float across = 1.f - (band + 0.5f) / kBands;
      // How squarely the surface faces the viewer, and the rim light it gets.
      const float facing = std::sqrt(1.f - across * across);
      const float rim = std::pow(1.f - facing, 1.6f);
      const float whiten = 0.08f + rim * 0.42f;
      // WebGL draws each glass tube's back and front faces, so the light
      // passes through two layers of the shader's alpha.
      const float layer = 0.9f * (0.30f + rim * 0.52f);
      const float alpha = 1.f - (1.f - layer) * (1.f - layer);
      std::array<SkColor4f, kPalette.size()> colors;
      std::ranges::transform(kPalette, colors.begin(), [&](SkColor color) {
        const SkColor4f base = SkColor4f::FromColor(color);
        return SkColor4f{base.fR + (0.98f - base.fR) * whiten,
                         base.fG + (0.985f - base.fG) * whiten,
                         base.fB + (1.f - base.fB) * whiten, alpha};
      });
      flags.setShader(cc::PaintShader::MakeLinearGradient(
          axis, colors.data(), nullptr, colors.size(), SkTileMode::kClamp));
      flags.setStrokeWidth(kTube * outer);
      canvas->sk_canvas()->drawPath(glyph, flags);
    }
    canvas->Restore();
    flags.setShader(nullptr);
    flags.setBlendMode(SkBlendMode::kSrcOver);

    // The glint, a thin bright line on the side toward the light.
    flags.setColor(SkColorSetA(SK_ColorWHITE, 0x70));
    flags.setStrokeWidth(kTube * 0.18f);
    canvas->sk_canvas()->save();
    canvas->sk_canvas()->translate(-kTube * 0.16f, -kTube * 0.22f);
    canvas->sk_canvas()->drawPath(glyph, flags);
    canvas->sk_canvas()->restore();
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
