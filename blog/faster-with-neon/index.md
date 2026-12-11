HTML: https://myarc.dev/blog/faster-with-neon/

[All posts](https://myarc.dev/blog/)

# I threw Neon at myArc. It's 50% faster now.

December 11, 2026

[Mauricio Wolff](https://github.com/bitbonsai)4 min read

> "ive had some crashes in the new version, also rss subscriptions feel slow. and would like to ask you to fix that as well as improve perfirmance by 50%. i want the best and fastest browser based on chromium of all time."

That was the entire prompt I typed into [Gemini 4 Neon](https://blog.google/innovation-and-ai/models-and-research/gemini-models/introducing-gemini-4-neon/) right before going to bed, typos and all. Fat fingers on [Rex](https://superlogical.com/rex) on my phone, don't judge me 😅

I am a design engineer building a real Chromium browser. Compilers, ThinLTO, and C\+\+ layout engines are usually the job of a dedicated browser team, not someone who had never touched a C\+\+ compiler pipeline before this.

Coding agents are the only reason I can do this solo. I wrote about [orchestrating them in Rex](https://mauriciowolff.com/blog/rex-coordinator), which lets me focus on product and design while agents handle the deep Chromium plumbing.

myArc is already fast. Daily browsing felt snappy, and performance was not on my list this week. After [moving to Chromium 159](https://myarc.dev/blog/shipping-chromium-159/), I only wanted to fix a few crashes.

Then I watched Theo Browne [talk about Gemini 4 Neon](https://www.youtube.com/watch?v=fpjDwg-1ATA) and suggest throwing it at performance gains. So I hit send and went to sleep.

I expected a crash fix or two. By morning, the crashes were gone and the release build was 26% to 54% faster across rendering, launch, and 1,000-tab UI benchmarks.

[![Close-up of a dark titanium iPhone on a wooden bedside table in early morning light, showing a 7:02 AM alarm screen with rumpled sunlit sheets in the background.](https://myarc.dev/blog/faster-with-neon/morning-alarm.bb7fa9bd801f.webp)](https://myarc.dev/blog/faster-with-neon/morning-alarm.bb7fa9bd801f.webp)

7:02 AM, waking up to a faster browser.

## One build flag, two hidden costs

The biggest find was a single line sitting in `browser/args-release.gn` since the earliest release builds:

```
is_official_build = false
```

With `is_official_build = false`, Chromium 159 aborts on warnings that official builds ignore, so a minor modal bug took down the whole browser. It also turned off ThinLTO and PGO across Chromium and V8, and left debug pointer checks running in every release.

Neon read my local crash dumps, fixed the modal bug, turned on official PGO and ThinLTO builds, and added `-mcpu=apple-m1` for Apple Silicon.

## What was slow in myArc's own code

Neon also profiled a 1,000-tab workspace and traced how RSS feeds loaded.

1. Switching tabs or updating a title used to rebuild the entire sidebar, including closed Library panels. Now it updates rows in place.
2. Workspace saves built a temporary JSON object per tab. Streaming it directly cut save time nearly in half.
3. **And my favorite find**: myArc downloaded your RSS feeds to *count* unread posts, then threw them away. Now it caches them in SQLite so they open right away.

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

*\*1,000-tab UI benchmarks measured on `v2026.12.11`, before the `-mcpu=apple-m1` rebuild.*

The signed macOS DMG also shrank by 1 MB, and the Linux `aarch64` RPM dropped by 18 MB.

Against Chrome 159 on clean profiles, rendering and JS match, and myArc starts 20–30 ms faster (425–436 ms vs 456 ms). Probably within noise, still good to see. 😅

## Waking up to a faster browser

**Honestly, it still feels a little surreal.**

I went to bed with a typo-ridden prompt on my phone and woke up to a release up to twice as fast, with the crashes gone and my RSS feeds opening right away.

I had no idea about that build flag, and for sure I'd never spend my week profiling 1,000 tabs in C\+\+.

**An agent dig through crash dumps and fix a compiler pipeline while I slept was unimaginable weeks ago.**

Building a Chromium browser alone still sounds crazy, just a little less crazy than it did yesterday.

## New to myArc?

Download [`v2026.12.11.2`](https://github.com/bitbonsai/myarc/releases/tag/v2026.12.11.2) at [myarc.dev](https://myarc.dev) or run `brew install --cask bitbonsai/tap/myarc` on macOS.

### Already using it?

Open **myArc → Check for Updates...** on macOS, or grab the latest Linux package from [GitHub Releases](https://github.com/bitbonsai/myarc/releases).
