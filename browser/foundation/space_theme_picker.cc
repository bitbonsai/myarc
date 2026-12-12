#include "myarc/space_theme_picker.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <numbers>
#include <string>
#include <utility>

#include "base/functional/bind.h"
#include "base/strings/string_number_conversions.h"
#include "cc/paint/paint_flags.h"
#include "cc/paint/paint_shader.h"
#include "third_party/skia/include/core/SkColor.h"
#include "third_party/skia/include/core/SkPath.h"
#include "third_party/skia/include/core/SkPoint.h"
#include "ui/accessibility/ax_enums.mojom.h"
#include "ui/base/cursor/cursor.h"
#include "ui/base/cursor/mojom/cursor_type.mojom-shared.h"
#include "third_party/skia/include/core/SkPathBuilder.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/color/color_id.h"
#include "ui/color/color_provider.h"
#include "ui/events/event.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/gfx/canvas.h"
#include "ui/gfx/color_utils.h"
#include "ui/gfx/font_list.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/gfx/geometry/point_f.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/rect_conversions.h"
#include "ui/gfx/geometry/rect_f.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/geometry/skia_conversions.h"
#include "ui/gfx/geometry/vector2d_f.h"
#include "ui/gfx/scoped_canvas.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/controls/button/button.h"
#include "ui/views/controls/focus_ring.h"
#include "ui/views/controls/highlight_path_generator.h"
#include "ui/views/controls/label.h"
#include "ui/views/layout/box_layout.h"
#include "ui/views/layout/fill_layout.h"

namespace myarc {

const std::array<SkColor, SpaceThemePickerView::kChipCount>
    SpaceThemePickerView::kChipColors = {
        SkColorSetRGB(0xF3, 0xEA, 0xE4), SkColorSetRGB(0xF2, 0x9B, 0xBB),
        SkColorSetRGB(0xA6, 0x72, 0x9E), SkColorSetRGB(0xF2, 0x5E, 0x6C),
        SkColorSetRGB(0xFF, 0x86, 0x57), SkColorSetRGB(0xF8, 0xD5, 0x58),
        SkColorSetRGB(0x33, 0xE8, 0x95), SkColorSetRGB(0x6D, 0xBA, 0xD9),
        SkColorSetRGB(0x66, 0x67, 0x89), SkColorSetRGB(0xB7, 0xC9, 0xA8),
        SkColorSetRGB(0x8F, 0xBF, 0xE0), SkColorSetRGB(0xE8, 0xA0, 0xB4),
};

namespace {

constexpr double kPi = 3.14159265358979323846;

constexpr std::array<const char16_t *, 9> kPresetNames = {
    u"Cream", u"Pink", u"Plum", u"Coral", u"Orange",
    u"Amber", u"Mint", u"Sky",  u"Slate"};

// Overall picker geometry: 264 DIP wide with 12 DIP outer inset -> 240 DIP
// content column.
constexpr int kOuterInset = 12;
constexpr int kSectionGap = 10;
constexpr int kPadWidth = 240;
constexpr int kPadHeight = 190;
constexpr float kPadRadius = 10.0f;

// Active dot: 24px diameter with 3px white ring; secondary dot: 18px diameter
// with 2.5px white ring.
constexpr float kActiveDotRadius = 12.0f;
constexpr float kActiveDotRing = 3.0f;
constexpr float kSecondaryDotRadius = 9.0f;
constexpr float kSecondaryDotRing = 2.5f;
constexpr float kDotHitRadius = 16.0f;

// +/- buttons sit bottom-center inside the 240x190 pad.
constexpr int kPadButtonSize = 24;
constexpr int kPadButtonGap = 6;
constexpr int kPadButtonBottomInset = 8;

// 9 preset chips evenly spaced across 240 DIP: 9 * 24 + 8 * 3 = 240.
constexpr int kPresetCell = 24;
constexpr int kPresetDiameter = 18;
constexpr int kPresetGap = 3;

// Opacity slider: rounded checkerboard fade track with white vertical pill.
constexpr int kSliderHeight = 22;
constexpr int kTrackHeight = 14;
constexpr float kThumbWidth = 6.0f;
constexpr float kThumbHeight = 20.0f;
constexpr int kCheckerSize = 4;

// Grain rotary dial: 38x38 circular dotted arc with rotating notch.
constexpr int kDialSize = 26;
constexpr int kDialDotCount = 13;
constexpr float kDialArcStartDeg = 135.0f;
constexpr float kDialArcSweepDeg = 270.0f;
constexpr float kDialClickThreshold = 3.0f;

bool IsDark(const ui::ColorProvider *provider) {
  return !provider ||
         color_utils::IsDark(provider->GetColor(ui::kColorSysSurface));
}

// Places two stops symmetrically around the pad center along `angle_deg`
// (0° = right, 90° = down).
void InitialPositionsForAngle(int angle_deg, gfx::PointF *p1,
                              gfx::PointF *p2) {
  const double rad = static_cast<double>(angle_deg) * kPi / 180.0;
  constexpr float kRadius = 0.24f;
  const float dx = static_cast<float>(std::cos(rad)) * kRadius;
  const float dy = static_cast<float>(std::sin(rad)) * kRadius;
  *p1 = gfx::PointF(std::clamp(0.5f - dx, 0.12f, 0.88f),
                    std::clamp(0.46f - dy, 0.12f, 0.88f));
  *p2 = gfx::PointF(std::clamp(0.5f + dx, 0.12f, 0.88f),
                    std::clamp(0.46f + dy, 0.12f, 0.88f));
}

SkColor ContrastingSecondColor(SkColor base) {
  color_utils::HSL hsl{};
  color_utils::SkColorToHSL(base, &hsl);
  const double h = std::fmod(hsl.h + 0.38, 1.0);
  const double s = std::clamp(hsl.s < 0.25 ? 0.68 : hsl.s, 0.55, 0.85);
  const double l = std::clamp(hsl.l > 0.75 ? 0.54 : hsl.l, 0.44, 0.66);
  return color_utils::HSLToSkColor({h, s, l}, SK_AlphaOPAQUE);
}

SkColor ShiftColorToHue(SkColor base, double hue) {
  color_utils::HSL hsl{};
  color_utils::SkColorToHSL(base, &hsl);
  const double h = std::clamp(hue, 0.0, 1.0);
  // If coming from a near-neutral preset (Cream, Slate), lift saturation and
  // clamp lightness so sliding the rainbow bar immediately yields vivid color.
  const double s = hsl.s < 0.30 ? 0.78 : std::clamp(hsl.s, 0.50, 0.92);
  const double l =
      (hsl.s < 0.30 || hsl.l > 0.82 || hsl.l < 0.28) ? 0.58 : hsl.l;
  return color_utils::HSLToSkColor({h, s, l}, SK_AlphaOPAQUE);
}

constexpr int NextGrainStep(int grain) {
  if (grain < 35) {
    return 35;
  }
  if (grain < 70) {
    return 70;
  }
  if (grain < 100) {
    return 100;
  }
  return 0;
}

static_assert(NextGrainStep(0) == 35 && NextGrainStep(34) == 35);
static_assert(NextGrainStep(35) == 70 && NextGrainStep(69) == 70);
static_assert(NextGrainStep(70) == 100 && NextGrainStep(99) == 100);
static_assert(NextGrainStep(100) == 0);

// Small circular button anchored bottom-center inside ColorPadView: reverse
// gradient (⇄) or reset to default (↺).
class PadStepButton final : public views::Button {
  METADATA_HEADER(PadStepButton, views::Button)

public:
  enum class Kind { kSwap, kReset };

  PadStepButton(Kind kind, PressedCallback callback)
      : views::Button(std::move(callback)), kind_(kind) {
    SetPreferredSize(gfx::Size(kPadButtonSize, kPadButtonSize));
    SetFocusBehavior(FocusBehavior::ACCESSIBLE_ONLY);
    views::InstallCircleHighlightPathGenerator(this);
  }

