#ifndef MYARC_UPDATER_MAC_H_
#define MYARC_UPDATER_MAC_H_

#import <Foundation/Foundation.h>

@class NSMenu;
@class NSMenuItem;

namespace myarc {

// Inserts "Check for Updates…" into `app_menu` at `index` on release builds
// and starts Sparkle a few seconds later, or on the first click if that comes
// sooner. Does nothing when the app bundle has no Sparkle.framework, as in dev
// builds. Builds with test hooks start it only under
// --myarc-test-update-feed=<appcast URL>, right away.
void AddUpdaterMenuItem(NSMenu* app_menu, NSInteger index);

// Checks for an update now, in the updater's own window, as that menu item
// does. False when this build can't update itself.
bool CheckForUpdates();

// Rebinds the macOS "About myArc" menu item to open myArc's native About
// window instead of Chromium's chrome://settings/help page.
void BindAboutMenuItem(NSMenuItem* about_item);

// Reads and writes Sparkle's automatic update check preference
// (SUEnableAutomaticChecks), syncing the running updater when loaded.
bool IsAutoUpdateEnabled();
void SetAutoUpdateEnabled(bool enabled);

}  // namespace myarc

#endif  // MYARC_UPDATER_MAC_H_
