HTML: https://myarc.dev/ipad/

# Bonsai Browser for iPadOS

The iPadOS companion for myArc, built in SwiftUI and WebKit on the same Rust workspace core.

[Download myArc for macOS and Linux →](https://myarc.dev/download/)[How your data stays yours →](https://myarc.dev/docs/your-data/)

## Free during public TestFlight beta

In Apple Beta App Review

The public TestFlight beta is free and is in Apple Beta App Review now. The join link appears here when Apple approves it.

**$2.99** one-time on the App Store after the beta.

Pay once, with everything stored on your device or your own iCloud Drive. It helps cover the $99/year Apple Developer Program fee while macOS and Linux stay free under GPL-3.0.

![Bonsai Browser app icon](https://myarc.dev/ipad/media/bonsai-icon.6240b5877f14.webp)

## Why the different name and logo on iPad?

Apple App Store Guideline 4.1(a) requires an iPadOS name and icon distinct from Arc, so the iPad companion ships on the App Store as **Bonsai Browser** with the bitbonsai particle tree icon. It shares the same workspace format and Profile container: turning on iCloud Drive Sync reads and writes the same `myarc-workspace-v1.json` file as desktop myArc on macOS.

## Four screens on iPad

Captured on iPad Pro 13-inch. The sidebar, page card and Space gradient match the macOS and Linux apps.

[![myArc on iPadOS, Light: Light appearance with a lavender-to-blue Space gradient behind the sidebar and page card. Favorites, folders, pinned tabs and Today tabs stay in one sidebar.](https://myarc.dev/ipad/media/ipados-light.db69ff9eef83.webp)](https://myarc.dev/ipad/media/ipados-light.db69ff9eef83.webp)

Light  
Light appearance with a lavender-to-blue Space gradient behind the sidebar and page card. Favorites, folders, pinned tabs and Today tabs stay in one sidebar.

[![myArc on iPadOS, Dark: Dark appearance with the Dusk indigo-to-plum gradient and a rounded page card.](https://myarc.dev/ipad/media/ipados-dark.320ef53f7cab.webp)](https://myarc.dev/ipad/media/ipados-dark.320ef53f7cab.webp)

Dark  
Dark appearance with the Dusk indigo-to-plum gradient and a rounded page card.

[![myArc on iPadOS, Work Space: A crimson-to-plum Work Space using the same Rust workspace theme fields and grain as the desktop apps.](https://myarc.dev/ipad/media/ipados-space-theme.caf323af7ed1.webp)](https://myarc.dev/ipad/media/ipados-space-theme.caf323af7ed1.webp)

Work Space  
A crimson-to-plum Work Space using the same Rust workspace theme fields and grain as the desktop apps.

[![myArc on iPadOS, Command Bar: The Command Bar sits above the on-screen keyboard. Results list myarc.dev, open tabs, Favorites and pinned items; type / for actions.](https://myarc.dev/ipad/media/ipados-command-bar.326aad218a55.webp)](https://myarc.dev/ipad/media/ipados-command-bar.326aad218a55.webp)

Command Bar  
The Command Bar sits above the on-screen keyboard. Results list myarc.dev, open tabs, Favorites and pinned items; type / for actions.

## What it does

One workspace across iPad and Mac. Native SwiftUI and WebKit on iPad, Chromium on macOS and Linux, with the same Rust workspace core.

### Spaces and Profiles

A Space keeps its own tabs, pinned items, folders, Favorites and theme. A Profile keeps cookies, logins, history and site storage apart in its own `WKWebsiteDataStore`, and several Spaces can share one Profile. Swipe sideways in the sidebar or tap a Space icon in the footer to switch; Spaces from other Profiles sit after a divider.

### iCloud Drive Sync with macOS

Turn on Sync with iCloud Drive per Profile in Settings. macOS and iPad read and write the same `myarc-workspace-v1.json` in your private iCloud container and reconcile edits with a deterministic 3-way merge. Sync covers Spaces, Favorites and pinned tabs, while cookies, saved passwords, history and extensions stay local to each device.

### Full-width collapsed mode

Collapse the sidebar and the page takes the full window width. Swipe in from the left edge, or hover there with a trackpad, to slide the sidebar over the page without resizing the web view. A restore button stays above the page card so touch-only iPads can bring the sidebar back; `⌘S` toggles it from a keyboard.

### Command Bar and hardware keys

Tap the address pill or press `⌘L` for the current tab, or `⌘T` for a new one. Type a URL or search, jump to an open tab, or start with `/` for actions such as pin, close, split or switch Space. Magic Keyboard and external keyboards get shortcuts for tabs, Spaces, Split View, reload, Settings and the recent-tab switcher.

Also included: Split View, Peek, an RSS reader with OPML import and export, CSS Boosts, a content blocker built on `WKContentRuleList`, unread badges on Favorites, and Arc import from `StorableSidebar.json`.

## iPad limits

- Requires iPadOS 17 or later.
- Pages render in WebKit (Apple requires WebKit on iPadOS outside the EU).
- Chrome extensions are unavailable; password managers work through iPadOS AutoFill.
- The local CLI and MCP control server are desktop-only.

[Download myArc for macOS and Linux](https://myarc.dev/download/)[iPadOS shots in the gallery](https://myarc.dev/screenshots/?os=ipados)[User docs](https://myarc.dev/docs/)[Feedback and chat](https://app.slirc.org/#myarc-general)
