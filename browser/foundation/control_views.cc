#include "myarc/control_views.h"

#include <utility>

#include "base/scoped_observation.h"
#include "cc/paint/paint_flags.h"
#include "myarc/icons.h"
#include "ui/gfx/paint_vector_icon.h"
#include "ui/accessibility/ax_enums.mojom.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/gfx/canvas.h"
#include "ui/gfx/color_utils.h"
#include "ui/gfx/font_list.h"
#include "ui/gfx/geometry/rect_f.h"
#include "ui/gfx/scoped_canvas.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/background.h"
#include "ui/views/border.h"
#include "ui/views/controls/button/label_button.h"
#include "ui/views/controls/button/md_text_button.h"
#include "ui/views/controls/highlight_path_generator.h"
#include "ui/views/controls/label.h"
#include "ui/views/view_utils.h"
#include "ui/views/view_observer.h"

namespace myarc::controls {
namespace {

SkColor Faded(SkColor color) {
  return SkColorSetA(color, SkColorGetA(color) * kDisabledAlpha / 0xFF);
}

class ButtonBackground : public views::Background {
 public:
  ButtonBackground(Kind kind, ButtonSize size, bool dark)
      : kind_(kind), size_(size), dark_(dark) {}

  void Paint(gfx::Canvas* canvas, views::View* view) const override {
    const views::Button* button = views::Button::AsButton(view);
    const views::Button::ButtonState state =
        button ? button->GetState() : views::Button::STATE_NORMAL;
    const bool active = state == views::Button::STATE_HOVERED ||
                        state == views::Button::STATE_PRESSED;
    const SkColor rest = dark_ ? kSecondaryFillDark : kSecondaryFillLight;
    const SkColor hover = dark_ ? kSecondaryHoverDark : kSecondaryHoverLight;
    SkColor fill = SK_ColorTRANSPARENT;
    switch (kind_) {
      case Kind::kPrimary:
        fill = active ? kPrimaryHover : kPrimary;
        break;
      case Kind::kDanger:
        fill = active ? color_utils::AlphaBlend(SK_ColorBLACK, kDanger, 0.12f)
                      : kDanger;
        break;
      case Kind::kSecondary:
        fill = active ? hover : rest;
        break;
      case Kind::kQuiet:
        fill = active ? rest : SK_ColorTRANSPARENT;
        break;
    }
    if (!view->GetEnabled()) {
      fill = Faded(fill);
    }

    gfx::ScopedCanvas scoped(canvas);
    const float scale = canvas->UndoDeviceScaleFactor();
    gfx::RectF rect(view->GetLocalBounds());
    rect.Scale(scale);
    const float radius = size_.radius * scale;
    cc::PaintFlags flags;
    flags.setAntiAlias(true);
    if (SkColorGetA(fill)) {
      flags.setColor(fill);
      canvas->DrawRoundRect(rect, radius, flags);
    }
  }

 private:
  const Kind kind_;
  const ButtonSize size_;
  const bool dark_;
};

void PaintDialogKeycap(gfx::Canvas* canvas,
                       const gfx::Rect& badge,
                       bool primary,
                       bool enabled) {
  cc::PaintFlags flags;
  flags.setAntiAlias(true);
  flags.setColor(SkColorSetA(SK_ColorWHITE, 0x14));
  canvas->DrawRoundRect(gfx::RectF(badge), 4, flags);
  flags.setStyle(cc::PaintFlags::kStroke_Style);
  flags.setStrokeWidth(1);
  flags.setColor(SkColorSetA(SK_ColorWHITE, 0x26));
  gfx::RectF rim(badge);
  rim.Inset(0.5f);
  canvas->DrawRoundRect(rim, 3.5f, flags);
  const SkColor ink =
      enabled ? SkColorSetA(SK_ColorWHITE, 0xBF) : Faded(SK_ColorWHITE);
  if (primary) {
    canvas->DrawImageInt(gfx::CreateVectorIcon(kCornerDownLeftIcon, 14, ink),
                         badge.x() + 7, badge.y() + 2);
  } else {
    const gfx::FontList font;
    canvas->DrawStringRectWithFlags(
        u"ESC", font.Derive(9 - font.GetFontSize(), gfx::Font::NORMAL,
                             gfx::Font::Weight::MEDIUM),
        ink, badge, gfx::Canvas::TEXT_ALIGN_CENTER);
  }
}

class DialogKeycap final : public views::View, public views::ViewObserver {
  METADATA_HEADER(DialogKeycap, views::View)

