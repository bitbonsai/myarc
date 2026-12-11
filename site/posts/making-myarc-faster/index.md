---
title: "Making myArc faster, and fixing the Chromium 159 modal crash"
summary: "Switching myArc releases to official Chromium builds with ThinLTO and PGO, cutting 1,000-tab UI latency in half, and making RSS subscriptions open from the background cache."
date: 2026-12-11
draft: true
---

Right after moving myArc to Chromium 159, a handful of crashes showed up in daily use on `v2026.12.10.3`. Digging through the local Crashpad dumps turned up one real bug in our macOS glass code and one build flag that had been slowing every release down for months.

## One build flag, two problems

Until `v2026.12.11`, `browser/args-release.gn` shipped with `is_official_build = false` and `enable_dangling_raw_ptr_checks = true`.

In Chromium 159, `base/check.cc` treats `base::NotFatalUntil::M163` and `DUMP_WILL_BE_CHECK` as `LOGGING_FATAL` whenever `OFFICIAL_BUILD` is not defined. That is deliberate for internal test builds, where Chromium wants to catch invariant violations early. In a browser people actually use, it turns future-milestone warnings into hard `SIGABRT` crashes.

The same flag also turned off three major compiler optimizations:

- **ThinLTO** (`use_thin_lto`)
- **Chromium Profile-Guided Optimization** (`chrome_pgo_phase = 2`, using Chromium's `mac-arm` and `linux` `.profdata` profiles)
- **V8 builtins PGO** (optimizing V8's embedded JavaScript builtins in `mksnapshot`)

Keeping `enable_dangling_raw_ptr_checks = true` in shipped releases also added PartitionAlloc dangling-pointer bookkeeping on every `raw_ptr` destruction. Dangling-pointer checks belong in dev and hooks builds, not in the binary people browse with.

## The modal glass sheet crash

Turning on official builds was not enough on its own. The crash in `v2026.12.10.3` was a real invariant bug in `browser/foundation/glass_mac.mm`:

```text
FATAL:ui/views/bubble/bubble_frame_view.cc:623
Check failed: button_area_rect.size() == GetButtonAreaSize() (0x0 vs. 36x22).
```

When `ApplyBubbleGlass` adds macOS's red close dot to a frosted sheet dialog, it hid Chromium's own close button with `frame->close_button()->SetVisible(false)` without updating `WidgetDelegate::SetShowCloseButton(false)`. On the next layout pass, `BubbleFrameView::Layout` skipped the hidden button (`0x0`), while `GetButtonAreaSize()` still asked the delegate whether the close button should be shown (`36x22`).

Calling `delegate->SetShowCloseButton(false)` followed by `frame->ResetWindowControls()` keeps both sides in sync.

## Cutting sidebar and workspace overhead

While profiling a 1,000-item workspace (10 Spaces, 100 items each), three hot paths stood out in myArc's own C++ code:

1. **Off-screen Library work on every refresh.** `SidebarView::SetModel` populated `library_spaces_` by calling `Present(pin)` across every Space's pinned tabs (592 times in the 1,000-tab benchmark) even when the Library panel was closed. It now builds `library_spaces_` lazily only when the Library is open.
2. **Duplicate item presentation.** `SetModel` called `Present(item)` once to diff against the previous model, then `MakeItem` and `MakeFolder` called `Present(item)` again for every row. Caching the pass's `ItemPresentation` map cuts those lookups in half.
3. **Heap-heavy workspace saves.** `EncodeWorkspaceMetadata` built a `base::DictValue` tree of roughly 1,000 nested dictionaries and serialized it with `base::WriteJson` on every Space switch. Writing JSON directly into a single pre-reserved `std::string` buffer produces the same schema while dropping 1,000-item save latency from 2.37 ms to 1.29 ms median.

## Instant RSS opens and loading feedback

Perceived performance matters just as much as benchmark numbers. Clicking an RSS subscription in the sidebar used to feel dead for a second or two, even though `FeedsService` had already fetched the feed in the background.

`FeedsService` was polling every subscription, parsing unread counts, and throwing the response body away. Clicking the subscription then started a cold network request, while `FeedViewerURLLoaderThrottle` deferred navigation until the entire response finished downloading. Meanwhile, the sidebar only appended `" (loading)"` to the end of the title, where ellipsis cut it off.

In `v2026.12.11`:

- `FeedsService` keeps a bounded in-memory cache of fetched feed bodies (up to 64 feeds / 32 MiB) and starts its initial poll 3 seconds after launch instead of 15.
- A `URLLoaderRequestInterceptor` serves subscribed feeds straight from that cache with zero network round-trip, then quietly refreshes entries older than 60 seconds in the background. Pressing `Cmd+R` still bypasses the cache for a live fetch.
- Loading rows in the sidebar strip `" (loading)"` from the title and display a native 14 px `views::Throbber` spinner so cold RSS fetches and slow sites give immediate visual feedback.

## Before and after

Measured on an Apple M5 Pro (macOS 26.7.3) comparing `v2026.12.10.3` against `v2026.12.11` on the same machine:

| Workload | `v2026.12.10.3` | `v2026.12.11` | Change |
| --- | ---: | ---: | ---: |
| Blink DOM + CSS style/layout | 149.40 ms | 87.20 ms | 1.71× faster (−41.6%) |
| Combined DOM + JS benchmark | 182.00 ms | 119.50 ms | 1.52× faster (−34.3%) |
| Warm launch + first page render | 1,418.1 ms | 990.9 ms | 1.43× faster (−30.1%) |
| `CrBrowserMain` UI tasks p95 (1,000 items) | 45.80 ms | 21.18 ms | 2.16× faster (−53.8%) |
| Atomic workspace save p50 / p95 (1,000 items) | 2.37 / 2.68 ms | 1.29 / 1.53 ms | 1.84× faster (−45.6%) |
| Command bar open p95 (1,000 items) | 138.6 ms | 102.1 ms | 1.36× faster (−26.3%) |

`v2026.12.11` is available now from myArc > Check for Updates, Homebrew (`brew upgrade --cask myarc`), and [myarc.dev/download](https://myarc.dev/download/), with Linux Official + ThinLTO + PGO builds following on `bb8`.
