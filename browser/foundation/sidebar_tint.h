#ifndef MYARC_SIDEBAR_TINT_H_
#define MYARC_SIDEBAR_TINT_H_

#include <optional>

#include "base/functional/callback_forward.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/base/models/image_model.h"
#include "ui/gfx/geometry/point_f.h"

namespace gfx {
class Canvas;
class Rect;
}  // namespace gfx

namespace ui {
class ColorProvider;
}  // namespace ui

namespace views {
class Widget;
}  // namespace views

namespace myarc {

// A Space's theme from Choose a Theme: an opaque colour and how strongly it
// tints the sidebar, from 0 to 100 percent.
struct SpaceTheme {
  SkColor color;
  int opacity;
  // The gradient's second stop; without one the theme shades `color` alone.
  std::optional<SkColor> color2;
  // Monochrome noise grain over the tint, 0 to 100 percent.
  int grain = 0;
  // Direction of the gradient in degrees, clockwise from left to right, under
  // one full turn. Unset draws the default diagonal.
  std::optional<int> angle;
  // Paints `color` as one even fill with no gradient: smoked glass over the
  // window's material, or opaque when solid.
  bool flat = false;
  // An Agent Space with no theme colour: GetSidebarTint draws its fixed
  // neutral gray stops instead of shading `color`.
  bool agent_default = false;
  // The desktop theme's colour: painted as it is, whatever the appearance, so
  // the window matches the rest of the desktop.
  bool desktop = false;
  bool operator==(const SpaceTheme&) const = default;
};

// An Agent Space with no theme colour: neutral graphite in dark mode, cool
// light gray in light mode, unlike Dusk's indigo and plum.
inline constexpr SpaceTheme kAgentSidebarTheme{
    .color = SkColorSetRGB(0x1F, 0x21, 0x26),
    .opacity = 100,
    .agent_default = true};

// Private windows: a smoked near-black sidebar unlike any Space's tint.
inline constexpr SpaceTheme kPrivateSidebarTheme{
    .color = SkColorSetRGB(0x0F, 0x10, 0x12),
    .opacity = 100,
    .flat = true};

// The Space tint over the window's material: a translucent diagonal gradient
// across the whole window, from the top-leading corner to the bottom-trailing
// one.
struct SidebarTint {
  SkColor start;
  SkColor end;
};

// The ends of a theme's gradient in normalized view coordinates: x grows to the
// right and y grows down, and both ends stay inside [0, 1]. Without an angle
// the gradient runs from the top-leading corner to the bottom-trailing one;
// with one it is centered on the view and turned clockwise from left to right,
// so 0 is left to right, 90 top to bottom and 45 the default diagonal.
struct SidebarGradientEndpoints {
  gfx::PointF start;
  gfx::PointF end;
};
SidebarGradientEndpoints GetSidebarGradientEndpoints(
    std::optional<int> angle_deg);

// Without a theme, fixed stops per appearance, Dusk's indigo to plum in
// dark mode. A theme shades its colour toward black in dark mode and toward
// white in light mode, so the sidebar's labels stay readable, and scales the
// stops' alpha by its opacity. Over the window's glass the tint is translucent,
// at most about two thirds for a theme and 85% for Dusk, so the blurred desktop
// shows through as in Arc.
// `solid` keeps the near-opaque fill, for Reduce Transparency and for
// surfaces with no glass behind them. A flat theme is its colour at 80%
// over the glass, or opaque when solid.
SidebarTint GetSidebarTint(bool dark,
                           const std::optional<SpaceTheme>& theme,
                           bool solid = false);

// A Space's sidebar theme: its own colour when set, the neutral gray for an
// Agent Space with none, and no tint for any other unthemed Space.
std::optional<SpaceTheme> SidebarThemeFor(
    bool agent,
    bool has_theme,
    SkColor color,
    int opacity,
    std::optional<SkColor> color2 = std::nullopt,
    int grain = 0,
    std::optional<int> angle = std::nullopt);

// A tileable 128 by 128 monochrome noise bitmap, generated once for the
// appearance. `PaintSidebarGrain` repeats it over the tint.
const SkBitmap& SidebarGrainTile(bool dark);

// Paints the theme's grain over `bounds`: a tiny tileable noise at up to 12%
// alpha at 100%. Does nothing for 0.
void PaintSidebarGrain(gfx::Canvas* canvas,
                       const gfx::Rect& bounds,
                       int grain,
                       bool dark);

// Arc paints its peeked sidebar opaque in the Space colour. This is the tint
// where the sidebar sits, over the frame colour standing in for the material.
SkColor GetSidebarPeekColor(const ui::ColorProvider& provider,
                            const std::optional<SpaceTheme>& theme);

// The theme `widget`'s sidebar shows: the current Space's, or the one the
// Create a Space panel previews. Setting it runs the widget's observer, with
// `fade` for a crossfade.
void SetSidebarTheme(views::Widget& widget,
                     std::optional<SpaceTheme> theme,
                     bool fade);
std::optional<SpaceTheme> GetSidebarTheme(const views::Widget* widget);
// The colour a desktop theme gives browsers, such as Omarchy's on Linux. It
// stands in for Dusk and its light counterpart wherever a Space has no theme of
// its own. Unset returns to those.
void SetSidebarDesktopColor(views::Widget& widget,
                            std::optional<SkColor> color);
// Shows `shown` and holds theme changes back until ResumeSidebarTheme, which
// then shows the latest theme set meanwhile. GetSidebarTheme returns `shown`
// while held, so nothing that reads the theme (activation repaints the frame)
// shows the new one early. A window about to show a copy of another one holds
// that window's theme until the copy goes.
void HoldSidebarTheme(views::Widget& widget, std::optional<SpaceTheme> shown);
// Runs the widget's observer once with the theme held since, `fade` for a
// crossfade, and takes theme changes again. Does nothing when none were held.
void ResumeSidebarTheme(views::Widget& widget, bool fade);
// The frame that paints `widget`'s tint repaints from this; one per widget.
void SetSidebarThemeObserver(views::Widget& widget,
                             base::RepeatingCallback<void(bool fade)> observer);

// Lifts a dark favicon's HSL lightness when it has low contrast against a dark
// sidebar background, preserving hue and alpha. Non-image models and readable
// icons pass through untouched.
ui::ImageModel EnsureFaviconContrast(const ui::ImageModel& icon,
                                     const std::optional<SpaceTheme>& theme);

}  // namespace myarc

#endif  // MYARC_SIDEBAR_TINT_H_
