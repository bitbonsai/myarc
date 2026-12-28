#include "myarc/glass_mac.h"

#include <algorithm>
#include <memory>
#include <optional>

#include "base/memory/raw_ref.h"
#include "cc/paint/paint_canvas.h"
#include "cc/paint/paint_flags.h"
#include "third_party/skia/include/core/SkRRect.h"
#include "ui/aura/window.h"
#include "ui/base/class_property.h"
#include "ui/compositor/layer.h"
#include "ui/gfx/canvas.h"
#include "ui/gfx/geometry/insets_f.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/rect_f.h"
#include "ui/gfx/geometry/rounded_corners_f.h"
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

namespace myarc {
namespace {

DEFINE_UI_CLASS_PROPERTY_KEY(bool, kWidgetGlassKey, false)

// The compositor owns any blur, and a client can't tell whether it happens.
// Hyprland blurs a toplevel and its xdg_popups, but not the wl_subsurfaces
// Chromium uses for bubbles with a parent. Mac's tints count on a blur, so
// raise them until text stays legible over a sharp page.
constexpr U8CPU kMinDarkAlpha = 0xB5;
constexpr U8CPU kMinLightAlpha = 0xD2;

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
  const SkColor fill =
      glass ? SkColorSetA(glass_tint,
                          std::max<U8CPU>(SkColorGetA(glass_tint),
                                          dark ? kMinDarkAlpha : kMinLightAlpha))
            : opaque_fill;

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
    }
  }
  MarkGlass(widget, glass);
  return glass;
}

}  // namespace myarc
