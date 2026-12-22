"""Embed approved brand assets into one independently hostable HTML file."""
from pathlib import Path
import base64
import hashlib
import io
import json
import re

from PIL import Image
from fontTools.ttLib import TTFont

from artwork import bake_shadow
from benchmarks import HOMEPAGE_CSS as BENCHMARKS_CSS, URL as BENCHMARKS_URL, benchmarks_section, build_benchmarks, cli_section
from blog import build_blog
from changelog import CHANGELOG_URL, build_changelog_page, check_release, dialog as changelog_dialog, load_changelog
from design_system import design_system_doc
from discovery import build_discovery
from docs import URL as DOCS_URL, build_docs, load_docs
from download import appcast, apply_release, build_download, read_release
from from_arc import URL as FROM_ARC_URL, build_from_arc
from ipad import URL as IPAD_URL, build_ipad
from screenshots import URL as SCREENSHOTS_URL, build_screenshots
from welcome import build_welcome

ROOT = Path(__file__).resolve().parent
BRAND = ROOT.parent / 'design' / 'brand'
ASSETS = BRAND / 'assets'
CACHE = ROOT / '.cache' / 'build'


def cached_bytes(tag, source_bytes, builder):
    key = hashlib.sha256(tag.encode() + b'\0' + source_bytes).hexdigest()[:20]
    path = CACHE / f'{key}.bin'
    if path.is_file():
        return path.read_bytes()
    data = builder()
    CACHE.mkdir(parents=True, exist_ok=True)
    path.write_bytes(data)
    return data


def uri(mime, data):
    return f'data:{mime};base64,' + base64.b64encode(data).decode('ascii')


def logo(name, size=64, shadow=None):
    src = ASSETS / name
    tag = f'logo:{name}:{size}:{json.dumps(shadow, sort_keys=True)}'
    def _build():
        with Image.open(src) as image:
            image = image.convert('RGBA')
            image.thumbnail((size, size), Image.Resampling.LANCZOS)
            if shadow:
                image = bake_shadow(image, **shadow)
            output = io.BytesIO()
            image.save(output, format='WEBP', quality=90, method=6)
            return output.getvalue()
    return uri('image/webp', cached_bytes(tag, src.read_bytes(), _build))


def screenshot(name, width, published):
    src = ROOT / 'assets' / name
    def _build():
        with Image.open(src) as image:
            image = image.convert('RGBA')
            image.thumbnail((width, width), Image.Resampling.LANCZOS)
            output = io.BytesIO()
            image.save(output, format='WEBP', quality=80, method=6)
            return output.getvalue()
    data = cached_bytes(f'shot:{name}:{width}', src.read_bytes(), _build)
    # The same bytes ship beside the page, so the no-JS full-size link costs no second encode.
    (ROOT / published).write_bytes(data)
    return uri('image/webp', data)


