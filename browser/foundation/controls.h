#ifndef MYARC_CONTROLS_H_
#define MYARC_CONTROLS_H_

#include "third_party/skia/include/core/SkColor.h"

// Button and switch tokens shared by every myArc surface. They mirror the
// --btn-* and --switch-* variables in site/index.template.html, and
// site/check.py fails the site build when the two drift apart.
namespace myarc::controls {

inline constexpr SkColor kPrimary = SkColorSetRGB(0x03, 0x4B, 0xF4);
inline constexpr SkColor kPrimaryHover = SkColorSetRGB(0x03, 0x3D, 0xD0);
inline constexpr SkColor kDanger = SkColorSetRGB(0xD7, 0x3A, 0x31);
inline constexpr SkColor kGhostTextLight = kPrimary;
inline constexpr SkColor kGhostTextDark = SkColorSetRGB(0x8F, 0xB1, 0xFF);
inline constexpr SkAlpha kGhostRingAlpha = 0x59;
inline constexpr SkAlpha kGhostHoverAlpha = 0x14;
inline constexpr float kGhostRingWidth = 1.5f;
inline constexpr SkAlpha kDisabledAlpha = 0x66;
inline constexpr SkColor kQuietTextLight = SkColorSetRGB(0x54, 0x61, 0x6D);
inline constexpr SkColor kQuietTextDark = SkColorSetRGB(0xD2, 0xD9, 0xE1);

struct ButtonSize {
  int height;
  float radius;
  int padding;
  int font_size;
};
inline constexpr ButtonSize kRegular{28, 7.f, 18, 13};
inline constexpr ButtonSize kLarge{36, 9.f, 20, 14};
inline constexpr ButtonSize kHero{42, 12.f, 22, 14};

inline constexpr int kSwitchWidth = 38;
inline constexpr int kSwitchHeight = 20;
inline constexpr int kSwitchKnob = 16;
inline constexpr SkColor kSwitchOn = kPrimary;
inline constexpr SkColor kSwitchOffLight = SkColorSetARGB(0x29, 0x18, 0x24, 0x32);
inline constexpr SkColor kSwitchOffDark = SkColorSetARGB(0x33, 0xFF, 0xFF, 0xFF);
inline constexpr SkColor kSwitchKnobOff = SkColorSetRGB(0xD6, 0xD6, 0xDA);

enum class Kind { kPrimary, kGhost, kQuiet, kDanger };

}  // namespace myarc::controls

#endif  // MYARC_CONTROLS_H_
