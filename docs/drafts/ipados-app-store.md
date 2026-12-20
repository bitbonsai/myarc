# Bonsai Browser for iPadOS: App Store Connect listing

> Note: Keep all App Store Connect metadata, What to Test notes, and screenshots free of "Arc" and "myArc" references to satisfy Apple App Store Guideline 4.1(a).

## App Name

Bonsai Browser

## Subtitle (24/30 characters)

Sidebar browser for iPad

## Promotional text (143/170 characters)

Spaces, Profiles, private iCloud Drive sync, collapsed full-width browsing, Command Bar and hardware keyboard shortcuts. $2.99 one-time purchase.

## Keywords (84/100 characters)

bonsai,browser,spaces,profiles,sidebar,privacy,iCloud,command bar,keyboard,split,rss

## What to Test (TestFlight)

Public TestFlight beta of Bonsai Browser for iPadOS: Spaces, Profiles, Favorites, nested folders, Split View, Peek, Command Bar, RSS reader, CSS Boosts, content blocking, and optional private iCloud Drive sync.

## Description

Bonsai Browser is a sidebar-first web browser for iPad built in SwiftUI and WebKit on a portable Rust workspace core.

Spaces and Profiles

Each Space holds the tabs for one project or context, with its own pinned items, nested folders, Favorites and color theme. Each Profile isolates cookies, logins, history and site storage inside its own WKWebsiteDataStore, and several Spaces can share one Profile. Swipe sideways in the sidebar or tap a Space icon in the footer to switch.

Private iCloud Drive Sync

Turn on Sync with iCloud Drive per Profile in Settings to keep Spaces, Favorites and pinned tabs synced across your Apple devices through your own iCloud container, using a deterministic 3-way merge. Cookies, saved passwords, history and site storage stay local to each device.

Full-width collapsed mode

Collapse the sidebar to give the page the full window width. Swipe in from the left edge, or hover there with a trackpad, to slide the sidebar over the page without resizing the web view. Press Command-S to toggle the sidebar from a hardware keyboard.

Command Bar and keyboard shortcuts

Tap the address pill or press Command-L for the current tab, or Command-T for a new tab. Type a URL or search, jump to an open tab, or start with / for actions such as pin, close, split or switch Space. Magic Keyboard and external keyboards include shortcuts for tabs, Spaces, Split View, reload, Settings and the recent-tab switcher.

Also included

Split View, Peek link previews, an RSS reader with OPML import and export, per-site CSS Boosts, content blocking built on WKContentRuleList, and unread badges on Favorites.

Pricing and privacy

$2.99 one-time purchase. Your workspaces stay on your device or in your own iCloud Drive, with zero analytics or usage tracking.

Requirements

Requires iPadOS 17 or later. Password managers work through iPadOS AutoFill. Pages render in WebKit.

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
