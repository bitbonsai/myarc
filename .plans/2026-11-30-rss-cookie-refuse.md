# Refuse cookie banners in RSS panes

Goal: a post opened from a feed loads with its cookie banner already refused. Normal tabs don't change. A toggle in the feed's More menu turns it off.

## Where it hooks in

- `FeedSplitNavigationThrottle` (`browser/foundation/feed_viewer.cc`) cancels a click on a feed item and calls `PeekController::OpenFeedArticleInSplit` (`browser/foundation/peek.cc`), which opens the post in a split pane. That pane's `WebContents` is the only one that gets the helper.
- The feed page's More menu is built in `crates/feeds/src/render.rs` (`#more-menu`, next to `#toggle-raw`).
- The bundled uBOL ships an `annoyances-cookies` ruleset, off by default. This plan leaves it off: it hides banners everywhere and doesn't click Reject.

## Plan

1. Add a `WebContentsObserver` helper, attached in `OpenFeedArticleInSplit` when the pref is on. It stays with that pane only.
2. On each main-frame load of that pane, and in subframes (Sourcepoint draws its banner in an iframe), run a script in an isolated world. It clicks the reject button of OneTrust, Didomi, Cookiebot, Usercentrics, Quantcast (`qc-cmp2`), TrustArc and Sourcepoint, using a `MutationObserver` for about 10 seconds to catch late banners, then disconnects. It only clicks buttons and calls no page globals.
3. Add the Profile pref `myarc.feeds.refuse_cookie_banners`, on by default.
4. Add a "Refuse cookie banners" item with `aria-pressed` to the feed More menu, wired to the pref the same way the feed page's other actions reach the browser.
5. Check one real site per consent manager in an RSS pane, and check that a normal tab of the same site still shows its banner.

## Limits

- Sites with their own banner code, not one of the consent managers above, keep their banner.
- Refusing sets the site's own "rejected" cookie, so the banner stays gone on later visits in normal tabs too.

## Status

- 2026-11-30: planned. Waits for the `out/MyarcHooks` trailer build to free `/tmp/myarc-build.lock`.
- 2026-11-30: built and checked on `out/MyarcRelease`. Refused in a feed pane while a normal tab kept its banner: OneTrust (theverge.com), Didomi (euronews.com), Cookiebot (cookiebot.com), Usercentrics (usercentrics.com), Quantcast (techspot.com, via More options), TrustArc (sap.com), Sourcepoint (weather.com). The More menu item flips the pref and a reload shows it. Banners that offer no free Reject stay, by design.