  void PaintButtonContents(gfx::Canvas *canvas) override {
    const gfx::RectF bounds(GetLocalBounds());
    const gfx::PointF center = bounds.CenterPoint();
    const bool enabled = GetEnabled();
    const bool hovered =
        enabled && (GetState() == STATE_HOVERED || GetState() == STATE_PRESSED);
    const float radius = bounds.width() / 2.0f - 0.5f;

    cc::PaintFlags fill;
    fill.setAntiAlias(true);
    fill.setColor(SkColorSetA(
        SK_ColorWHITE,
        enabled ? (hovered ? SkAlpha{0x2E} : SkAlpha{0x1A}) : SkAlpha{0x0A}));
    canvas->DrawCircle(center, radius, fill);

    cc::PaintFlags border;
    border.setAntiAlias(true);
    border.setStyle(cc::PaintFlags::kStroke_Style);
    border.setStrokeWidth(1.0f);
    border.setColor(
        SkColorSetA(SK_ColorWHITE, enabled ? SkAlpha{0x33} : SkAlpha{0x14}));
    canvas->DrawCircle(center, radius, border);

    cc::PaintFlags glyph;
    glyph.setAntiAlias(true);
    glyph.setStyle(cc::PaintFlags::kStroke_Style);
    glyph.setStrokeWidth(1.5f);
    glyph.setStrokeCap(cc::PaintFlags::kRound_Cap);
    glyph.setStrokeJoin(cc::PaintFlags::kRound_Join);
    glyph.setColor(
        SkColorSetA(SK_ColorWHITE, enabled ? SkAlpha{0xEC} : SkAlpha{0x4A}));

    if (kind_ == Kind::kSwap) {
      // Two opposing horizontal arrows (⇄).
      const float x0 = center.x() - 4.2f;
      const float x1 = center.x() + 4.2f;
      const float y_top = center.y() - 2.3f;
      const float y_bot = center.y() + 2.3f;
      canvas->DrawLine(gfx::PointF(x0, y_top), gfx::PointF(x1, y_top), glyph);
      canvas->DrawLine(gfx::PointF(x1 - 2.0f, y_top - 1.9f),
                       gfx::PointF(x1, y_top), glyph);
      canvas->DrawLine(gfx::PointF(x1 - 2.0f, y_top + 1.9f),
                       gfx::PointF(x1, y_top), glyph);
      canvas->DrawLine(gfx::PointF(x1, y_bot), gfx::PointF(x0, y_bot), glyph);
      canvas->DrawLine(gfx::PointF(x0 + 2.0f, y_bot - 1.9f),
                       gfx::PointF(x0, y_bot), glyph);
      canvas->DrawLine(gfx::PointF(x0 + 2.0f, y_bot + 1.9f),
                       gfx::PointF(x0, y_bot), glyph);
      return;
    }

    // Counter-clockwise reset arrow (↺).
    constexpr float kArcR = 4.3f;
    const SkRect arc_rect =
        SkRect::MakeLTRB(center.x() - kArcR, center.y() - kArcR,
                         center.x() + kArcR, center.y() + kArcR);
    const SkPath arc =
        SkPathBuilder().addArc(arc_rect, -145.0f, 290.0f).detach();
    canvas->DrawPath(arc, glyph);
    // Arrowhead at the top-left end of the arc.
    const gfx::PointF tip(center.x() - kArcR * 0.82f,
                          center.y() - kArcR * 0.57f);
    canvas->DrawLine(tip, gfx::PointF(tip.x() + 0.2f, tip.y() - 3.1f), glyph);
    canvas->DrawLine(tip, gfx::PointF(tip.x() + 3.1f, tip.y() + 0.4f), glyph);
  }

private:
  const Kind kind_;
};

BEGIN_METADATA(PadStepButton)
END_METADATA

// Rainbow wheel chip sitting in the 9th slot of the presets row; clicking
// flips the row into the inline Hue slider.
class RainbowChip final : public views::Button {
  METADATA_HEADER(RainbowChip, views::Button)

public:
  explicit RainbowChip(PressedCallback callback)
      : views::Button(std::move(callback)) {
    SetPreferredSize(gfx::Size(kPresetCell, kPresetCell));
    SetFocusBehavior(FocusBehavior::ACCESSIBLE_ONLY);
    views::InstallCircleHighlightPathGenerator(this);
    GetViewAccessibility().SetName(u"Custom color");
    SetTooltipText(u"Custom color");
  }

  ui::Cursor GetCursor(const ui::MouseEvent &event) override {
    return ui::mojom::CursorType::kHand;
  }

  void PaintButtonContents(gfx::Canvas *canvas) override {
    const gfx::RectF bounds(GetLocalBounds());
    const gfx::PointF center = bounds.CenterPoint();
    const float r = kPresetDiameter / 2.0f;
    const SkColor4f stops[] = {
        SkColor4f::FromColor(SkColorSetRGB(0xF2, 0x5E, 0x6C)),
        SkColor4f::FromColor(SkColorSetRGB(0xFF, 0x86, 0x57)),
        SkColor4f::FromColor(SkColorSetRGB(0xF8, 0xD5, 0x58)),
        SkColor4f::FromColor(SkColorSetRGB(0x33, 0xE8, 0x95)),
        SkColor4f::FromColor(SkColorSetRGB(0x59, 0xB8, 0xE6)),
        SkColor4f::FromColor(SkColorSetRGB(0x4C, 0x5F, 0xD9)),
        SkColor4f::FromColor(SkColorSetRGB(0xC9, 0x6E, 0xE0)),
        SkColor4f::FromColor(SkColorSetRGB(0xF2, 0x5E, 0x6C)),
    };
    cc::PaintFlags fill;
    fill.setAntiAlias(true);
    fill.setShader(cc::PaintShader::MakeSweepGradient(
        center.x(), center.y(), stops, nullptr, std::size(stops),
        SkTileMode::kClamp, 0.0f, 360.0f));
    canvas->DrawCircle(center, r, fill);

    cc::PaintFlags rim;
    rim.setAntiAlias(true);
    rim.setStyle(cc::PaintFlags::kStroke_Style);
    rim.setStrokeWidth(1.2f);
    rim.setColor(SkColorSetA(
        SK_ColorWHITE,
        (GetState() == STATE_HOVERED || GetState() == STATE_PRESSED)
            ? SkAlpha{0x99}
            : SkAlpha{0x55}));
    canvas->DrawCircle(center, r - 0.6f, rim);
  }
};

BEGIN_METADATA(RainbowChip)
END_METADATA

// Compact ‹ back button sitting on the left of the inline Hue row.
class HueBackButton final : public views::Button {
  METADATA_HEADER(HueBackButton, views::Button)

public:
  explicit HueBackButton(PressedCallback callback)
      : views::Button(std::move(callback)) {
    SetPreferredSize(gfx::Size(22, 22));
    SetFocusBehavior(FocusBehavior::ACCESSIBLE_ONLY);
    views::InstallCircleHighlightPathGenerator(this);
    GetViewAccessibility().SetName(u"Back to presets");
    SetTooltipText(u"Back to presets");
  }

  ui::Cursor GetCursor(const ui::MouseEvent &event) override {
    return ui::mojom::CursorType::kHand;
  }

  void PaintButtonContents(gfx::Canvas *canvas) override {
    const gfx::RectF bounds(GetLocalBounds());
    const gfx::PointF center = bounds.CenterPoint();
    const bool active =
        GetState() == STATE_HOVERED || GetState() == STATE_PRESSED;
    const float r = bounds.width() / 2.0f - 0.5f;

    cc::PaintFlags fill;
    fill.setAntiAlias(true);
    fill.setColor(SkColorSetA(SK_ColorWHITE, active ? SkAlpha{0x28}
                                                    : SkAlpha{0x14}));
    canvas->DrawCircle(center, r, fill);

    cc::PaintFlags border;
    border.setAntiAlias(true);
    border.setStyle(cc::PaintFlags::kStroke_Style);
    border.setStrokeWidth(1.0f);
    border.setColor(SkColorSetA(SK_ColorWHITE, 0x2E));
    canvas->DrawCircle(center, r, border);

    cc::PaintFlags chevron;
    chevron.setAntiAlias(true);
    chevron.setStyle(cc::PaintFlags::kStroke_Style);
    chevron.setStrokeWidth(1.6f);
    chevron.setStrokeCap(cc::PaintFlags::kRound_Cap);
    chevron.setStrokeJoin(cc::PaintFlags::kRound_Join);
    chevron.setColor(SkColorSetA(SK_ColorWHITE, 0xE6));
    canvas->DrawLine(gfx::PointF(center.x() + 1.5f, center.y() - 3.6f),
                     gfx::PointF(center.x() - 2.0f, center.y()), chevron);
    canvas->DrawLine(gfx::PointF(center.x() - 2.0f, center.y()),
                     gfx::PointF(center.x() + 1.5f, center.y() + 3.6f),
                     chevron);
  }
};

BEGIN_METADATA(HueBackButton)
END_METADATA

} // namespace

// Full-spectrum inline rainbow Hue slider for the active dot.
class HueSliderView final : public views::View {
  METADATA_HEADER(HueSliderView, views::View)

public:
  using ColorCallback = base::RepeatingCallback<void(SkColor)>;

  HueSliderView(ColorCallback on_change, base::RepeatingClosure on_escape)
      : on_change_(std::move(on_change)), on_escape_(std::move(on_escape)) {
    SetPreferredSize(gfx::Size(200, kPresetCell));
    SetFocusBehavior(FocusBehavior::ACCESSIBLE_ONLY);
    views::FocusRing::Install(this);
    GetViewAccessibility().SetRole(ax::mojom::Role::kSlider);
    GetViewAccessibility().SetName(u"Color hue");
  }

  void SetColor(SkColor color) {
    color_ = color;
    color_utils::HSL hsl{};
    color_utils::SkColorToHSL(color, &hsl);
    hue_ = std::clamp(hsl.h, 0.0, 1.0);
    UpdateAccessibility();
    SchedulePaint();
  }

