---
title: "I threw Gemini 4 Neon at myArc overnight. It came back 50% faster."
summary: "Inspired by Theo Browne, I gave Gemini 4 Neon a one-line prompt before bed: fix a few Chromium 159 crashes and make myArc faster. I thought it was fast enough already. I was wrong."
date: 2026-12-11
draft: true
---

I thought myArc was already fast enough.

Daily browsing felt snappy, there were no obvious bottlenecks bugging me, and performance wasn't even on my list for this week. The only real itch after jumping to Chromium 159 was a handful of crashes I wanted to clean up.

Then I watched [Theo Browne](https://www.youtube.com/@theo) talk about **Gemini 4 Neon** and how people should start throwing it at performance work. That stuck with me. So right before going to bed, I opened a fresh session, gave Neon a ridiculously basic prompt (fix the crashes, make myArc 50% faster, I want the fastest Chromium browser out there), added one quick note about RSS subscriptions feeling slow with no loading feedback, and went to sleep.

I was expecting maybe a small cleanup and a crash fix or two.

**I woke up to a browser that is up to 54% faster.**

## The one flag hiding in plain sight

Without going too deep into the weeds, the biggest surprise was a single line sitting in `browser/args-release.gn` since our earliest builds:

```gn
is_official_build = false
```

That one flag was hurting twice.

First, in Chromium 159, non-official builds turn future-milestone warnings into hard crashes. Combined with a small close-button bug on frosted modal dialogs, that explained the crashes I had been hitting.

Second, `is_official_build = false` had been silently turning off the exact compiler pipeline that makes Chrome fast: **ThinLTO**, **Chromium Profile-Guided Optimization**, and **V8 builtins PGO**. On top of that, release builds were still carrying PartitionAlloc dangling-pointer checks on every pointer teardown.

Neon caught all of it from the local Crashpad dumps and `args-release.gn`, pulled Chromium 159's official `mac-arm` and Linux PGO profiles plus V8's builtins PGO profiles, and rebuilt the whole thing while I slept.

## And then it kept going

On top of the compiler wins, Neon profiled a 1,000-tab workspace and trimmed a few hot paths in myArc's own code:

- **Sidebar refreshes** were doing work for off-screen Library cards on every update and looking up tab presentations twice.
- **Workspace saves** were building thousands of heap-allocated JSON dictionaries on every Space switch instead of streaming straight to a buffer.
- **RSS subscriptions** were already being fetched in the background by `FeedsService`, which parsed unread counts and then threw the downloaded feed away. Now myArc caches those feeds in memory so clicking a subscription opens immediately, quietly refreshes in the background when stale, and shows a native spinner in the sidebar whenever a page or cold feed is actually loading.

## The numbers

Measured head-to-head on my Apple M5 Pro (macOS 26.7.3), comparing yesterday's `v2026.12.10.3` against `v2026.12.11`:

| Workload | `v2026.12.10.3` | `v2026.12.11` | Improvement |
| --- | ---: | ---: | ---: |
| Blink DOM + CSS style/layout | 149.40 ms | **87.20 ms** | **1.71× faster (−41.6%)** |
| Combined DOM + JS benchmark | 182.00 ms | **119.50 ms** | **1.52× faster (−34.3%)** |
| Warm launch + first page render | 1,418.1 ms | **990.9 ms** | **1.43× faster (−30.1%)** |
| `CrBrowserMain` UI tasks p95 (1,000 tabs) | 45.80 ms | **21.18 ms** | **2.16× faster (−53.8%)** |
| Workspace save p50 / p95 (1,000 items) | 2.37 / 2.68 ms | **1.29 / 1.53 ms** | **1.84× faster (−45.6%)** |
| Command bar open p95 (1,000 tabs) | 138.6 ms | **102.1 ms** | **1.36× faster (−26.3%)** |

The signed macOS DMG even came out a megabyte smaller than yesterday's build.

## The sky is the limit

That was one lazy, two-sentence prompt before bed.

Seeing Neon pull real crash dumps off disk, trace them to a build flag and a Views layout invariant, pull the right PGO profiles, optimize C++ hot paths, benchmark before and after, cut the macOS release, and kick off the Linux builds on `bb8`... honestly, it changes how you think about what a solo developer can ship.

myArc was already my daily driver before last night. Today it is noticeably snappier, steadier on Chromium 159, and opens RSS feeds without making you stare at a frozen tab. If you have been curious about it, `v2026.12.11` is a great build to take for a spin.

## New to myArc?

Download [`v2026.12.11`](https://github.com/bitbonsai/myarc/releases/tag/v2026.12.11) at [myarc.dev](https://myarc.dev) or run `brew install --cask bitbonsai/tap/myarc` on macOS.

### Already using it?

Open **myArc → Check for Updates...** on macOS, or grab the latest Linux package from [GitHub Releases](https://github.com/bitbonsai/myarc/releases).
