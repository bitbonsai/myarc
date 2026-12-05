HTML: https://myarc.dev/blog/arc-parity/

[All posts](https://myarc.dev/blog/)

# Parity with Arc while there's still time

December 05, 2026

[Mauricio Wolff](https://github.com/bitbonsai)3 min read

Arc shuts down on December 22\. That's 17 days away. After that I can't open it next to myArc and compare the two, so I'm spending these days on parity.

Today that meant Settings. I went through all six tabs with Arc's Settings open beside them. Everything below is in v2026.12.05 and later.

## General

General is the short one. It has a switch for automatic updates, another to warn before quitting, and a button that jumps to Profile Settings. We don't have sync because we don't have signup. All data stays on your computer.

[![The General tab of myArc Settings in dark mode, with Automatically update myArc switched on, Warn before quitting switched off and a Profile Settings button](https://myarc.dev/blog/arc-parity/general.ea1ec321e256.webp)](https://myarc.dev/blog/arc-parity/general.ea1ec321e256.webp)

General, with automatic updates on.

## Profiles

Each Profile now has its own search engine, search suggestions, Auto Archive timer and download folder. The list on the left shows how many Spaces use it, and the pencil below opens a drawer for the name and icon.

The five rows under Your Data and Settings open Chromium's pages for privacy, passwords, credit cards, notifications and clearing browsing data. They open for the Profile you selected in the list.

[![The Profiles tab listing one Profile used by 3 Spaces, beside cards for search engine, Archive tabs after 12 hours, Download location and five Your Data and Settings rows](https://myarc.dev/blog/arc-parity/profiles.432f4f829d4e.webp)](https://myarc.dev/blog/arc-parity/profiles.432f4f829d4e.webp)

One Profile shared by three Spaces, with its own search and archive settings.

## Links

Little Arc got its own global hotkey. `Option+Cmd+N` opens one from any app, and `Option+Cmd+Click` sends a link there. `Shift+Click` opens a link in *Peek*. A Little Arc you leave idle moves into Archived Tabs after 6 hours. You can stretch that to 30 days.

[![The Links tab with four Little Arc settings, two Peek switches and an Air Traffic Control button](https://myarc.dev/blog/arc-parity/links.b9525201a53c.webp)](https://myarc.dev/blog/arc-parity/links.b9525201a53c.webp)

Little Arc and Peek each get their own card.

The button at the bottom opens Air Traffic Control, where you write routes that decide where links open. A route matches a URL with Contains, Starts with, Ends with or Equals, then opens it in the Space you pick, even one in another Profile. Links that match nothing go to the default.

[![The Air Traffic Control sheet with four routes: figma.com and github.com open in a Space named Work, news.ycombinator.com in Reading and .pdf links in Little Arc, with Little Arc as the default](https://myarc.dev/blog/arc-parity/air-traffic-control.b677dba7a5e1.webp)](https://myarc.dev/blog/arc-parity/air-traffic-control.b677dba7a5e1.webp)

Four invented routes. Work links land in the Work Space and PDFs open in Little Arc.

## Search

Site Search skips the search engine. Type a shortcut or a site name in the command bar, press `Tab`, and whatever you type next goes straight to that site. `yt` then `Tab` searches YouTube. Each site has a color, and the command bar glows in it when you press `Tab`.

[![The myArc command bar in Site Search mode with a red YouTube chip before the search field and a soft red glow around the bar](https://myarc.dev/blog/arc-parity/site-search-glow.f953268891f0.webp)](https://myarc.dev/blog/arc-parity/site-search-glow.f953268891f0.webp)

`yt`, then `Tab`. The glow fades in under a second.

myArc ships with YouTube, Amazon, Wikipedia, GitHub, Spotify and a few more. Add your own with any URL that has `%s` where the query goes.

[![The Search tab with a Site Search list including YouTube, Amazon, Wikipedia and GitHub, and a form editing YouTube's name, the shortcut yt, its URL and a row of color dots](https://myarc.dev/blog/arc-parity/search.428a374cd721.webp)](https://myarc.dev/blog/arc-parity/search.428a374cd721.webp)

YouTube answers to `yt`. If it's in your history, typing `you` and pressing `Tab` works too.

## Shortcuts

This is the big one. You can remap 84 commands. Click a shortcut and press the new keys, hit Backspace to clear it, or Esc to back out. If two commands end up on the same keys, the panel names both. The menu bar updates as soon as you change something, and Reset All Shortcuts puts everything back.

[![The Shortcuts tab with a search field above a list of commands such as Add Split View, Archive Tab and Clear Unpinned Tabs, each with its key combination, and a Reset All Shortcuts button](https://myarc.dev/blog/arc-parity/shortcuts.356c53a58f49.webp)](https://myarc.dev/blog/arc-parity/shortcuts.356c53a58f49.webp)

Commands with no shortcut show three dashes until you give them one.

One piece is still missing. When a website uses the same keys as a myArc shortcut, you can't choose yet which of the two gets the keypress.

## Advanced

Boosts have a master switch now. Turn it off and every site shows without its Boost, and your Boosts stay saved.

Export Data used to write a bookmarks file. It still can, as HTML that any browser imports. The new option is `myArc Backup.json`, a single file with the Spaces, Boosts and feeds of every Profile. Passwords and cookies stay out of it.

Coming from somewhere else? Import from Another Browser brings bookmarks, history and passwords from Chrome, Safari or Firefox. That row lands in the next build.

[![The Advanced tab with Import from Arc, Import from Another Browser and Export Data rows, an Enable Boosts on websites you visit switch that is on, and an Allow agents to control myArc switch that is off](https://myarc.dev/blog/arc-parity/advanced.337c85c4c2ee.webp)](https://myarc.dev/blog/arc-parity/advanced.337c85c4c2ee.webp)

Both imports sit above Export Data.

## 17 days

Still using Arc? [Download myArc](https://myarc.dev/download/) and press Import from Arc. It brings over your Spaces, folders, pins and Favorites.

Already have it? **myArc → Check for Updates…**

And there's more to come. For Mac, Linux and soon Windows!
