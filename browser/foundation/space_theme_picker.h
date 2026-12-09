#ifndef MYARC_SPACE_THEME_PICKER_H_
#define MYARC_SPACE_THEME_PICKER_H_

#include <array>
#include <optional>

#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "myarc/sidebar_tint.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/views/controls/slider.h"
#include "ui/views/view.h"

namespace views {
class Label;
}  // namespace views

namespace myarc {

class ThemeChip;
class OpacitySlider;

// A cut-down Arc theme popover: a grid of colour chips, a second row of chips
// for the gradient's end colour, and opacity and grain sliders. Each press or
// slider move runs `change`, so the owner can preview the theme; the sliders
// wait for a first colour.
class SpaceThemePickerView final : public views::View,
                                   public views::SliderListener {
  METADATA_HEADER(SpaceThemePickerView, views::View)

 public:
  using ChangeCallback = base::RepeatingCallback<void(SpaceTheme)>;
  static constexpr size_t kChipCount = 12;
  // Cream, pink, purple, red, orange, yellow, green, blue, slate, sage, sky
  // and rose, in two rows of six.
  static const std::array<SkColor, kChipCount> kChipColors;

  SpaceThemePickerView(const std::optional<SpaceTheme>& current,
                       ChangeCallback change);
  ~SpaceThemePickerView() override;

  // Selects chip `index` and sets the opacity, as if the user had, for
  // background captures.
  void Select(size_t index, int opacity);

 private:
  // views::View:
  void OnThemeChanged() override;
  // views::SliderListener:
  void SliderValueChanged(views::Slider* sender,
                          float value,
                          float old_value,
                          views::SliderChangeReason reason) override;

  SpaceTheme Theme() const;
  void PickChip(size_t index);
  void PickGradientChip(std::optional<size_t> index);
  void Update();

  ChangeCallback change_;
  std::optional<size_t> chip_;
  std::optional<size_t> gradient_chip_;
  int opacity_ = 100;
  int grain_ = 0;
  std::array<raw_ptr<ThemeChip>, kChipCount> chips_ = {};
  std::array<raw_ptr<ThemeChip>, kChipCount> gradient_chips_ = {};
  raw_ptr<ThemeChip> no_gradient_ = nullptr;
  raw_ptr<views::Label> percent_ = nullptr;
  raw_ptr<views::Label> grain_percent_ = nullptr;
  raw_ptr<OpacitySlider> slider_ = nullptr;
  raw_ptr<OpacitySlider> grain_slider_ = nullptr;
};

}  // namespace myarc

#endif  // MYARC_SPACE_THEME_PICKER_H_