 public:
  DialogKeycap(views::View& button, bool primary) : primary_(primary) {
    observation_.Observe(&button);
    SetCanProcessEventsWithinSubtree(false);
    GetViewAccessibility().SetIsIgnored(true);
  }

  void OnPaint(gfx::Canvas* canvas) override {
    PaintDialogKeycap(canvas, GetLocalBounds(), primary_,
                       GetEnabledInViewsSubtree());
  }

  void OnViewBoundsChanged(views::View* button) override {
    SetBounds(button->GetMirroredXWithWidthInView(button->width() - 36, 28),
              (button->height() - 18) / 2, 28, 18);
  }

  void OnViewIsDeleting(views::View* view) override { observation_.Reset(); }

 private:
  const bool primary_;
  base::ScopedObservation<views::View, views::ViewObserver> observation_{this};
};

BEGIN_METADATA(DialogKeycap)
END_METADATA

// Reserve trailing padding for the keycap, keeping it outside the label.
class DialogButton final : public views::LabelButton {
  METADATA_HEADER(DialogButton, views::LabelButton)

 public:
  DialogButton(PressedCallback callback, const std::u16string& text, bool primary)
      : views::LabelButton(std::move(callback), text), primary_(primary) {}

  void PaintButtonContents(gfx::Canvas* canvas) override {
    const gfx::Rect badge(width() - 36, (height() - 18) / 2, 28, 18);
    PaintDialogKeycap(canvas, badge, primary_, GetEnabled());
  }

