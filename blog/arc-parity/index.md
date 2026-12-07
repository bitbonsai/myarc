HTML: https://myarc.dev/blog/arc-parity/

[All posts](https://myarc.dev/blog/)

# Parity with Arc while there's still time

December 06, 2026

[Mauricio Wolff](https://github.com/bitbonsai)4 min read

[Arc shuts down on December 22](https://arc.net/). After that, I won't be able to open it next to myArc to check how something behaved or where a setting lived. So while I still can, I opened both Settings windows side by side and went through all six tabs.

Everything I found in those six tabs is now in myArc. The last gap closed in v2026.12.07.

## General

General is the quiet tab. Automatic updates, a warning before quitting, and a jump to Profile Settings. You won't see a sync toggle here because there is no account and no cloud behind myArc. Your workspace stays on your machine.

[![The General tab of myArc Settings in dark mode, with Automatically update myArc switched on, Warn before quitting switched off and a Profile Settings button](https://myarc.dev/blog/arc-parity/general.ea1ec321e256.webp)](https://myarc.dev/blog/arc-parity/general.ea1ec321e256.webp)

General, with automatic updates on.

## Profiles

I split my browsing across Profiles, so each one needed its own search engine, search suggestions, Auto Archive timer, and download folder. The list on the left shows how many Spaces share each Profile, and the pencil at the bottom lets you rename it or swap its icon.

Under Your Data and Settings, the five rows hand off to Chromium's own screens for privacy, passwords, credit cards, notifications, and clearing browsing data. Each one opens for the Profile you picked in the list, not whichever window happened to be in front.

[![The Profiles tab listing one Profile used by 3 Spaces, beside cards for search engine, Archive tabs after 12 hours, Download location and five Your Data and Settings rows](https://myarc.dev/blog/arc-parity/profiles.432f4f829d4e.webp)](https://myarc.dev/blog/arc-parity/profiles.432f4f829d4e.webp)

One Profile shared by three Spaces, with its own search and archive settings.

## Links

`Option+Cmd+N` now opens a Little Arc window from anywhere on your Mac. Inside myArc, `Option+Cmd+Click` sends a link to Little Arc and `Shift+Click` opens it in Peek. Leave a Little Arc window alone for six hours and it quietly moves to Archived Tabs, or you can stretch that timer out to 30 days.

[![The Links tab with four Little Arc settings, two Peek switches and an Air Traffic Control button](https://myarc.dev/blog/arc-parity/links.b9525201a53c.webp)](https://myarc.dev/blog/arc-parity/links.b9525201a53c.webp)

Little Arc and Peek, side by side.

Air Traffic Control sits at the bottom of the tab. You write a rule to match a URL (contains, starts with, ends with, or equals) and pick which Space gets it, even one in another Profile. Send `github.com` to Work, send `.pdf` links to Little Arc, and let everything else fall back to your default.

[![The Air Traffic Control sheet with four routes: figma.com and github.com open in a Space named Work, news.ycombinator.com in Reading and .pdf links in Little Arc, with Little Arc as the default](https://myarc.dev/blog/arc-parity/air-traffic-control.b677dba7a5e1.webp)](https://myarc.dev/blog/arc-parity/air-traffic-control.b677dba7a5e1.webp)

Example routes for Figma, GitHub, Hacker News and PDFs.

## Search

Site Search skips the search engine step. Type `yt`, hit `Tab`, and you're searching YouTube straight from the command bar. Typing the start of the site's name works too. Each site has its own color, and the command bar picks up a soft glow around the edge so you can tell which one you're in.

[![The myArc command bar in Site Search mode with a red YouTube chip before the search field and a soft red glow around the bar](https://myarc.dev/blog/arc-parity/site-search-glow.f953268891f0.webp)](https://myarc.dev/blog/arc-parity/site-search-glow.f953268891f0.webp)

`yt`, then `Tab`. The glow fades in under a second.

YouTube, Amazon, Wikipedia, GitHub, Spotify, and a few others come set up out of the box. For anything else, drop in a URL with `%s` where the query goes and pick a color.

[![The Search tab with a Site Search list including YouTube, Amazon, Wikipedia and GitHub, and a form editing YouTube's name, the shortcut yt, its URL and a row of color dots](https://myarc.dev/blog/arc-parity/search.428a374cd721.webp)](https://myarc.dev/blog/arc-parity/search.428a374cd721.webp)

If YouTube is in your history, `you` followed by `Tab` works too.

## Shortcuts

Shortcuts was the biggest piece of this pass. There are 84 commands in the list now, and you can rebind any of them. Click a row, press the keys you want, and the menu bar updates right away. `Backspace` clears a binding, `Esc` backs out, conflicts call out both commands, and Reset All Shortcuts puts everything back if you paint yourself into a corner.

[![The Shortcuts tab with a search field above a list of commands such as Add Split View, Archive Tab and Clear Unpinned Tabs, each with its key combination, and a Reset All Shortcuts button](https://myarc.dev/blog/arc-parity/shortcuts.356c53a58f49.webp)](https://myarc.dev/blog/arc-parity/shortcuts.356c53a58f49.webp)

Commands with no shortcut show three dashes until you give them one.

The last Arc detail landed in v2026.12.07. When a website uses the same shortcut as myArc, you pick who wins the keypress with a Prefer Websites or Prefer myArc setting on each shortcut, and a quick double press runs the myArc command anyway.

## Advanced

Advanced got two things I wanted before more people switch over: better ways to move data in and out, and a kill switch for Boosts.

You can turn Boosts off across every site without deleting them. Export Data still writes plain bookmarks HTML if you're taking links to another browser, and now also exports `myArc Backup.json` with your Spaces, Boosts, and feeds across all Profiles (leaving passwords and cookies out). Right above it sit Import from Arc and Import from Another Browser, which pulls in bookmarks, history, and passwords from Chrome, Safari, or Firefox.

[![The Advanced tab with Import from Arc, Import from Another Browser and Export Data rows, an Enable Boosts on websites you visit switch that is on, and an Allow agents to control myArc switch that is off](https://myarc.dev/blog/arc-parity/advanced.337c85c4c2ee.webp)](https://myarc.dev/blog/arc-parity/advanced.337c85c4c2ee.webp)

Both imports sit above Export Data.

## Before December 22

If you're still on Arc and want to test the move while both browsers are side by side, [download myArc](https://myarc.dev/download/) and run Import from Arc. It brings over your Spaces, folders, pins, and Favorites.

Already running it? Hit **myArc → Check for Updates…**.
