# myArc branding system

Current website implementation: [site/index.template.html](site/index.template.html). Asset provenance and licenses: [ATTRIBUTION.md](ATTRIBUTION.md). Original artwork and export tooling: [design/brand/README.md](design/brand/README.md).

## Designer

Mauricio Wolff ([@bitbonsai](https://github.com/bitbonsai), [mauriciowolff.com](https://mauriciowolff.com)) designed myArc's visual system. That covers the palette and its light and dark tokens, the Outfit type scale and wordmark lockups, the website and docs layouts, and the native glass surfaces and buttons. He makes every decision in this file and reviews each native surface side by side with its reference capture before it lands on `main`. Agents implement the specs he sets.

## Identity

Use **myArc**, with that capitalization. Primary headline: **myArc, forever yours.**

The colorful ribbon mark accompanies the outlined wordmark. The custom barless A belongs only to the wordmark; headings and body copy use Outfit's normal characters.

Header and footer ribbon marks are **1rem square**, vertically centered beside the wordmark. Header wordmark height is 1.75rem, reduced to 1.375rem below 40rem viewport width. Footer wordmark height is 1.5rem. Keep .5rem between mark and wordmark, or .375rem below 40rem. Preserve each image's proportions and transparent padding.

Use ink wordmarks on light surfaces and ivory wordmarks on dark surfaces. Ribbon colors stay unchanged in both themes. Decorative artwork gets an empty alt; the containing home link and wordmark supply the accessible name.

## Color

Brand palette:

- Ivory: `#F5F2EC`
- Ink: `#182432`
- Midnight: `#101C2B`
- Primary blue: `#034BF4`
- Primary hover: `#033DD0`
- Muted heart: `#B86B73`

Light theme:

- Page: ivory
- Main text: ink
- Secondary text: `#54616D`
- Text links and focus rings: primary blue

Dark theme:

- Page: `#0B1420`
- Main text: `#D2D9E1`
- Headings: ivory
- Secondary text: `#B1BCC9`
- Text links and focus rings: `#8FB1FF`, lightened for contrast on navy

Primary buttons keep the same blue fill and white text in both themes. Hover scales them to 1.02 over 180ms with ease-out on hover-capable fine pointers; reduced motion disables scaling. Development CTAs place the user-supplied GitHub SVG mark at 1.125rem before their label, with a .625rem gap; hide this decorative SVG from assistive technology. Text links start at 90% opacity and become opaque on hover or keyboard focus. Header navigation uses the theme's main text color without underlines, becoming the theme's link color on hover/focus.

Semantic CSS variables are `--page`, `--text`, `--quiet`, `--panel`, `--link-rgb` and `--link-solid`. Keep the named brand colors available separately.

## Buttons and switches

The website and the native browser share one set of control tokens. The site defines them as `--btn-*` and `--switch-*` variables in [site/index.template.html](site/index.template.html), and the browser mirrors them in [browser/foundation/controls.h](browser/foundation/controls.h). `site/check.py` fails the site build when the values drift. The [design system page](https://myarc.dev/docs/design-system/) shows live specimens and the full token table.

- Primary: `#034BF4` fill, `#033DD0` on hover, white label. Same in both themes.
- Secondary in the browser: a gray fill, ink at 6% (10% on hover) with an ink label in light mode, white at 10% (16% on hover) with a `#ECECEF` label in dark mode. It sits quietly on frosted glass next to the blue primary.
- Secondary on the site (ghost): transparent, blue label inside a 1.5px ring at 35% of the label color. Hover adds an 8% fill and makes the ring solid. The label is `#034BF4` in light mode and `#8FB1FF` in dark mode. The ghost is site-only; an outline beside the primary read too loud on the browser's glass.
- Quiet: bare label in the theme's quiet color, for Cancel and icon-only actions.
- Danger: `#D73A31`, only for deleting a Profile.
- Labels are semibold (600). Disabled controls drop to 40% opacity.

Three sizes keep the corner radius near a quarter of the height, the ratio of the site's 12px radius on its 47px call to action: regular 28/7 with 18 side padding, large 36/9 with 20, hero 42/12 with 22. The site's `.button` uses the hero radius and padding at 1rem text. Settings, toasts, Library and the Feed popover use regular; the agent prompt, updater and Create Space use large; the welcome uses hero.

The switch is a 38 × 20 track with a round 16px knob. It is `#034BF4` when on. Off, the track is ink at 16% in light mode and white at 20% in dark mode. Settings and the ad-blocker row use the same switch.

## System preference

`prefers-color-scheme` selects light or dark mode automatically and responds when the system preference changes. CSS variables control surfaces and text. Native `<picture>` sources select the matching wordmark. Theme-aware `theme-color` metadata colors browser chrome.

The page uses HTML/CSS for this behavior. There is no theme toggle, stored override, account setting or JavaScript theme detector.

## Typography

Use the embedded variable **Outfit** font. All font sizes use rem; the root remains 100% so browser text-size preferences work.

- Body: 1.125rem, line-height 1.55
- Main headline: 5.5rem, stepping down to 4.5rem / 3.75rem / 2.5rem
- Section headings: 2.75rem, reduced to 2.25rem below 48rem
- Subheadings and status labels: 1.5rem, semibold
- Hero introduction: 1.375rem, reduced to 1.125rem on small screens
- Footer: 1rem

Section headings share a size at each breakpoint and sit above their content. Avoid tiny uppercase sidebar labels and empty heading columns. Keep paragraphs at readable measures rather than stretching every line across the page.

## Layout and surfaces

The content wrapper is at most 80rem wide. Horizontal padding is 3rem, then 1.5rem at mobile widths up to 48rem, including phones below 40rem.

Sections use 6rem vertical padding, reduced to 4.5rem below 48rem. Space separates sections; horizontal divider rules are unnecessary.

Principles and document lists may use useful content columns. Headings stay above their grids. Where it stands shows the top of a myArc window under its heading, fading out at the bottom, with a See it full size button and three status columns that stack below 48rem. Light and dark captures follow the page theme. The window rises in as it scrolls into view; hover, or keyboard focus on the button, slides it up and moves the fade down over 300ms. Phones zoom into the sidebar and skip the hover. The screenshot keeps its own window edge; CSS adds a rounded clip, a faint rim and a drop shadow that stays visible on the dark page. Avoid large spacer hacks and artwork overlapping text.

Reuse the original monochrome grain at a 16rem tile size on the page. Light mode stacks two layers of it so it shows on ivory; dark mode uses one. Keep it static. Rounded panels use a 1.75rem radius, reduced to 1.25rem on mobile.

## Progress journal

Blog index and articles reuse the homepage shell, shared Outfit assets and theme tokens. Article titles use 3.5rem, reduced to 2.5rem below 48rem. Article sections use 2rem; preview titles use 2rem, reduced to 1.5rem below 48rem. The index omits the introductory banner, retaining a visually hidden Blog heading for assistive technology. Muted month/year labels group posts; month text uses #5F6B76 in light mode and #8794A3 in dark mode. Title, full date and abstract share one column beside each thumbnail. Abstracts remain complete in the HTML and use CSS nowrap/overflow/ellipsis to occupy one line. Thumbnails sit beside titles at 8rem wide, reduced to 5.5rem on mobile, with the complete image contained rather than cropped. Body text stays 1.125rem, dates and code use 1rem, and reading columns are capped at 68ch. Code keeps Outfit. Original screenshots remain in source. Published WebP derivatives preserve proportions, are capped at 2400px, provide responsive variants and use a 1rem CSS radius. Blog brand assets are shared/cacheable; the homepage retains embedded visuals.

Keep the Blog navigation link visible on mobile. The header development button uses 1rem text below 48rem so both links fit where possible; the header wraps at narrower widths. Body links, visible focus and reduced-motion behavior remain shared.

## Interaction and accessibility

Body links retain underlines. Their underline offset moves from .125rem to .3125rem over .2s ease-in-out. Keyboard focus has a visible .1875rem outline with an offset.

Post figures use a subtle .9-to-1 image opacity change on hover or focus within. Explicit captions are centered, normal-style Outfit at 1rem, with .5rem spacing and line-height 1.4. Caption text changes from the theme quiet color to main text on hover/focus over .15s. This adapts the reference treatment while preserving readable resting contrast. Reduced motion removes figure transitions; alt text never becomes an automatic visible caption.

Adjacent article images use a two-column grid with uncropped 16:10 image boxes and their own captions. Phone gaps are 1rem. A transparent native dialog enlarges the image over a blur-only 2rem backdrop, with no dimming tint. The backdrop has no entry opacity animation. Content starts hidden; the controller lets the backdrop paint before revealing the content, avoiding a visible pre-animation frame. Reduced motion reveals content immediately. The content group enters with a 300ms opacity/96%-to-100% scale transition; reduced motion removes it. Caption text sits in a theme-colored pill. Lucide's X uses a 44px circular close target with an accessible label. Keyboard Escape, backdrop click and the close control dismiss it; focus returns to its image link. A small first-party script progressively enhances real full-image links.

Native cross-document View Transitions blur/fade the root over 1s on same-origin navigation. Incoming content sharpens from 2rem blur; outgoing content blurs and fades away with matching ease-in-out timing. The header has its own capture and stays crisp. The shared template opts all HTML pages in with `@view-transition`; reduced motion sets navigation to `none`. Unsupported browsers retain ordinary links. Navigation adds no router or JavaScript; the article lightbox is a separate progressive enhancement.

Intro motion is finite and ends within five seconds. The homepage hero ribbon is the one exception: it is drawn in WebGL, a sheen crosses it every 7 to 12 seconds, and a short showpiece plays every 9 to 14 seconds or on click. It pauses off screen, and reduced motion keeps the static image. Footer hover/focus produces one heart pulse per 1.5 seconds, 40 BPM. `prefers-reduced-motion` disables animation, transitions and smooth scrolling in both themes.

Verify light and dark rendering, image decoding, text contrast, keyboard focus and mobile overflow. Theme-specific wordmarks must change with the system preference while ribbon artwork stays unchanged.

## Publishing and social previews

Install [build dependencies](site/requirements.txt), then build with `python3 site/build.py`. The homepage embeds its visuals. Blog shells use shared first-party assets; post screenshots are optimized static WebP files. Authoring and publishing instructions are in the [website README](site/README.md). Homepage font and visual assets remain embedded; blog assets use content-hashed first-party files. Public favicon files and the 1200 × 630 `og-image.png` are separate crawler/social-preview assets.

Homepage and image-free posts use the approved navy social card, regardless of color preference. Illustrated posts use their first Markdown image for Open Graph/Twitter previews and an optimized WebP derivative for the index thumbnail. Reference images must be labelled clearly as targets, separate from implemented myArc behavior. Canonical URL: `https://myarc.dev/`. GitHub Pages hosts the artifact branch; Cloudflare provides DNS. Hosting is separate from local browser operation.

Branding describes an open-source browser project. Keep release requirements distinct from working product behavior. Logo rights and trademark clearance remain unverified as recorded in the attribution document.