def _build_grain():
    with Image.open(ASSETS / 'grain.png') as grain:
        grain = grain.convert('RGBA')
        grain.putalpha(grain.getchannel('A').point(lambda value: value // 2))
        out = io.BytesIO()
        grain.save(out, format='WEBP', lossless=True, method=6)
        return out.getvalue()


grain_raw = cached_bytes('grain', (ASSETS / 'grain.png').read_bytes(), _build_grain)


def _build_font():
    font = TTFont(ASSETS / 'Outfit.ttf', recalcTimestamp=False)
    font.flavor = 'woff2'
    out = io.BytesIO()
    font.save(out)
    return out.getvalue()


font_raw = cached_bytes('outfit-woff2', (ASSETS / 'Outfit.ttf').read_bytes(), _build_font)
heart = (ASSETS / 'heart.svg').read_text()
heart = heart.replace('<svg\n', '<svg class="heart" role="img" aria-label="love" focusable="false"\n', 1)
assets = {
    # The hero ribbon (image fallback, WebGL canvas, script), shared by the homepage and /welcome/. First, so its own tokens resolve below.
    '@@RIBBON@@': (ROOT / 'ribbon.html').read_text().strip(),
    '@@OUTFIT_FONT@@': uri('font/woff2', font_raw),
    '@@WORDMARK_INK@@': uri('image/svg+xml', (ASSETS / 'wordmark-ink.svg').read_bytes()),
    '@@WORDMARK_IVORY@@': uri('image/svg+xml', (ASSETS / 'wordmark-ivory.svg').read_bytes()),
    '@@LOGO_MATTE@@': logo('myarc-matte.png'),
    '@@LOGO_MATTE_LG@@': logo('myarc-matte.png', 256),
    '@@LOGO_GLASS_LG@@': logo('myarc-glass.png', 256),
    '@@LOGO_HERO@@': logo('myarc-matte.png', 960, {
        'radius': 48, 'offset': (0, 40), 'color': (24, 36, 50, 46), 'padding': 240,
    }),
    # 2x the 74rem content width. The peek and the full-size dialog share one embedded copy per theme.
    '@@PRODUCT_SHOT_LIGHT@@': screenshot('product-window-light.png', 2368, 'product-window-light.webp'),
    '@@PRODUCT_SHOT_DARK@@': screenshot('product-window-dark.png', 2368, 'product-window-dark.webp'),
    '@@DEMO_WALLPAPER_LIGHT@@': uri('image/webp', (ROOT / 'assets' / 'demo-wallpaper-light.webp').read_bytes()),
    '@@DEMO_WALLPAPER_DARK@@': uri('image/webp', (ROOT / 'assets' / 'demo-wallpaper-dark.webp').read_bytes()),
    '@@XKCD_STANDARDS@@': uri('image/png', (ROOT / 'assets' / 'xkcd-standards.png').read_bytes()),
    '@@MW_BG@@': uri('image/webp', (ROOT / 'assets' / 'mw-bg.webp').read_bytes()),
    '@@MW_FAVICON@@': uri('image/svg+xml', (ROOT / 'assets' / 'mw-favicon.svg').read_bytes()),
    '@@MW_LOGO@@': uri('image/svg+xml', (ROOT / 'assets' / 'mw-logo.svg').read_bytes()),
    '@@PROMO_VIDEO@@': '/myarc-promo.mp4?v=' + hashlib.sha256((ROOT / 'myarc-promo.mp4').read_bytes()).hexdigest()[:12],
    '@@PROMO_POSTER@@': uri('image/webp', (ROOT / 'myarc-promo-poster.webp').read_bytes()),
    '@@GRAIN@@': uri('image/webp', grain_raw),
    '@@FAVICON@@': uri('image/png', (BRAND / 'exports' / 'mark-matte-128.png').read_bytes()),
    '@@HEART@@': heart,
}
notices = {
    'Outfit': (ASSETS / 'Outfit-OFL.txt').read_text(),
    'Lucide': (ASSETS / 'Lucide-LICENSE.txt').read_text(),
    'artwork': 'User-supplied ribbon logos. Original grain and custom wordmark generated for myArc. See repository ATTRIBUTION.md for provenance and rights limitations.',
}
notice_json = json.dumps(notices, ensure_ascii=True).replace('<', '\\u003c')


def embed(template, prefix=None):
    assert len(template.encode()) < 1_000_000, 'Page template is unexpectedly large'
    for token, value in assets.items():
        if token not in template:
            continue
        if prefix is not None and value.startswith('data:'):
            mime, encoded = value[5:].split(';base64,', 1)
            data = base64.b64decode(encoded)
            suffix = {'font/woff2': 'woff2', 'image/svg+xml': 'svg', 'image/webp': 'webp', 'image/png': 'png'}[mime]
            name = token.strip('@').lower().replace('_', '-') + '.' + hashlib.sha256(data).hexdigest()[:12] + '.' + suffix
            folder = ROOT / 'blog/_assets'
            folder.mkdir(exist_ok=True)
            (folder / name).write_bytes(data)
            value = prefix + '_assets/' + name
        template = template.replace(token, value)
    assert not re.search(r'@@[A-Z_]+@@', template), 'Unresolved asset token'
    template = template.replace('</head>', f'<script type="application/json" id="asset-notices">{notice_json}</script>\n</head>', 1)
    assert template.rstrip().endswith('</html>'), 'Incomplete HTML document'
    return template


def _build_og():
    with Image.open(ROOT / 'og-image.png') as image:
        out = io.BytesIO()
        image.save(out, format='WEBP', quality=90, method=6)
        return out.getvalue()


(ROOT / 'og-image.webp').write_bytes(cached_bytes('og-image', (ROOT / 'og-image.png').read_bytes(), _build_og))

try:
    release = read_release(ROOT)
    changelog = load_changelog(ROOT)
    check_release(changelog, release)
except ValueError as error:
    raise SystemExit(f'Release data invalid: {error}') from None
template = apply_release((ROOT / 'index.template.html').read_text(), release, changelog_dialog(changelog, release))
try:
    docs = load_docs(ROOT) + [design_system_doc()]
    posts = build_blog(ROOT, template, embed, ['https://myarc.dev/download/', SCREENSHOTS_URL, IPAD_URL, BENCHMARKS_URL, FROM_ARC_URL, CHANGELOG_URL, DOCS_URL] + [doc.url for doc in docs])
    build_docs(ROOT, template, embed, docs)
except (ValueError, OSError, RecursionError) as error:
    raise SystemExit(f'Blog build failed: {error}') from None
build_download(ROOT, template, embed, release)
build_ipad(ROOT, template, embed)
bench_results = build_benchmarks(ROOT, template, embed)
build_from_arc(ROOT, template, embed, bench_results)
build_changelog_page(ROOT, template, embed, changelog, release)
(ROOT / 'download' / 'release.json').write_bytes((ROOT / 'release.json').read_bytes())
build_screenshots(ROOT, template, embed)
build_welcome(ROOT, template, embed)
(ROOT / 'appcast.xml').write_text(appcast(release))
template = template.replace('</style>', BENCHMARKS_CSS + '  </style>', 1)
template = template.replace('@@CLI_SECTION@@', cli_section(bench_results), 1)
template = template.replace('@@BENCHMARKS@@', benchmarks_section(bench_results), 1)
template = template.replace('</head>', '<link rel="alternate" type="text/markdown" href="https://myarc.dev/index.md" title="Markdown">\n<link rel="alternate" type="text/plain" href="https://myarc.dev/llms.txt" title="Site context">\n</head>', 1)
html = embed(template)
(ROOT / 'index.html').write_text(html)
build_discovery(ROOT, html, posts, docs)
print(f'Built {ROOT / "index.html"}: {len(html.encode()):,} bytes. All visual assets embedded.')
