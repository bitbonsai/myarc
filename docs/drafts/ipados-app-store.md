# Bonsai Browser for iPadOS: App Store Connect listing

> Note: Keep all App Store Connect metadata, What to Test notes, and screenshots free of "Arc" and "myArc" references to satisfy Apple App Store Guideline 4.1(a).

## App Name

Bonsai Browser

## Subtitle (24/30 characters)

Sidebar browser for iPad

## Promotional text (156/170 characters)

Spaces, Profiles, private iCloud Drive Sync, full-width collapsed mode, Command Bar and keyboard shortcuts. $2.99 one-time. No subscription, no account.

## Keywords (84/100 characters)

bonsai,browser,spaces,profiles,sidebar,privacy,iCloud,command bar,keyboard,split,rss

## What to Test (TestFlight)

Public TestFlight beta of Bonsai Browser for iPadOS: Spaces, Profiles, Favorites, nested folders, Split View, Peek, Command Bar, built-in RSS reader, CSS Boosts, content blocking, and optional private iCloud Drive sync.

## Description

Bonsai Browser is a fast, sidebar-first web browser for iPad built with native SwiftUI, WebKit, and a portable Rust workspace core.

Spaces and Profiles

A Space keeps the tabs for one part of your life, with its own pinned items, nested folders, Favorites and custom color theme. A Profile keeps cookies, logins, history and site storage separate in its own WKWebsiteDataStore. Several Spaces can share one Profile. Swipe sideways in the sidebar or tap a Space icon in the footer to switch; Spaces from other Profiles sit after a divider.

Private iCloud Drive Sync

Turn on Sync with iCloud Drive per Profile in Settings to sync Spaces, Favorites and pinned tabs across your Apple devices using your private iCloud container with deterministic 3-way merge. There is no Bonsai account, server or hosted service. Cookies, saved passwords, history and site storage stay on each device.

Full-width collapsed mode

Collapse the sidebar to give the page the full width. Swipe in from the left edge, or hover there with a trackpad, to slide the sidebar over the page without resizing the web view. Press Command-S to toggle the sidebar from a hardware keyboard.

Command Bar and keyboard shortcuts

Tap the address pill or press Command-L for the current tab, or Command-T for a new tab. Type a URL or search, jump to an open tab, or start with / for actions such as pin, close, split or switch Space. Magic Keyboard and external keyboards get shortcuts for tabs, Spaces, Split View, reload, Settings and the recent-tab switcher.

Also included

Split View, Peek link previews, an RSS reader with OPML import and export, per-site CSS Boosts, an ad and tracker blocker built on WKContentRuleList, and unread badges on Favorites.

Pricing and privacy

$2.99 one-time purchase. No subscription. No account. Bonsai Browser includes no analytics and no usage tracking.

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
