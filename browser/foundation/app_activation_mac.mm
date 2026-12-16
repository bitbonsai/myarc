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
  NSWindow* target = window.GetNativeNSWindow();
  if (!target) {
    return;
  }
  __weak NSWindow* weak_window = target;
  auto raise_if_active = ^{
    NSWindow* ns_window = weak_window;
    if (NSApp.active && ns_window.visible) {
      [ns_window makeKeyAndOrderFront:nil];
    }
  };
  dispatch_async(dispatch_get_main_queue(), raise_if_active);

  if (!NSApp.active) {
    NSDate* active_deadline = [NSDate dateWithTimeIntervalSinceNow:3];
    __block id active_observer = [NSNotificationCenter.defaultCenter
        addObserverForName:NSApplicationDidBecomeActiveNotification
                    object:NSApp
                     queue:NSOperationQueue.mainQueue
                usingBlock:^(NSNotification*) {
                  if (active_observer) {
                    [NSNotificationCenter.defaultCenter
                        removeObserver:active_observer];
                    active_observer = nil;
                  }
                  if (active_deadline.timeIntervalSinceNow > 0) {
                    raise_if_active();
                    dispatch_async(dispatch_get_main_queue(), raise_if_active);
                  }
                }];
    dispatch_after(
        dispatch_time(DISPATCH_TIME_NOW,
                      static_cast<int64_t>(3.1 * NSEC_PER_SEC)),
        dispatch_get_main_queue(), ^{
          if (active_observer) {
            [NSNotificationCenter.defaultCenter removeObserver:active_observer];
            active_observer = nil;
          }
        });
  }

  // Beat cold-start or AppKit post-activation raises of a main browser window
  // without blocking genuine user clicks or switching to another app.
  NSDate* key_deadline = [NSDate dateWithTimeIntervalSinceNow:0.8];
  __block id key_observer = [NSNotificationCenter.defaultCenter
      addObserverForName:NSWindowDidBecomeKeyNotification
                  object:nil
                   queue:NSOperationQueue.mainQueue
              usingBlock:^(NSNotification* notification) {
                NSWindow* ns_window = weak_window;
                if (!ns_window || !ns_window.visible ||
                    key_deadline.timeIntervalSinceNow <= 0) {
                  if (key_observer) {
                    [NSNotificationCenter.defaultCenter
                        removeObserver:key_observer];
                    key_observer = nil;
                  }
                  return;
                }
                if (notification.object == ns_window) {
                  return;
                }
                NSEventType type = NSApp.currentEvent.type;
                bool user_initiated = type == NSEventTypeLeftMouseDown ||
                                      type == NSEventTypeRightMouseDown ||
                                      type == NSEventTypeOtherMouseDown ||
                                      type == NSEventTypeKeyDown;
                if (user_initiated) {
                  if (key_observer) {
                    [NSNotificationCenter.defaultCenter
                        removeObserver:key_observer];
                    key_observer = nil;
                  }
                  return;
                }
                dispatch_async(dispatch_get_main_queue(), raise_if_active);
              }];
  dispatch_after(
      dispatch_time(DISPATCH_TIME_NOW, static_cast<int64_t>(0.9 * NSEC_PER_SEC)),
      dispatch_get_main_queue(), ^{
        if (key_observer) {
          [NSNotificationCenter.defaultCenter removeObserver:key_observer];
          key_observer = nil;
        }
      });
}

}  // namespace myarc