 private:
  const bool primary_;
};

BEGIN_METADATA(DialogButton)
END_METADATA

}  // namespace

SkColor TextColor(Kind kind, bool dark) {
  switch (kind) {
    case Kind::kPrimary:
    case Kind::kDanger:
      return SK_ColorWHITE;
    case Kind::kSecondary:
      return dark ? kSecondaryTextDark : kSecondaryTextLight;
    case Kind::kQuiet:
      return dark ? kQuietTextDark : kQuietTextLight;
  }
}

std::unique_ptr<views::Background> CreateButtonBackground(Kind kind,
                                                          ButtonSize size,
                                                          bool dark) {
  return std::make_unique<ButtonBackground>(kind, size, dark);
}

void StyleButton(views::LabelButton& button,
                 Kind kind,
                 ButtonSize size,
                 bool dark) {
  const gfx::FontList base;
  const gfx::FontList font =
      base.Derive(size.font_size - base.GetFontSize(), gfx::Font::NORMAL,
                  gfx::Font::Weight::SEMIBOLD);
  for (views::View* child : button.children()) {
    if (auto* label = views::AsViewClass<views::Label>(child)) {
      label->SetFontList(font);
      label->SetSubpixelRenderingEnabled(false);
    }
  }
  const SkColor text = TextColor(kind, dark);
  button.SetTextSubpixelRenderingEnabled(false);
  button.SetEnabledTextColors(text);
  button.SetTextColor(views::Button::STATE_DISABLED, Faded(text));
  button.SetHorizontalAlignment(gfx::ALIGN_CENTER);
  button.SetAppearDisabledInInactiveWidget(false);
  button.SetBackground(CreateButtonBackground(kind, size, dark));
  button.SetBorder(views::CreateEmptyBorder(gfx::Insets::VH(0, size.padding)));
  button.SetMinSize(gfx::Size(0, size.height));
  button.SetMaxSize(gfx::Size(0, size.height));
  views::InstallRoundRectHighlightPathGenerator(&button, gfx::Insets(),
                                                size.radius);
}

std::unique_ptr<views::LabelButton> MakeButton(
    views::Button::PressedCallback callback,
    const std::u16string& text,
    Kind kind,
    ButtonSize size,
    bool dark) {
  auto button =
      std::make_unique<views::LabelButton>(std::move(callback), text);
  StyleButton(*button, kind, size, dark);
  return button;
}

std::unique_ptr<views::LabelButton> MakeDialogButton(
    views::Button::PressedCallback callback,
    const std::u16string& text,
    bool primary,
    bool default_action) {
  auto button = std::make_unique<DialogButton>(std::move(callback), text, primary);
  button->SetIsDefault(default_action);
  StyleButton(*button, primary ? Kind::kPrimary : Kind::kSecondary, kLarge,
              /*dark=*/true);
  button->SetBorder(views::CreateEmptyBorder(
      gfx::Insets::TLBR(0, kLarge.padding, 0, 44)));
  return button;
}

void AddDialogButtonKeycap(views::MdTextButton& button, bool primary) {
  const gfx::Insets padding = button.GetInsets();
  button.SetCustomPadding(gfx::Insets::TLBR(
      padding.top(), kLarge.padding, padding.bottom(), 44));
  auto* keycap = button.AddChildView(
      std::make_unique<DialogKeycap>(button, primary));
  keycap->OnViewBoundsChanged(&button);
}

Switch::Switch(PressedCallback callback,
               const std::u16string& name,
               bool dark)
    : views::Button(std::move(callback)), dark_(dark) {
  GetViewAccessibility().SetRole(ax::mojom::Role::kSwitch);
  GetViewAccessibility().SetName(name);
  views::InstallRoundRectHighlightPathGenerator(this, gfx::Insets(),
                                                kSwitchHeight / 2);
  SetOn(false);
}

Switch::~Switch() = default;

void Switch::SetOn(bool on) {
  on_ = on;
  GetViewAccessibility().SetCheckedState(
      on ? ax::mojom::CheckedState::kTrue : ax::mojom::CheckedState::kFalse);
  SchedulePaint();
}

void Switch::SetDark(bool dark) {
  dark_ = dark;
  SchedulePaint();
}

gfx::Size Switch::CalculatePreferredSize(
    const views::SizeBounds& available_size) const {
  return gfx::Size(kSwitchWidth, kSwitchHeight);
}

void Switch::OnPaintBackground(gfx::Canvas* canvas) {
  const gfx::RectF track(0, (height() - kSwitchHeight) / 2.f, kSwitchWidth,
                         kSwitchHeight);
  SkColor fill = on_ ? kSwitchOn : (dark_ ? kSwitchOffDark : kSwitchOffLight);
  SkColor knob = (on_ || !dark_) ? SK_ColorWHITE : kSwitchKnobOff;
  if (!GetEnabled()) {
    fill = Faded(fill);
    knob = Faded(knob);
  }
  cc::PaintFlags flags;
  flags.setAntiAlias(true);
  flags.setColor(fill);
  canvas->DrawRoundRect(track, kSwitchHeight / 2.f, flags);

  const float inset = (kSwitchHeight - kSwitchKnob) / 2.f;
  const float r = kSwitchKnob / 2.f;
  const gfx::PointF center(
      on_ ? track.right() - inset - r : track.x() + inset + r,
      track.CenterPoint().y());
  flags.setColor(SkColorSetA(SK_ColorBLACK, GetEnabled() ? 0x26 : 0x0F));
  canvas->DrawCircle(gfx::PointF(center.x(), center.y() + 0.5f), r + 0.5f,
                     flags);
  flags.setColor(knob);
  canvas->DrawCircle(center, r, flags);
}

BEGIN_METADATA(Switch)
END_METADATA

}  // namespace myarc::controls
