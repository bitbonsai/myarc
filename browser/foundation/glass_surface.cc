#include "myarc/glass_mac.h"

#include <algorithm>

#include "build/build_config.h"
#include "cc/paint/paint_canvas.h"
#include "cc/paint/paint_flags.h"
#include "cc/paint/paint_shader.h"
#include "third_party/skia/include/core/SkColor.h"
#include "third_party/skia/include/core/SkPoint.h"
#include "third_party/skia/include/core/SkRRect.h"
#include "third_party/skia/include/core/SkRect.h"
#include "third_party/skia/include/core/SkTileMode.h"
#include "ui/gfx/canvas.h"
#include "ui/gfx/geometry/rect_f.h"

namespace myarc {

void PaintDarkGlassSurface(gfx::Canvas* canvas,
                           const gfx::RectF& bounds,
                           float corner_radius) {
  PaintGlassSurface(canvas, bounds, corner_radius, GlassStyle());
}

void PaintGlassSurface(gfx::Canvas* canvas,
                       const gfx::RectF& bounds,
                       float corner_radius,
                       const GlassStyle& style) {
  const bool glass = !ShouldReduceTransparency();
  cc::PaintCanvas* paint = canvas->sk_canvas();
  const SkRect sk_rect =
      SkRect::MakeXYWH(bounds.x(), bounds.y(), bounds.width(), bounds.height());
  const SkRRect rrect = SkRRect::MakeRectXY(sk_rect, corner_radius, corner_radius);

  paint->save();
  paint->clipRRect(rrect, /*do_anti_alias=*/true);

  cc::PaintFlags flags;
  flags.setAntiAlias(true);
  if (glass) {
#if BUILDFLAG(IS_LINUX)
    // Nothing promises a blur behind the surface, so the dark glass carries
    // more of its own fill. Matches ApplyBubbleGlass.
    constexpr SkColor kDarkFill = SkColorSetA(dialog::kDarkGlassTint, 0xB5);
#else
    constexpr SkColor kDarkFill = dialog::kDarkGlassTint;
#endif
    flags.setColor(style.dark ? kDarkFill : dialog::kLightGlassTint);
    paint->drawRect(sk_rect, flags);

    // Subtle ribbon-tinted ambient blue & violet glows matching
    // MyarcUpdaterCanvasView.
    if (style.ambient_glow) {
    const SkColor4f blue_colors[] = {
        {0.20f, 0.44f, 1.00f, 0.18f},
        {0.20f, 0.44f, 1.00f, 0.0f},
    };
    const float blue_radius = std::max(bounds.width() * 0.45f, 110.0f);
    flags.setShader(cc::PaintShader::MakeRadialGradient(
        SkPoint::Make(bounds.x() + bounds.width() * 0.14f,
                      bounds.y() + bounds.height() * 0.48f),
        blue_radius, blue_colors, nullptr, 2, SkTileMode::kClamp));
    paint->drawRect(sk_rect, flags);

    const SkColor4f violet_colors[] = {
        {0.62f, 0.32f, 1.00f, 0.12f},
        {0.62f, 0.32f, 1.00f, 0.0f},
    };
    const float violet_radius = std::max(bounds.width() * 0.42f, 100.0f);
    flags.setShader(cc::PaintShader::MakeRadialGradient(
        SkPoint::Make(bounds.x() + bounds.width() * 0.36f,
                      bounds.y() + bounds.height() * 0.22f),
        violet_radius, violet_colors, nullptr, 2, SkTileMode::kClamp));
    paint->drawRect(sk_rect, flags);
    }

    // Top glass sheen.
    const float sheen_height = std::min(bounds.height() * 0.6f, 76.0f);
    const SkPoint sheen_pts[] = {
        SkPoint::Make(0, bounds.y()),
        SkPoint::Make(0, bounds.y() + sheen_height),
    };
    const float sheen = style.dark ? 0.07f : 0.55f;
    const SkColor4f sheen_colors[] = {{1, 1, 1, sheen}, {1, 1, 1, 0.0f}};
    flags.setShader(cc::PaintShader::MakeLinearGradient(
        sheen_pts, sheen_colors, nullptr, 2, SkTileMode::kClamp));
    paint->drawRect(sk_rect, flags);
  } else {
    flags.setColor(style.dark ? SkColorSetRGB(0x22, 0x22, 0x24)
                              : SkColorSetRGB(0xF2, 0xF2, 0xF5));
    paint->drawRect(sk_rect, flags);
  }

  paint->restore();

  if (style.rim) {
    // The specular rim: a hairline, brighter than the fill, inside the edge.
    cc::PaintFlags rim;
    rim.setAntiAlias(true);
    rim.setStyle(cc::PaintFlags::kStroke_Style);
    rim.setStrokeWidth(1);
    rim.setColor(style.dark ? SkColorSetA(SK_ColorWHITE, 0x2E)
                            : SkColorSetA(SK_ColorBLACK, 0x1A));
    const float inset = 0.5f;
    paint->drawRRect(
        SkRRect::MakeRectXY(sk_rect.makeInset(inset, inset),
                            corner_radius - inset, corner_radius - inset),
        rim);
  }
}

}  // namespace myarc
