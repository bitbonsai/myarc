#include "myarc/glass_mac.h"

#include <algorithm>
#include <memory>
#include <optional>

#include "base/memory/raw_ref.h"
#include "base/scoped_observation.h"
#include "cc/paint/paint_canvas.h"
#include "cc/paint/paint_flags.h"
#include "third_party/skia/include/core/SkPath.h"
#include "ui/aura/window.h"
#include "ui/aura/window_observer.h"
#include "ui/base/class_property.h"
#include "ui/compositor/layer.h"
#include "ui/gfx/canvas.h"
#include "ui/gfx/geometry/insets_f.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/rect_f.h"
#include "ui/gfx/geometry/rounded_corners_f.h"
#include "ui/gfx/geometry/rrect_f.h"
#include "ui/gfx/scoped_canvas.h"
#include "ui/gfx/skia_paint_util.h"
#include "ui/views/bubble/bubble_border.h"
#include "ui/views/bubble/bubble_dialog_delegate_view.h"
#include "ui/views/bubble/bubble_frame_view.h"
#include "ui/views/controls/scroll_view.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_delegate.h"
#include "ui/views/window/non_client_view.h"
#include "ui/wm/core/window_util.h"

namespace myarc {
namespace {

// The create menu's blur.
constexpr float kBlurSigma = 22.f;

// Blurs what `layer` covers inside `insets`, which hold a bubble's shadow.
void SetBlur(ui::Layer& layer,
             const gfx::Size& size,
             const gfx::Insets& insets,
             float radius) {
  gfx::RectF panel{gfx::SizeF(size)};
  panel.Inset(gfx::InsetsF(insets));
  layer.SetBackdropFilterBounds(gfx::RRectF(panel, radius));
  layer.SetBackgroundBlur(panel.IsEmpty() ? 0.f : kBlurSigma);
}

// Keeps a window's blur on its panel as the window resizes.
class WindowBlur : public aura::WindowObserver {
 public:
  WindowBlur(aura::Window& window, const gfx::Insets& insets, float radius)
      : insets_(insets), radius_(radius) {
    observation_.Observe(&window);
    SetBlur(*window.layer(), window.bounds().size(), insets_, radius_);
  }

  // aura::WindowObserver:
  void OnWindowBoundsChanged(aura::Window* window,
                             const gfx::Rect& old_bounds,
                             const gfx::Rect& new_bounds,
                             ui::PropertyChangeReason reason) override {
    if (old_bounds.size() != new_bounds.size()) {
      SetBlur(*window->layer(), new_bounds.size(), insets_, radius_);
    }
  }
  void OnWindowDestroying(aura::Window* window) override {
    observation_.Reset();
  }

 private:
  const gfx::Insets insets_;
  const float radius_;
  base::ScopedObservation<aura::Window, aura::WindowObserver> observation_{
      this};
};

}  // namespace
}  // namespace myarc

DEFINE_UI_CLASS_PROPERTY_TYPE(myarc::WindowBlur*)

namespace myarc {
namespace {

DEFINE_OWNED_UI_CLASS_PROPERTY_KEY(WindowBlur, kWindowBlurKey)
DEFINE_UI_CLASS_PROPERTY_KEY(bool, kWidgetGlassKey, false)

// Chromium blurs behind widgets drawn inside the browser window. One with a
// surface of its own depends on the desktop: Hyprland blurs a toplevel and its
// xdg_popups, but not the wl_subsurfaces Chromium uses for bubbles. Those need
// more fill to stay legible over a sharp page.
constexpr U8CPU kDarkBlurredAlpha = 0xA8;
constexpr U8CPU kLightBlurredAlpha = 0xC8;
constexpr U8CPU kMinDarkAlpha = 0xB5;
constexpr U8CPU kMinLightAlpha = 0xD2;

// True when `window` shares its owner's compositor, and so can blur it.
bool IsInOwnerWindow(aura::Window* window) {
  const aura::Window* owner = window ? wm::GetTransientParent(window) : nullptr;
  return owner && owner->GetRootWindow() == window->GetRootWindow();
}

// Windows opened opaque paint black wherever their content is translucent.
bool IsTranslucent(const views::Widget& widget) {
  const ui::Layer* layer = widget.GetLayer();
  return layer && !layer->fills_bounds_opaquely();
}

void MarkGlass(views::Widget& widget, bool glass) {
  if (aura::Window* window = widget.GetNativeWindow()) {
    window->SetProperty(kWidgetGlassKey, glass);
  }
}

// The bubble's fill, with a specular rim one physical pixel wide inside its
// edge.
class GlassBubbleBackground : public views::BubbleBackground {
 public:
  GlassBubbleBackground(views::BubbleBorder& border, bool dark)
      : views::BubbleBackground(&border), border_(border), dark_(dark) {}

