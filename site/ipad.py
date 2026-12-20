"""Build the dedicated /ipad/ page for myArc on iPadOS."""
from html import escape
from pathlib import Path
import hashlib
import json
import re
import shutil

from blog import page_shell
from screenshots import _encode_cached_webp

URL = 'https://myarc.dev/ipad/'
REPO = 'https://github.com/bitbonsai/myarc'
TITLE = 'Bonsai Browser for iPadOS'
SUMMARY = 'Bonsai Browser is the iPadOS companion for myArc: Spaces, Profiles, private iCloud Drive sync with macOS, collapsed full-width browsing, Command Bar and hardware shortcuts. Free during public TestFlight beta.'
LEDE = 'The iPadOS companion for myArc. Native SwiftUI and WebKit, synced with your Mac.'

# Flip to True when the public TestFlight beta link goes live.
TESTFLIGHT_LIVE = False
TESTFLIGHT_URL = 'https://testflight.apple.com/join/Fv5JPBt7'

SHOTS = [
    ('ipados-light.png', 'Light', 'Spaces, Favorites, folders and Today tabs in one sidebar.'),
    ('ipados-dark.png', 'Dark', 'Dusk theme with a rounded page card.'),
    ('ipados-space-theme.png', 'Work Space', 'Per-Space colors and grain matching desktop myArc.'),
    ('ipados-command-bar.png', 'Command Bar', 'Search, jump to open tabs, or type / for actions.'),
]

FEATURES = [
    ('Spaces and Profiles', 'Separate tabs, Favorites and themes per Space. Cookies and logins stay isolated per Profile.'),
    ('iCloud Drive Sync', 'Opt-in per Profile with a deterministic 3-way merge. Syncs Spaces, Favorites and pinned tabs with macOS.'),
    ('Full-width mode', 'Collapse the sidebar so pages fill the screen. Swipe or hover the left edge, or press <kbd>⌘S</kbd>, to bring it back.'),
    ('Command Bar and keyboard', 'Press <kbd>⌘L</kbd> or <kbd>⌘T</kbd> to search, jump to tabs, or run <code>/</code> actions. Full Magic Keyboard shortcuts.'),
]