  ui::Cursor GetCursor(const ui::MouseEvent &event) override {
    return ui::mojom::CursorType::kHand;
  }

  bool OnMousePressed(const ui::MouseEvent &event) override {
    if (!event.IsOnlyLeftMouseButton()) {
      return false;
    }
    dragging_ = true;
    SetHueFromX(event.x());
    return true;
  }

  bool OnMouseDragged(const ui::MouseEvent &event) override {
    if (!dragging_) {
      return false;
    }
    SetHueFromX(event.x());
    return true;
  }

  void OnMouseReleased(const ui::MouseEvent &event) override {
    dragging_ = false;
  }

  void OnMouseCaptureLost() override { dragging_ = false; }

  bool OnKeyPressed(const ui::KeyEvent &event) override {
    switch (event.key_code()) {
    case ui::VKEY_LEFT:
    case ui::VKEY_DOWN:
      CommitHue(std::fmod(hue_ - 1.0 / 36.0 + 1.0, 1.0));
      return true;
    case ui::VKEY_RIGHT:
    case ui::VKEY_UP:
      CommitHue(std::fmod(hue_ + 1.0 / 36.0, 1.0));
      return true;
    case ui::VKEY_ESCAPE:
      on_escape_.Run();
      return true;
    default:
      return false;
    }
  }

  void OnPaint(gfx::Canvas *canvas) override {
    const gfx::RectF full(GetLocalBounds());
    constexpr float kBarH = 12.0f;
    constexpr float kThumbR = 7.5f;
    const float bar_y = full.CenterPoint().y() - kBarH / 2.0f;
    const gfx::RectF bar(full.x(), bar_y, full.width(), kBarH);
    const float bar_r = kBarH / 2.0f;

    const SkPoint pts[2] = {SkPoint::Make(bar.x(), bar.CenterPoint().y()),
                            SkPoint::Make(bar.right(), bar.CenterPoint().y())};
    const SkColor4f stops[] = {
        SkColor4f::FromColor(SkColorSetRGB(0xF2, 0x5E, 0x6C)),
        SkColor4f::FromColor(SkColorSetRGB(0xFF, 0x86, 0x57)),
        SkColor4f::FromColor(SkColorSetRGB(0xF8, 0xD5, 0x58)),
        SkColor4f::FromColor(SkColorSetRGB(0x33, 0xE8, 0x95)),
        SkColor4f::FromColor(SkColorSetRGB(0x59, 0xB8, 0xE6)),
        SkColor4f::FromColor(SkColorSetRGB(0x4C, 0x5F, 0xD9)),
        SkColor4f::FromColor(SkColorSetRGB(0xC9, 0x6E, 0xE0)),
        SkColor4f::FromColor(SkColorSetRGB(0xF2, 0x5E, 0x6C)),
    };
    cc::PaintFlags track;
    track.setAntiAlias(true);
    track.setShader(cc::PaintShader::MakeLinearGradient(
        pts, stops, nullptr, std::size(stops), SkTileMode::kClamp));
    canvas->DrawRoundRect(bar, bar_r, track);

    cc::PaintFlags rim;
    rim.setAntiAlias(true);
    rim.setStyle(cc::PaintFlags::kStroke_Style);
    rim.setStrokeWidth(1.0f);
    rim.setColor(SkColorSetA(SK_ColorWHITE, 0x28));
    gfx::RectF inset = bar;
    inset.Inset(0.5f);
    canvas->DrawRoundRect(inset, bar_r - 0.5f, rim);

    // Circular white-ringed thumb at current hue.
    const float usable = std::max(1.0f, bar.width() - kThumbR * 2.0f);
    const float cx =
        bar.x() + kThumbR + static_cast<float>(std::clamp(hue_, 0.0, 1.0)) * usable;
    const gfx::PointF center(cx, full.CenterPoint().y());

    cc::PaintFlags fill;
    fill.setAntiAlias(true);
    fill.setColor(color_);
    canvas->DrawCircle(center, kThumbR - 1.25f, fill);

    cc::PaintFlags ring;
    ring.setAntiAlias(true);
    ring.setStyle(cc::PaintFlags::kStroke_Style);
    ring.setStrokeWidth(2.5f);
    ring.setColor(SK_ColorWHITE);
    canvas->DrawCircle(center, kThumbR - 1.25f, ring);

    cc::PaintFlags shadow;
    shadow.setAntiAlias(true);
    shadow.setStyle(cc::PaintFlags::kStroke_Style);
    shadow.setStrokeWidth(1.0f);
    shadow.setColor(SkColorSetA(SK_ColorBLACK, 0x55));
    canvas->DrawCircle(center, kThumbR, shadow);
  }

private:
  void SetHueFromX(int x) {
    constexpr float kThumbR = 7.5f;
    const float usable = std::max(1.0f, width() - kThumbR * 2.0f);
    const double h =
        std::clamp((static_cast<double>(x) - kThumbR) / usable, 0.0, 1.0);
    CommitHue(h);
  }

  void CommitHue(double h) {
    hue_ = std::clamp(h, 0.0, 1.0);
    color_ = ShiftColorToHue(color_, hue_);
    UpdateAccessibility();
    SchedulePaint();
    on_change_.Run(color_);
  }

  void UpdateAccessibility() {
    const int deg = static_cast<int>(std::lround(hue_ * 360.0));
    GetViewAccessibility().SetValue(base::NumberToString16(deg) + u" degrees");
  }

  ColorCallback on_change_;
  base::RepeatingClosure on_escape_;
  SkColor color_ = SK_ColorWHITE;
  double hue_ = 0.0;
  bool dragging_ = false;
};

BEGIN_METADATA(HueSliderView)
END_METADATA

// Always-spatial 240x190 gradient pad with 0, 1, or 2 draggable stops (double-
// click adds a color, click + Delete/Backspace removes the selected color) and
// reverse (⇄) / reset-to-default (↺) controls.
class ColorPadView final : public views::View {
  METADATA_HEADER(ColorPadView, views::View)

public:
  using ActiveDotCallback = base::RepeatingCallback<void(int)>;
  using AddAtCallback = base::RepeatingCallback<void(const gfx::PointF &)>;
  using AngleChangeCallback = base::RepeatingCallback<void(int)>;

  ColorPadView(bool has_theme, SkColor color1, std::optional<SkColor> color2,
               std::optional<int> angle,
               ActiveDotCallback on_active_dot_change, AddAtCallback on_add_at,
               base::RepeatingClosure on_remove_active,
               base::RepeatingClosure on_swap, base::RepeatingClosure on_reset,
               AngleChangeCallback on_angle_change)
      : has_theme_(has_theme), color1_(color1), color2_(color2),
        on_active_dot_change_(std::move(on_active_dot_change)),
        on_add_at_(std::move(on_add_at)),
        on_remove_active_(std::move(on_remove_active)),
        on_angle_change_(std::move(on_angle_change)) {
    if (color2_) {
      InitialPositionsForAngle(angle.value_or(135), &pos1_, &pos2_);
    } else {
      pos1_ = gfx::PointF(0.5f, 0.46f);
      pos2_ = gfx::PointF(0.68f, 0.68f);
    }
    SetPreferredSize(gfx::Size(kPadWidth, kPadHeight));
    SetFocusBehavior(FocusBehavior::ALWAYS);
    views::FocusRing::Install(this);
    views::InstallRoundRectHighlightPathGenerator(this, gfx::Insets(),
                                                  kPadRadius);
    GetViewAccessibility().SetRole(ax::mojom::Role::kSlider);
    GetViewAccessibility().SetName(u"Gradient direction pad");

    swap_button_ = AddChildView(std::make_unique<PadStepButton>(
        PadStepButton::Kind::kSwap, std::move(on_swap)));
    swap_button_->GetViewAccessibility().SetName(u"Reverse gradient");
    swap_button_->SetTooltipText(u"Reverse gradient");

    reset_button_ = AddChildView(std::make_unique<PadStepButton>(
        PadStepButton::Kind::kReset, std::move(on_reset)));
    reset_button_->GetViewAccessibility().SetName(u"Reset to default theme");
    reset_button_->SetTooltipText(u"Reset to default");

    UpdateControls();
  }

  void SetHasTheme(bool has_theme) {
    if (has_theme_ == has_theme) {
      return;
    }
    has_theme_ = has_theme;
    if (!has_theme_) {
      color2_.reset();
      active_dot_ = 0;
    }
    UpdateControls();
    InvalidateLayout();
    SchedulePaint();
  }

  void SetDotColor(int dot_index, SkColor color) {
    has_theme_ = true;
    if (dot_index == 1 && color2_) {
      color2_ = color;
    } else {
      color1_ = color;
    }
    UpdateControls();
    InvalidateLayout();
    SchedulePaint();
  }

