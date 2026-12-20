HTML: https://myarc.dev/ipad/

# Bonsai Browser for iPadOS

The iPadOS companion for myArc, built in SwiftUI and WebKit on the same Rust workspace core.

[Download myArc for macOS and Linux →](https://myarc.dev/download/)[How your data stays yours →](https://myarc.dev/docs/your-data/)

## Public TestFlight beta

In Apple Beta App Review

Free during the public beta. The TestFlight link appears here once Apple approves the build.

![Bonsai Browser app icon](https://myarc.dev/ipad/media/bonsai-icon.6240b5877f14.webp)

## Why the different name and logo on iPad?

Apple App Store Guideline 4.1(a) requires an iPadOS name and icon distinct from Arc, so the iPad companion ships as **Bonsai Browser** with the bitbonsai particle tree icon. It uses the same workspace format and iCloud container as desktop myArc on macOS.

## Four screens on iPad

Captured on iPad Pro 13-inch. The sidebar, page card and Space gradient match the macOS and Linux apps.

[![myArc on iPadOS, Light: Light appearance with a lavender-to-blue Space gradient. Favorites, folders, pinned tabs and Today tabs live in one sidebar.](https://myarc.dev/ipad/media/ipados-light.db69ff9eef83.webp)](https://myarc.dev/ipad/media/ipados-light.db69ff9eef83.webp)

Light  
Light appearance with a lavender-to-blue Space gradient. Favorites, folders, pinned tabs and Today tabs live in one sidebar.

[![myArc on iPadOS, Dark: Dark appearance with the Dusk indigo-to-plum gradient and a rounded page card.](https://myarc.dev/ipad/media/ipados-dark.320ef53f7cab.webp)](https://myarc.dev/ipad/media/ipados-dark.320ef53f7cab.webp)

Dark  
Dark appearance with the Dusk indigo-to-plum gradient and a rounded page card.

[![myArc on iPadOS, Work Space: A crimson-to-plum Work Space matching the desktop theme colors and grain.](https://myarc.dev/ipad/media/ipados-space-theme.caf323af7ed1.webp)](https://myarc.dev/ipad/media/ipados-space-theme.caf323af7ed1.webp)

Work Space  
A crimson-to-plum Work Space matching the desktop theme colors and grain.

[![myArc on iPadOS, Command Bar: The Command Bar sits above the on-screen keyboard with open tabs, Favorites and pinned items; type / for actions.](https://myarc.dev/ipad/media/ipados-command-bar.326aad218a55.webp)](https://myarc.dev/ipad/media/ipados-command-bar.326aad218a55.webp)

Command Bar  
The Command Bar sits above the on-screen keyboard with open tabs, Favorites and pinned items; type / for actions.

## What it does

Same workspace across iPad and Mac. Native on iPadOS, Chromium on macOS and Linux.

### Spaces and Profiles

Each Space has its own tabs, pinned items, folders, Favorites and theme. Each Profile isolates cookies, logins, history and site data, and multiple Spaces can share one Profile. Swipe sideways in the sidebar or tap a Space icon in the footer to switch.

### iCloud Drive Sync with macOS

Turn on iCloud Drive Sync per Profile in Settings. Mac and iPad sync Spaces, Favorites, folders and pinned tabs through your private iCloud container using a deterministic 3-way merge. Cookies, passwords and history stay local to each device.

### Full-width collapsed mode

Collapse the sidebar so the page fills the screen. Swipe in from the left edge, or hover there with a trackpad, to slide the sidebar over the page without resizing it. Press `⌘S` on a hardware keyboard to toggle.

### Command Bar and hardware keys

Tap the address pill, or press `⌘L` for the current tab and `⌘T` for a new one. Search, jump to open tabs and Favorites, or start with `/` to pin, close, split or switch Space. External keyboards support shortcuts for tabs, Spaces, Split View, reload, Settings and recent tabs.

Also included: Split View, Peek, an RSS reader with OPML import and export, CSS Boosts, built-in ad and tracker blocking, unread badges on Favorites, and Arc import.

## iPad limits

- Requires iPadOS 17 or later.
- Pages render in WebKit (Apple requires WebKit on iPadOS outside the EU).
- Chrome extensions are unavailable; password managers work through iPadOS AutoFill.
- The local CLI and MCP control server are desktop-only.

[Download myArc for macOS and Linux](https://myarc.dev/download/)[iPadOS shots in the gallery](https://myarc.dev/screenshots/?os=ipados)[User docs](https://myarc.dev/docs/)[Feedback and chat](https://app.slirc.org/#myarc-general)
