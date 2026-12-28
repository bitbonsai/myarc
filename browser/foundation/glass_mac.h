#ifndef MYARC_GLASS_MAC_H_
#define MYARC_GLASS_MAC_H_

#include "build/build_config.h"
#include "myarc/corner_radii.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/gfx/native_ui_types.h"

#if BUILDFLAG(IS_MAC) && defined(__OBJC__)
#import <Cocoa/Cocoa.h>
#endif

namespace gfx {
class Canvas;
class RectF;
}  // namespace gfx

namespace views {
class Widget;
}  // namespace views

namespace myarc {

// Canonical design tokens shared by all myArc frosted-glass dialogs,
// modal panels, About myArc, and the Sparkle updater UI.
namespace dialog {

inline float CornerRadius() {
  return radii::SheetCornerRadius();
}
inline constexpr int kPadding = 24;
inline constexpr int kTitleTopPadding = 36;
inline constexpr int kButtonMinWidth = 84;
inline constexpr float kCloseDotSize = 12.0f;
inline constexpr float kCloseDotInset = 12.0f;

// Frosted dark/light surface fills.
inline constexpr float kDarkGlassRed = 0x18 / 255.0f;
inline constexpr float kDarkGlassGreen = 0x18 / 255.0f;
inline constexpr float kDarkGlassBlue = 0x1D / 255.0f;
inline constexpr float kDarkGlassAlpha = 0.50f;
inline constexpr SkColor kDarkGlassTint = SkColorSetARGB(0x80, 0x18, 0x18, 0x1D);
inline constexpr SkColor kLightGlassTint = SkColorSetARGB(0xD4, 0xFA, 0xFA, 0xFD);

}  // namespace dialog

// What PaintGlassSurface draws on top of the glass fill.
struct GlassStyle {
  // Dark glass, or the matching light glass.
  bool dark = true;
  // The ambient blue and violet glows the toast and updater show.
  bool ambient_glow = true;
  // A 1 DIP specular rim just inside the edge.
  bool rim = false;
};

// Paints the glass fill and top sheen, plus whatever `style` adds, inside a
// rounded rect. Reduce Transparency draws a solid fill instead. The toast's
// PaintDarkGlassSurface is the dark glass with the glows and no rim.
void PaintGlassSurface(gfx::Canvas* canvas,
                       const gfx::RectF& bounds,
                       float corner_radius,
                       const GlassStyle& style);

// Frosted glass material presets for myArc-owned surfaces.
enum class GlassMaterial {
  // Frosted window backdrop (e.g. Settings window).
  kWindow,
  // Floating popover, picker, or command bar.
  kPopover,
  // High-contrast HUD, prompt, toast, or tooltip.
  kHud,
  // Modal dialog or window sheet.
  kSheet,
};

#if BUILDFLAG(IS_MAC)

// True when macOS "Reduce transparency" is enabled.
bool ShouldReduceTransparency();

// Paints the canonical myArc dark frosted-glass surface (ambient blue/violet
// glow and top sheen, or solid dark fill when Reduce Transparency is on)
// matching MyarcSparkleUserDriver.
void PaintDarkGlassSurface(gfx::Canvas* canvas,
                           const gfx::RectF& bounds,
                           float corner_radius);

// Installs or updates an NSVisualEffectView behind `widget`'s compositor view
// with behind-window blending, a rounded mask matching `corner_radius` (0 for
// unmasked), and Dark/Light appearance. Removes any installed backdrop and
// returns false when Reduce Transparency is on.
bool ApplyWidgetGlass(views::Widget& widget,
                      GlassMaterial material,
                      float corner_radius,
                      bool dark,
                      const gfx::Insets& insets = gfx::Insets());

// True if ApplyWidgetGlass or ApplyBubbleGlass has already styled `widget`.
bool HasWidgetGlass(const views::Widget& widget);

// Styles a BubbleFrameView-backed widget (BubbleDialogDelegate,
// BubbleDialogModelHost, or DialogDelegate) with a frosted glass backdrop and
// translucent `glass_tint` (or `opaque_fill` when Reduce Transparency is on).
// Returns true when frosted glass is active.
bool ApplyBubbleGlass(views::Widget& widget,
                      GlassMaterial material,
                      bool dark,
                      SkColor glass_tint,
                      SkColor opaque_fill);

// Animates a card-shuffle transition using a snapshot of `native_view`,
// sliding and tilting the captured card off-screen to reveal the new page
// underneath. No-op when Reduce Motion is enabled or `snapshot` is empty.
void AnimateCardShuffle(gfx::NativeView native_view,
                        const SkBitmap& snapshot,
                        bool reverse);

#if defined(__OBJC__)
// Installs or updates a behind-window glass backdrop view (NSGlassEffectView on
// macOS 26+, NSVisualEffectView on earlier macOS) in `window`'s contentView, or
// removes it and returns nil when Reduce Transparency is on.
NSView* ApplyNSWindowGlass(NSWindow* window,
                           GlassMaterial material,
                           CGFloat corner_radius,
                           bool dark,
                           NSEdgeInsets insets = NSEdgeInsetsZero);
#endif  // defined(__OBJC__)

#else  // !BUILDFLAG(IS_MAC)

void PaintDarkGlassSurface(gfx::Canvas* canvas,
                           const gfx::RectF& bounds,
                           float corner_radius);

#if BUILDFLAG(IS_LINUX)

// Linux paints translucent fills and leaves any blur to the compositor; see
// glass_linux.cc.

// True when the display server can't blend translucent windows.
bool ShouldReduceTransparency();

// True when `widget` is translucent, so its own glass shows what is behind it.
bool ApplyWidgetGlass(views::Widget& widget,
                      GlassMaterial material,
                      float corner_radius,
                      bool dark,
                      const gfx::Insets& insets = gfx::Insets());

bool HasWidgetGlass(const views::Widget& widget);

// Fills a BubbleFrameView-backed widget with `glass_tint`, raised to stay
// legible without a blur, and draws a specular rim. Uses `opaque_fill` and
// returns false when the widget can't be translucent.
bool ApplyBubbleGlass(views::Widget& widget,
                      GlassMaterial material,
                      bool dark,
                      SkColor glass_tint,
                      SkColor opaque_fill);

#else  // !BUILDFLAG(IS_LINUX)

inline bool ShouldReduceTransparency() {
  return true;
}

inline bool ApplyWidgetGlass(views::Widget& widget,
                             GlassMaterial material,
                             float corner_radius,
                             bool dark,
                             const gfx::Insets& insets = gfx::Insets()) {
  return false;
}

inline bool HasWidgetGlass(const views::Widget& widget) {
  return false;
}

inline bool ApplyBubbleGlass(views::Widget& widget,
                             GlassMaterial material,
                             bool dark,
                             SkColor glass_tint,
                             SkColor opaque_fill) {
  return false;
}

#endif  // BUILDFLAG(IS_LINUX)

inline void AnimateCardShuffle(gfx::NativeView native_view,
                               const SkBitmap& snapshot,
                               bool reverse) {}

#endif  // BUILDFLAG(IS_MAC)

}  // namespace myarc

#endif  // MYARC_GLASS_MAC_H_