  SkColor AddSecondDotAt(const gfx::PointF &norm_pos) {
    has_theme_ = true;
    color2_ = ContrastingSecondColor(color1_);
    pos2_ = gfx::PointF(std::clamp(norm_pos.x(), 0.0f, 1.0f),
                        std::clamp(norm_pos.y(), 0.0f, 1.0f));
    active_dot_ = 1;
    UpdateControls();
    InvalidateLayout();
    SchedulePaint();
    return *color2_;
  }

  void SetPrimaryAt(const gfx::PointF &norm_pos, SkColor color) {
    has_theme_ = true;
    color1_ = color;
    color2_.reset();
    pos1_ = gfx::PointF(std::clamp(norm_pos.x(), 0.0f, 1.0f),
                        std::clamp(norm_pos.y(), 0.0f, 1.0f));
    active_dot_ = 0;
    UpdateControls();
    InvalidateLayout();
    SchedulePaint();
  }

  void RemoveActiveDot() {
    if (!color2_) {
      has_theme_ = false;
      active_dot_ = 0;
      UpdateControls();
      InvalidateLayout();
      SchedulePaint();
      return;
    }
    if (active_dot_ == 0) {
      color1_ = *color2_;
      pos1_ = pos2_;
    }
    color2_.reset();
    active_dot_ = 0;
    UpdateControls();
    InvalidateLayout();
    SchedulePaint();
  }

  void SwapDots() {
    if (!color2_) {
      return;
    }
    std::swap(color1_, *color2_);
    UpdateAccessibility();
    SchedulePaint();
  }

  // Direction from the primary dot to the second one, clockwise from left to
  // right, 0 to 359. Unset without a second dot.
  std::optional<int> AngleDegrees() const {
    if (!has_theme_ || !color2_) {
      return std::nullopt;
    }
    const double radians =
        std::atan2(static_cast<double>(pos2_.y() - pos1_.y()),
                   static_cast<double>(pos2_.x() - pos1_.x()));
    int degrees =
        static_cast<int>(std::lround(radians * 180.0 / std::numbers::pi));
    return (degrees % 360 + 360) % 360;
  }

  void SetActiveDot(int dot_index) {
    active_dot_ = (dot_index == 1 && color2_) ? 1 : 0;
    UpdateAccessibility();
    SchedulePaint();
  }

  // views::View:
  void Layout(PassKey) override {
    LayoutSuperclass<views::View>(this);
    std::vector<PadStepButton *> visible;
    if (swap_button_->GetVisible()) {
      visible.push_back(swap_button_);
    }
    if (reset_button_->GetVisible()) {
      visible.push_back(reset_button_);
    }
    const int count = static_cast<int>(visible.size());
    if (count == 0) {
      return;
    }
    const int total_w = kPadButtonSize * count + kPadButtonGap * (count - 1);
    const int x = (width() - total_w) / 2;
    const int y = height() - kPadButtonBottomInset - kPadButtonSize;
    const int step = kPadButtonSize + kPadButtonGap;
    for (int i = 0; i < count; ++i) {
      visible[i]->SetBounds(x + step * i, y, kPadButtonSize, kPadButtonSize);
    }
  }

  ui::Cursor GetCursor(const ui::MouseEvent &event) override {
    return ui::mojom::CursorType::kHand;
  }

  bool OnMousePressed(const ui::MouseEvent &event) override {
    if (!event.IsOnlyLeftMouseButton()) {
      return false;
    }
    if ((swap_button_->GetVisible() &&
         swap_button_->bounds().Contains(event.location())) ||
        (reset_button_->GetVisible() &&
         reset_button_->bounds().Contains(event.location()))) {
      return false;
    }
    RequestFocus();
    const gfx::PointF pt(event.location());
    if (event.GetClickCount() == 2) {
      dragging_ = false;
      on_add_at_.Run(PointToNormalized(pt));
      return true;
    }
    if (!has_theme_) {
      return true;
    }
    dragging_ = true;

    const gfx::PointF p1 = NormalizedToPoint(pos1_);
    const float d1 = (pt - p1).Length();
    if (color2_) {
      const gfx::PointF p2 = NormalizedToPoint(pos2_);
      const float d2 = (pt - p2).Length();
      const int inactive = active_dot_ == 0 ? 1 : 0;
      const float d_inactive = inactive == 0 ? d1 : d2;
      const float d_active = active_dot_ == 0 ? d1 : d2;
      if (d_inactive <= kDotHitRadius && d_inactive < d_active) {
        active_dot_ = inactive;
        UpdateAccessibility();
        SchedulePaint();
        on_active_dot_change_.Run(active_dot_);
        return true;
      }
      if (d_active <= kDotHitRadius) {
        return true;
      }
    } else if (d1 <= kDotHitRadius) {
      return true;
    }

    MoveActiveDotTo(pt);
    return true;
  }

  bool OnMouseDragged(const ui::MouseEvent &event) override {
    if (!dragging_) {
      return false;
    }
    MoveActiveDotTo(gfx::PointF(event.location()));
    return true;
  }

  void OnMouseReleased(const ui::MouseEvent &event) override {
    dragging_ = false;
  }

  void OnMouseCaptureLost() override { dragging_ = false; }

  bool OnKeyPressed(const ui::KeyEvent &event) override {
    if (event.key_code() == ui::VKEY_BACK ||
        event.key_code() == ui::VKEY_DELETE) {
      if (has_theme_) {
        on_remove_active_.Run();
        return true;
      }
      return false;
    }
    if (!has_theme_) {
      return false;
    }
    constexpr float kStep = 0.04f;
    gfx::PointF pos = active_dot_ == 1 && color2_ ? pos2_ : pos1_;
    switch (event.key_code()) {
    case ui::VKEY_LEFT:
      pos.set_x(std::clamp(pos.x() - kStep, 0.0f, 1.0f));
      break;
    case ui::VKEY_RIGHT:
      pos.set_x(std::clamp(pos.x() + kStep, 0.0f, 1.0f));
      break;
    case ui::VKEY_UP:
      pos.set_y(std::clamp(pos.y() - kStep, 0.0f, 1.0f));
      break;
    case ui::VKEY_DOWN:
      pos.set_y(std::clamp(pos.y() + kStep, 0.0f, 1.0f));
      break;
    case ui::VKEY_SPACE:
    case ui::VKEY_RETURN:
      if (color2_) {
        active_dot_ = active_dot_ == 0 ? 1 : 0;
        UpdateAccessibility();
        SchedulePaint();
        on_active_dot_change_.Run(active_dot_);
        return true;
      }
      return false;
    default:
      return false;
    }
    SetActiveDotNormalized(pos);
    return true;
  }