CSS = '''
    .journal.ipad-page { max-width: 72rem; padding: 3rem 0 5rem }
    .ipad-page { --ipad-border: color-mix(in srgb, currentColor 12%, transparent) }
    .ipad-hero { position: relative; display: grid; grid-template-columns: minmax(0, 1.2fr) minmax(0, .9fr); align-items: start; gap: 2.5rem 3.5rem }
    .ipad-hero::before { content: ''; position: absolute; z-index: -1; top: -4rem; right: -4rem; width: 34rem; height: 26rem; pointer-events: none; filter: blur(3.5rem); opacity: .42;
      background: radial-gradient(42% 45% at 35% 40%, rgb(26 133 255 / .42), transparent 70%), radial-gradient(36% 42% at 68% 35%, rgb(124 108 255 / .36), transparent 70%), radial-gradient(40% 42% at 55% 72%, rgb(255 122 92 / .3), transparent 70%) }
    .ipad-page h1 { font-size: 3.75rem; line-height: 1.02; letter-spacing: -.045em; max-width: 12ch }
    .ipad-lede { margin-top: 1.125rem; max-width: 42ch; color: var(--quiet); font-size: 1.1875rem; line-height: 1.48 }
    .ipad-hero-links { display: flex; flex-wrap: wrap; gap: .75rem 1.5rem; margin-top: 1.25rem; font-weight: 500 }
    .ipad-identity { display: flex; align-items: center; gap: 1.5rem; margin-top: 2rem; padding: 1.5rem; border-radius: 1.25rem; border: 1px solid var(--ipad-border); background: color-mix(in srgb, currentColor 3%, transparent) }
    .ipad-icon-wrap { position: relative; display: block; width: 5.5rem; height: 5.5rem; flex: none; border-radius: 1.35rem; box-shadow: 0 .85rem 1.75rem -.65rem rgb(0 0 0 / .65) }
    .ipad-icon-wrap::after { content: ''; position: absolute; inset: 0; border-radius: inherit; padding: 1.5px; pointer-events: none;
      background: linear-gradient(135deg, rgb(235 244 255 / .62), rgb(235 244 255 / .05) 36%, rgb(235 244 255 / .05) 64%, rgb(235 244 255 / .44));
      -webkit-mask: linear-gradient(#000 0 0) content-box, linear-gradient(#000 0 0); -webkit-mask-composite: xor; mask: linear-gradient(#000 0 0) content-box, linear-gradient(#000 0 0); mask-composite: exclude }
    .ipad-app-icon { display: block; width: 100%; height: 100%; border-radius: inherit }
    .ipad-identity h2 { font-size: 1.5rem; letter-spacing: -.02em }
    .ipad-identity p { margin-top: .5rem; color: var(--quiet); font-size: 1rem; line-height: 1.55 }
    .ipad-identity code { padding: .05em .35em; border: 1px solid color-mix(in srgb, currentColor 18%, transparent); border-radius: .375rem; background: color-mix(in srgb, currentColor 6%, transparent); font-size: .9375rem; overflow-wrap: anywhere }
    .ipad-price { margin-top: 1.75rem; padding-top: 1.5rem; border-top: 1px solid var(--ipad-border) }
    .ipad-price p { color: var(--quiet); font-size: 1rem; line-height: 1.5 }
    .ipad-price p + p { margin-top: .625rem }
    .ipad-price strong { color: var(--text); font-size: 1.5rem; font-weight: 600; letter-spacing: -.02em }

    .ipad-beta { padding: 1.75rem; border-radius: 1.5rem; border: 1px solid var(--ipad-border); background: color-mix(in srgb, var(--page) 82%, transparent);
      -webkit-backdrop-filter: blur(1.25rem); backdrop-filter: blur(1.25rem);
      box-shadow: inset 0 1px 0 rgb(255 255 255 / .55), 0 1.25rem 2.75rem -1.5rem rgb(16 28 43 / .22) }
    .ipad-beta h2 { font-size: 1.75rem; letter-spacing: -.03em; line-height: 1.15 }
    .ipad-status { display: inline-flex; align-items: center; margin-top: 1rem; padding: .25rem .625rem; border-radius: 999px; border: 1px solid rgb(var(--link-rgb) / .28); background: rgb(var(--link-rgb) / .1); color: var(--link-solid); font-size: .875rem; font-weight: 600 }
    .ipad-beta p { margin-top: 1rem; color: var(--quiet); font-size: 1rem; line-height: 1.5 }
    .ipad-beta .button { justify-content: center; width: 100%; margin-top: 1.25rem }
    .ipad-beta .ipad-price { margin-top: 1.25rem; padding-top: 1.25rem }

    .ipad-section { margin-top: 4.5rem }
    .ipad-section > h2 { font-size: 2rem; letter-spacing: -.035em; line-height: 1.15 }
    .ipad-section > p { margin-top: .75rem; max-width: 62ch; color: var(--quiet); font-size: 1.0625rem }
    .ipad-gallery { display: grid; grid-template-columns: repeat(2, minmax(0, 1fr)); gap: 1.5rem; margin-top: 2rem }
    .ipad-gallery figure { margin: 0; min-width: 0; border-radius: 1.25rem; border: 1px solid var(--ipad-border); overflow: hidden; background: color-mix(in srgb, var(--page) 82%, transparent) }
    .ipad-gallery a { display: block; background: color-mix(in srgb, currentColor 4%, transparent); text-decoration: none }
    .ipad-gallery img { display: block; width: 100%; aspect-ratio: 4 / 3; object-fit: cover }
    .ipad-gallery figcaption { padding: 1.125rem 1.25rem 1.25rem; color: var(--quiet); font-size: 1rem; line-height: 1.48 }
    .ipad-tag { display: inline-block; margin-bottom: .5rem; color: var(--link-solid); font-size: .875rem; font-weight: 600; letter-spacing: .04em; text-transform: uppercase }

    .ipad-features { display: grid; grid-template-columns: repeat(2, minmax(0, 1fr)); gap: 1.25rem; margin-top: 2rem }
    .ipad-feature { padding: 1.5rem; border-radius: 1.25rem; border: 1px solid var(--ipad-border); background: color-mix(in srgb, var(--page) 84%, transparent) }
    .ipad-feature h3 { font-size: 1.375rem; letter-spacing: -.02em; line-height: 1.25 }
    .ipad-feature p { margin-top: .75rem; color: var(--quiet); font-size: 1rem; line-height: 1.55 }
    .ipad-feature code, .ipad-limits code { padding: .05em .35em; border: 1px solid color-mix(in srgb, currentColor 18%, transparent); border-radius: .375rem; background: color-mix(in srgb, currentColor 6%, transparent); font-size: .9375rem; overflow-wrap: anywhere }
    .ipad-page kbd { padding: .05em .35em; border: 1px solid color-mix(in srgb, currentColor 18%, transparent); border-bottom-width: 2px; border-radius: .375rem; background: color-mix(in srgb, currentColor 6%, transparent); font-family: inherit; font-size: .9375rem; font-weight: 500; white-space: nowrap }
    .ipad-more { margin-top: 1.5rem; max-width: 68ch; color: var(--quiet); font-size: 1rem; line-height: 1.55 }
    .ipad-limits { margin-top: 2rem; padding: 1.5rem; border-radius: 1.25rem; border: 1px solid var(--ipad-border); background: color-mix(in srgb, currentColor 3%, transparent) }
    .ipad-limits h2 { font-size: 1.5rem; letter-spacing: -.02em }
    .ipad-limits ul { margin-top: 1rem; padding: 0; list-style: none }
    .ipad-limits li { color: var(--quiet); font-size: 1rem; line-height: 1.5 }
    .ipad-limits li + li { margin-top: .5rem }
    .ipad-links { display: flex; flex-wrap: wrap; gap: 1rem 2rem; margin-top: 3rem; padding-top: 2rem; border-top: 1px solid var(--ipad-border); font-weight: 500 }

    @media (prefers-color-scheme: dark) {
      .ipad-page { --ipad-border: rgb(255 255 255 / .12) }
      .ipad-beta { background: color-mix(in srgb, var(--panel) 84%, transparent); box-shadow: inset 0 1px 0 rgb(255 255 255 / .12), 0 1.5rem 3rem -1.5rem rgb(0 0 0 / .75) }
      .ipad-gallery figure, .ipad-feature { background: color-mix(in srgb, var(--panel) 58%, transparent) }
    }
    @media (max-width: 56rem) {
      .ipad-hero { grid-template-columns: minmax(0, 1fr); gap: 2rem }
      .ipad-features { grid-template-columns: minmax(0, 1fr) }
    }
    @media (max-width: 48rem) {
      .journal.ipad-page { padding: 2rem 0 4rem }
      .ipad-page h1 { font-size: 2.75rem }
      .ipad-lede { font-size: 1.125rem }
      .ipad-identity { flex-direction: column; align-items: flex-start; gap: 1rem }
      .ipad-gallery { grid-template-columns: minmax(0, 1fr) }
      .ipad-beta { padding: 1.375rem }
      .ipad-section { margin-top: 3.5rem }
    }
    @media (prefers-reduced-motion: reduce) {
      .ipad-beta, .ipad-gallery figure { transition: none }
    }
'''