  void Paint(gfx::Canvas* canvas, views::View* view) const override {
    views::BubbleBackground::Paint(canvas, view);
    if (border_->visible_arrow()) {
      // The rim would draw a line across the arrow's base.
      return;
    }
    gfx::RectF bounds(view->GetLocalBounds());
    bounds.Inset(gfx::InsetsF(border_->GetInsets()));
    gfx::ScopedCanvas scoped(canvas);
    const float scale = canvas->UndoDeviceScaleFactor();
    bounds.Scale(scale);
    bounds.Inset(0.5f);
    const float radius =
        std::max(0.f, border_->rounded_corners().upper_left() * scale - 0.5f);
    cc::PaintFlags rim;
    rim.setAntiAlias(true);
    rim.setStyle(cc::PaintFlags::kStroke_Style);
    rim.setStrokeWidth(1);
    rim.setShader(gfx::CreateGradientShader(
        gfx::Point(0, static_cast<int>(bounds.y())),
        gfx::Point(0, static_cast<int>(bounds.bottom())),
        dark_ ? SkColorSetA(SK_ColorWHITE, 0x38)
              : SkColorSetA(SK_ColorWHITE, 0xE6),
        dark_ ? SkColorSetA(SK_ColorWHITE, 0x14)
              : SkColorSetA(SK_ColorBLACK, 0x1A)));
    canvas->DrawRoundRect(bounds, radius, rim);
  }

 private:
  // The frame view owns both the border and this background.
  const raw_ref<views::BubbleBorder> border_;
  const bool dark_;
};

}  // namespace

bool ShouldReduceTransparency() {
  // X11 without a compositing manager shows translucent windows on black.
  return !views::Widget::IsWindowCompositingSupported();
}

bool HasWidgetGlass(const views::Widget& widget) {
  const aura::Window* window = widget.GetNativeWindow();
  return window && window->GetProperty(kWidgetGlassKey);
}

bool ApplyWidgetGlass(views::Widget& widget,
                      GlassMaterial material,
                      float corner_radius,
                      bool dark,
                      const gfx::Insets& insets) {
  // These widgets paint their own fill, shape and rim. Settings, the one
  // kWindow surface, paints a solid fill on Linux.
  const bool glass = material != GlassMaterial::kWindow &&
                     !ShouldReduceTransparency() && IsTranslucent(widget);
  MarkGlass(widget, glass);
  aura::Window* window = widget.GetNativeWindow();
  if (glass && IsInOwnerWindow(window)) {
    // Contents that fade on their own layer take the blur with them.
    views::View* contents = widget.GetContentsView();
    if (contents && contents->layer()) {
      SetBlur(*contents->layer(), window->bounds().size(), insets,
              corner_radius);
    } else {
      window->SetProperty(
          kWindowBlurKey,
          std::make_unique<WindowBlur>(*window, insets, corner_radius));
    }
  }
  return glass;
}

bool ApplyBubbleGlass(views::Widget& widget,
                      GlassMaterial material,
                      bool dark,
                      SkColor glass_tint,
                      SkColor opaque_fill) {
  // A translucent widget already has no Wayland opaque region: see
  // WaylandWindow::IsOpaqueWindow().
  const bool glass = !ShouldReduceTransparency() && IsTranslucent(widget);
  aura::Window* window = widget.GetNativeWindow();
  const bool blurred = glass && IsInOwnerWindow(window);
  const U8CPU alpha =
      blurred ? (dark ? kDarkBlurredAlpha : kLightBlurredAlpha)
              : std::max<U8CPU>(SkColorGetA(glass_tint),
                                dark ? kMinDarkAlpha : kMinLightAlpha);
  const SkColor fill = glass ? SkColorSetA(glass_tint, alpha) : opaque_fill;

  if (views::WidgetDelegate* delegate = widget.widget_delegate()) {
    views::View* contents = delegate->GetContentsView();
    // Modal BubbleDialogModelHost wraps its contents in a ScrollView whose
    // default opaque kColorDialogBackground would cover the glass.
    if (auto* scroll = views::AsViewClass<views::ScrollView>(contents)) {
      scroll->SetBackgroundColor(std::nullopt);
    }
    // Before the fill changes: BubbleDialogDelegate CHECKs that an opaque
    // contents layer paints its own background.
    if (glass && contents && contents->layer() && !contents->background()) {
      contents->layer()->SetFillsBoundsOpaquely(false);
    }
    if (auto* bubble = delegate->AsBubbleDialogDelegate()) {
      bubble->SetBackgroundColor(fill);
    }
  }

  auto* frame = widget.non_client_view()
                    ? views::AsViewClass<views::BubbleFrameView>(
                          widget.non_client_view()->frame_view())
                    : nullptr;
  if (frame) {
    // Also marks the client view's layer translucent.
    frame->SetBackgroundColor(fill);
    frame->SetRoundedCorners(
        gfx::RoundedCornersF(radii::PopoverCornerRadius()));
    if (views::BubbleBorder* border = frame->bubble_border()) {
      if (glass) {
        frame->SetBackground(
            std::make_unique<GlassBubbleBackground>(*border, dark));
      } else {
        frame->SetBackground(std::make_unique<views::BubbleBackground>(border));
      }
      if (blurred) {
        window->SetProperty(
            kWindowBlurKey,
            std::make_unique<WindowBlur>(*window, border->GetInsets(),
                                         radii::PopoverCornerRadius()));
      }
    }
  }
  MarkGlass(widget, glass);
  return glass;
}

}  // namespace myarc
