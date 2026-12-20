# myArc for iPadOS: App Store Connect listing

## Subtitle (26/30 characters)

Arc-style browsing on iPad

## Promotional text (155/170 characters)

Spaces, Profiles, iCloud Drive Sync with macOS, full-width collapsed mode, Command Bar and hardware shortcuts. $2.99 one-time. No subscription, no account.

## Keywords (82/100 characters)

myArc,Arc,spaces,profiles,browser,sidebar,privacy,iCloud,command bar,keyboard,work

## Description

myArc brings Arc's sidebar workflow to iPad in a native SwiftUI and WebKit app built on the same Rust workspace core as myArc for macOS and Linux.

Spaces and Profiles

A Space keeps the tabs for one part of your life, with its own pinned items, folders, Favorites and color theme. A Profile keeps cookies, logins, history and site storage separate in its own WKWebsiteDataStore. Several Spaces can share one Profile. Swipe sideways in the sidebar or tap a Space icon in the footer to switch; Spaces from other Profiles sit after a divider.

iCloud Drive Sync with macOS

Turn on Sync with iCloud Drive per Profile in Settings. macOS and iPad read and write the same myarc-workspace-v1.json in your private iCloud Drive and reconcile edits with a deterministic 3-way merge. There is no myArc account, server or hosted service. Spaces, Favorites and pinned tabs sync; cookies, saved passwords, history and extensions stay on each device.

Full-width collapsed mode

Collapse the sidebar to give the page the full width. Swipe in from the left edge, or hover there with a trackpad, to slide the sidebar over the page without resizing the web view. A restore button stays above the page card on touch-only iPads. Press Command-S to toggle the sidebar from a keyboard.

Command Bar and keyboard shortcuts

Tap the address pill or press Command-L for the current tab, or Command-T for a new tab. Type a URL or search, jump to an open tab, or start with / for actions such as pin, close, split or switch Space. Magic Keyboard and external keyboards get shortcuts for tabs, Spaces, Split View, reload, Settings and the recent-tab switcher.

Also included

Split View, Peek, an RSS reader with OPML import and export, CSS Boosts, an ad and tracker blocker built on WKContentRuleList, unread badges on Favorites, and Arc import from StorableSidebar.json.

Pricing and privacy

$2.99 one-time purchase. No subscription. No account. myArc adds no analytics and no usage tracking. The purchase helps cover the $99/year Apple Developer Program fee; macOS and Linux remain free under GPL-3.0.

Limits

Requires iPadOS 17 or later. No Chrome extensions; password managers work through iPadOS AutoFill. There is no local CLI or MCP control server. Pages render in WebKit, the engine behind Safari, rather than Chromium.

myArc is an independent project, not affiliated with Arc or The Browser Company.

## iPad 13-inch screenshot captions

Use the four 2752 x 2064 captures in `site/screenshots-src/ipados/`, in this order.

1. Light (`ipados-light.png`)

   Spaces, Profiles and Favorites in one sidebar. Light mode with a lavender-to-blue Space gradient.

2. Dark (`ipados-dark.png`)

   Dark mode with the Dusk gradient and a rounded page card. Spaces, folders and pinned tabs stay in place.

3. Work Space (`ipados-space-theme.png`)

   Give each Space its own color, gradient, angle, opacity and grain. This is a crimson-to-plum Work Space.

4. Command Bar (`ipados-command-bar.png`)

   Press Command-L or tap the address pill. Switch tabs, open a site or type / for actions, with the bar above the keyboard.
