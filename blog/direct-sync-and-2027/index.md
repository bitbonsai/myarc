HTML: https://myarc.dev/blog/direct-sync-and-2027/

[All posts](https://myarc.dev/blog/)

# Sync Mac \+ Linux with no account, hello 2027!

December 31, 2026

[Mauricio Wolff](https://github.com/bitbonsai)4 min read

Happy New Year!

[Arc stopped working on December 22](https://myarc.dev/blog/long-live-arc/). **myArc** was already my default browser, and now even more than before. Before 2026 wraps up, **myArc** 1.2 is out, and we just crossed 950 downloads on GitHub (almost 1,000, though I have no idea how many of you are still using it since nothing in the browser tracks that).

## Profiles and Spaces, synced with no account

On my Mac I could already sync my Spaces through iCloud Drive. That didn't help much when I sat down at my Linux laptop and wanted a tab I had pinned on the Mac.

Having to sign up to use a browser was one of the things that annoyed me about Arc, and I didn't want that back. Imagine me asking you to create a **myArc** account just to reach your own tabs. Big nope. 🙅‍♂️

So **myArc** 1.2.3 ships **Direct Sync**, built on [iroh](https://iroh.computer/). Your whole sidebar (Profiles, Spaces, tabs, and settings, in the exact order you arranged them) stays in sync across your Mac and Linux machines over end-to-end encrypted peer-to-peer connections, with no myArc server and no account.

[![Direct Sync in Settings > General showing MacBook Pro as Main and ThinkPad X1 synced](https://myarc.dev/blog/direct-sync-and-2027/direct-sync.1f50f7111554.webp)](https://myarc.dev/blog/direct-sync-and-2027/direct-sync.1f50f7111554.webp)

Direct Sync in Settings \> General, with MacBook Pro as Main and ThinkPad X1 paired.

Pairing works like Bluetooth:

1. Turn on **Direct Sync** under `Settings > General` on both computers.
2. On the computer you want as your **Main** device, find the other one under **Nearby** and click **Pair**. (If you're on different networks, click **With code** and type the 6-character rotating code like `A7K 9P2`.)
3. Confirm the 6-digit code matches on both screens.

Whichever computer starts pairing is the **Main** one. The other backs up what it had, mirrors your setup 1:1, and from then on both stay in sync in seconds.

If I have an Air Traffic Control rule to open GitHub links in a specific Space, that syncs too.

Things that belong to the machine itself (logins, history, and extensions) stay local. See [Your data](https://myarc.dev/docs/your-data/#direct-sync) for the full list.

## Linux TLC: Omarchy and frosted glass

I loved the attention to detail in Arc, and that inspires me to do the same in **myArc**.

On [Omarchy](https://omarchy.org), setting **myArc** as your default browser works right from onboarding or `Settings > General`, matching `omarchy-default-browser` so your shortcut and links open straight there.

On Hyprland, the Command Bar, sidebar popovers, Boost Editor, Feed Popover, and right-click menus now render inside the browser window with real frosted glass blur over the page behind them, matching the native feel on Mac.

[![The frosted glass Command Bar in myArc on Omarchy and Hyprland](https://myarc.dev/blog/direct-sync-and-2027/omarchy-command-bar.1574c59576ab.webp)](https://myarc.dev/blog/direct-sync-and-2027/omarchy-command-bar.1574c59576ab.webp)

The frosted glass Command Bar in myArc on Omarchy and Hyprland.

## Live Folders and DRM

If you follow blogs or news over RSS, you can subscribe to any feed and expand it right inside the sidebar like a normal folder. Its latest posts show up as clickable rows with unread dots, and the list refreshes on its own in the background.

On the Mac, Netflix, Spotify Web Player, and Disney\+ now play right in the tab via macOS WebKit and FairPlay (with opt-in Widevine on Linux `x86_64`).

## One more thing for 2027: Bloodscape

Building **myArc** taught me **so much** about Chromium and its limits. It's a huge codebase, built for Chrome first, and it's very hard to change, move away from, or strip things out.

Parts of it still feel bloated or slow, and you can't get the same attention to detail when dozens of teams are pulling the engine in different directions.

Then [Blood Browser](https://bloodbrowser.context.dev/) came out, a headless browser written in [Blood](https://blood-lang.org/). I took it as a base and wondered if it would be possible to build the full thing:

> a real desktop browser with sidebar, Spaces, Profiles, and an MCP server for agents, without carrying Chromium's weight. All the good things of myArc without Chromium legacy. And voila!

[![](bloodscape-poster.0540cff8b23d.webp)](bloodscape.509103f956f6.mp4)

Bloodscape onboarding and live browser demo.

Remember Netscape Navigator? I miss the days when the web felt a little freer, before Communicator came along and ruined it. That's where **Bloodscape** gets its name. Go take a look at [bloodscape.org](https://bloodscape.org).

## What about myarc and bloodscape?

Both browsers live side by side now. **myArc** is the Chromium reference: latest Chromium, full extensions, and less than half Chrome's memory at 10 tabs in [our benchmarks](https://myarc.dev/benchmarks/) (218 MiB vs 536 MiB, at 0.2% idle CPU). **Bloodscape** is where I push what a browser can be without Chromium underneath: 34.8 MB on disk instead of Chrome's 793 MB, and ready for an agent in 12 ms.

If you haven't tried **myArc** 1.2.3 yet, [grab it here](https://myarc.dev/download/) and [open an issue](https://github.com/bitbonsai/myarc/issues) for anything that gets in your way.

Have a great 2027! 🎉

Launch fireworks
