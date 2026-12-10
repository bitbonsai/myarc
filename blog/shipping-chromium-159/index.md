HTML: https://myarc.dev/blog/shipping-chromium-159/

[All posts](https://myarc.dev/blog/)

# Shipping Chromium 159 two days after Google

December 10, 2026

[Mauricio Wolff](https://github.com/bitbonsai)3 min read

Staying on top of upstream Chromium is one of the hardest promises an independent browser can make.

Security fixes and web platform changes ship every few weeks. Fall a couple of milestones behind and you are staring at a pile of merge conflicts and a browser people should not trust as their daily driver (or at least, I wouldn't).

Chromium `159.0.8154.58` went stable two days ago, on December 8\. **Today, myArc is already running on it.**

[![A MacBook Pro engulfed in flames while displaying the Chromium logo, Chromium 159, and a blue progress bar](https://myarc.dev/blog/shipping-chromium-159/chromium-159-fire.bb6bdc57e045.webp)](https://myarc.dev/blog/shipping-chromium-159/chromium-159-fire.bb6bdc57e045.webp)

What compiling Chromium 159 on my laptop feels like.

## Why clean jumps hurt

Incremental Chromium builds are fast. Clean major-version jumps are not.

My Linux build box at home (an 8-core Ryzen 7 with 32 GB of RAM) handles regular releases without breaking a sweat, but a clean jump from 158 to 159 takes roughly 2.5 to 3.5 hours for `x64`, and **closer to 6 hours** once you include `arm64`. That is fine overnight, it is miserable when you still want to work with the computer while it's frying an egg.

## Renting 48 cores for the morning

Instead of waiting half a day, I rented a Hetzner `ccx63`: 48 dedicated AMD EPYC cores, 192 GB of RAM, and 960 GB of local NVMe, billed at **€1.66/hour**.

Here is how the morning went:

- **7 minutes 29 seconds** to sync Chromium `159.0.8154.58`, install the Linux and `arm64` sysroots, and dry-run all 215 patches. Mindblowing.
- **164 patches** applied cleanly. **32** fuzzy-applied. Only **19 files** had real conflicts.
- **1 hour 19 minutes** from first compile to a linked 531 MB Linux `x64` binary, including fixing every 159 API break along the way. Only five files in `browser/foundation/` needed small updates (mostly `MdTextButton::SetBgColorOverrideDeprecated` moving to `ColorVariant`).
- **Zero servers left running.** Once the rebased branch and its exported patches were pushed to GitHub, I deleted the machine.

Total Hetzner uptime: **1 hour 50 minutes**. Total bill: **about €3.30**.💰

## Meanwhile, on the Mac

macOS still needs a real Mac to build `myArc.app`.

Why not rent one in the cloud for two hours too? Well... found out that AWS EC2 Mac has a 24-hour minimum at around **$25 a day**, and myArc is not getting donations (yet). So my M5 Pro took the hit right on my desk, fans screaming like a jet engine ready for takeoff.

The good news is that the Hetzner run had already done almost all the rebase work. On macOS, only two Objective-C\+\+ files needed a one-line namespace update (`WindowOpenDisposition` moved to `ui::mojom::WindowOpenDisposition`), and a macOS Secure Keyboard Entry bug we had patched in 158 turned out to be fixed upstream in 159 already.

About **2 hours and 35 minutes** later, `myArc.app` linked cleanly on Chromium `159.0.8154.58` with dangling-pointer checks on and opened `myarc.dev` without a hiccup.

[![myArc running on macOS on Chromium 159.0.8154.58 showing the dark sidebar and myarc.dev](https://myarc.dev/blog/shipping-chromium-159/macos-159-smoke.1794a442e48f.webp)](https://myarc.dev/blog/shipping-chromium-159/macos-159-smoke.1794a442e48f.webp)

myArc running on Chromium 159.0.8154.58 on macOS right after the build finished.

## Keeping this pace

This upgrade was also one of the gates on our [1.0 release plan](https://github.com/bitbonsai/myarc/blob/main/.plans/1.0-RELEASE.md): prove that our patch queue can absorb a full Chromium milestone cleanly on both platforms. We're almost there.

**It held up better than I expected**. Chromium 159 went stable two days ago, and we are already on it, with a repeatable setup that costs three euros on Linux and a loud afternoon on the Mac. That is the pace we plan to keep for every release.

## New to myArc?

Download [`v2026.12.10.1`](https://github.com/bitbonsai/myarc/releases/tag/v2026.12.10.1) at [myarc.dev](https://myarc.dev) or run `brew install --cask bitbonsai/tap/myarc` on macOS.

### Already using it?

Open **myArc → Check for Updates...** on macOS, or grab the latest Linux package from [GitHub Releases](https://github.com/bitbonsai/myarc/releases).
