#ifndef MYARC_CORNER_RADII_H_
#define MYARC_CORNER_RADII_H_

#include <algorithm>

namespace myarc::radii {

// Canonical corner radius tokens for myArc surfaces.
//
// Measured against AppKit on macOS 26 (Tahoe, BrowserNativeWidgetWindow with
// unifiedCompact toolbar style -> 20 pt, matching
// BrowserFrameViewMac::GetRestoredWindowCornerRadius()) and macOS 15 (Sequoia,
// 16 pt fallback). Using one shared token keeps the main window, Settings,
// dialogs, sheets, updater, and floating popovers visually aligned when open
// side by side on the same system.
float WindowCornerRadius();
float SheetCornerRadius();
float PopoverCornerRadius();

// Apple Liquid Glass concentric corner rule (ConcentricRectangle): an inner
// rounded surface inset `inset` DIP from a rounded parent uses
// `max(0, outer_radius - inset)`.
constexpr float Concentric(float outer_radius, float inset) {
  return std::max(0.0f, outer_radius - inset);
}

constexpr int ConcentricInt(int outer_radius, int inset) {
  return std::max(0, outer_radius - inset);
}

}  // namespace myarc::radii

#endif  // MYARC_CORNER_RADII_H_
