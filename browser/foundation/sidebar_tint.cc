#include "myarc/sidebar_tint.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <numbers>
#include <utility>
#include <vector>

#include "base/containers/lru_cache.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/no_destructor.h"
#include "cc/paint/paint_flags.h"
#include "cc/paint/paint_image.h"
#include "cc/paint/paint_shader.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/private/chromium/SkPMColor.h"
#include "ui/base/class_property.h"
#include "ui/gfx/canvas.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/color/color_id.h"
#include "ui/color/color_provider.h"
#include "ui/gfx/color_utils.h"
#include "ui/gfx/image/image.h"
#include "ui/gfx/image/image_skia.h"
#include "ui/gfx/image/image_skia_rep.h"
#include "ui/views/view.h"
#include "ui/views/widget/widget.h"

namespace myarc {
namespace {

struct SidebarThemeState {
  // The theme the sidebar shows.
  std::optional<SpaceTheme> theme;
  // While held, the theme to show once released.
  std::optional<SpaceTheme> pending;
  base::RepeatingCallback<void(bool)> observer;
  bool held = false;
  // Shown while `theme` is unset.
  std::optional<SkColor> desktop_color;
};

}  // namespace
}  // namespace myarc

DEFINE_UI_CLASS_PROPERTY_TYPE(myarc::SidebarThemeState*)