def _beta_cta(testflight_live):
    if testflight_live:
        return (
            f'<a class="button" href="{escape(TESTFLIGHT_URL, quote=True)}">Join the public beta on TestFlight</a>'
            '<p>Free during the public TestFlight beta. Open the link on iPad to install through the TestFlight app.</p>'
        )
    return (
        '<span class="ipad-status">In Apple Beta App Review</span>'
        '<p>Free beta. The TestFlight link appears here once Apple approves the build.</p>'
    )


def content(media, testflight_live=TESTFLIGHT_LIVE, icon_href='media/bonsai-icon.webp'):
    beta = _beta_cta(testflight_live)
    gallery = []
    for index, (name, label, caption) in enumerate(SHOTS):
        href, width, height = media[name]
        loading = 'eager' if index == 0 else 'lazy'
        alt = f'myArc on iPadOS, {label}: {caption}'
        gallery.append(
            f'<figure><a href="{escape(href, quote=True)}"><img src="{escape(href, quote=True)}" '
            f'alt="{escape(alt, quote=True)}" width="{width}" height="{height}" loading="{loading}" decoding="async"></a>'
            f'<figcaption><span class="ipad-tag">{escape(label)}</span><br>{escape(caption)}</figcaption></figure>'
        )
    features = ''.join(
        f'<article class="ipad-feature"><h3>{escape(title)}</h3><p>{body}</p></article>'
        for title, body in FEATURES
    )
    hero = (
        '<section class="ipad-hero">'
        '<div>'
        f'<h1 class="rise">{TITLE}</h1>'
        f'<p class="ipad-lede rise">{escape(LEDE)}</p>'
        '<p class="ipad-hero-links rise"><a href="/download/">Download myArc for macOS and Linux &rarr;</a>'
        '<a href="/docs/your-data/">How your data stays yours &rarr;</a></p>'
        '</div>'
        '<aside class="ipad-beta rise" aria-labelledby="beta-title">'
        '<h2 id="beta-title">Public TestFlight beta</h2>'
        f'{beta}'
        '</aside>'
        '</section>'
        '<section class="ipad-identity" aria-labelledby="name-title">'
        f'<span class="ipad-icon-wrap"><img class="ipad-app-icon" src="{escape(icon_href, quote=True)}" alt="Bonsai Browser app icon" width="176" height="176" decoding="async"></span>'
        '<div>'
        '<h2 id="name-title">Why "Bonsai Browser"?</h2>'
        '<p>'
        'App Store rules require a name and icon distinct from Arc. It is the same companion app and syncs with desktop myArc over iCloud Drive.'
        '</p>'
        '</div>'
        '</section>'
    )
    shots = (
        '<section class="ipad-section" id="screenshots">'
        '<h2>On iPad</h2>'
        f'<div class="ipad-gallery">{"".join(gallery)}</div>'
        '</section>'
    )
    features_section = (
        '<section class="ipad-section" id="features">'
        '<h2>Highlights</h2>'
        f'<div class="ipad-features">{features}</div>'
        '<p class="ipad-more">Also included: Split View, Peek, RSS reader, CSS Boosts, ad blocking, and Arc import. <a href="/docs/ipad/">Read the iPadOS guide &rarr;</a></p>'
        '</section>'
    )
    limits = (
        '<section class="ipad-limits" aria-labelledby="limits-title">'
        '<h2 id="limits-title">iPad limits</h2>'
        '<ul>'
        '<li>iPadOS 17 or later.</li>'
        '<li>WebKit engine (required by Apple on iPadOS outside the EU).</li>'
        '<li>No Chrome extensions; passwords use iPadOS AutoFill.</li>'
        '<li>CLI and MCP control are desktop-only.</li>'
        '</ul>'
        '</section>'
    )
    footer = (
        '<p class="ipad-links">'
        '<a href="/download/">Download myArc for macOS and Linux</a>'
        '<a href="/screenshots/?os=ipados">iPadOS shots in the gallery</a>'
        '<a href="/docs/">User docs</a>'
        '<a href="https://app.slirc.org/#myarc-general">Feedback and chat</a>'
        '</p>'
    )
    return hero + shots + features_section + limits + footer


