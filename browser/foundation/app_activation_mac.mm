#import <Cocoa/Cocoa.h>

#include "myarc/app_activation.h"

#include "base/strings/sys_string_conversions.h"

namespace myarc {

bool IsAppActive() {
  return NSApp.active;
}

bool IsControlKeyDown() {
  return NSEvent.modifierFlags & NSEventModifierFlagControl;
}

bool IsNaturalScrollEnabled() {
  // The key is missing until the setting is changed, and scrolling is natural
  // then. NSUserDefaults drops its cache when another process changes it.
  id direction = [NSUserDefaults.standardUserDefaults
      objectForKey:@"com.apple.swipescrolldirection"];
  return direction ? [direction boolValue] : YES;
}

void SetShownInWindowsMenu(gfx::NativeWindow window, bool shown) {
  NSWindow* ns_window = window.GetNativeNSWindow();
  ns_window.excludedFromWindowsMenu = !shown;
}

std::string DescribeWindowsMenu() {
  std::string titles;
  for (NSMenuItem* item in NSApp.windowsMenu.itemArray) {
    if ([item.target isKindOfClass:[NSWindow class]] ||
        item.action == @selector(makeKeyAndOrderFront:)) {
      titles += base::SysNSStringToUTF8(item.title) + ";";
    }
  }
  return titles;
}

void OrderWindowAbove(gfx::NativeWindow window, gfx::NativeWindow other) {
  NSWindow* ns_window = window.GetNativeNSWindow();
  NSWindow* ns_other = other.GetNativeNSWindow();
  if (ns_window.visible && ns_other.visible) {
    [ns_window orderWindow:NSWindowAbove relativeTo:ns_other.windowNumber];
  }
}

void RaiseWhenAppActivates(gfx::NativeWindow window) {
  if (NSApp.active) {
    return;
  }
  __weak NSWindow* weak_window = window.GetNativeNSWindow();
  NSDate* deadline = [NSDate dateWithTimeIntervalSinceNow:3];
  NSNotificationCenter* center = NSNotificationCenter.defaultCenter;
  __block id observer =
      [center addObserverForName:NSApplicationDidBecomeActiveNotification
                          object:NSApp
                           queue:NSOperationQueue.mainQueue
                      usingBlock:^(NSNotification* notification) {
                        [NSNotificationCenter.defaultCenter
                            removeObserver:observer];
                        observer = nil;
                        NSWindow* ns_window = weak_window;
                        if (ns_window.visible &&
                            deadline.timeIntervalSinceNow > 0) {
                          [ns_window makeKeyAndOrderFront:nil];
                        }
                      }];
}

}  // namespace myarc
