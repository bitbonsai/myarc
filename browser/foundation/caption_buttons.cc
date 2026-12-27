#include "myarc/caption_buttons.h"

#include <algorithm>
#include <string>
#include <string_view>
#include <utility>

#include "base/environment.h"
#include "base/strings/string_split.h"
#include "base/strings/string_util.h"
#include "build/build_config.h"
#include "ui/views/window/window_button_order_provider.h"

namespace myarc {

bool WindowManagerCannotMinimize() {
#if BUILDFLAG(IS_LINUX)
  static const bool cannot_minimize = [] {
    auto env = base::Environment::Create();
    if (env->HasVar("HYPRLAND_INSTANCE_SIGNATURE") || env->HasVar("SWAYSOCK") ||
        env->HasVar("NIRI_SOCKET")) {
      return true;
    }
    const std::string desktops =
        env->GetVar("XDG_CURRENT_DESKTOP").value_or(std::string());
    return std::ranges::any_of(
        base::SplitStringPiece(desktops, ":", base::TRIM_WHITESPACE,
                               base::SPLIT_WANT_NONEMPTY),
        [](std::string_view desktop) {
          return base::EqualsCaseInsensitiveASCII(desktop, "hyprland") ||
                 base::EqualsCaseInsensitiveASCII(desktop, "sway") ||
                 base::EqualsCaseInsensitiveASCII(desktop, "niri") ||
                 base::EqualsCaseInsensitiveASCII(desktop, "river");
        });
  }();
  return cannot_minimize;
#else
  return false;
#endif
}

std::vector<views::FrameButton> UsableCaptionButtons(
    std::vector<views::FrameButton> buttons) {
  if (WindowManagerCannotMinimize()) {
    std::erase(buttons, views::FrameButton::kMinimize);
  }
  return buttons;
}

std::vector<views::FrameButton> HeaderCaptionButtons() {
  const auto* provider = views::WindowButtonOrderProvider::GetInstance();
  std::vector<views::FrameButton> shown;
  for (views::FrameButton button :
       {views::FrameButton::kClose, views::FrameButton::kMinimize,
        views::FrameButton::kMaximize}) {
    if (std::ranges::contains(provider->leading_buttons(), button) ||
        std::ranges::contains(provider->trailing_buttons(), button)) {
      shown.push_back(button);
    }
  }
  return UsableCaptionButtons(std::move(shown));
}

int HeaderControlsX() {
#if BUILDFLAG(IS_LINUX)
  const int buttons = HeaderCaptionButtons().size();
  return kCaptionButtonMargin +
         (buttons ? buttons * kCaptionButtonWidth + 3 : 0);
#else
  return 77;
#endif
}

}  // namespace myarc