  void OnPaint(gfx::Canvas *canvas) override {
    const gfx::RectF bounds(GetLocalBounds());
    gfx::ScopedCanvas scoped(canvas);
    canvas->ClipPath(
        SkPath::RRect(gfx::RectFToSkRect(bounds), kPadRadius, kPadRadius),
        /*do_anti_alias=*/true);

    // Dark pad base surface + live gradient preview.
    cc::PaintFlags bg;
    bg.setAntiAlias(true);
    bg.setColor(SkColorSetRGB(0x16, 0x17, 0x1D));
    canvas->DrawRect(bounds, bg);

    if (has_theme_ && color2_) {
      const SidebarGradientEndpoints ends =
          GetSidebarGradientEndpoints(AngleDegrees());
      const SkPoint pts[2] = {
          SkPoint::Make(bounds.x() + ends.start.x() * bounds.width(),
                        bounds.y() + ends.start.y() * bounds.height()),
          SkPoint::Make(bounds.x() + ends.end.x() * bounds.width(),
                        bounds.y() + ends.end.y() * bounds.height())};
      const SkColor4f stops[2] = {
          SkColor4f::FromColor(SkColorSetA(color1_, 0x78)),
          SkColor4f::FromColor(SkColorSetA(*color2_, 0x78))};
      cc::PaintFlags grad;
      grad.setAntiAlias(true);
      grad.setShader(cc::PaintShader::MakeLinearGradient(
          pts, stops, nullptr, 2, SkTileMode::kClamp));
      canvas->DrawRect(bounds, grad);
    }

    // Ambient radial glow under each dot.
    if (has_theme_) {
      PaintDotGlow(canvas, NormalizedToPoint(pos1_), color1_);
      if (color2_) {
        PaintDotGlow(canvas, NormalizedToPoint(pos2_), *color2_);
      }
    }

    // Subtle dotted grid.
    cc::PaintFlags grid_dot;
    grid_dot.setAntiAlias(true);
    grid_dot.setColor(SkColorSetA(SK_ColorWHITE, 0x26));
    constexpr float kGridStep = 16.0f;
    for (float y = 11.0f; y < bounds.height() - 6.0f; y += kGridStep) {
      for (float x = 12.0f; x < bounds.width() - 6.0f; x += kGridStep) {
        canvas->DrawCircle(gfx::PointF(x, y), 1.1f, grid_dot);
      }
    }

    // Subtle dashed connector between the two spatial stops.
    if (has_theme_ && color2_) {
      const gfx::PointF p1 = NormalizedToPoint(pos1_);
      const gfx::PointF p2 = NormalizedToPoint(pos2_);
      const gfx::Vector2dF delta = p2 - p1;
      const float len = delta.Length();
      if (len > 4.0f) {
        const float ux = delta.x() / len;
        const float uy = delta.y() / len;
        cc::PaintFlags dash;
        dash.setAntiAlias(true);
        dash.setStyle(cc::PaintFlags::kStroke_Style);
        dash.setStrokeWidth(1.4f);
        dash.setStrokeCap(cc::PaintFlags::kRound_Cap);
        dash.setColor(SkColorSetA(SK_ColorWHITE, 0x6E));
        for (float d = 0.0f; d < len; d += 7.0f) {
          const float seg_end = std::min(d + 3.2f, len);
          canvas->DrawLine(gfx::PointF(p1.x() + ux * d, p1.y() + uy * d),
                           gfx::PointF(p1.x() + ux * seg_end,
                                       p1.y() + uy * seg_end),
                           dash);
        }
      }
    }

    // Draw inactive dot first, active dot on top.
    if (has_theme_) {
      if (color2_) {
        if (active_dot_ == 0) {
          PaintDot(canvas, NormalizedToPoint(pos2_), *color2_,
                   /*active=*/false);
          PaintDot(canvas, NormalizedToPoint(pos1_), color1_, /*active=*/true);
        } else {
          PaintDot(canvas, NormalizedToPoint(pos1_), color1_, /*active=*/false);
          PaintDot(canvas, NormalizedToPoint(pos2_), *color2_, /*active=*/true);
        }
      } else {
        PaintDot(canvas, NormalizedToPoint(pos1_), color1_, /*active=*/true);
      }
    }

    // Crisp 1px inner border around the rounded pad.
    cc::PaintFlags border;
    border.setAntiAlias(true);
    border.setStyle(cc::PaintFlags::kStroke_Style);
    border.setStrokeWidth(1.0f);
    border.setColor(SkColorSetA(SK_ColorWHITE, 0x1E));
    gfx::RectF inset_bounds = bounds;
    inset_bounds.Inset(0.5f);
    canvas->DrawRoundRect(inset_bounds, kPadRadius - 0.5f, border);
  }

private:
  gfx::RectF TravelRect() const {
    // Leaves room for the 24px active dot at top/sides and keeps dots clear of
    // the +/- buttons anchored at the bottom center.
    return gfx::RectF(18.0f, 18.0f, width() - 36.0f,
                      height() - 18.0f -
                          (kPadButtonSize + kPadButtonBottomInset + 16.0f));
  }

  gfx::PointF NormalizedToPoint(const gfx::PointF &norm) const {
    const gfx::RectF travel = TravelRect();
    return gfx::PointF(
        travel.x() + std::clamp(norm.x(), 0.0f, 1.0f) * travel.width(),
        travel.y() + std::clamp(norm.y(), 0.0f, 1.0f) * travel.height());
  }

  gfx::PointF PointToNormalized(const gfx::PointF &pt) const {
    const gfx::RectF travel = TravelRect();
    const float nx =
        travel.width() > 0.0f ? (pt.x() - travel.x()) / travel.width() : 0.0f;
    const float ny =
        travel.height() > 0.0f ? (pt.y() - travel.y()) / travel.height() : 0.0f;
    return gfx::PointF(std::clamp(nx, 0.0f, 1.0f), std::clamp(ny, 0.0f, 1.0f));
  }

  void MoveActiveDotTo(const gfx::PointF &pt) {
    SetActiveDotNormalized(PointToNormalized(pt));
  }

  void SetActiveDotNormalized(const gfx::PointF &norm) {
    if (active_dot_ == 1 && color2_) {
      pos2_ = norm;
    } else {
      active_dot_ = 0;
      pos1_ = norm;
    }
    UpdateAccessibility();
    SchedulePaint();
    if (const auto angle = AngleDegrees()) {
      on_angle_change_.Run(*angle);
    }
  }

  void PaintDotGlow(gfx::Canvas *canvas, const gfx::PointF &center,
                    SkColor color) const {
    const SkColor4f stops[] = {
        SkColor4f::FromColor(SkColorSetA(color, 0x3D)),
        SkColor4f::FromColor(SkColorSetA(color, 0x00)),
    };
    cc::PaintFlags glow;
    glow.setAntiAlias(true);
    glow.setShader(cc::PaintShader::MakeRadialGradient(
        SkPoint::Make(center.x(), center.y()), 92.0f, stops, nullptr, 2,
        SkTileMode::kClamp));
    canvas->DrawCircle(center, 92.0f, glow);
  }

  void PaintDot(gfx::Canvas *canvas, const gfx::PointF &center, SkColor color,
                bool active) const {
    const float radius = active ? kActiveDotRadius : kSecondaryDotRadius;
    const float ring = active ? kActiveDotRing : kSecondaryDotRing;
    const float stroke_r = radius - ring / 2.0f;

    cc::PaintFlags fill;
    fill.setAntiAlias(true);
    fill.setColor(color);
    canvas->DrawCircle(center, stroke_r, fill);

    cc::PaintFlags white_ring;
    white_ring.setAntiAlias(true);
    white_ring.setStyle(cc::PaintFlags::kStroke_Style);
    white_ring.setStrokeWidth(ring);
    white_ring.setColor(active ? SK_ColorWHITE
                               : SkColorSetA(SK_ColorWHITE, 0xEB));
    canvas->DrawCircle(center, stroke_r, white_ring);

    cc::PaintFlags hairline;
    hairline.setAntiAlias(true);
    hairline.setStyle(cc::PaintFlags::kStroke_Style);
    hairline.setStrokeWidth(1.0f);
    hairline.setColor(SkColorSetA(SK_ColorBLACK, active ? 0x55 : 0x3D));
    canvas->DrawCircle(center, radius, hairline);
  }

  void UpdateControls() {
    swap_button_->SetVisible(has_theme_ && color2_.has_value());
    swap_button_->SetEnabled(has_theme_ && color2_.has_value());
    reset_button_->SetVisible(has_theme_);
    reset_button_->SetEnabled(has_theme_);
    UpdateAccessibility();
  }

  void UpdateAccessibility() {
    if (!has_theme_) {
      GetViewAccessibility().SetValue(u"Default theme");
      return;
    }
    std::u16string value =
        (active_dot_ == 1 && color2_) ? u"Second stop" : u"Primary stop";
    if (const auto angle = AngleDegrees()) {
      value += u", angle " + base::NumberToString16(*angle) + u" degrees";
    }
    GetViewAccessibility().SetValue(value);
  }

  bool has_theme_ = false;
  SkColor color1_;
  std::optional<SkColor> color2_;
  gfx::PointF pos1_;
  gfx::PointF pos2_;
  int active_dot_ = 0;
  bool dragging_ = false;

  ActiveDotCallback on_active_dot_change_;
  AddAtCallback on_add_at_;
  base::RepeatingClosure on_remove_active_;
  AngleChangeCallback on_angle_change_;
  raw_ptr<PadStepButton> swap_button_ = nullptr;
  raw_ptr<PadStepButton> reset_button_ = nullptr;
};

BEGIN_METADATA(ColorPadView)
END_METADATA

// Single-row preset swatch button.
class ThemeChip : public views::Button {
  METADATA_HEADER(ThemeChip, views::Button)

public:
  ThemeChip(SkColor color, PressedCallback callback)
      : views::Button(std::move(callback)), color_(color) {
    SetPreferredSize(gfx::Size(kPresetCell, kPresetCell));
    SetFocusBehavior(FocusBehavior::ACCESSIBLE_ONLY);
    views::InstallCircleHighlightPathGenerator(this);
  }

  void SetSelected(bool selected) {
    selected_ = selected;
    GetViewAccessibility().SetIsSelected(selected);
    SchedulePaint();
  }

  void PaintButtonContents(gfx::Canvas *canvas) override {
    const bool dark = IsDark(GetColorProvider());
    const gfx::PointF center = gfx::RectF(GetLocalBounds()).CenterPoint();
    const float radius = kPresetDiameter / 2.0f;

    cc::PaintFlags flags;
    flags.setAntiAlias(true);
    flags.setColor(color_);
    canvas->DrawCircle(center, radius, flags);

    if (selected_) {
      flags.setStyle(cc::PaintFlags::kStroke_Style);
      flags.setStrokeWidth(2.0f);
      flags.setColor(dark ? SK_ColorWHITE : SkColorSetRGB(0x33, 0x33, 0x33));
      canvas->DrawCircle(center, radius + 2.0f, flags);
    } else if (GetState() == STATE_HOVERED || GetState() == STATE_PRESSED) {
      flags.setStyle(cc::PaintFlags::kStroke_Style);
      flags.setStrokeWidth(1.5f);
      flags.setColor(
          SkColorSetA(dark ? SK_ColorWHITE : SK_ColorBLACK, SkAlpha{0x55}));
      canvas->DrawCircle(center, radius + 1.75f, flags);
    }
  }

private:
  const SkColor color_;
  bool selected_ = false;
};

BEGIN_METADATA(ThemeChip)
END_METADATA

// Opacity slider: rounded checkerboard track fading into the primary colour
// with a white vertical pill thumb.
class OpacitySlider : public views::Slider {
  METADATA_HEADER(OpacitySlider, views::Slider)

public:
  explicit OpacitySlider(views::SliderListener *listener)
      : views::Slider(listener) {
    SetValueIndicatorRadius(kThumbWidth / 2.0f);
    SetPreferredSize(gfx::Size(0, kSliderHeight));
    SetFocusBehavior(FocusBehavior::ACCESSIBLE_ONLY);
    views::FocusRing::Install(this);
    views::InstallRoundRectHighlightPathGenerator(this, gfx::Insets(),
                                                  kTrackHeight / 2.0f);
  }