namespace myarc {
namespace {

// Kept on the root view, which lives as long as its widget.
DEFINE_OWNED_UI_CLASS_PROPERTY_KEY(SidebarThemeState, kSidebarThemeStateKey)

SidebarThemeState* GetState(const views::Widget* widget) {
  const views::View* root = widget ? widget->GetRootView() : nullptr;
  return root ? root->GetProperty(kSidebarThemeStateKey) : nullptr;
}

SidebarThemeState* EnsureState(views::Widget& widget) {
  views::View* root = widget.GetRootView();
  if (!root) {
    return nullptr;
  }
  if (!root->GetProperty(kSidebarThemeStateKey)) {
    root->SetProperty(kSidebarThemeStateKey,
                      std::make_unique<SidebarThemeState>());
  }
  return root->GetProperty(kSidebarThemeStateKey);
}

}  // namespace

SidebarGradientEndpoints GetSidebarGradientEndpoints(
    std::optional<int> angle_deg) {
  if (!angle_deg) {
    return {gfx::PointF(0.0f, 0.0f), gfx::PointF(1.0f, 1.0f)};
  }
  // Screen degrees: clockwise from the rightward ray, with y growing down.
  const int turned = ((*angle_deg % 360) + 360) % 360;
  const double radians =
      static_cast<double>(turned) * std::numbers::pi / 180.0;
  const float dx = static_cast<float>(std::cos(radians)) * 0.5f;
  const float dy = static_cast<float>(std::sin(radians)) * 0.5f;
  return {gfx::PointF(0.5f - dx, 0.5f - dy), gfx::PointF(0.5f + dx, 0.5f + dy)};
}

SidebarTint GetSidebarTint(bool dark,
                           const std::optional<SpaceTheme>& theme,
                           bool solid) {
  if (!theme) {
    // Dark: Dusk, Arc's deep indigo (#151228) at the top-leading corner to
    // a dark plum (#261229) at the bottom-trailing one. Over the glass the
    // stops are darker and about 85% opaque, so the blurred desktop lifts
    // them to those colours; solid draws them as they are.
    if (dark) {
      return solid ? SidebarTint{SkColorSetARGB(242, 0x15, 0x12, 0x28),
                                 SkColorSetARGB(242, 0x26, 0x12, 0x29)}
                   : SidebarTint{SkColorSetARGB(217, 0x0F, 0x0D, 0x26),
                                 SkColorSetARGB(217, 0x23, 0x0D, 0x27)};
    }
    return SidebarTint{SkColorSetARGB(166, 227, 224, 242),
                       SkColorSetARGB(166, 240, 230, 240)};
  }
  if (theme->desktop) {
    return {theme->color, theme->color};
  }
  if (theme->agent_default) {
    // Neutral graphite over the glass, a touch louder when solid; cool light
    // gray in light mode, where the alpha keeps the desktop faintly visible.
    if (dark) {
      return solid ? SidebarTint{SkColorSetARGB(242, 0x1D, 0x1F, 0x24),
                                 SkColorSetARGB(242, 0x26, 0x28, 0x2F)}
                   : SidebarTint{SkColorSetARGB(217, 0x16, 0x18, 0x1D),
                                 SkColorSetARGB(217, 0x20, 0x22, 0x29)};
    }
    return SidebarTint{SkColorSetARGB(166, 0xE4, 0xE5, 0xE9),
                       SkColorSetARGB(166, 0xEC, 0xEE, 0xF2)};
  }
  const SkColor color = SkColorSetA(theme->color, SK_AlphaOPAQUE);
  if (theme->flat) {
    // Dark enough to read as private at a glance, with the blurred desktop
    // still faintly lifting it.
    const SkColor smoked = SkColorSetA(color, solid ? SK_AlphaOPAQUE : 204);
    return {smoked, smoked};
  }
  // At 100% the sidebar is two thirds tint over the glass, or nearly opaque
  // when solid; at 0% the material shows plain.
  const SkAlpha alpha = static_cast<SkAlpha>(
      (solid ? 230 : 170) * std::clamp(theme->opacity, 0, 100) / 100);
  // White labels need a deep shade, black ones a pale tint. The end stop is a
  // step stronger, like the default gradient, and takes the theme's second
  // colour when it has one.
  const SkColor base = dark ? SK_ColorBLACK : SK_ColorWHITE;
  const SkColor start = color_utils::AlphaBlend(color, base, 0.40f);
  const SkColor end_color =
      theme->color2 ? SkColorSetA(*theme->color2, SK_AlphaOPAQUE) : color;
  const SkColor end =
      color_utils::AlphaBlend(end_color, base, dark ? 0.55f : 0.60f);
  return {SkColorSetA(start, alpha), SkColorSetA(end, alpha)};
}

namespace {

// A 128 by 128 noise tile, the same every launch: xorshift32 from a fixed
// seed, a quarter of the pixels faint white in dark mode or black in light.
SkBitmap MakeGrainTile(bool dark) {
  SkBitmap tile;
  tile.allocN32Pixels(128, 128);
  const SkPMColor speck = SkPreMultiplyColor(
      dark ? SkColorSetARGB(40, 0xFF, 0xFF, 0xFF)
           : SkColorSetARGB(30, 0x00, 0x00, 0x00));
  uint32_t state = 0x9E3779B9u ^ (dark ? 0x51ED270Bu : 0x2545F491u);
  for (int y = 0; y < tile.height(); ++y) {
    for (int x = 0; x < tile.width(); ++x) {
      state ^= state << 13;
      state ^= state >> 17;
      state ^= state << 5;
      *tile.getAddr32(x, y) = (state & 3) ? SK_ColorTRANSPARENT : speck;
    }
  }
  tile.setImmutable();
  return tile;
}

}  // namespace

const SkBitmap& SidebarGrainTile(bool dark) {
  static const base::NoDestructor<SkBitmap> dark_tile(MakeGrainTile(true));
  static const base::NoDestructor<SkBitmap> light_tile(MakeGrainTile(false));
  return dark ? *dark_tile : *light_tile;
}

void PaintSidebarGrain(gfx::Canvas* canvas,
                       const gfx::Rect& bounds,
                       int grain,
                       bool dark) {
  if (!canvas || grain <= 0 || bounds.IsEmpty()) {
    return;
  }
  // At 100% the noise is 12% opaque, subtle enough to read as texture.
  const SkAlpha alpha = static_cast<SkAlpha>(
      std::clamp(grain, 0, 100) * (255 * 12 / 100) / 100);
  cc::PaintFlags flags;
  flags.setAntiAlias(true);
  flags.setAlphaf(alpha / 255.0f);
  flags.setShader(cc::PaintShader::MakeImage(
      cc::PaintImage::CreateFromBitmap(SidebarGrainTile(dark)),
      SkTileMode::kRepeat, SkTileMode::kRepeat, nullptr));
  canvas->DrawRect(bounds, flags);
}

SkColor GetSidebarPeekColor(const ui::ColorProvider& provider,
                            const std::optional<SpaceTheme>& theme) {
  const bool dark =
      color_utils::IsDark(provider.GetColor(ui::kColorSysSurface));
  const SidebarTint tint = GetSidebarTint(dark, theme);
  // The sidebar covers about the first quarter of the gradient.
  const SkColor sidebar = color_utils::AlphaBlend(tint.end, tint.start, 0.25f);
  return color_utils::GetResultingPaintColor(
      sidebar, provider.GetColor(ui::kColorFrameActive));
}

std::optional<SpaceTheme> SidebarThemeFor(bool agent,
                                          bool has_theme,
                                          SkColor color,
                                          int opacity,
                                          std::optional<SkColor> color2,
                                          int grain,
                                          std::optional<int> angle) {
  if (has_theme) {
    return SpaceTheme{
        .color = SkColorSetA(color, SK_AlphaOPAQUE),
        .opacity = opacity,
        .color2 = color2 ? std::optional(SkColorSetA(*color2, SK_AlphaOPAQUE))
                         : std::nullopt,
        .grain = std::clamp(grain, 0, 100),
        .angle = angle ? std::optional(std::clamp(*angle, 0, 359))
                       : std::nullopt};
  }
  return agent ? std::optional(kAgentSidebarTheme) : std::nullopt;
}

void SetSidebarTheme(views::Widget& widget,
                     std::optional<SpaceTheme> theme,
                     bool fade) {
  SidebarThemeState* state = EnsureState(widget);
  if (!state) {
    return;
  }
  if (state->held) {
    state->pending = theme;
    return;
  }
  if (state->theme == theme) {
    return;
  }
  state->theme = theme;
  if (state->observer) {
    state->observer.Run(fade);
  }
}

void HoldSidebarTheme(views::Widget& widget, std::optional<SpaceTheme> shown) {
  SidebarThemeState* state = EnsureState(widget);
  if (!state) {
    return;
  }
  if (!state->held) {
    state->pending = state->theme;
    state->held = true;
  }
  if (state->theme != shown) {
    state->theme = shown;
    if (state->observer) {
      state->observer.Run(/*fade=*/false);
    }
  }
}

void ResumeSidebarTheme(views::Widget& widget, bool fade) {
  SidebarThemeState* state = EnsureState(widget);
  if (!state || !std::exchange(state->held, false)) {
    return;
  }
  if (state->theme == state->pending) {
    return;
  }
  state->theme = state->pending;
  if (state->observer) {
    state->observer.Run(fade);
  }
}

std::optional<SpaceTheme> GetSidebarTheme(const views::Widget* widget) {
  const SidebarThemeState* state = GetState(widget);
  if (state && !state->theme && state->desktop_color) {
    return SpaceTheme{
        .color = *state->desktop_color, .opacity = 100, .desktop = true};
  }
  return state ? state->theme : std::nullopt;
}

void SetSidebarDesktopColor(views::Widget& widget,
                            std::optional<SkColor> color) {
  SidebarThemeState* state = EnsureState(widget);
  if (color) {
    color = SkColorSetA(*color, SK_AlphaOPAQUE);
  }
  if (!state || state->desktop_color == color) {
    return;
  }
  state->desktop_color = color;
  if (state->observer && !state->theme) {
    state->observer.Run(/*fade=*/false);
  }
}

void SetSidebarThemeObserver(
    views::Widget& widget,
    base::RepeatingCallback<void(bool fade)> observer) {
  if (SidebarThemeState* state = EnsureState(widget)) {
    state->observer = std::move(observer);
  }
}

namespace {

// A dark icon on a dark sidebar needs inversion only when almost none of its
// visible pixels clear a 2.5:1 contrast ratio against the sidebar fill; badges
// with light glyphs inside a dark square already have readable pixels.
bool NeedsLightnessInvert(const SkBitmap& bitmap, SkColor background) {
  if (bitmap.drawsNothing() || bitmap.width() <= 0 || bitmap.height() <= 0) {
    return false;
  }
  double visible_alpha = 0.0;
  double readable_alpha = 0.0;
  for (int y = 0; y < bitmap.height(); ++y) {
    for (int x = 0; x < bitmap.width(); ++x) {
      const SkColor color = bitmap.getColor(x, y);
      const SkAlpha alpha = SkColorGetA(color);
      if (alpha < 32) {
        continue;
      }
      const double weight = static_cast<double>(alpha) / 255.0;
      visible_alpha += weight;
      if (color_utils::GetContrastRatio(SkColorSetA(color, SK_AlphaOPAQUE),
                                        background) >= 2.5f) {
        readable_alpha += weight;
      }
    }
  }
  return visible_alpha >= 1.0 && (readable_alpha / visible_alpha) < 0.08;
}

SkBitmap InvertBitmapLightness(const SkBitmap& source) {
  SkBitmap out;
  out.allocN32Pixels(source.width(), source.height());
  out.eraseColor(SK_ColorTRANSPARENT);
  for (int y = 0; y < source.height(); ++y) {
    for (int x = 0; x < source.width(); ++x) {
      const SkColor color = source.getColor(x, y);
      const SkAlpha alpha = SkColorGetA(color);
      if (alpha == 0) {
        continue;
      }
      color_utils::HSL hsl;
      color_utils::SkColorToHSL(color, &hsl);
      hsl.l = 1.0 - hsl.l;
      *out.getAddr32(x, y) =
          SkPreMultiplyColor(color_utils::HSLToSkColor(hsl, alpha));
    }
  }
  out.setImmutable();
  return out;
}

// The bitmap generation ID and scale of each of an icon's representations, and
// the background it sits on.
using FaviconContrastKey =
    std::pair<std::vector<std::pair<uint32_t, float>>, SkColor>;
// Lifted icons, or a null image for icons that are readable as they are.
using FaviconContrastCache =
    base::LRUCache<FaviconContrastKey, gfx::ImageSkia>;

// UI sequence only, like the icons it holds.
FaviconContrastCache& GetFaviconContrastCache() {
  static base::NoDestructor<FaviconContrastCache> cache(256);
  return *cache;
}

// The lifted icon, or a null image if none of `reps` needs it.
gfx::ImageSkia LiftFavicon(const std::vector<gfx::ImageSkiaRep>& reps,
                           SkColor background) {
  gfx::ImageSkia lifted;
  if (std::ranges::none_of(reps, [background](const gfx::ImageSkiaRep& rep) {
        return NeedsLightnessInvert(rep.GetBitmap(), background);
      })) {
    return lifted;
  }
  for (const gfx::ImageSkiaRep& rep : reps) {
    const SkBitmap& bitmap = rep.GetBitmap();
    if (bitmap.drawsNothing()) {
      continue;
    }
    lifted.AddRepresentation(
        gfx::ImageSkiaRep(InvertBitmapLightness(bitmap), rep.scale()));
  }
  return lifted;
}

gfx::ImageSkia AdaptFaviconSkia(gfx::ImageSkia source,
                                std::optional<SpaceTheme> theme,
                                const ui::ColorProvider* provider) {
  if (!provider) {
    return source;
  }
  const SkColor background = GetSidebarPeekColor(*provider, theme);
  if (!color_utils::IsDark(background)) {
    return source;
  }
  source.EnsureRepsForSupportedScales();
  const std::vector<gfx::ImageSkiaRep> reps = source.image_reps();
  if (reps.empty()) {
    return source;
  }
  FaviconContrastKey key;
  key.second = background;
  key.first.reserve(reps.size());
  for (const gfx::ImageSkiaRep& rep : reps) {
    key.first.emplace_back(rep.GetBitmap().getGenerationID(), rep.scale());
  }
  // Redraws ask again for the same icons; scan each one's pixels once.
  FaviconContrastCache& cache = GetFaviconContrastCache();
  auto cached = cache.Get(key);
  if (cached == cache.end()) {
    cached = cache.Put(std::move(key), LiftFavicon(reps, background));
  }
  return cached->second.isNull() ? source : cached->second;
}

}  // namespace

ui::ImageModel EnsureFaviconContrast(const ui::ImageModel& icon,
                                     const std::optional<SpaceTheme>& theme) {
  if (icon.IsEmpty() || !icon.IsImage()) {
    return icon;
  }
  const gfx::ImageSkia source = icon.GetImage().AsImageSkia();
  if (source.isNull()) {
    return icon;
  }
  return ui::ImageModel::FromImageGenerator(
      base::BindRepeating(&AdaptFaviconSkia, source, theme), source.size());
}

}  // namespace myarc
