HTML: https://myarc.dev/docs/ipad/

# iPadOS companion (Bonsai Browser)

How to install Bonsai Browser on iPadOS, sync your myArc Profiles over iCloud Drive, use sidebar gestures, and drive it with a hardware keyboard.

**Bonsai Browser** is the iPadOS companion for myArc. It is built in SwiftUI and WebKit on the same Rust workspace core as macOS and Linux, and syncs your Spaces, Favorites, and pinned tabs with desktop myArc over your private iCloud Drive container.

## Why the different name and icon on iPad?

Apple App Store Guideline 4.1(a) requires an iPadOS app name and icon distinct from Arc, so the iPad companion ships on the App Store as **Bonsai Browser** with the gold bitbonsai particle tree icon. Under the hood it reads and writes the same `myarc-workspace-v1.json` workspace format as desktop myArc on macOS.

## Install on iPadOS

Bonsai Browser requires **iPadOS 17 or later**.

- Join the public beta from the [iPadOS page](https://myarc.dev/ipad/) once Apple Beta App Review approves the current TestFlight build.
- Open the TestFlight link on your iPad and install **Bonsai Browser** through Apple's TestFlight app.

## Sync with desktop myArc (iCloud Drive)

Sync is opt-in and configured per Profile. Both devices read and write `myarc-workspace-v1.json` inside your private iCloud Drive container and reconcile concurrent edits with a deterministic 3-way merge.

1. On **macOS**, open `Settings > General > iCloud Drive Sync` and turn on **Sync with iCloud Drive** for the Profile you want to share.
2. On **iPadOS**, open `Settings` in Bonsai Browser, select the matching Profile, and turn on **Sync with iCloud Drive**.
3. Wait a few seconds for the initial merge. Spaces, Favorites, folders, and pinned tabs stay in sync automatically whenever either device changes them.

**What syncs:** Spaces, themes, icons, Favorites, folders, and pinned tabs.

**What stays local to each device:** cookies, logins, browsing history, saved passwords, and site storage. Use iPadOS AutoFill with your password manager for logins.

## Gestures and collapsed browsing

- **Collapse the sidebar:** Swipe left on the sidebar or press `Cmd+S` on a hardware keyboard. The active web page expands to the full width of the iPad window.
- **Peek the sidebar while collapsed:** Swipe in from the left edge of the screen (or hover at the left edge with a trackpad) to slide the sidebar over the page without resizing the web view.
- **Switch Spaces:** Swipe horizontally on the sidebar footer or tap any Space icon. Spaces from other Profiles appear after the divider.
- **Refresh a page:** Pull down at the top of the page.

## Command Bar and hardware keyboard

Tap the address pill in the sidebar, or press `Cmd+L` (current tab) or `Cmd+T` (new tab) on a Magic Keyboard or external keyboard:

- Type a URL or search query to navigate.
- Jump directly to an open tab, Favorite, or pinned item.
- Start with `/` to run workspace actions such as pin, close, split, or switch Space.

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

## Other features on iPadOS

- **Split View:** Open two tabs side by side inside the same Space.
- **Peek:** Preview links in a floating card over the current page without leaving your tab.
- **RSS reader:** Subscribe to feeds, read articles beside the feed list, and import or export OPML files.
- **CSS Boosts:** Apply per-site custom CSS and color/font overrides.
- **Content blocking:** Built-in ad and tracker blocking powered by `WKContentRuleList`.

## Differences from desktop myArc

- **WebKit engine:** Apple requires WebKit on iPadOS outside the EU, so pages render in WebKit rather than Chromium.
- **Extensions:** Chrome extensions are unavailable on iPadOS. Password managers work through iPadOS AutoFill.
- **Automation:** The local `myarc` CLI and MCP control server are desktop-only (macOS and Linux).

[Next: Arc browser alternative for Linux →](https://myarc.dev/docs/arc-alternative-linux/)
