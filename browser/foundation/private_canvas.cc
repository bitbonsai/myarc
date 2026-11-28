#include "myarc/private_canvas.h"

#include <cmath>
#include <memory>
#include <numbers>

#include "base/memory/raw_ref.h"
#include "base/scoped_observation.h"
#include "base/time/time.h"
#include "cc/paint/paint_flags.h"
#include "cc/paint/paint_shader.h"
#include "third_party/skia/include/core/SkColor.h"
#include "third_party/skia/include/core/SkRRect.h"
#include "ui/accessibility/ax_enums.mojom.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/color/color_id.h"
#include "ui/compositor/layer.h"
#include "ui/gfx/animation/animation.h"
#include "ui/gfx/animation/linear_animation.h"
#include "ui/gfx/canvas.h"
#include "ui/gfx/font.h"
#include "ui/gfx/geometry/rect_f.h"
#include "ui/gfx/geometry/rrect_f.h"
#include "ui/gfx/paint_vector_icon.h"
#include "ui/gfx/scoped_canvas.h"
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

constexpr int kTileSize = 64;
constexpr int kTilePadding = 18;  // Room for the shadow and the float.
constexpr float kTileRadius = 17;
constexpr int kGlyphSize = 34;
// One slow breath: the light drifts round the tile and the tile floats.
constexpr base::TimeDelta kAmbientCycle = base::Seconds(7);

SkColor4f Rgba(SkColor color, float alpha) {
  SkColor4f result = SkColor4f::FromColor(color);
  result.fA = alpha;
  return result;
}