  void SetColor(SkColor color) {
    color_ = color;
    SchedulePaint();
  }

  void OnPaint(gfx::Canvas *canvas) override {
    const bool dark = IsDark(GetColorProvider());
    const gfx::Rect content = GetContentsBounds();
    const gfx::RectF track(content.x(),
                           content.CenterPoint().y() - kTrackHeight / 2.0f,
                           content.width(), kTrackHeight);
    const float radius = kTrackHeight / 2.0f;

    {
      gfx::ScopedCanvas scoped(canvas);
      canvas->ClipPath(SkPath::RRect(gfx::RectFToSkRect(track), radius, radius),
                       /*do_anti_alias=*/true);
      const SkColor light = dark ? SkColorSetRGB(0x6E, 0x6E, 0x6E)
                                 : SkColorSetRGB(0xFF, 0xFF, 0xFF);
      const SkColor shade = dark ? SkColorSetRGB(0x2C, 0x2C, 0x2C)
                                 : SkColorSetRGB(0xCC, 0xCC, 0xCC);
      canvas->FillRect(gfx::ToEnclosingRect(track), light);
      for (int x = 0; x < track.width(); x += kCheckerSize) {
        for (int row = 0; row * kCheckerSize < kTrackHeight; ++row) {
          if ((x / kCheckerSize + row) % 2) {
            canvas->FillRect(
                gfx::Rect(static_cast<int>(track.x()) + x,
                          static_cast<int>(track.y()) + row * kCheckerSize,
                          kCheckerSize, kCheckerSize),
                shade);
          }
        }
      }
      const SkPoint points[] = {{track.x(), 0}, {track.right(), 0}};
      const SkColor4f colors[] = {
          SkColor4f::FromColor(SkColorSetA(color_, 0)),
          SkColor4f::FromColor(SkColorSetA(color_, SK_AlphaOPAQUE))};
      cc::PaintFlags gradient;
      gradient.setShader(cc::PaintShader::MakeLinearGradient(
          points, colors, nullptr, 2, SkTileMode::kClamp));
      canvas->DrawRect(track, gradient);
    }

    cc::PaintFlags track_border;
    track_border.setAntiAlias(true);
    track_border.setStyle(cc::PaintFlags::kStroke_Style);
    track_border.setStrokeWidth(1.0f);
    track_border.setColor(
        SkColorSetA(dark ? SK_ColorWHITE : SK_ColorBLACK, SkAlpha{0x24}));
    gfx::RectF inset_track = track;
    inset_track.Inset(0.5f);
    canvas->DrawRoundRect(inset_track, radius - 0.5f, track_border);

    const float half_w = kThumbWidth / 2.0f;
    const float travel = std::max(0.0f, content.width() - kThumbWidth);
    const float cx = content.x() + half_w + GetValue() * travel;
    const gfx::RectF thumb(cx - half_w,
                           track.CenterPoint().y() - kThumbHeight / 2.0f,
                           kThumbWidth, kThumbHeight);
    cc::PaintFlags fill;
    fill.setAntiAlias(true);
    fill.setColor(SK_ColorWHITE);
    canvas->DrawRoundRect(thumb, half_w, fill);

    cc::PaintFlags outline;
    outline.setAntiAlias(true);
    outline.setStyle(cc::PaintFlags::kStroke_Style);
    outline.setStrokeWidth(1.0f);
    outline.setColor(SkColorSetA(SK_ColorBLACK, SkAlpha{0x45}));
    gfx::RectF thumb_stroke = thumb;
    thumb_stroke.Inset(0.5f);
    canvas->DrawRoundRect(thumb_stroke, std::max(0.5f, half_w - 0.5f), outline);
  }

private:
  SkColor color_ = SK_ColorWHITE;
};

BEGIN_METADATA(OpacitySlider)
END_METADATA

// Circular dotted arc dial with a rotating notch for grain (0..100).
// Supports vertical or angular dragging, click-to-cycle (0/35/70/100), and
// keyboard adjustment.
class GrainDialView final : public views::View {
  METADATA_HEADER(GrainDialView, views::View)

public:
  using ChangeCallback = base::RepeatingCallback<void(int)>;

  GrainDialView(int grain, ChangeCallback on_change)
      : grain_(std::clamp(grain, 0, 100)), on_change_(std::move(on_change)) {
    SetPreferredSize(gfx::Size(kDialSize, kDialSize));
    SetFocusBehavior(FocusBehavior::ACCESSIBLE_ONLY);
    views::FocusRing::Install(this);
    views::InstallCircleHighlightPathGenerator(this);
    GetViewAccessibility().SetRole(ax::mojom::Role::kSlider);
    GetViewAccessibility().SetName(u"Theme grain");
    UpdateAccessibility();
  }

  void SetGrain(int grain) {
    const int clamped = std::clamp(grain, 0, 100);
    if (clamped == grain_) {
      return;
    }
    grain_ = clamped;
    UpdateAccessibility();
    SchedulePaint();
  }

  ui::Cursor GetCursor(const ui::MouseEvent &event) override {
    return ui::mojom::CursorType::kHand;
  }

  bool OnMousePressed(const ui::MouseEvent &event) override {
    if (!event.IsOnlyLeftMouseButton()) {
      return false;
    }
    pressing_ = true;
    drag_mode_ = DragMode::kPending;
    press_point_ = gfx::PointF(event.location());
    press_grain_ = grain_;
    return true;
  }

  bool OnMouseDragged(const ui::MouseEvent &event) override {
    if (!pressing_) {
      return false;
    }
    const gfx::PointF pt(event.location());
    const gfx::Vector2dF delta = pt - press_point_;
    if (drag_mode_ == DragMode::kPending) {
      if (delta.Length() < kDialClickThreshold) {
        return true;
      }
      drag_mode_ = std::abs(delta.x()) > std::abs(delta.y()) * 1.2f
                       ? DragMode::kAngular
                       : DragMode::kVertical;
    }

    int next = grain_;
    if (drag_mode_ == DragMode::kAngular) {
      next = PointToAngularGrain(pt);
    } else {
      next =
          std::clamp(press_grain_ + static_cast<int>(std::lround(
                                        (press_point_.y() - pt.y()) * 1.25f)),
                     0, 100);
    }
    ApplyGrain(next);
    return true;
  }

  void OnMouseReleased(const ui::MouseEvent &event) override {
    if (!pressing_) {
      return;
    }
    const bool was_click = (drag_mode_ == DragMode::kPending);
    pressing_ = false;
    drag_mode_ = DragMode::kNone;
    if (was_click) {
      ApplyGrain(NextGrainStep(grain_));
    }
  }

  void OnMouseCaptureLost() override {
    pressing_ = false;
    drag_mode_ = DragMode::kNone;
  }

  bool OnKeyPressed(const ui::KeyEvent &event) override {
    switch (event.key_code()) {
    case ui::VKEY_LEFT:
    case ui::VKEY_DOWN:
      ApplyGrain(std::clamp(grain_ - 5, 0, 100));
      return true;
    case ui::VKEY_RIGHT:
    case ui::VKEY_UP:
      ApplyGrain(std::clamp(grain_ + 5, 0, 100));
      return true;
    case ui::VKEY_HOME:
      ApplyGrain(0);
      return true;
    case ui::VKEY_END:
      ApplyGrain(100);
      return true;
    case ui::VKEY_SPACE:
    case ui::VKEY_RETURN:
      ApplyGrain(NextGrainStep(grain_));
      return true;
    default:
      return false;
    }
  }

