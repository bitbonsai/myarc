HTML: https://myarc.dev/blog/agents-and-rss/

[All posts](https://myarc.dev/blog/)

# Agents in the browser, and RSS

November 28, 2026

[Mauricio Wolff](https://github.com/bitbonsai)5 min read

This morning I asked an agent to use the `myarc` CLI to open my blog, click into the latest post, and save a screenshot to Downloads. It worked, just slowly enough that I got annoyed watching it.

So I timed it. Turns out Chromium wasn't the slow part at all. `myarc tabs` took 50 ms, and taking a 1250x929 PNG screenshot of a background Agent Space tab took 60 ms. The delay was everything the agent had to do around the CLI: `open` returned while the page was still loading, `click` dumped 12.7 KB of full page prose instead of just the interactive refs, and there was no `myarc screenshot <path>` command, so the agent had to pipe base64 JSON through Python. Every missing shortcut cost another full LLM round-trip.

## Agents in the browser you already use

Most browser automation tools spin up a separate, blank headless Chromium. That's fine for CI, and annoying for real work.

The moment you need an agent to check something behind a login or test a local app with your extensions running, headless gets in the way. You end up copying cookies around, hitting auth walls, or guessing what's on screen from a terminal log.

With `myarc`, the agent works inside the browser you're already using, in its own isolated **Agent Space**. You can log in to a site normally and let the agent take over from there. Want to watch what it's doing? Click the bot icon in the sidebar footer and see the page live. Rather not watch? Leave it running in the background while you stay in your own Space, completely out of its reach. And if it starts doing something you didn't ask for, hit **Stop** and cut access on the spot.

[![myArc sidebar showing the filled robot icon for the Agent Space in the Space header and sidebar footer](https://myarc.dev/blog/agents-and-rss/agent-space-icon.94f9834f5979.webp)](https://myarc.dev/blog/agents-and-rss/agent-space-icon.94f9834f5979.webp)

Click the bot icon in the sidebar footer to watch what an agent is doing live, or stay in your own Space.

[![Agent Space header with the Stop button active beside an open agent tab](https://myarc.dev/blog/agents-and-rss/agent-space-stop.f7ac8431e496.webp)](https://myarc.dev/blog/agents-and-rss/agent-space-stop.f7ac8431e496.webp)

When an agent is connected, Stop sits at the top of the Agent Space to cut access on the spot.

In build `2026.11.28.1`, the CLI catches up to `agent-browser` on the day-to-day commands:

```
myarc open -i https://mauriciowolff.com   # waits for load, prints compact refs
myarc click -i @e1                        # -i works on actions, not just snapshot
myarc scroll down [@e4]                   # up, down, left, right, top, bottom
myarc wait [10000]                        # defaults to 10s
myarc screenshot ~/Downloads/post.png     # writes PNG/JPEG straight to disk
```

Re-running that same 5-step journey (`open -i`, `click -i`, `click -i`, `screenshot`, `close`) took **1.12 seconds** total. The `/blog` outline dropped from 12.7 KB to 5.9 KB, and the post outline went from roughly 4.5 KB down to 927 bytes.

## No separate skill to maintain

Shipping a separate skill file for `myarc` felt backwards once the CLI was working. External skill files go stale the moment you change a flag, and coding agents often run in sandboxes that can't fetch docs from GitHub anyway.

So the agent guide now lives inside the `myarc` binary itself:

```
myarc skill
```

`myarc --help` points agents straight to it. It works offline inside a sandbox and always matches the build on disk. If you want your agents to reach for `myarc` automatically instead of `agent-browser`, one line in your global `AGENTS.md` or `CLAUDE.md` is enough:

```
Use `myarc` for browser tasks; run `myarc skill` first.
```

## RSS without another app, extension, or account

I still read a lot of personal blogs, and every few months I try to get back into RSS. Every time, the same thing stops me: picking an RSS app, installing an extension, or signing up for a sync service, and then forgetting to open that separate app two weeks later.

Having RSS built into the browser fixes that. Nothing extra to install, and no outside service to depend on. Open an RSS feed in a normal Chromium browser and you get a wall of raw XML; open the same feed in myArc and you get a reader you can actually use.

[![Raw unformatted XML shown when opening mauriciowolff.com/rss.xml in stock Chromium](https://myarc.dev/blog/agents-and-rss/chrome-raw-rss.167ac39b99e0.webp)](https://myarc.dev/blog/agents-and-rss/chrome-raw-rss.167ac39b99e0.webp)

Opening `mauriciowolff.com/rss.xml` in regular Chromium just dumps raw XML.

[![myArc rendering the same mauriciowolff.com/rss.xml feed in the built-in reader with a Subscribe button, post filter, and RSS sidebar folder](https://myarc.dev/blog/agents-and-rss/myarc-rss-reader.eb67d8a41897.webp)](https://myarc.dev/blog/agents-and-rss/myarc-rss-reader.eb67d8a41897.webp)

The same feed in myArc: readable posts, filter box, Subscribe button, and an RSS folder in the sidebar.

When a site advertises an RSS, Atom, or JSON feed, myArc shows a feed icon right inside the address bar. One click subscribes and drops it into your Space's **RSS** folder, which shows an unread dot when something new arrives and per-feed unread counters when you open it. Clicking a feed opens its articles in the built-in reader, with a toggle to put the original page beside it in Split View when you want the real layout. Right-clicking marks a feed or the whole RSS folder as read, or unsubscribes right from the sidebar.

[![myArc showing mauriciowolff.com/blog with the RSS feed icon inside the URL pill and the RSS folder open in the sidebar](https://myarc.dev/blog/agents-and-rss/myarc-rss-discovery.4ff5519ccd90.webp)](https://myarc.dev/blog/agents-and-rss/myarc-rss-discovery.4ff5519ccd90.webp)

When a page advertises a feed, the RSS icon shows up right inside the URL pill.

## Also in this week's builds

A few other things landed since the [Boosts post](https://myarc.dev/blog/boosts/). Folders now nest up to 9 levels deep across the sidebar and Arc import/export, modal dialogs and popovers share the same dark frosted glass and red close dot, and Split View animates open and closed.

On macOS, 1Password Touch ID now works out of the box via Chrome/Arc/Chromium native messaging fallback, and you can install or update via Homebrew (`brew install --cask bitbonsai/tap/myarc`).

Build `2026.11.28.1` is live on the [download page](https://myarc.dev/download/), on Homebrew, and via **myArc → Check for Updates…**.
