HTML: https://myarc.dev/blog/faster-with-neon/

[All posts](https://myarc.dev/blog/)

# I threw Neon at myArc. It's 50% faster now.

December 11, 2026

[Mauricio Wolff](https://github.com/bitbonsai)5 min read

> "ive had some crashes in the new version, also rss subscriptions feel slow. and would like to ask you to fix that as well as improve perfirmance by 50%. i want the best and fastest browser based on chromium of all time."

That was the lazy prompt I typed into [Gemini 4 Neon](https://blog.google/innovation-and-ai/models-and-research/gemini-models/introducing-gemini-4-neon/) right before going to bed, typos, jokes and all. I could have added "make no mistakes" as well at the end. Fat fingers on [Rex](https://superlogical.com/rex) on my phone, don't judge me 😅

Just to remind you, I've never thought about building a browser until now, and it [started more as a challenge](https://myarc.dev/blog/building-in-public/) to [my agent engineering limits](https://mauriciowolff.com/blog/rex-coordinator) and my wish to keep a really novel UX/UI alive after [Arc's sunsetting](https://arc.net/).

So now I am building a real Chromium browser. And a good one, might I humbly add. MyArc is already fast, and performance was not on my list this week. After [moving to Chromium 159](https://myarc.dev/blog/shipping-chromium-159/), I only wanted to fix a few update dialog crashes and check what I could do to load Hackernews RSS faster.

Then I watched Theo Browne [talk about Gemini 4 Neon](https://www.youtube.com/watch?v=fpjDwg-1ATA) and suggest **throwing it at performance gains** kinda YOLO. That's the reason I added "improve performance by 50%", half jokingly. Then I hit send and went to sleep.

## Expectations low, and a nice surprise

I expected the dialog crash fix, some improvement in RSS and **maybe** a little performance gain.

But when I woke up, the crashes were gone, RSS was fixed and the release build was up to 54% faster across rendering, launch, and the 1k-tab UI benchmarks that I asked it to do a couple days ago.

[![Close-up of a dark titanium iPhone on a wooden bedside table in early morning light, showing a 7:02 AM alarm screen with rumpled sunlit sheets in the background.](https://myarc.dev/blog/faster-with-neon/morning-alarm.bb7fa9bd801f.webp)](https://myarc.dev/blog/faster-with-neon/morning-alarm.bb7fa9bd801f.webp)

7:02 AM, waking up to a faster browser.

## One build flag I didn't know existed

The biggest find was a single line sitting in `browser/args-release.gn`:

```
is_official_build = false
```

With that, Chromium 159 crashes on warnings that official builds are fine with, so a minor modal bug takes down the whole browser (which is what was happening with session restore). It also turned off `ThinLTO` and `PGO` across Chromium and V8, that I had to ask what the hell that was because I never heard before.

Neon read my local crash dumps, fixed the modal bug, turned on official PGO and ThinLTO builds, and added `-mcpu=apple-m1` for Apple Silicon.

It also profiled a 1k tab workspace and traced how RSS feeds loaded. This was a test that I asked it to do to push it to the limits and see what happened, can't say I didn't remember some colleagues tabs in Chrome...

Doing that it found few things that completely passed on previous reviews and builds:

1. Switching tabs or updating a tab title would rebuild the entire sidebar, including closed Library panels.
2. Workspace saves built a temporary JSON object per tab.
3. **And my favorite find**: myArc downloaded your RSS feeds to *count* unread posts, then threw them away 🤦‍♂️. first it cached as a json, then I asked it to put them in SQLite and open instantly.

## Before and after

[![Horizontal bar chart comparing myArc v2026.12.10.3 and v2026.12.11.1 across six benchmarks on Apple M5 Pro, showing 1.36x to 2.16x speedups.](https://myarc.dev/blog/faster-with-neon/benchmarks.627b6e5c9d9a.webp)](https://myarc.dev/blog/faster-with-neon/benchmarks.627b6e5c9d9a.webp)

Before and after on an Apple M5 Pro (macOS 26.7.3).

Full benchmark numbers

| Workload | `v2026.12.10.3` | `v2026.12.11.1` | Improvement |
| --- | --- | --- | --- |
| Blink DOM \+ CSS style/layout | 149.40 ms | 82.80 ms | 1.80× faster (−44.6%) |
| Combined DOM \+ JS benchmark | 182.00 ms | 114.10 ms | 1.60× faster (−37.3%) |
| Warm launch \+ first page render | 1,418.1 ms | 983.1 ms | 1.44× faster (−30.7%) |
| `CrBrowserMain` UI tasks p95 (1,000 tabs)\* | 45.80 ms | 21.18 ms | 2.16× faster (−53.8%) |
| Workspace save p50 / p95 (1,000 items)\* | 2.37 / 2.68 ms | 1.29 / 1.53 ms | 1.84× faster (−45.6%) |
| Command bar open p95 (1,000 tabs)\* | 138.6 ms | 102.1 ms | 1.36× faster (−26.3%) |

*\*1k-tab UI benchmarks measured on `v2026.12.11`, before the `-mcpu=apple-m1` rebuild.*

### Bonus: smaller installers

Installers got a bit smaller, not significantly, but less is more.

The macOS DMG shrank by 1 MB, and the Linux `aarch64` RPM dropped by 18 MB. Not bad.

Then I asked it to do a benchmark against Chrome 159 on clean profiles, to see how was it. Rendering and JS match, and myArc starts 20–30 ms faster (425–436 ms vs 456 ms). Ok, it's most likely noise, but still nice to see. 😅

## Waking up to a faster browser

**Honestly, it still feels a little surreal what this model can do.**

I went to bed after thumbing a lazy prompt on my phone, and woke up to a release up to twice as fast, with the crashes gone and my RSS feeds fixed.

I also learned about some build flags, and didn't think about running the 1k tabs as a stress test. Neon did that by digging through crash dumps and improved performance the asked 50%, in a few hours, without any glitches. While I slept.

**Building a Chromium browser alone still sounds crazy**, but now it's possible.

Now I wonder what would happen if I asked it to improve 80%... nah, kidding. After I saw the results I asked if there was more to squeeze, it said around 3% but that would change v8 and it would be maintenance hell. So I'm really happy the way it is now.

Onto the next fix/feature, Arc is sunsetting in 10 days.

## New to myArc?

Download [`v2026.12.11.2`](https://github.com/bitbonsai/myarc/releases/tag/v2026.12.11.2) at [myarc.dev](https://myarc.dev) or run `brew install --cask bitbonsai/tap/myarc` on macOS.

### Already using it?

Open **myArc → Check for Updates...** on macOS, or grab the latest Linux package from [GitHub Releases](https://github.com/bitbonsai/myarc/releases).
