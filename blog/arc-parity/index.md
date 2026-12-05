HTML: https://myarc.dev/blog/arc-parity/

[All posts](https://myarc.dev/blog/)

# Parity with Arc while there's still time

December 06, 2026

[Mauricio Wolff](https://github.com/bitbonsai)3 min read

[Arc shuts down on December 22](https://arc.net/). I opened both browsers side by side while I still could and went through all six Settings tabs. Here's what made it into myArc v2026.12.05 and what's still missing.

## General

In General, you can turn automatic updates on or off, ask for a warning before quitting, or jump straight to Profile Settings. myArc keeps your workspace on your computer and doesn't sync it between devices.

[![The General tab of myArc Settings in dark mode, with Automatically update myArc switched on, Warn before quitting switched off and a Profile Settings button](https://myarc.dev/blog/arc-parity/general.ea1ec321e256.webp)](https://myarc.dev/blog/arc-parity/general.ea1ec321e256.webp)

General, with automatic updates on.

## Profiles

Each Profile now has its own search engine, search suggestions, Auto Archive timer and download folder. The list on the left shows how many Spaces share each Profile. Click the pencil below it to change the selected Profile's name or icon.

Under Your Data and Settings, myArc opens Chromium's own controls for privacy, passwords, credit cards, notifications and clearing browsing data. Those controls apply to the Profile you selected.

[![The Profiles tab listing one Profile used by 3 Spaces, beside cards for search engine, Archive tabs after 12 hours, Download location and five Your Data and Settings rows](https://myarc.dev/blog/arc-parity/profiles.432f4f829d4e.webp)](https://myarc.dev/blog/arc-parity/profiles.432f4f829d4e.webp)

One Profile shared by three Spaces, with its own search and archive settings.

## Links

Press `Option+Cmd+N` from any app to open a Little Arc window. In myArc, `Option+Cmd+Click` opens a link there and `Shift+Click` opens it in Peek. An idle Little Arc window moves to Archived Tabs after six hours by default. You can give it up to 30 days.

[![The Links tab with four Little Arc settings, two Peek switches and an Air Traffic Control button](https://myarc.dev/blog/arc-parity/links.b9525201a53c.webp)](https://myarc.dev/blog/arc-parity/links.b9525201a53c.webp)

Little Arc and Peek each get their own card.

Air Traffic Control lets you send links to a specific Space, even one in another Profile. For example, you can send links containing `github.com` to Work and links ending in `.pdf` to Little Arc. The match options are Contains, Starts with, Ends with and Equals. Any link that doesn't match a rule uses your default.

[![The Air Traffic Control sheet with four routes: figma.com and github.com open in a Space named Work, news.ycombinator.com in Reading and .pdf links in Little Arc, with Little Arc as the default](https://myarc.dev/blog/arc-parity/air-traffic-control.b677dba7a5e1.webp)](https://myarc.dev/blog/arc-parity/air-traffic-control.b677dba7a5e1.webp)

Example routes for Figma, GitHub, Hacker News and PDFs.

## Search

To search YouTube from the command bar, type `yt`, press `Tab`, then enter your search. You can start with the site's name instead of its shortcut. The color around the bar tells you which site's search you're using.

[![The myArc command bar in Site Search mode with a red YouTube chip before the search field and a soft red glow around the bar](https://myarc.dev/blog/arc-parity/site-search-glow.f953268891f0.webp)](https://myarc.dev/blog/arc-parity/site-search-glow.f953268891f0.webp)

`yt`, then `Tab`. The glow fades in under a second.

myArc ships with YouTube, Amazon, Wikipedia, GitHub, Spotify and a few more. Add your own with any URL that has `%s` where the query goes.

[![The Search tab with a Site Search list including YouTube, Amazon, Wikipedia and GitHub, and a form editing YouTube's name, the shortcut yt, its URL and a row of color dots](https://myarc.dev/blog/arc-parity/search.428a374cd721.webp)](https://myarc.dev/blog/arc-parity/search.428a374cd721.webp)

If YouTube is in your history, `you` followed by `Tab` works too.

## Shortcuts

You can remap 84 commands. Click a shortcut and press the new keys. Use `Backspace` to clear it or `Esc` to cancel. If two commands use the same keys, Settings shows both. Changes show up in the menu bar right away, and Reset All Shortcuts restores the defaults.

[![The Shortcuts tab with a search field above a list of commands such as Add Split View, Archive Tab and Clear Unpinned Tabs, each with its key combination, and a Reset All Shortcuts button](https://myarc.dev/blog/arc-parity/shortcuts.356c53a58f49.webp)](https://myarc.dev/blog/arc-parity/shortcuts.356c53a58f49.webp)

Commands with no shortcut show three dashes until you give them one.

You still can't choose who gets the keypress when a website and myArc use the same shortcut.

## Advanced

You can turn off Boosts across all sites without deleting them.

Export Data still saves bookmarks as HTML for other browsers. It can also write `myArc Backup.json`, a single file with the Spaces, Boosts and feeds from every Profile. The backup leaves out passwords and cookies.

Import from Another Browser is planned for the next build. It brings over bookmarks, history and passwords from Chrome, Safari or Firefox.

[![The Advanced tab with Import from Arc, Import from Another Browser and Export Data rows, an Enable Boosts on websites you visit switch that is on, and an Allow agents to control myArc switch that is off](https://myarc.dev/blog/arc-parity/advanced.337c85c4c2ee.webp)](https://myarc.dev/blog/arc-parity/advanced.337c85c4c2ee.webp)

Both imports sit above Export Data.

## Bring over your Arc setup

If you're still using Arc, [download myArc](https://myarc.dev/download/) and choose Import from Arc to bring over your Spaces, folders, pins and Favorites. If you already have myArc, choose **myArc → Check for Updates…**.
