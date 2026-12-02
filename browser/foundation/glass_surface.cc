#include "myarc/glass_mac.h"

#include <algorithm>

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
    flags.setColor(dialog::kDarkGlassTint);
    paint->drawRect(sk_rect, flags);

    // Subtle ribbon-tinted ambient blue & violet glows matching
    // MyarcUpdaterCanvasView.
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

    // Top glass sheen.
    const float sheen_height = std::min(bounds.height() * 0.6f, 76.0f);
    const SkPoint sheen_pts[] = {
        SkPoint::Make(0, bounds.y()),
        SkPoint::Make(0, bounds.y() + sheen_height),
    };
    const SkColor4f sheen_colors[] = {{1, 1, 1, 0.07f}, {1, 1, 1, 0.0f}};
    flags.setShader(cc::PaintShader::MakeLinearGradient(
        sheen_pts, sheen_colors, nullptr, 2, SkTileMode::kClamp));
    paint->drawRect(sk_rect, flags);
  } else {
    flags.setColor(SkColorSetRGB(0x22, 0x22, 0x24));
    paint->drawRect(sk_rect, flags);
  }

  paint->restore();

  // Crisp 1px outer specular hairline.
  cc::PaintFlags rim;
  rim.setAntiAlias(true);
  rim.setStyle(cc::PaintFlags::kStroke_Style);
  rim.setStrokeWidth(1.0f);
  rim.setColor(
      glass ? SkColorSetA(SK_ColorWHITE,
                          static_cast<U8CPU>(dialog::kDarkRimAlpha * 255))
            : SkColorSetRGB(0x3A, 0x3A, 0x3D));
  paint->drawRRect(
      SkRRect::MakeRectXY(sk_rect.makeInset(0.5f, 0.5f),
                          std::max(0.0f, corner_radius - 0.5f),
                          std::max(0.0f, corner_radius - 0.5f)),
      rim);
}

}  // namespace myarc
