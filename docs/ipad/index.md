HTML: https://myarc.dev/docs/ipad/

# iPadOS companion (Bonsai Browser)

Install Bonsai Browser on iPadOS, sync myArc Profiles over iCloud Drive, and use sidebar gestures and hardware keyboard shortcuts.

**Bonsai Browser** is the iPadOS companion for myArc. It runs on SwiftUI and WebKit with the same Rust workspace core as macOS and Linux, and syncs Spaces, Favorites, and pinned tabs with desktop myArc over your private iCloud Drive container.

## Why the different name and icon

Apple App Store Guideline 4.1(a) requires an iPadOS app name and icon distinct from Arc. The iPad companion ships as **Bonsai Browser** with the gold bitbonsai particle tree icon, and reads and writes the same `myarc-workspace-v1.json` file as desktop myArc.

## Install on iPadOS

Requires **iPadOS 17 or later**.

1. Open [Bonsai Browser on Public TestFlight](https://testflight.apple.com/join/Fv5JPBt7) (or the [iPadOS page](https://myarc.dev/ipad/)) on your iPad.
2. Install **Bonsai Browser** through Apple's TestFlight app.

## Sync with desktop myArc

Syncing is opt-in and set per Profile. Each Profile uses its own file (`profiles/<uuid>/workspace.json`) in your private iCloud container and merges concurrent edits safely across devices.

1. On macOS, open `Settings > General > Folder Sync`. If the folder shown isn't `~/Library/Mobile Documents/iCloud~dev~myarc~browser/Documents`, click Choose Folder…, press `Cmd+Shift+G` and paste that path. Then turn on **Sync with a folder** for the Profile you want to share.
2. On iPadOS, open `Settings` in Bonsai Browser, select the matching Profile, and turn on **Sync with iCloud Drive**.
3. Wait a few seconds for the first merge. Changes to Spaces, Favorites, folders, and pinned tabs sync automatically after that.

Sync covers Spaces, themes, icons, Favorites, folders, and pinned tabs. Cookies, logins, history, saved passwords, and site storage stay local to each device; use iPadOS AutoFill with your password manager for logins.

## Gestures and collapsed mode

- Swipe left on the sidebar (or press `Cmd+S`) to collapse it so the page fills the window.
- Swipe in from the left edge (or hover there with a trackpad) to slide the sidebar over the page without resizing it.
- Swipe sideways on the sidebar footer, or tap a Space icon, to switch Spaces. Spaces from other Profiles appear after the divider.
- Pull down at the top of a page to reload.

## Command Bar and keyboard shortcuts

Tap the address pill in the sidebar, or press `Cmd+L` (current tab) or `Cmd+T` (new tab) on a Magic Keyboard or external keyboard. Type a URL or search query, jump to an open tab or Favorite, or start with `/` to pin, close, split, or switch Space.

| Action | Shortcut |
| --- | --- |
| Focus Command Bar (current tab) | `Cmd+L` |
| New tab in Command Bar | `Cmd+T` |
| Toggle sidebar | `Cmd+S` |
| Close tab | `Cmd+W` |
| Reload page | `Cmd+R` |
| Switch recent tabs | `Ctrl+Tab` |
| Switch Space | `Ctrl+1` to `Ctrl+9` |
| Open Settings | `Cmd+,` |

## Included features

- Split View for two tabs side by side inside the same Space.
- Peek to preview links in a floating card over the current tab.
- RSS reader with side-by-side article view and OPML import/export.
- CSS Boosts for per-site style overrides.
- Built-in ad and tracker blocking.

## Differences from desktop myArc

- Pages render in WebKit rather than Chromium (Apple requires WebKit on iPadOS outside the EU).
- Chrome extensions are unavailable; password managers work through iPadOS AutoFill.
- The local `myarc` CLI and MCP control server are desktop-only (macOS and Linux).

[Next: Arc browser alternative for Linux →](https://myarc.dev/docs/arc-alternative-linux/)