  void OnPaint(gfx::Canvas *canvas) override {
    const bool dark = IsDark(GetColorProvider());
    const gfx::PointF center = gfx::RectF(GetLocalBounds()).CenterPoint();
    const float t_value = grain_ / 100.0f;

    // Circular dotted arc (135 deg -> 405 deg clockwise).
    constexpr float kArcRadius = 11.0f;
    const SkColor dot_lit =
        dark ? SK_ColorWHITE : SkColorSetRGB(0x24, 0x24, 0x28);
    const SkColor dot_dim =
        SkColorSetA(dark ? SK_ColorWHITE : SK_ColorBLACK, SkAlpha{0x36});
    cc::PaintFlags dot_flags;
    dot_flags.setAntiAlias(true);
    for (int i = 0; i < kDialDotCount; ++i) {
      const float frac = static_cast<float>(i) / (kDialDotCount - 1);
      const float rad = (kDialArcStartDeg + frac * kDialArcSweepDeg) *
                        static_cast<float>(kPi) / 180.0f;
      const gfx::PointF p(center.x() + std::cos(rad) * kArcRadius,
                          center.y() + std::sin(rad) * kArcRadius);
      const bool lit = grain_ > 0 && frac <= t_value + 0.001f;
      dot_flags.setColor(lit ? dot_lit : dot_dim);
      canvas->DrawCircle(p, 1.0f, dot_flags);
    }

    // Inner circular dial body.
    constexpr float kKnobRadius = 7.5f;
    cc::PaintFlags knob;
    knob.setAntiAlias(true);
    knob.setColor(SkColorSetRGB(0x2A, 0x2A, 0x30));
    canvas->DrawCircle(center, kKnobRadius, knob);

    cc::PaintFlags knob_border;
    knob_border.setAntiAlias(true);
    knob_border.setStyle(cc::PaintFlags::kStroke_Style);
    knob_border.setStrokeWidth(1.0f);
    knob_border.setColor(
        SkColorSetA(dark ? SK_ColorWHITE : SK_ColorBLACK, SkAlpha{0x2E}));
    canvas->DrawCircle(center, kKnobRadius - 0.5f, knob_border);

    // Rotating radial notch.
    const float notch_rad = (kDialArcStartDeg + t_value * kDialArcSweepDeg) *
                            static_cast<float>(kPi) / 180.0f;
    const float cos_a = std::cos(notch_rad);
    const float sin_a = std::sin(notch_rad);
    cc::PaintFlags notch;
    notch.setAntiAlias(true);
    notch.setStyle(cc::PaintFlags::kStroke_Style);
    notch.setStrokeWidth(1.5f);
    notch.setStrokeCap(cc::PaintFlags::kRound_Cap);
    notch.setColor(SK_ColorWHITE);
    canvas->DrawLine(
        gfx::PointF(center.x() + cos_a * 2.6f, center.y() + sin_a * 2.6f),
        gfx::PointF(center.x() + cos_a * 6.0f, center.y() + sin_a * 6.0f),
        notch);
  }

private:
  enum class DragMode { kNone, kPending, kVertical, kAngular };

  int PointToAngularGrain(const gfx::PointF &pt) const {
    const gfx::PointF center = gfx::RectF(GetLocalBounds()).CenterPoint();
    const float deg = std::atan2(pt.y() - center.y(), pt.x() - center.x()) *
                      180.0f / static_cast<float>(kPi);
    float rel = deg - kDialArcStartDeg;
    while (rel < 0.0f) {
      rel += 360.0f;
    }
    while (rel >= 360.0f) {
      rel -= 360.0f;
    }
    if (rel <= kDialArcSweepDeg) {
      return std::clamp(
          static_cast<int>(std::lround((rel / kDialArcSweepDeg) * 100.0f)), 0,
          100);
    }
    return rel < (kDialArcSweepDeg + 45.0f) ? 100 : 0;
  }

  void ApplyGrain(int next) {
    if (next == grain_) {
      return;
    }
    grain_ = next;
    UpdateAccessibility();
    SchedulePaint();
    on_change_.Run(grain_);
  }

  void UpdateAccessibility() {
    GetViewAccessibility().SetValue(base::NumberToString16(grain_) + u"%");
    SetTooltipText(u"Grain " + base::NumberToString16(grain_) + u"%");
  }

  int grain_ = 0;
  bool pressing_ = false;
  DragMode drag_mode_ = DragMode::kNone;
  gfx::PointF press_point_;
  int press_grain_ = 0;
  ChangeCallback on_change_;
};

BEGIN_METADATA(GrainDialView)
END_METADATA

// Compact live sample pill under the grain dial showing the current Space
// gradient and noise intensity as the user turns the dial.
class GrainSampleView final : public views::View {
  METADATA_HEADER(GrainSampleView, views::View)

 public:
  GrainSampleView() {
    SetPreferredSize(gfx::Size(36, kSliderHeight));
    SetTooltipText(u"Grain");
    GetViewAccessibility().SetName(u"Grain preview");
  }

  void SetTheme(const SpaceTheme& theme) {
    theme_ = theme;
    SchedulePaint();
  }

  void OnPaint(gfx::Canvas* canvas) override {
    const bool dark = IsDark(GetColorProvider());
    const gfx::RectF full(GetLocalBounds());
    const gfx::RectF bounds(full.x(), full.CenterPoint().y() - kTrackHeight / 2.0f,
                            full.width(), kTrackHeight);
    const float radius = kTrackHeight / 2.0f;

    // Base fill using the active Space gradient stops, tilted like the window.
    const SidebarTint stops = GetSidebarTint(dark, theme_, /*solid=*/true);
    const SidebarGradientEndpoints ends =
        GetSidebarGradientEndpoints(theme_.angle);
    const SkPoint pts[2] = {
        SkPoint::Make(bounds.x() + ends.start.x() * bounds.width(),
                      bounds.y() + ends.start.y() * bounds.height()),
        SkPoint::Make(bounds.x() + ends.end.x() * bounds.width(),
                      bounds.y() + ends.end.y() * bounds.height())};
    const SkColor4f colors[2] = {
        SkColor4f::FromColor(SkColorSetA(stops.start, SK_AlphaOPAQUE)),
        SkColor4f::FromColor(SkColorSetA(stops.end, SK_AlphaOPAQUE))};
    cc::PaintFlags bg;
    bg.setAntiAlias(true);
    bg.setShader(cc::PaintShader::MakeLinearGradient(
        pts, colors, nullptr, 2, SkTileMode::kClamp));
    canvas->DrawRoundRect(bounds, radius, bg);

    // Live grain preview scaled so 0% is smooth and 100% is clearly legible
    // inside this small pill.
    if (theme_.grain > 0) {
      cc::PaintFlags noise;
      noise.setAntiAlias(true);
      noise.setAlphaf(std::clamp(theme_.grain, 0, 100) / 100.0f);
      noise.setShader(cc::PaintShader::MakeImage(
          cc::PaintImage::CreateFromBitmap(SidebarGrainTile(dark)),
          SkTileMode::kRepeat, SkTileMode::kRepeat, nullptr));
      canvas->DrawRoundRect(bounds, radius, noise);
    }
  }

