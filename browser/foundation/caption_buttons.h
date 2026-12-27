#ifndef MYARC_CAPTION_BUTTONS_H_
#define MYARC_CAPTION_BUTTONS_H_

#include <vector>

#include "ui/views/window/frame_buttons.h"

namespace myarc {

// Size of one window button in the sidebar's header row on Linux.
inline constexpr int kCaptionButtonWidth = 22;
inline constexpr int kCaptionButtonHeight = 32;
// The row's left and top margin.
inline constexpr int kCaptionButtonMargin = 8;

// True on Wayland compositors that have no way to show a minimized window
// again (Hyprland, Sway, niri, river).
bool WindowManagerCannotMinimize();

// `buttons` without Minimize where the window manager cannot restore one.
std::vector<views::FrameButton> UsableCaptionButtons(
    std::vector<views::FrameButton> buttons);

// The window buttons the sidebar's header row draws on Linux, left to right:
// those the desktop's button layout names on either side. Empty for ":", as on
// Omarchy.
std::vector<views::FrameButton> HeaderCaptionButtons();

// Where the header row's own controls start: past the macOS traffic lights, or
// past HeaderCaptionButtons() on Linux.
int HeaderControlsX();

}  // namespace myarc

#endif  // MYARC_CAPTION_BUTTONS_H_
