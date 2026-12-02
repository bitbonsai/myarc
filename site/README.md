# myarc.dev website and progress journal

Public website and Markdown progress journal for myArc. [Live site](https://myarc.dev/). Current visual rules and theme tokens are in [design.md](../design.md).

## Build

`index.template.html` supplies the shared layout and theme. `build.py` embeds Outfit, wordmarks, ribbon artwork, grain and license notices, then builds the homepage, blog index and approved posts. Build and check the site with [mise](https://mise.jdx.dev), which installs Python and keeps the dependencies in a `.venv` folder at the repo root:

```sh
mise trust
mise run site-check
python site/check_browser.py
```

`site-check` installs `site/requirements.txt`, builds the site, then runs the unit tests, the gallery test, `check.py`, `check_seo.py` and `tools/check_docs.py`. `check_browser.py` stays separate because it drives agent-browser with Chrome.

User docs live in `docs-src/slug/index.md`, with `title`, `summary`, `area` (Getting started, Your workspace, Control, Help or Brand and design) and `order` front matter. `design_system.py` adds the visual Design system reference at `/docs/design-system/` under Brand and design using the same docs shell. `docs.py` renders them into the ignored `docs/` folder at `/docs/slug/`, with an index grouped by area. Each page has the area nav on the left, the page in the middle and an On this page list on the right, built from its `##` and `###` headings. `docs-toc.js`, content-hashed into `docs/_assets/`, highlights the section in view; without JavaScript the list stays plain links. Markdown docs take no images, and links between them are relative, such as `../install/`, so they work on the site and in the repository.

Build dependencies: Python 3.9+, Pillow, fontTools, Brotli, PyYAML and markdown-it-py. The Markdown parser runs only during builds, with raw HTML disabled. Markdownify/Beautiful Soup export the same rendered main content to Markdown, omitting decorative branding. Generated pages have no client-side runtime service dependency. Image-bearing articles load a small content-hashed first-party script for native-dialog lightboxes. Image links remain usable when JavaScript or dialog support is unavailable; homepage/index browsing and theme selection need no JavaScript. The homepage remains a standalone HTML file; blog pages use content-hashed first-party assets in their generated `_assets/` folder. Font timestamps are preserved for deterministic builds.

The browser check needs agent-browser and Chrome. It closes agent-browser and Chrome for Testing helpers, including lingering test helpers. These checks exercise the website, not native browser behavior.

## Downloads page and release data

`download.py` builds `/download/` for the beta release. Every release-specific value comes from `release.json`: `published`, `version`, `date` (YYYY-MM-DD), `dmg_url` (a `.dmg` asset under the repository's `releases/download/`), `size_bytes`, `sha256`, `release_url`, `min_macos` and `proprietary_codecs` (state H.264/AAC only if the build has them). With Sparkle on, it also holds `ed_signature`, the DMG's EdDSA signature that `tools/package_release.sh` prints. The build then writes `/appcast.xml`, the Sparkle feed that installed builds check, with that release as its only item; without a signature the feed has no items. While `published` is `false`, or the file is missing, the page says "First beta build coming soon", has no download button or first-launch steps, and the homepage and header do not link to it. To publish a release: upload the DMG to a GitHub prerelease, fill in `release.json`, set `published` to `true`, add the release's entry at the top of `changelog.md`, then rebuild, check and publish as below.

Linux has an enabled preview link at `/download/#linux`. Until binaries are published, it links the GitHub Linux release channel and labels the AUR command as not yet available. After verifying a public upload, add the optional `linux` object to `release.json`: `tarball_url` (the repository's Linux `.tar.xz` asset), `sha256` and `aur_published` (boolean). This metadata is independent of the macOS version and never enters the Sparkle appcast. The [Linux packaging guide](../packaging/linux/README.md) covers generated metadata, release commands and publication gates.

`changelog.md` holds one short paragraph per release under a `## vVERSION (YYYY-MM-DD)` heading, newest first, in inline Markdown without raw HTML. `changelog.py` renders it into the homepage's Recent updates dialog, which the hero's version link opens, with What works today and all GitHub releases linked at the bottom. Without JavaScript the version link opens the GitHub releases page. The build stops when the first entry isn't the version in `release.json`. A published file is validated and the build stops on bad values. `check_seo.py` asserts the button is the only `.dmg` link in the site. Draft prerelease notes with the same warnings: `python3 site/release_notes.py > /tmp/notes.md` (works once the values are filled, whatever `published` says).

## Progress posts and publishing

[Authoring instructions](posts/README.md) cover metadata, approval and screenshots. Put each Markdown post and its local images in `site/posts/slug/`, with its date in front matter. Drafts are excluded by default. `site/blog/` is ignored generated output; the sitemap contains only published routes. Source and generated screenshots are separate so deleting a source reference removes the public artifact on the next deployment.

Publish with `mise exec -- python site/publish.py`. The publisher rebuilds and checks the homepage, uses the existing `bitbonsai` GitHub CLI login, and updates the artifact-only branch without force. It preserves the domain/HTTPS configuration and unrelated root files, while replacing the generated blog subtree so unpublishing removes article pages and screenshots. Credentials are never written to the website or receipt. Run the unit/browser checks before publishing.

Optional `thumbnail: local-image.png` front matter overrides only the blog-index thumbnail; otherwise the first article image is used. It shares screenshot path/format/size limits and the site image budget, preserves transparency, and never enters the article, gallery or social cover. For uncropped logos, center artwork on a transparent 8:5 source canvas.

## Delivery and machine-readable content

Published post images are high-quality WebP derivatives, capped at 2400px, with a 960px responsive variant when useful. HTML dimensions reserve space; first images load eagerly and later images lazily. Article heads preload unique full-size zoom images at low priority, so opening the lightbox can reuse those requests. Original PNG/JPEG sources remain in `site/posts/` and are excluded from deployment. Every article image requires an explicit caption; publication rejects missing or empty captions. SVG wordmarks and compatible PNG/ICO favicons retain their native formats. Blog font, grain and small ribbon assets are shared and content-hashed for caching.

GitHub Pages negotiates gzip automatically for text responses. Live `Content-Encoding: gzip` and byte-for-byte decompressed read-back were verified; tiny responses may stay uncompressed. Uploading `.gz` sidecars does not configure content negotiation on Pages. GitHub Pages itself cannot negotiate `Accept: text/markdown`. The optional [Markdown edge Worker](edge/README.md) implements it without User-Agent detection; it is deployed on `myarc.dev/*`, with curl checks covering HTML and Markdown bodies, response headers and fallback behavior.

Every HTML page advertises its Markdown equivalent in the document head with `rel="alternate"`; article headers show Mauricio Wolff linked to his GitHub profile, a decorative 28px circular portrait and estimated reading time, without a visible Markdown link. Reading time rounds rendered body text up at 200 words/minute, minimum one minute, excluding image alt text, captions and header metadata. The user-authorized portrait source is `assets/mauricio-wolff.webp`, an 84px WebP copied to shared content-hashed blog assets. It stays outside post images, covers and galleries; public author metadata uses Mauricio Wolff while publication Git identity stays `bitbonsai`. Outputs: `/index.md`, `/blog/index.md`, and `/blog/YYYY-MM-DD-slug/index.md`. `/llms.txt` provides project status and discovery links; `/llms-full.txt` contains the generated published text. Drafts and unpublished posts are excluded from both. HTML canonical URLs stay in the sitemap, with post image entries. Source dates are preserved without invented modification timestamps.

Blog metadata includes author attribution, canonical/social fields, language, Blog/BlogPosting and BreadcrumbList JSON-LD. `check_seo.py` checks metadata and local targets before publication. This improves delivery and machine readability; indexing, rankings and AI citations remain unmeasured. Search Console submission and external rich-result validation have not been performed.

## Design

Fable/high produced the layout using `/frontend-design`. Section headings sit above their content. Body text is 1.125rem, section headings share one scale, and subheadings/status labels are 1.5rem. Where it stands shows the top of a myArc window that fades out, above three status columns. Light and dark captures are embedded once each and follow the page theme. Clicking the window or See it full size opens the matching capture in the same glass dialog as What works; the dialog copies the embedded source, so the page carries no second copy. Without JavaScript the button links to `product-window-light.webp` or `product-window-dark.webp`, which the build writes beside the homepage and the publisher uploads. Full alpha checklist opens a dialog listing the required alpha items by area, each marked Done, Partial or Missing; without JavaScript it links to `docs/ALPHA.md` on GitHub.

Adjacent article figures form a two-column image grid, including on phones. Captions stay attached. Clicking opens the full published image in a transparent native dialog with a blur-only backdrop applied immediately. Content starts explicitly hidden. Normal-motion opening paints the backdrop before revealing the content on a later animation frame; reduced motion reveals it immediately. Pending reveal frames are cancelled on close. While open, unmodified Left/Right arrows wrap through article images in DOM order, keeping focus in place and updating alt text and caption together. Image/caption swaps blur and fade over 300ms while the backdrop stays blurred; reduced motion swaps immediately. Repeated arrows replace the pending swap, and closing cancels it. The image/caption group fades and scales from 96% over 300ms; reduced motion opens it instantly. Captions sit in theme-colored pills. Escape, the accessible Lucide X and outside click dismiss it and return focus. The dialog stays outside exported main content.

Blog index and article content use a centered 68ch reading column. Article title, metadata and body share its left edge; text stays left-aligned. Header/footer retain the wider site layout, and phone gutters stay 1.5rem.

Header/footer ribbon marks are 1rem square beside outlined Outfit wordmarks. Header links are ink without underlines at rest; document links remain underlined. Once a release is published, the header ends with a filled Download button, preceded by an icon-only GitHub link labelled "myArc on GitHub". The phone menu drops that icon, since the header bar already has one, and shows the button full width. The hero's filled button is Download too, beside a version link that opens Recent updates, or Follow development beside See what works before any release. Every GitHub link carries the user-supplied GitHub SVG mark, with fill inherited from the text color.

The page follows `prefers-color-scheme` automatically. Dark-mode body text uses softer `#D2D9E1`, while headings retain ivory `#F5F2EC`. CSS variables switch surfaces/text and native picture sources select ivory wordmarks in dark mode. Blue primary buttons and colorful artwork remain unchanged. Original grain covers the page in both themes. The site converts the 256px tile to lossless transparent WebP at half the source opacity (6/255). Light mode stacks two layers of that tile, roughly doubling its strength without a second image. The hero shadow is baked into transparent WebP during the build, with smaller blurs and reserved padding that preserves artwork size and layout. Header/footer marks use separate 64px images without shadows. Scrolling needs no live artwork filters or forced GPU layers. Reduced motion disables animation, transitions and smooth scrolling.

Same-origin page navigation uses native cross-document View Transitions with a one-second blur/fade. The root snapshots animate between clear and 2rem blur while the header stays separately captured. Shared CSS opts the homepage, index and posts in. Reduced motion opts out entirely. Unsupported browsers retain ordinary navigation; page transitions need no router or runtime JavaScript.

## Verification

Offline font/image decoding, no remote page-resource requests, minimum text size, clipping and overflow checks passed at 320/390/768/900/1024/1440. Dark rendering, wordmark switching and sampled AA text contrast passed at 1440/390. Keyboard focus, link hover and the 40-BPM footer heart remain checked. Fresh light/dark desktop and dark mobile screenshots were inspected.

Internal post title/thumbnail links are relative, so localhost navigation stays on localhost while canonical/social URLs remain production HTTPS. The browser check serves generated pages over loopback HTTP and follows actual title and thumbnail links through home → blog → post → blog → home, asserting origin/path without rewriting links. Chrome `pageswap` evidence confirms transitions in desktop/light and phone/dark modes, and their absence under reduced motion. A fresh navigation recording was inspected. Other-browser transition support remains unmeasured.

All six documentation URLs returned anonymous HTTP 200; an actual Roadmap click also opened the expected GitHub document. Safari, Firefox and screen readers remain unmeasured.

## Hosting and discovery

GitHub Pages serves the root of the artifact-only `gh-pages` branch. Preserve `CNAME` and `.nojekyll` when publishing. HTTPS is enforced on `myarc.dev`; `www` redirects to the apex. Cloudflare proxies the existing GitHub Pages apex A records without changing their targets; the `www` CNAME stays DNS-only. The Markdown Worker is attached to `myarc.dev/*`, and TLS uses Full (strict). Ordinary artifact publication remains independent of that edge deployment.

The approved 1200 × 630 `og-image.png`, public favicon files, `robots.txt` and `sitemap.xml` support crawlers/social previews. Normal page visuals stay embedded and independently usable offline. Open Graph, Twitter large-image metadata, canonical URL and WebSite JSON-LD describe the unreleased project without claiming a shipped application. Existing social-preview caches may need refreshing.

Full Outfit OFL and Lucide ISC notices are retained in the inert `asset-notices` JSON block. Supplied-logo rights and trademark clearance remain unverified; see [attribution](../ATTRIBUTION.md).