def build_ipad(root, template, embed, testflight_live=TESTFLIGHT_LIVE):
    """Build site/ipad/index.html and WebP media from the four iPadOS captures."""
    root = Path(root)
    folder = root / 'ipad'
    media_dir = folder / 'media'
    cache_dir = root / '.cache' / 'ipad'
    if folder.exists():
        shutil.rmtree(folder)
    media_dir.mkdir(parents=True)
    cache_dir.mkdir(parents=True, exist_ok=True)
    media = {}
    for name, _, _ in SHOTS:
        src_path = root / 'screenshots-src' / 'ipados' / name
        if not src_path.is_file():
            raise ValueError(f'ipad: missing iPadOS screenshot {src_path}')
        data, width, height = _encode_cached_webp(cache_dir, src_path, 86, 1400)
        digest = hashlib.sha256(data).hexdigest()[:12]
        output_name = f'{Path(name).stem}.{digest}.webp'
        (media_dir / output_name).write_bytes(data)
        media[name] = (f'media/{output_name}', width, height)
    icon_src = root.parent / 'apple' / 'ipados' / 'MyArcIPad' / 'Assets.xcassets' / 'AppIcon.appiconset' / 'AppIcon-1024.png'
    icon_data, _, _ = _encode_cached_webp(cache_dir, icon_src, 90, 256)
    icon_name = f'bonsai-icon.{hashlib.sha256(icon_data).hexdigest()[:12]}.webp'
    (media_dir / icon_name).write_bytes(icon_data)
    page = page_shell(template, TITLE, SUMMARY, URL, content(media, testflight_live, f'media/{icon_name}'))
    schema = {'@context': 'https://schema.org', '@graph': [
        {'@type': 'WebPage', 'name': TITLE, 'description': SUMMARY, 'url': URL, 'inLanguage': 'en', 'isPartOf': {'@type': 'WebSite', 'name': 'myArc', 'url': 'https://myarc.dev/'}},
        {'@type': 'BreadcrumbList', 'itemListElement': [{'@type': 'ListItem', 'position': 1, 'name': 'myArc', 'item': 'https://myarc.dev/'}, {'@type': 'ListItem', 'position': 2, 'name': 'iPadOS', 'item': URL}]}]}
    page = re.sub(r'(<script type="application/ld\+json">).*?(</script>)', lambda match: match[1] + json.dumps(schema).replace('<', '\\u003c') + match[2], page, count=1, flags=re.S)
    page = page.replace(' aria-current="page"', '').replace('<main id="main" class="journal">', '<main id="main" class="journal ipad-page">', 1)
    page = page.replace('</style>', CSS + '  </style>', 1)
    (folder / 'index.html').write_text(embed(page, '../blog/'))
    print(f'Built iPadOS page: {len(SHOTS)} shots, TestFlight {"live" if testflight_live else "in review"}')