// A frosted glass tile lit from the top left, in the RSS logo's pink to blue,
// with the incognito glyph on it. Without Reduce Motion its light drifts and
// it floats a pixel or two.
class PrivateTile final : public views::View,
                          public views::AnimationDelegateViews {
  METADATA_HEADER(PrivateTile, views::View)

 public:
  explicit PrivateTile(const gfx::VectorIcon& icon)
      : views::AnimationDelegateViews(this), icon_(icon) {
    SetPreferredSize(
        gfx::Size(kTileSize + 2 * kTilePadding, kTileSize + 2 * kTilePadding));
    GetViewAccessibility().SetIsIgnored(true);
    if (!gfx::Animation::PrefersReducedMotion()) {
      ambient_.Start();
    }
  }

  // views::View:
  void OnPaint(gfx::Canvas* canvas) override {
    const double turn = ambient_.GetCurrentValue() * 2 * std::numbers::pi;
    const float bob = ambient_.is_animating() ? 1.5f * std::sin(turn) : 0;
    const gfx::RectF tile(kTilePadding, kTilePadding + bob, kTileSize,
                          kTileSize);
    const SkRRect rrect(gfx::RRectF(tile, kTileRadius));
    cc::PaintFlags flags;
    flags.setAntiAlias(true);

    // A soft shadow under the tile and a tighter contact one.
    flags.setColor(SkColorSetRGB(0x2A, 0x24, 0x48));
    flags.setLooper(gfx::CreateShadowDrawLooper(
        {gfx::ShadowValue(gfx::Vector2d(0, 7), 22,
                          SkColorSetA(SK_ColorBLACK, 110)),
         gfx::ShadowValue(gfx::Vector2d(0, 1), 3,
                          SkColorSetA(SK_ColorBLACK, 70))}));
    canvas->sk_canvas()->drawRRect(rrect, flags);
    flags.setLooper(nullptr);

    gfx::ScopedCanvas scoped(canvas);
    canvas->sk_canvas()->clipRRect(rrect, true);
    // Shaders carry their own alpha; the paint's alpha would scale it.
    flags.setColor(SK_ColorBLACK);

    // Frosted base: pink through violet to blue, its axis swaying a little.
    const float sway = 0.35f * std::sin(turn);
    const float cx = tile.CenterPoint().x(), cy = tile.CenterPoint().y();
    const float reach = kTileSize * 0.7f;
    const float angle = std::numbers::pi_v<float> / 4 + sway;
    const SkPoint axis[] = {
        {cx - reach * std::cos(angle), cy - reach * std::sin(angle)},
        {cx + reach * std::cos(angle), cy + reach * std::sin(angle)}};
    const SkColor4f base[] = {Rgba(SkColorSetRGB(0xFF, 0x6B, 0xB5), 0.88f),
                              Rgba(SkColorSetRGB(0xA8, 0x5E, 0xF7), 0.88f),
                              Rgba(SkColorSetRGB(0x3A, 0x86, 0xFF), 0.88f)};
    flags.setShader(cc::PaintShader::MakeLinearGradient(axis, base, nullptr, 3,
                                                        SkTileMode::kClamp));
    canvas->sk_canvas()->drawRect(gfx::RectFToSkRect(tile), flags);

    // Frost: a pale wash, then the key light wandering near the top left.
    flags.setShader(nullptr);
    flags.setColor(SkColorSetA(SK_ColorWHITE, 0x1C));
    canvas->sk_canvas()->drawRect(gfx::RectFToSkRect(tile), flags);
    flags.setColor(SK_ColorBLACK);
    const SkColor4f light[] = {{1, 1, 1, 0.55f}, {1, 1, 1, 0}};
    flags.setShader(cc::PaintShader::MakeRadialGradient(
        SkPoint::Make(tile.x() + kTileSize * (0.30f + 0.12f * std::cos(turn)),
                      tile.y() + kTileSize * (0.16f + 0.06f * std::sin(turn))),
        kTileSize * 0.72f, light, nullptr, 2, SkTileMode::kClamp));
    canvas->sk_canvas()->drawRect(gfx::RectFToSkRect(tile), flags);

    // Glass depth: a sheen over the top half and shade along the bottom.
    const SkPoint sheen[] = {{0, tile.y()}, {0, tile.y() + kTileSize / 2.f}};
    const SkColor4f sheen_colors[] = {{1, 1, 1, 0.22f}, {1, 1, 1, 0}};
    flags.setShader(cc::PaintShader::MakeLinearGradient(
        sheen, sheen_colors, nullptr, 2, SkTileMode::kClamp));
    canvas->sk_canvas()->drawRect(gfx::RectFToSkRect(tile), flags);
    const SkPoint shade[] = {{0, tile.y() + kTileSize * 0.55f},
                             {0, tile.bottom()}};
    const SkColor4f shade_colors[] = {{0, 0, 0, 0}, {0, 0, 0, 0.22f}};
    flags.setShader(cc::PaintShader::MakeLinearGradient(
        shade, shade_colors, nullptr, 2, SkTileMode::kClamp));
    canvas->sk_canvas()->drawRect(gfx::RectFToSkRect(tile), flags);
    flags.setShader(nullptr);

    // The glass's edge catches the light along the top.
    gfx::RectF edge = tile;
    edge.Inset(0.5f);
    const SkPoint rim[] = {{0, tile.y()}, {0, tile.bottom()}};
    const SkColor4f rim_colors[] = {{1, 1, 1, 0.55f}, {1, 1, 1, 0.12f}};
    flags.setShader(cc::PaintShader::MakeLinearGradient(
        rim, rim_colors, nullptr, 2, SkTileMode::kClamp));
    flags.setStyle(cc::PaintFlags::kStroke_Style);
    flags.setStrokeWidth(1);
    canvas->sk_canvas()->drawRRect(
        SkRRect(gfx::RRectF(edge, kTileRadius - 0.5f)), flags);

    // The glyph, white, lifted off the glass by a faint drop.
    const int glyph_x = std::round(cx - kGlyphSize / 2.f);
    const int glyph_y = std::round(cy - kGlyphSize / 2.f);
    {
      gfx::ScopedCanvas drop(canvas);
      canvas->Translate(gfx::Vector2d(glyph_x, glyph_y + 1));
      gfx::PaintVectorIcon(canvas, *icon_, kGlyphSize,
                           SkColorSetA(SK_ColorBLACK, 0x45));
    }
    canvas->Translate(gfx::Vector2d(glyph_x, glyph_y));
    gfx::PaintVectorIcon(canvas, *icon_, kGlyphSize, SK_ColorWHITE);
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
  const raw_ref<const gfx::VectorIcon> icon_;
  gfx::LinearAnimation ambient_{kAmbientCycle,
                                gfx::LinearAnimation::kDefaultFrameRate, this};
};

BEGIN_METADATA(PrivateTile)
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
    AddChildView(std::make_unique<PrivateTile>(icon));
    auto* heading =
        AddChildView(std::make_unique<views::Label>(u"Browsing privately"));
    heading->SetSubpixelRenderingEnabled(false);
    heading->SetFontList(
        heading->font_list().DeriveWithSizeDelta(5).DeriveWithWeight(
            gfx::Font::Weight::SEMIBOLD));
    heading->SetEnabledColor(ui::kColorSysOnSurface);
    heading->SetProperty(views::kMarginsKey, gfx::Insets::TLBR(6, 0, 8, 0));
    heading->GetViewAccessibility().SetRole(ax::mojom::Role::kHeading);
    auto* note = AddChildView(std::make_unique<views::Label>(
        u"Nothing you visit here is saved to your history, cookies, or Spaces "
        u"once you close this window."));
    note->SetSubpixelRenderingEnabled(false);
    note->SetEnabledColor(ui::kColorSysOnSurfaceSubtle);
    note->SetMultiLine(true);
    note->SetHorizontalAlignment(gfx::ALIGN_CENTER);
    note->SetMaximumWidth(360);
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
