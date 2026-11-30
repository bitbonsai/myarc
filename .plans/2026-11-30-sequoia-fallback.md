# macOS 15 fallback

Goal: myArc looks right on macOS 15 Sequoia, and the minimum version moves from 26 to 15. A tester with a Sequoia Mac checks each build.

## What breaks today

- `features::IsGlassFrameEnabled()` (`ui/base/ui_base_features.cc`) needs macOS 26, and the glass window setup in `browser_native_widget_mac.mm` sits inside `@available(macOS 26.0, *)`. On 15 the sidebar is a flat light blue.
- The page card loses its inset and rounded corners on 15. The line that drops them hasn't been found yet; check whether it depends on the same glass check.
- `GetRestoredWindowCornerRadius()` is 16 pt below 26 and 20 pt on 26.

## Plan

1. On macOS 15, install the `NSVisualEffectView` sidebar material that the `myarc-visual-parity` path already builds, outside the macOS 26 block.
2. Keep the page card's inset and rounded corners on 15, with radii matched to the 16 pt window corner.
3. Leave Liquid Glass and continuous corners on 26 only.
4. Move the minimum to 15: `site/release.json` `min_macos`, the download page, the Homebrew cask and `LSMinimumSystemVersion`.
5. Send the tester a build, then fix what they report before the next release.

## Status

- 2026-11-30: planned. Starts after the trailer captures, because both need the build lock.
- 2026-11-30: implemented macOS 15 sidebar material fallback, rounded page card, and minimum macOS 15 metadata; waiting on Sequoia tester check.
