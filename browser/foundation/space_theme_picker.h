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
} // namespace views

namespace myarc {

class ColorPadView;
class GrainDialView;
class GrainSampleView;
class HueSliderView;
class OpacitySlider;
class ThemeChip;

// Space theme popover: an always-spatial 2D gradient pad with one or two
// draggable stops (colors stay locked while aiming the gradient), a single row
// of eight preset swatches plus a rainbow wheel chip that toggles an inline
// hue slider in place, an opacity slider, and a rotary grain dial. Each edit
// runs `change` so the owner can preview the theme live.
class SpaceThemePickerView final : public views::View,
                                   public views::SliderListener {
  METADATA_HEADER(SpaceThemePickerView, views::View)

public:
  using ChangeCallback =
      base::RepeatingCallback<void(std::optional<SpaceTheme>)>;
  static constexpr size_t kChipCount = 12;
  // Cream, pink, plum, coral, orange, amber, mint, sky, slate, plus three
  // legacy entries retained for caller compatibility (first nine are shown).
  static const std::array<SkColor, kChipCount> kChipColors;

  SpaceThemePickerView(const std::optional<SpaceTheme> &current,
                       ChangeCallback change);
  ~SpaceThemePickerView() override;

  // Selects preset `index` for the primary colour and sets the opacity, as if
  // the user had, for background captures.
  void Select(size_t index, int opacity);

private:
  static constexpr size_t kVisibleChipCount = 8;

  // views::View:
  void OnThemeChanged() override;
  // views::SliderListener:
  void SliderValueChanged(views::Slider *sender, float value, float old_value,
                          views::SliderChangeReason reason) override;

  SpaceTheme Theme() const;
  std::optional<SpaceTheme> CurrentTheme() const;
  void PickPreset(size_t index);
  void OnHueChanged(SkColor color);
  void SetHueMode(bool show_hue);
  void OnActiveDotChanged(int dot_index);
  void AddColorAt(const gfx::PointF &norm_pos);
  void RemoveActiveColor();
  void SwapColors();
  void ResetToDefault();
  void OnAngleChanged(int angle);
  void OnGrainChanged(int grain);
  void Update();

  ChangeCallback change_;
  bool has_theme_ = false;
  SkColor color1_;
  std::optional<SkColor> color2_;
  int active_dot_ = 0;
  int opacity_ = 100;
  int grain_ = 0;
  // Independent gradient direction in degrees (0..359); cleared when the
  // second dot goes.
  std::optional<int> angle_;

  raw_ptr<ColorPadView> pad_ = nullptr;
  raw_ptr<views::View> presets_row_ = nullptr;
  raw_ptr<views::View> hue_row_ = nullptr;
  raw_ptr<HueSliderView> hue_slider_ = nullptr;
  std::array<raw_ptr<ThemeChip>, kVisibleChipCount> chips_ = {};
  raw_ptr<OpacitySlider> slider_ = nullptr;
  raw_ptr<GrainDialView> grain_dial_ = nullptr;
  raw_ptr<GrainSampleView> grain_sample_ = nullptr;
};

} // namespace myarc

#endif // MYARC_SPACE_THEME_PICKER_H_
