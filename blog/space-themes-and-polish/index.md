HTML: https://myarc.dev/blog/space-themes-and-polish/

[All posts](https://myarc.dev/blog/)

# Space themes and the details that stick

December 09, 2026

[Mauricio Wolff](https://github.com/bitbonsai)3 min read

The goal of **myArc** is Arc parity, and then some. Wherever Arc's version of something can be done better, we do it better. That is a harder target than "close enough", because every feature gets looked at twice: once to keep what people already love, and once to ask what Arc left on the table.

We have already gone past Arc in a few places. [RSS](https://myarc.dev/blog/agents-and-rss/) is built in, with nothing else to install. [Profiles and Spaces](https://myarc.dev/blog/one-window-two-profiles/) keep Work and Personal logins apart inside a single window. [Boosts](https://myarc.dev/blog/boosts/) are CSS-only and can be started from four places, where Arc hides creation behind a context menu. Each one is Arc's idea, carried further.

[`v2026.12.09.3`](https://github.com/bitbonsai/myarc/releases/tag/v2026.12.09.3) continues that work in the details people actually notice.

## The Space Theme Picker

Arc's theme picker is one of the best things it ever shipped, so it stays. The 2D dotted color pad is there. Two draggable dots hold your two colors, and the gradient runs along the line between them, so the angle follows your drag. Nine presets sit under the pad as starting points.

[![The Space Theme Picker with a dotted color pad, two draggable gradient stops in blue and pink, nine presets, an Opacity slider, and a compact Grain dial with a live noise swatch pill](https://myarc.dev/blog/space-themes-and-polish/theme-picker.3dbf1482f1f1.webp)](https://myarc.dev/blog/space-themes-and-polish/theme-picker.3dbf1482f1f1.webp)

The color pad, two draggable stops, and the grain dial with its live noise swatch.

The improvement is in the controls below the pad. Opacity gets a checkerboard slider, so you can see what transparency does to the sidebar before you commit. Grain gets a compact dial with a live noise swatch pill sitting flush with that slider. You watch the grain change while you turn the dial. An unlabeled dial makes you guess; the swatch shows you.

## Keycaps in dialogs

Custom dialogs get read in a split second. The approval dialog asks a yes or no question, and **myArc** draws its own chrome around it, so the keyboard hints have to look native.

[![A centered approval dialog with translucent ESC and Return keycaps over a frosted glass panel](https://myarc.dev/blog/space-themes-and-polish/dialog-keycaps.73d17f8f4f6b.webp)](https://myarc.dev/blog/space-themes-and-polish/dialog-keycaps.73d17f8f4f6b.webp)

The approval dialog with translucent ESC and Return keycaps.

`ESC` and Return (`↩`) now sit in translucent keycaps that let the dialog's own glass show through, so the hint reads as part of the window. I tried a pixel-bitmap keycap first and it aliased at small sizes. A beveled one looked like 2005\. A translucent fill with a hairline edge keeps the letters sharp. You read it once and then stop noticing it, which is the point.

## The workflow wins

Three smaller fixes shipped in the same release. The Agent Space now defaults to a neutral gray, so you never mistake it for a personal Space. Site Controls gained an inline Boost toggle plus per-site Clear Cache and Clear Cookies, which saves a trip through settings. The Tabs menu gained Reset all tabs in this Space and Reveal Tab in Sidebar, for when a Space gets messy or a tab goes missing.

[![Side-by-side collage showing the neutral gray Agent Space sidebar with red Stop button on the left, and the Site Controls popover with inline Boosts and its More menu showing Clear Cache and Clear Cookies on the right](https://myarc.dev/blog/space-themes-and-polish/details-collage.4ba8271d3c63.webp)](https://myarc.dev/blog/space-themes-and-polish/details-collage.4ba8271d3c63.webp)

Neutral gray Agent Space on the left; Site Controls with inline Boosts and per-site Clear Cache and Clear Cookies on the right.

Chromium still renders the pages. Everything you touch around them is where **myArc** tries to beat the browser it started from.