 private:
  SpaceTheme theme_;
};

BEGIN_METADATA(GrainSampleView)
END_METADATA

SpaceThemePickerView::SpaceThemePickerView(
    const std::optional<SpaceTheme> &current, ChangeCallback change)
    : change_(std::move(change)),
      has_theme_(current.has_value()),
      color1_(current ? current->color : kChipColors[0]),
      color2_(current ? current->color2 : std::nullopt),
      opacity_(current ? std::clamp(current->opacity, 0, 100) : 100),
      grain_(current ? std::clamp(current->grain, 0, 100) : 0),
      angle_(current ? current->angle : std::nullopt) {
  SetLayoutManager(std::make_unique<views::BoxLayout>(
      views::BoxLayout::Orientation::kVertical, gfx::Insets(kOuterInset),
      kSectionGap));

  // 1. Always-spatial 240x190 gradient pad (double-click to add, click +
  // Delete/Backspace to remove, reverse ⇄ and reset-to-default ↺ buttons).
  pad_ = AddChildView(std::make_unique<ColorPadView>(
      has_theme_, color1_, color2_, angle_,
      base::BindRepeating(&SpaceThemePickerView::OnActiveDotChanged,
                          base::Unretained(this)),
      base::BindRepeating(&SpaceThemePickerView::AddColorAt,
                          base::Unretained(this)),
      base::BindRepeating(&SpaceThemePickerView::RemoveActiveColor,
                          base::Unretained(this)),
      base::BindRepeating(&SpaceThemePickerView::SwapColors,
                          base::Unretained(this)),
      base::BindRepeating(&SpaceThemePickerView::ResetToDefault,
                          base::Unretained(this)),
      base::BindRepeating(&SpaceThemePickerView::OnAngleChanged,
                          base::Unretained(this))));
  if (color2_ && !angle_) {
    angle_ = pad_->AngleDegrees();
  }

  // 2. Single 24px slot toggling between 8 presets + rainbow wheel and the
  // inline Hue bar ([ ‹ | rainbow ]).
  auto *swatch_slot = AddChildView(std::make_unique<views::View>());
  swatch_slot->SetLayoutManager(std::make_unique<views::FillLayout>());
  swatch_slot->SetPreferredSize(gfx::Size(kPadWidth, kPresetCell));

  presets_row_ = swatch_slot->AddChildView(std::make_unique<views::View>());
  presets_row_->SetLayoutManager(std::make_unique<views::BoxLayout>(
      views::BoxLayout::Orientation::kHorizontal, gfx::Insets(), kPresetGap));
  for (size_t i = 0; i < kVisibleChipCount; ++i) {
    chips_[i] = presets_row_->AddChildView(std::make_unique<ThemeChip>(
        kChipColors[i], base::BindRepeating(&SpaceThemePickerView::PickPreset,
                                            base::Unretained(this), i)));
    chips_[i]->GetViewAccessibility().SetName(kPresetNames[i]);
    chips_[i]->SetTooltipText(kPresetNames[i]);
  }
  presets_row_->AddChildView(std::make_unique<RainbowChip>(
      base::BindRepeating(&SpaceThemePickerView::SetHueMode,
                          base::Unretained(this), true)));

  hue_row_ = swatch_slot->AddChildView(std::make_unique<views::View>());
  auto *hue_layout =
      hue_row_->SetLayoutManager(std::make_unique<views::BoxLayout>(
          views::BoxLayout::Orientation::kHorizontal, gfx::Insets(), 8));
  hue_layout->set_cross_axis_alignment(
      views::BoxLayout::CrossAxisAlignment::kCenter);
  hue_row_->AddChildView(std::make_unique<HueBackButton>(
      base::BindRepeating(&SpaceThemePickerView::SetHueMode,
                          base::Unretained(this), false)));
  hue_slider_ = hue_row_->AddChildView(std::make_unique<HueSliderView>(
      base::BindRepeating(&SpaceThemePickerView::OnHueChanged,
                          base::Unretained(this)),
      base::BindRepeating(&SpaceThemePickerView::SetHueMode,
                          base::Unretained(this), false)));
  hue_layout->SetFlexForView(hue_slider_, 1);
  hue_row_->SetVisible(false);

  // 3. Bottom row: opacity slider (left) + grain dial & borderless sample pill.
  auto *bottom = AddChildView(std::make_unique<views::View>());
  auto *bottom_layout =
      bottom->SetLayoutManager(std::make_unique<views::BoxLayout>(
          views::BoxLayout::Orientation::kHorizontal, gfx::Insets(), 10));
  bottom_layout->set_cross_axis_alignment(
      views::BoxLayout::CrossAxisAlignment::kCenter);

  slider_ = bottom->AddChildView(std::make_unique<OpacitySlider>(this));
  slider_->GetViewAccessibility().SetName(u"Theme opacity");
  slider_->SetValue(opacity_ / 100.0f);
  bottom_layout->SetFlexForView(slider_, 1);

  auto *grain_group = bottom->AddChildView(std::make_unique<views::View>());
  auto *grain_layout =
      grain_group->SetLayoutManager(std::make_unique<views::BoxLayout>(
          views::BoxLayout::Orientation::kHorizontal, gfx::Insets(), 6));
  grain_layout->set_cross_axis_alignment(
      views::BoxLayout::CrossAxisAlignment::kCenter);

  grain_dial_ = grain_group->AddChildView(std::make_unique<GrainDialView>(
      grain_, base::BindRepeating(&SpaceThemePickerView::OnGrainChanged,
                                  base::Unretained(this))));

  grain_sample_ =
      grain_group->AddChildView(std::make_unique<GrainSampleView>());

  Update();
}

SpaceThemePickerView::~SpaceThemePickerView() = default;

void SpaceThemePickerView::Select(size_t index, int opacity) {
  opacity_ = std::clamp(opacity, 0, 100);
  slider_->SetValue(opacity_ / 100.0f);
  if (index >= kChipCount) {
    Update();
    return;
  }
  has_theme_ = true;
  active_dot_ = 0;
  color1_ = kChipColors[index];
  pad_->SetActiveDot(0);
  pad_->SetDotColor(0, color1_);
  Update();
  change_.Run(CurrentTheme());
}

void SpaceThemePickerView::OnThemeChanged() {
  views::View::OnThemeChanged();
  grain_sample_->SchedulePaint();
}

SpaceTheme SpaceThemePickerView::Theme() const {
  return SpaceTheme{
      .color = color1_,
      .opacity = opacity_,
      .color2 = color2_,
      .grain = grain_,
      .angle = angle_,
  };
}

std::optional<SpaceTheme> SpaceThemePickerView::CurrentTheme() const {
  return has_theme_ ? std::optional(Theme()) : std::nullopt;
}

void SpaceThemePickerView::SliderValueChanged(
    views::Slider *sender, float value, float old_value,
    views::SliderChangeReason reason) {
  if (sender != slider_) {
    return;
  }
  const int percent =
      std::clamp(static_cast<int>(std::lround(value * 100)), 0, 100);
  if (percent == opacity_) {
    return;
  }
  has_theme_ = true;
  opacity_ = percent;
  pad_->SetHasTheme(true);
  Update();
  change_.Run(CurrentTheme());
}

void SpaceThemePickerView::PickPreset(size_t index) {
  if (index >= kChipCount) {
    return;
  }
  has_theme_ = true;
  const SkColor color = kChipColors[index];
  if (active_dot_ == 1 && color2_) {
    color2_ = color;
    pad_->SetDotColor(1, color);
  } else {
    active_dot_ = 0;
    color1_ = color;
    pad_->SetDotColor(0, color);
  }
  Update();
  change_.Run(CurrentTheme());
}

void SpaceThemePickerView::OnHueChanged(SkColor color) {
  has_theme_ = true;
  if (active_dot_ == 1 && color2_) {
    color2_ = color;
    pad_->SetDotColor(1, color);
  } else {
    active_dot_ = 0;
    color1_ = color;
    pad_->SetDotColor(0, color);
  }
  Update();
  change_.Run(CurrentTheme());
}

void SpaceThemePickerView::SetHueMode(bool show_hue) {
  presets_row_->SetVisible(!show_hue);
  hue_row_->SetVisible(show_hue);
}

void SpaceThemePickerView::OnActiveDotChanged(int dot_index) {
  active_dot_ = (dot_index == 1 && color2_) ? 1 : 0;
  Update();
}

void SpaceThemePickerView::AddColorAt(const gfx::PointF &norm_pos) {
  if (!has_theme_) {
    has_theme_ = true;
    active_dot_ = 0;
    pad_->SetPrimaryAt(norm_pos, color1_);
    Update();
    change_.Run(CurrentTheme());
    return;
  }
  if (color2_) {
    return;
  }
  color2_ = pad_->AddSecondDotAt(norm_pos);
  active_dot_ = 1;
  angle_ = pad_->AngleDegrees().value_or(135);
  Update();
  change_.Run(CurrentTheme());
}

void SpaceThemePickerView::RemoveActiveColor() {
  if (!has_theme_) {
    return;
  }
  if (!color2_) {
    ResetToDefault();
    return;
  }
  if (active_dot_ == 0) {
    color1_ = *color2_;
  }
  color2_.reset();
  active_dot_ = 0;
  angle_.reset();
  pad_->RemoveActiveDot();
  Update();
  change_.Run(CurrentTheme());
}

void SpaceThemePickerView::SwapColors() {
  if (!has_theme_ || !color2_) {
    return;
  }
  std::swap(color1_, *color2_);
  pad_->SwapDots();
  Update();
  change_.Run(CurrentTheme());
}

void SpaceThemePickerView::ResetToDefault() {
  if (!has_theme_) {
    return;
  }
  has_theme_ = false;
  color2_.reset();
  active_dot_ = 0;
  grain_ = 0;
  angle_.reset();
  pad_->SetHasTheme(false);
  Update();
  change_.Run(std::nullopt);
}

void SpaceThemePickerView::OnAngleChanged(int angle) {
  if (!has_theme_ || !color2_) {
    return;
  }
  const int normalized = ((angle % 360) + 360) % 360;
  if (angle_ == normalized) {
    return;
  }
  angle_ = normalized;
  Update();
  change_.Run(CurrentTheme());
}

void SpaceThemePickerView::OnGrainChanged(int grain) {
  const int clamped = std::clamp(grain, 0, 100);
  if (clamped == grain_) {
    return;
  }
  has_theme_ = true;
  grain_ = clamped;
  pad_->SetHasTheme(true);
  Update();
  change_.Run(CurrentTheme());
}

void SpaceThemePickerView::Update() {
  const SkColor active_color =
      (active_dot_ == 1 && color2_) ? *color2_ : color1_;
  for (size_t i = 0; i < kVisibleChipCount; ++i) {
    chips_[i]->SetSelected(has_theme_ && active_color == kChipColors[i]);
  }
  hue_slider_->SetColor(active_color);
  const std::u16string pct = base::NumberToString16(opacity_) + u"%";
  slider_->GetViewAccessibility().SetValue(pct);
  slider_->SetColor(color1_);
  grain_dial_->SetGrain(grain_);
  grain_sample_->SetTheme(Theme());
}

BEGIN_METADATA(SpaceThemePickerView)
END_METADATA

} // namespace myarc
