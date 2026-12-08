#ifndef MYARC_APP_ACTIVATION_H_
#define MYARC_APP_ACTIVATION_H_

#include <string>

#include "build/build_config.h"
#include "ui/gfx/native_ui_types.h"

namespace myarc {

// Whether this app is the one the user is using. A Mac app in the background
// still reports its key window as active, and showing a window with
// activation there would bring the app forward.
#if BUILDFLAG(IS_MAC)
bool IsAppActive();
// Lists `window` in the Window menu, or leaves it out. An ordered-out window
// of a Profile window group is left out.
void SetShownInWindowsMenu(gfx::NativeWindow window, bool shown);
// The Window menu's window titles, for capture logs.
std::string DescribeWindowsMenu();
// Orders `window` just above `other` without activating either. An app in
// the background shows a window behind its other ones.
void OrderWindowAbove(gfx::NativeWindow window, gfx::NativeWindow other);
// Brings `window` to the front once more when this app comes forward, if it
// does so within a few seconds. A window shown while the app is in the
// background can't become key, and AppKit's own activation then raises the
// window that was key before over it.
void RaiseWhenAppActivates(gfx::NativeWindow window);
// Whether the Control key is held down now, for Ctrl+Tab's cycle.
bool IsControlKeyDown();
// Whether a two-finger swipe moves content with the fingers: System Settings >
// Trackpad > Scroll direction. Read for each gesture, so a change applies
// without a relaunch.
bool IsNaturalScrollEnabled();
#else
inline bool IsAppActive() {
  return true;
}
inline void SetShownInWindowsMenu(gfx::NativeWindow window, bool shown) {}
inline std::string DescribeWindowsMenu() {
  return {};
}
inline void OrderWindowAbove(gfx::NativeWindow window,
                             gfx::NativeWindow other) {}
inline void RaiseWhenAppActivates(gfx::NativeWindow window) {}
inline bool IsControlKeyDown() {
  return false;
}
#endif

}  // namespace myarc

#endif  // MYARC_APP_ACTIVATION_H_
