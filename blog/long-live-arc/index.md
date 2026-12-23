HTML: https://myarc.dev/blog/long-live-arc/

[All posts](https://myarc.dev/blog/)

# The king is dead, long live the king

December 23, 2026

[Mauricio Wolff](https://github.com/bitbonsai)7 min read

[![The Arc farewell page at arc.net, with handwritten names around a white Arc logo and the words "Thank you for using Arc."](https://myarc.dev/blog/long-live-arc/arc-farewell.e810ad5dc31e.webp)](https://myarc.dev/blog/long-live-arc/arc-farewell.e810ad5dc31e.webp)

Arc's goodbye page at arc.net.

Arc stopped working on December 22\. Long live Arc.

I've used Arc since 2023\. The small animations, micro-interactions and general TLC made me admire it.

When I heard the news, my heart sank a bit, I have to admit. Then I looked into alternatives and tried a few. I was already using Dia for a while, but it was not the same thing. Nothing I tried had the same care and attention to detail I recognized in Arc.

Around the same time I was reading about [Artcraft's public engineering practices](https://github.com/storytold/photocraft/blob/main/AGENTS.md) with coding agents. It's amazing what a small group achieved, recreating the whole Adobe suite and more. I use FigCraft constantly and let me tell you, it's impressive.

So I asked myself the obvious question:

> What if I make an open, private-first version of Arc, with AI as an option, and focus on agentic flows?

That is how **myArc** started.

I think it's important to express my heartfelt **thank you** to Josh and the Arc team for focusing on the user experience and coming up with the UI patterns I don't think we would have come up with otherwise. **Arc was one of a kind**, and it influenced a lot of what came after. It will be missed. Or maybe not, because its legacy lives on.

## Why it is open

**myArc** is GPL-3.0. Anyone can read the code, fork it and ship a modified version, and a distributed fork has to publish its source too. I was super happy when the first issue came in, and it was fixed the next day.

Being open keeps it from ending up like Arc. Closed source meant that when the company moved on, users got stranded.

I also wanted to open a browser and start using it without an account or a subscription. In **myArc**, your Space data is JSON on disk next to your Chromium profile. Saved, shareable, simple. One Profile can have multiple Spaces.

History and workspace data stay on your machine, with no browsing analytics and **nothing** to track you with. Your Spaces, Favorites and pinned tabs can be exported and moved without asking anyone.

## How myArc compares

On Dec 18, 2026, **myArc** hit 1.0 for macOS and Linux. The iPadOS version is in beta on TestFlight, and Windows is coming soon.

Most Arc replacements pick one direction.

- Dia replaced the sidebar with a cloud AI chat and requires an account.
- Zen rebuilt the vertical sidebar on Firefox, which is worth it if you want Gecko and Firefox Add-ons.
- Ardia is very impressive, but its design makes different calls, such as tabs across the top and a fixed location bar. That is taste, not a flaw, but it feels different from what I was looking for.
- One thing I liked in Ardia: you can move the sidebar to the right, and the address bar follows it.

**myArc** is my attempt to keep Arc's taste: the custom sidebar, Spaces, pinned tabs, folders, Peek and Split View, with small improvements where they earn their place. I don't want to put in features because I can. **Attention to detail comes first**, and if a change loses the feel, it doesn't ship.

Some things from Arc were annoying. Nothing is perfect. Having to sign up to use a browser got old, and Easels were something I never understood. Boosts had potential, but they didn't seem to get the same attention to detail as the rest. And the sidebar editor was a bit too fancy, imho. I really tried to keep the ethos and improve on those. Accounts are a no-go, ever. Syncing is still possible, though, using your JSON file.

Some things I consider important are here too. RSS is something from the OG internet, native and super cool; I use splits to quickly read the stuff I care about. Agents matter to me as well. I already spend a good amount of time in AI harnesses, so why not give them access to my browser to do things fast without me clicking around?

Finally, Artcraft's workflow proved a bit too much for this endeavour. But the Rust core proved super valuable for being multiplatform from the beginning, and [cross-compiling to Windows](https://myarc.dev/blog/windows-in-a-day/) has been a nice adventure as well.

## Moving in is not that straightforward

Arc's export only worked while Arc did, so **myArc** reads `StorableSidebar.json` directly. The importer also covers Dia, Chrome, Safari, Firefox, Brave, Zen and HTML bookmarks. Importing from Dia isn't trivial either. I don't get why locking people in is so important. They're my favorites, pins, Spaces and profiles, aren't they? I found a way.

The importer previews the Profiles, Favorites, Spaces and pinned tabs it will add, and reports what it left out. Re-importing the same file adds nothing. To undo the last import, run `myarc import --undo`. Simple and easy.

[![myArc's unified Import from another browser picker showing detected browsers including Arc, Chrome, Safari, Dia, and HTML Bookmarks](https://myarc.dev/blog/long-live-arc/import-picker.c2642d82e45e.webp)](https://myarc.dev/blog/long-live-arc/import-picker.c2642d82e45e.webp)

Import from Arc, Chrome, Safari, Firefox, Brave, Zen, Dia, or any HTML bookmarks file.

## Speed and memory

This is one of the highest priorities. Nothing would bother me more than having a 1GB process doing nothing. On an M5 Pro, **myArc** cold launches in `412 ms`, ahead of Ardia at `434 ms`, Chrome at `474 ms`, Dia at `761 ms` and Zen at `842 ms`.

But the more interesting metric is that with one tab open, it uses `187.6 MiB`, against `324.3 MiB` for Chrome, `341.4 MiB` for Ardia and `1,218.8 MiB` for Zen. Idle CPU is `0.2%`, against `3.4%` for Dia and `31.4%` for Zen. Check [all benchmarks](https://myarc.dev/benchmarks).

[![Horizontal bar charts comparing cold launch and one-tab memory across myArc, Ardia, Chrome, Dia and Zen on an M5 Pro](https://myarc.dev/blog/long-live-arc/speed-memory.206c58c38918.webp)](https://myarc.dev/blog/long-live-arc/speed-memory.206c58c38918.webp)

Cold launch and one-tab memory on an M5 Pro. Lower is better.

Couple more nice touches regarding performance:

- Background startup and restored tabs stay dormant until clicked.
- Memory Saver defaults to 30 minutes.

Everything is open source, and the [benchmark scripts](https://github.com/bitbonsai/myarc/tree/main/tools/bench) are in the repository so you can rerun every number.

## What about DRM (digital rights management)

DRM is a pain. On a Mac, protected video plays in-tab through Apple FairPlay using a WebKit embed, like Ardia does, with a short "Playing with macOS WebKit" toast and a Back button. If WebKit can't be used, **myArc** offers Open in Safari.

On Linux x86\_64, Widevine is an opt-in toggle in `Settings > General`, off by default, with a note that it downloads Google's component and a status line saying Google's terms apply. Turning it on downloads Google's closed-source Widevine component and takes a restart. It can't be built from Chromium's code, especially with the ungoogled-chromium patches.

So it works, with trade-offs, and you stay informed.

## Agents with their own Profile/Space, or one shared tab

Dia has its own assistant in the middle of the browser and wants an account. I already have AI tools I use and pay for, so I'd rather let those drive the browser than add another tool to the mix.

**So myArc doesn't ship a built-in AI assistant.** Browser control stays off until you turn it on. Then coding agents such as Claude Code, Codex, Cursor or Pi connect through the `myarc` CLI or `myarc mcp` server and work in an Agent Space with its own Profile, cookies and storage.

The first time an agent connects, a card asks for permission. While it works, a blue dot shows on the bot icon, and the Stop button next to the Agent Space name cuts access right away.

[![myArc showing the frosted glass permission card asking to allow myarc 1.1.0 to control the isolated Agent Space, with Don't allow and Allow buttons](https://myarc.dev/blog/long-live-arc/agent-control.795dc01765cf.webp)](https://myarc.dev/blog/long-live-arc/agent-control.795dc01765cf.webp)

An agent asks before connecting to your isolated Agent Space.

If the agent needs a site you're signed in to, log in inside the Agent Space. It gets those cookies from the Agent Profile, and you can log out when you're done.

Or share one of your own tabs with the agent. It can read and click that tab while the sharing lasts, and clicking the bot badge on the tab row stops it at once. A shared tab doesn't move your logins or cookies into the Agent Profile.

## Keeping Arc's ideas going

> My way of honoring Arc is to keep its ideas going in open source.

I use **myArc** as my main browser every day, and that is still the fastest way to find what feels off. Feedback is still the best way.

The code is on [GitHub](https://github.com/bitbonsai/myarc), the [latest release](https://myarc.dev/download/) is ready for macOS and Linux, and [Bonsai Browser for iPadOS](https://myarc.dev/ipad/) is on TestFlight. Windows coming soon.

**Arc stopped working on December 22\. Long live Arc.**

I can't bring Arc back, but I can keep the care it put into the small details going, one release at a time.

If you used Arc too, let me know how we can make myArc even better, and our hearts a bit fuller.
