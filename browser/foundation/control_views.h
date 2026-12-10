#ifndef MYARC_CONTROL_VIEWS_H_
#define MYARC_CONTROL_VIEWS_H_

#include <memory>
#include <string>

#include "myarc/controls.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/views/controls/button/button.h"

namespace views {
class Background;
class LabelButton;
class MdTextButton;
}  // namespace views

namespace myarc::controls {

// Label color for `kind` on a dark or light surface.
SkColor TextColor(Kind kind, bool dark);

// Paints `kind` for the owning button's hover, press and enabled state.
std::unique_ptr<views::Background> CreateButtonBackground(Kind kind,
                                                          ButtonSize size,
                                                          bool dark);

// Applies `kind` and `size` to `button`: background, semibold label in the
// kind's color, side padding, fixed height and focus ring shape. Labels keep
// their color in inactive windows, as the fill does.
void StyleButton(views::LabelButton& button,
                 Kind kind,
                 ButtonSize size,
                 bool dark);

std::unique_ptr<views::LabelButton> MakeButton(
    views::Button::PressedCallback callback,
    const std::u16string& text,
    Kind kind,
    ButtonSize size,
    bool dark);

// Dialog action with a trailing Escape or Return keycap. Return is registered
// only for an activatable prompt, so background permission cards keep focus.
std::unique_ptr<views::LabelButton> MakeDialogButton(
    views::Button::PressedCallback callback,
    const std::u16string& text,
    bool primary,
    bool default_action);

// Adds the same visual keycap to a Chromium dialog button, preserving its
// callback, input protection and default-key policy.
void AddDialogButtonKeycap(views::MdTextButton& button, bool primary);

// The myArc on/off switch: a kSwitchWidth × kSwitchHeight track with a round
// kSwitchKnob knob, brand blue when on.
class Switch : public views::Button {
  METADATA_HEADER(Switch, views::Button)

 public:
  Switch(PressedCallback callback, const std::u16string& name, bool dark);
  Switch(const Switch&) = delete;
  Switch& operator=(const Switch&) = delete;
  ~Switch() override;

  void SetOn(bool on);
  bool on() const { return on_; }
  void SetDark(bool dark);

  gfx::Size CalculatePreferredSize(
      const views::SizeBounds& available_size) const override;
  void OnPaintBackground(gfx::Canvas* canvas) override;

 private:
  bool on_ = false;
  bool dark_;
};

}  // namespace myarc::controls

#endif  // MYARC_CONTROL_VIEWS_H_
