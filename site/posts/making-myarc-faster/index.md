---
title: "I threw Gemini 4 Neon at myArc overnight. It came back 50% faster."
summary: "Inspired by Theo Browne, I gave Gemini 4 Neon a one-line prompt before bed: fix a few Chromium 159 crashes and make myArc faster. I thought it was fast enough already. I was wrong."
date: 2026-12-11
draft: true
typora-copy-images-to: ./
---

I thought myArc was fast enough.

Daily browsing felt responsive, nothing was lagging, and performance was not on my list for this week. The only real itch after moving to Chromium 159 was a handful of crashes I wanted to track down.

Then I watched [Theo Browne](https://www.youtube.com/@theo) talk about Gemini 4 Neon and suggest throwing it at performance gains. Before going to bed, I opened a fresh session, gave Neon a basic prompt (fix the crashes, make myArc 50% faster, I want the fastest Chromium browser out there), added a quick note about RSS subscriptions feeling slow with no loading feedback, and went to sleep.

I expected a crash fix or two and maybe a minor speedup. Instead, I woke up to a build that is up to 54% faster.

## One build flag, two hidden costs

The biggest surprise was a single line sitting in `browser/args-release.gn` since the earliest release builds:

```gn
is_official_build = false
```

In Chromium 159, that one setting does two expensive things at once.

First, non-official builds treat Chromium's future-milestone warnings (`base::NotFatalUntil::M163`) as fatal aborts. Paired with a close-button visibility mismatch on frosted modal sheets, that explained the crashes I had been seeing.

Second, `is_official_build = false` disables the compiler pipeline that gives Chrome its speed: ThinLTO, Chromium Profile-Guided Optimization, and V8 builtins PGO. Release builds were also keeping PartitionAlloc dangling-pointer checks on in shipped binaries, paying a runtime cost on every `raw_ptr` teardown.

Neon pulled the real Crashpad dumps from disk, traced both issues back to `args-release.gn` and `glass_mac.mm`, downloaded Chromium 159's `mac-arm` and Linux PGO profiles plus V8's builtins PGO profiles, and rebuilt the release binary overnight.

## Hot paths in myArc's own code

Compiler flags were only half the gain. Profiling a 1,000-tab workspace turned up three places where myArc itself was wasting time on the UI thread:

- `SidebarView::SetModel` populated off-screen Library cards across every Space on each refresh, even when the Library was closed, and resolved tab presentations twice per row.
- `EncodeWorkspaceMetadata` built roughly 1,000 heap-allocated JSON dictionaries on every Space switch instead of writing straight into a pre-sized string buffer.
- `FeedsService` already fetched subscribed RSS feeds in the background to count unread posts, then threw the downloaded body away. Clicking a subscription started a cold network request while the old page stayed frozen on screen.

Now `FeedsService` caches fetched feeds in memory (bounded to 64 feeds / 32 MiB) so subscribed feeds open immediately from cache, refresh quietly in the background when older than 60 seconds, and show a native spinner in the sidebar whenever a page or cold feed is loading.

## Before and after

Measured head-to-head on an Apple M5 Pro (macOS 26.7.3), comparing `v2026.12.10.3` against `v2026.12.11`:

| Workload | `v2026.12.10.3` | `v2026.12.11` | Change |
| --- | ---: | ---: | ---: |
| Blink DOM + CSS style/layout | 149.40 ms | 87.20 ms | 1.71× faster (−41.6%) |
| Combined DOM + JS benchmark | 182.00 ms | 119.50 ms | 1.52× faster (−34.3%) |
| Warm launch + first page render | 1,418.1 ms | 990.9 ms | 1.43× faster (−30.1%) |
| `CrBrowserMain` UI tasks p95 (1,000 tabs) | 45.80 ms | 21.18 ms | 2.16× faster (−53.8%) |
| Workspace save p50 / p95 (1,000 items) | 2.37 / 2.68 ms | 1.29 / 1.53 ms | 1.84× faster (−45.6%) |
| Command bar open p95 (1,000 tabs) | 138.6 ms | 102.1 ms | 1.36× faster (−26.3%) |

The signed macOS DMG also dropped by 1 MB compared to `v2026.12.10.3`.

## The sky is the limit

All of that started from a two-sentence prompt before bed.

Neon read local crash dumps, tracked down a build flag and a Views layout bug, pulled the PGO profiles, optimized C++ hot paths, benchmarked before and after, packaged the signed macOS release, and kicked off the Linux builds on `bb8`. For a solo project maintaining a Chromium fork, that changes what is realistic to ship in a week.

myArc was already my daily browser. With `v2026.12.11`, it is faster across the board, steadier on Chromium 159, and opens RSS feeds without stalling. Give it a try.

## New to myArc?

Download [`v2026.12.11`](https://github.com/bitbonsai/myarc/releases/tag/v2026.12.11) at [myarc.dev](https://myarc.dev) or run `brew install --cask bitbonsai/tap/myarc` on macOS.

### Already using it?

Open **myArc → Check for Updates...** on macOS, or grab the latest Linux package from [GitHub Releases](https://github.com/bitbonsai/myarc/releases).
