"""Build the dedicated /screenshots/ gallery page showcasing macOS and Linux features."""
from concurrent.futures import ThreadPoolExecutor
from html import escape
from pathlib import Path
import hashlib
import json
import re
import shutil

from PIL import Image

from blog import page_shell

URL = 'https://myarc.dev/screenshots/'
TITLE = 'Screenshots'
SUMMARY = 'Real screenshots of myArc on macOS and Linux: Spaces, Profiles, Command Bar, Peek, Split View, Boosts, RSS, Agent Space, and verified Linux distros.'
LEDE = 'Real captures from macOS and Linux — full windows alongside zoomed details showing how Spaces, Profiles, and multitasking work.'

# Each group has (slug, title, subtitle, shots).
# Each shot dict:
#   id: stable slug
#   os: 'macos' | 'linux'
#   crop: bool (True for zoomed detail shots)
#   title: short feature title
#   caption: concise 1-line explanation
#   src: either ('linux', 'filename.png') from site/screenshots-src/linux/,
#        ('root', 'filename.webp') from site/,
#        or ('blog', 'post-slug/prefix') resolved to the full-size hashed WebP in site/blog/.
GROUPS = [
    (
        'workspace',
        'Workspace & Themes',
        'Sidebar-first browsing in light and dark mode, with per-Space color gradients.',
        [
            {
                'id': 'macos-dark',
                'os': 'macos',
                'crop': False,
                'title': 'Dark mode with Liquid Glass',
                'caption': 'Dusk indigo-to-plum gradient behind a translucent sidebar and rounded page card on macOS.',
                'src': ('macos', 'macos-dark.png'),
            },
            {
                'id': 'linux-dark',
                'os': 'linux',
                'crop': False,
                'title': 'Wayland dark mode',
                'caption': 'Native Wayland on Linux with the seamless Dusk Space gradient and integrated left window controls.',
                'src': ('linux', 'linux-dark-wayland.png'),
            },
            {
                'id': 'macos-light',
                'os': 'macos',
                'crop': False,
                'title': 'Light mode workspace',
                'caption': 'Pinned folders, Favorites, and Spaces in light appearance on macOS.',
                'src': ('macos', 'macos-light.png'),
            },
            {
                'id': 'linux-light',
                'os': 'linux',
                'crop': False,
                'title': 'Wayland light mode',
                'caption': 'Seamless pale lavender Space gradient flowing from the sidebar around the page card on Linux.',
                'src': ('linux', 'linux-light-wayland.png'),
            },
            {
                'id': 'macos-two-themes',
                'os': 'macos',
                'crop': False,
                'title': 'Distinct Space themes',
                'caption': 'Each Space keeps its own tint and opacity so switching contexts is instant and unmistakable.',
                'src': ('macos', 'macos-two-themes.png'),
            },
            {
                'id': 'macos-theme-picker',
                'os': 'macos',
                'crop': True,
                'title': 'Space theme picker',
                'caption': 'Pick any color and tint strength per Space with live sidebar preview.',
                'src': ('macos', 'macos-theme-picker-crop.png'),
            },
            {
                'id': 'linux-theme-picker',
                'os': 'linux',
                'crop': True,
                'title': 'Space theme picker on Linux',
                'caption': 'Choose a Space color swatch and opacity slider with instant sidebar tinting on Wayland.',
                'src': ('linux', 'linux-theme-picker-crop.png'),
            },
        ],
    ),
    (
        'spaces-profiles',
        'Spaces & Profiles',
        'Keep work and personal cookies, logins, and extensions isolated inside one window.',
        [
            {
                'id': 'linux-profiles',
                'os': 'linux',
                'crop': True,
                'title': 'Profiles & auto-archive',
                'caption': 'Each Profile isolates cookies and logins, with per-Profile auto-archive timing (12h to 30d).',
                'src': ('linux', 'linux-profiles-crop.png'),
            },
            {
                'id': 'macos-profile-menu',
                'os': 'macos',
                'crop': True,
                'title': 'Switching Profiles in one window',
                'caption': 'Assign any Space to a Profile without juggling separate browser windows.',
                'src': ('macos', 'macos-profiles-crop.png'),
            },
            {
                'id': 'linux-space-menu',
                'os': 'linux',
                'crop': True,
                'title': 'Space actions menu',
                'caption': 'Change icon, rename, edit theme color, or export a Space as standard Netscape HTML.',
                'src': ('linux', 'linux-space-menu-crop.png'),
            },
            {
                'id': 'macos-icon-picker',
                'os': 'macos',
                'crop': True,
                'title': 'Space icons & emoji',
                'caption': 'Icons first — choose from 45 filled icons or search Unicode 15.1 emoji for every Space.',
                'src': ('macos', 'macos-icon-picker-crop.png'),
            },
            {
                'id': 'linux-icon-picker',
                'os': 'linux',
                'crop': True,
                'title': 'Space icons & emoji on Linux',
                'caption': 'Searchable Space icon and Unicode emoji picker in the Linux sidebar.',
                'src': ('linux', 'linux-icon-picker-crop.png'),
            },
            {
                'id': 'macos-library-spaces',
                'os': 'macos',
                'crop': False,
                'title': 'Library & Space cards',
                'caption': 'Jump between Spaces, inspect archived tabs, and browse downloads from the Library.',
                'src': ('macos', 'macos-library-spaces.png'),
            },
            {
                'id': 'linux-library-spaces',
                'os': 'linux',
                'crop': False,
                'title': 'Library & Space cards on Linux',
                'caption': 'Browse Spaces, media, downloads, Boosts, and archived tabs side by side in the Library.',
                'src': ('linux', 'linux-library-spaces.png'),
            },
        ],
    ),
    (
        'navigation',
        'Navigation & Multitasking',
        'Keyboard-first Command Bar, Peek cards, Split View, and Little Arc.',
        [
            {
                'id': 'macos-command-bar',
                'os': 'macos',
                'crop': False,
                'title': 'Command Bar',
                'caption': 'Press ⌘L or ⌘T to jump to open tabs, search, switch Spaces, or trigger browser actions.',
                'src': ('macos', 'macos-command-bar.png'),
            },
            {
                'id': 'linux-command-bar',
                'os': 'linux',
                'crop': True,
                'title': 'Command Bar on Linux',
                'caption': 'Ctrl+L / Ctrl+T opens the same centered Command Bar over the Dusk canvas.',
                'src': ('linux', 'linux-command-bar-crop.png'),
            },
            {
                'id': 'macos-peek',
                'os': 'macos',
                'crop': False,
                'title': 'Peek cards',
                'caption': 'Links from pinned tabs and Favorites open in a card over the current page — keep, split, or dismiss.',
                'src': ('macos', 'macos-peek.png'),
            },
            {
                'id': 'linux-peek',
                'os': 'linux',
                'crop': False,
                'title': 'Peek cards on Linux',
                'caption': 'Preview external links from pinned tabs in a floating card with expand and split controls.',
                'src': ('linux', 'linux-peek.png'),
            },
            {
                'id': 'macos-split-view',
                'os': 'macos',
                'crop': False,
                'title': 'Split View',
                'caption': 'Place two tabs side by side or stacked in one pane, with keyboard shortcuts to swap or close.',
                'src': ('macos', 'macos-split-view.png'),
            },
            {
                'id': 'linux-split-view',
                'os': 'linux',
                'crop': False,
                'title': 'Split View on Linux',
                'caption': 'Two tabs side by side in one Space with per-pane URL bars and keyboard focus switching.',
                'src': ('linux', 'linux-split-view.png'),
            },
            {
                'id': 'macos-little-arc',
                'os': 'macos',
                'crop': False,
                'title': 'Little Arc',
                'caption': 'Links from Slack, mail, or terminals open in a lightweight window you can promote to any Space.',
                'src': ('macos', 'macos-little-arc.png'),
            },
            {
                'id': 'linux-little-arc',
                'os': 'linux',
                'crop': False,
                'title': 'Little Arc on Linux',
                'caption': 'Floating Little Arc window with its own Wayland app_id and one-key promotion into any Space.',
                'src': ('linux', 'linux-little-arc.png'),
            },
            {
                'id': 'macos-folder-open-links',
                'os': 'macos',
                'crop': False,
                'title': 'Folders keep open links in view',
                'caption': 'A collapsed folder still lists every pinned link that is open, and hides the ones that are not.',
                'src': ('macos', 'macos-folder-open-links.png'),
            },
            {
                'id': 'macos-multi-select',
                'os': 'macos',
                'crop': False,
                'title': 'Select several tabs',
                'caption': 'Shift-click or Cmd-click tabs, then drag them into a folder together and they keep their order.',
                'src': ('macos', 'macos-multi-select.png'),
            },
        ],
    ),
    (
        'extras',
        'Boosts, RSS & Agents',
        'Built-in page customization, native feed reading, Arc import, and opt-in agent control.',
        [
            {
                'id': 'macos-boosts',
                'os': 'macos',
                'crop': False,
                'title': 'Boosts editor',
                'caption': 'Restyle any site with custom colors, fonts, CSS, and an element zapper saved locally.',
                'src': ('macos', 'macos-boosts.png'),
            },
            {
                'id': 'linux-boosts',
                'os': 'linux',
                'crop': False,
                'title': 'Boosts editor on Linux',
                'caption': 'Customize site colors, typography, zapped elements, and CSS locally from the sidebar.',
                'src': ('linux', 'linux-boosts.png'),
            },
            {
                'id': 'macos-rss',
                'os': 'macos',
                'crop': False,
                'title': 'Built-in RSS reader',
                'caption': 'Subscribe to feeds directly in the sidebar and read clean articles without a third-party service.',
                'src': ('macos', 'macos-rss.png'),
            },
            {
                'id': 'linux-rss',
                'os': 'linux',
                'crop': False,
                'title': 'Built-in RSS reader on Linux',
                'caption': 'Native feed view with instant post filtering and one-click sidebar subscriptions.',
                'src': ('linux', 'linux-rss.png'),
            },
            {
                'id': 'macos-agent-space',
                'os': 'macos',
                'crop': False,
                'title': 'Opt-in Agent Space',
                'caption': 'AI is off by default; when enabled, agents work inside a dedicated Space via CLI or MCP.',
                'src': ('macos', 'macos-agent-space.png'),
            },
            {
                'id': 'macos-arc-import',
                'os': 'macos',
                'crop': True,
                'title': 'Import from Arc preview',
                'caption': 'Preview Profiles, Spaces, folders, and pinned tabs before importing — zero duplicates on re-import.',
                'src': ('macos', 'macos-arc-import-crop.png'),
            },
        ],
    ),
    (
        'settings',
        'Settings & Shortcuts',
        'Remap 84 commands, pick whether websites or myArc win shortcut conflicts, route links with Air Traffic Control, and add Site Search shortcuts.',
        [
            {
                'id': 'linux-shortcuts',
                'os': 'linux',
                'crop': False,
                'title': 'Custom Shortcuts & website priority on Linux',
                'caption': 'Rebind 84 commands and choose Prefer Websites or Prefer myArc per shortcut, with quick double-press override.',
                'src': ('linux', 'linux-shortcuts.png'),
            },
            {
                'id': 'macos-shortcuts',
                'os': 'macos',
                'crop': False,
                'title': 'Custom Shortcuts & website priority on macOS',
                'caption': 'Rebind 84 commands and choose Prefer Websites or Prefer myArc per shortcut, with quick double-press override.',
                'src': ('macos', 'macos-shortcuts.png'),
            },
            {
                'id': 'macos-air-traffic-control',
                'os': 'macos',
                'crop': False,
                'title': 'Air Traffic Control',
                'caption': 'Route matching URLs to specific Spaces or Profiles, or send links straight to Little Arc.',
                'src': ('blog', 'arc-parity/air-traffic-control'),
            },
            {
                'id': 'macos-site-search',
                'os': 'macos',
                'crop': False,
                'title': 'Site Search shortcuts',
                'caption': 'Configure custom site shortcuts with %s queries and per-site command bar glow colors.',
                'src': ('blog', 'arc-parity/search'),
            },
        ],
    ),
]


def _resolve_blog_webp(root, spec):
    """Find the full-size hashed WebP emitted by build_blog for 'slug/stem'."""
    slug, stem = spec.split('/', 1)
    folder = Path(root) / 'blog' / slug
    matches = sorted(
        p for p in folder.glob(f'{stem}.*.webp')
        if not p.name.endswith('.960.webp')
    )
    if not matches:
        raise ValueError(f'screenshots: missing blog image {spec!r} in {folder}')
    return matches[0]


def _encode_cached_webp(cache_dir, src_path, quality, max_width=1400):
    """Encode src_path to <=max_width WebP, reusing a content-addressed cache."""
    raw = src_path.read_bytes()
    key = hashlib.sha256(f'{quality}:{max_width}:'.encode() + raw).hexdigest()[:20]
    cached_webp = cache_dir / f'{key}.webp'
    cached_meta = cache_dir / f'{key}.json'
    if cached_webp.is_file() and cached_meta.is_file():
        meta = json.loads(cached_meta.read_text())
        return cached_webp.read_bytes(), meta['w'], meta['h']
    with Image.open(src_path) as image:
        image = image.convert('RGBA')
        if image.width > max_width:
            new_h = round(image.height * max_width / image.width)
            image = image.resize((max_width, new_h), Image.Resampling.LANCZOS)
        w, h = image.size
        tmp = cache_dir / f'.{key}.tmp.webp'
        image.save(tmp, format='WEBP', quality=quality, method=6)
    data = tmp.read_bytes()
    tmp.replace(cached_webp)
    cached_meta.write_text(json.dumps({'w': w, 'h': h}))
    return data, w, h


def _emit_media(root, media_dir, cache_dir, shot):
    """Copy or convert one screenshot into screenshots/media/ as <=1400px WebP.

    Returns (relative_href, width, height).
    """
    kind, ref = shot['src']
    if kind in ('linux', 'macos'):
        src_path = Path(root) / 'screenshots-src' / kind / ref
        if not src_path.is_file():
            raise ValueError(f'screenshots: missing {kind} source {src_path}')
        data, w, h = _encode_cached_webp(cache_dir, src_path, quality=86)
        digest = hashlib.sha256(data).hexdigest()[:12]
        name = f'{shot["id"]}.{digest}.webp'
        (media_dir / name).write_bytes(data)
        return f'media/{name}', w, h

    if kind == 'root':
        src_path = Path(root) / ref
        if not src_path.is_file():
            raise ValueError(f'screenshots: missing root image {src_path}')
        data, w, h = _encode_cached_webp(cache_dir, src_path, quality=84)
        digest = hashlib.sha256(data).hexdigest()[:12]
        name = f'{shot["id"]}.{digest}.webp'
        (media_dir / name).write_bytes(data)
        return f'media/{name}', w, h

    if kind == 'blog':
        src_path = _resolve_blog_webp(root, ref)
        with Image.open(src_path) as image:
            w, h = image.size
        rel = f'../blog/{src_path.parent.name}/{src_path.name}'
        return rel, w, h

    raise ValueError(f'screenshots: unknown src kind {kind!r}')


CSS = '''
    .journal.screenshots-page { max-width: 72rem; padding: 3rem 0 5rem }
    .screenshots-page { --sc-border: color-mix(in srgb, currentColor 12%, transparent) }
    .sc-hero { max-width: 48rem }
    .screenshots-page h1 { font-size: 4rem; line-height: 1.02; letter-spacing: -.045em }
    .sc-lede { margin-top: 1.125rem; color: var(--quiet); font-size: 1.25rem; line-height: 1.48 }

    /* Platform filter pills */
    .sc-controls { display: flex; flex-wrap: wrap; align-items: center; justify-content: space-between; gap: 1rem; margin-top: 2rem; padding-bottom: 1.25rem; border-bottom: 1px solid var(--sc-border) }
    .sc-filters { display: flex; flex-wrap: wrap; gap: .5rem }
    .sc-filter { display: inline-flex; align-items: center; gap: .5rem; padding: .5rem 1rem; border-radius: 999px; border: 1px solid var(--sc-border); background: transparent; color: var(--text); font: inherit; font-size: .9375rem; font-weight: 600; cursor: pointer; transition: background-color .15s ease, border-color .15s ease, color .15s ease }
    .sc-filter:hover, .sc-filter:focus-visible { border-color: var(--link-solid); color: var(--link-solid) }
    .sc-filter[aria-pressed="true"] { background: var(--blue); border-color: var(--blue); color: #fff }
    .sc-count { font-size: .8125rem; font-weight: 500; opacity: .78; font-variant-numeric: tabular-nums }
    .sc-hint { color: var(--quiet); font-size: .9375rem }

    /* Feature groups */
    .sc-group { margin-top: 3.5rem }
    .sc-group[hidden] { display: none }
    .sc-group-head h2 { font-size: 2rem; letter-spacing: -.03em; line-height: 1.15 }
    .sc-group-head p { margin-top: .375rem; color: var(--quiet); font-size: 1.0625rem }
    .sc-grid { display: grid; grid-template-columns: repeat(2, minmax(0, 1fr)); gap: 1.5rem; margin-top: 1.5rem }

    /* Screenshot cards */
    .sc-card { display: flex; flex-direction: column; margin: 0; border-radius: 1.25rem; border: 1px solid var(--sc-border); overflow: hidden; background: color-mix(in srgb, var(--page) 82%, transparent); transition: transform .2s var(--ease), border-color .2s ease }
    .sc-card[hidden] { display: none }
    .sc-card:hover { border-color: color-mix(in srgb, var(--link-solid) 45%, transparent) }
    @media (hover: hover) and (pointer: fine) and (prefers-reduced-motion: no-preference) {
      .sc-card:hover { transform: translateY(-2px) }
    }
    .sc-frame { display: flex; align-items: center; justify-content: center; aspect-ratio: 16 / 10; padding: .75rem; background: color-mix(in srgb, currentColor 4%, transparent); text-decoration: none; overflow: hidden }
    .sc-card[data-crop="true"] .sc-frame { padding: 1.125rem; background: radial-gradient(circle at 50% 40%, color-mix(in srgb, rgb(var(--link-rgb)) 9%, transparent), color-mix(in srgb, currentColor 5%, transparent)) }
    .sc-frame img { width: auto; height: auto; max-width: 100%; max-height: 100%; border-radius: .625rem; box-shadow: 0 .625rem 1.75rem -.75rem rgb(0 0 0 / .35) }
    .sc-meta { padding: 1.125rem 1.25rem 1.25rem }
    .sc-meta-top { display: flex; flex-wrap: wrap; align-items: center; justify-content: space-between; gap: .5rem }
    .sc-meta h3 { font-size: 1.125rem; font-weight: 600; letter-spacing: -.015em; line-height: 1.3 }
    .sc-badges { display: inline-flex; align-items: center; gap: .375rem }
    .sc-badge { display: inline-block; padding: .15rem .55rem; border-radius: 999px; font-size: .75rem; font-weight: 600; letter-spacing: .01em; border: 1px solid var(--sc-border); color: var(--quiet) }
    .sc-badge-os { color: var(--text); background: color-mix(in srgb, currentColor 6%, transparent) }
    .sc-badge-detail { color: var(--link-solid); border-color: rgb(var(--link-rgb) / .35); background: rgb(var(--link-rgb) / .08) }
    .sc-meta p { margin-top: .375rem; color: var(--quiet); font-size: .9375rem; line-height: 1.48 }

    /* Lightbox */
    dialog.sc-lightbox { max-width: min(94vw, 88rem); max-height: 92vh; margin: auto; padding: 0; border: 1px solid rgb(255 255 255 / .14); border-radius: 1.25rem; background: #10131a; color: #f6f7fb; box-shadow: 0 2rem 5rem rgb(0 0 0 / .65); overflow: hidden }
    dialog.sc-lightbox::backdrop { background: rgb(8 10 16 / .82); -webkit-backdrop-filter: blur(8px); backdrop-filter: blur(8px) }
    .sc-lb-head { display: flex; align-items: center; justify-content: space-between; gap: 1rem; padding: .875rem 1.25rem; border-bottom: 1px solid rgb(255 255 255 / .1) }
    .sc-lb-title { font-weight: 600; font-size: 1rem }
    .sc-lb-actions { display: inline-flex; align-items: center; gap: .5rem }
    .sc-lb-pos { color: rgb(255 255 255 / .65); font-size: .875rem; font-variant-numeric: tabular-nums; margin-right: .25rem }
    .sc-lb-btn { padding: .375rem .75rem; border-radius: .5rem; border: 1px solid rgb(255 255 255 / .2); background: rgb(255 255 255 / .08); color: #fff; font: inherit; font-size: .875rem; font-weight: 500; cursor: pointer }
    .sc-lb-btn:hover, .sc-lb-btn:focus-visible { background: rgb(255 255 255 / .18) }
    .sc-lb-stage { display: flex; align-items: center; justify-content: center; padding: 1.25rem; max-height: calc(92vh - 8rem); overflow: auto }
    .sc-lb-stage img { max-width: 100%; max-height: calc(92vh - 10.5rem); width: auto; height: auto; border-radius: .625rem }
    .sc-lb-cap { padding: 0 1.25rem 1.125rem; color: rgb(255 255 255 / .78); font-size: .9375rem; text-align: center }

    @media (prefers-color-scheme: dark) {
      .screenshots-page { --sc-border: rgb(255 255 255 / .12) }
      .sc-card { background: color-mix(in srgb, var(--panel) 58%, transparent) }
    }
    @media (max-width: 52rem) {
      .sc-grid { grid-template-columns: minmax(0, 1fr) }
      .screenshots-page h1 { font-size: 2.75rem }
    }
    @media (prefers-reduced-motion: reduce) {
      .sc-card, .sc-filter { transition: none }
    }
'''

SCRIPT = """<script>
  (() => {
    const filters = [...document.querySelectorAll('.sc-filter')]
    const cards = [...document.querySelectorAll('.sc-card')]
    const groups = [...document.querySelectorAll('.sc-group')]
    const applyFilter = (os) => {
      filters.forEach((btn) => btn.setAttribute('aria-pressed', String(btn.dataset.filter === os)))
      cards.forEach((card) => { card.hidden = os !== 'all' && card.dataset.os !== os })
      groups.forEach((group) => { group.hidden = !group.querySelector('.sc-card:not([hidden])') })
    }
    filters.forEach((btn) => btn.addEventListener('click', () => applyFilter(btn.dataset.filter)))
    const param = new URLSearchParams(location.search).get('os')
    if (param === 'macos' || param === 'linux') applyFilter(param)

    const dialog = document.getElementById('sc-lightbox')
    if (!dialog || typeof dialog.showModal !== 'function') return
    const img = dialog.querySelector('img')
    const title = dialog.querySelector('.sc-lb-title')
    const cap = dialog.querySelector('.sc-lb-cap')
    const pos = dialog.querySelector('.sc-lb-pos')
    let visible = []
    let index = 0
    let opener = null

    const render = () => {
      const card = visible[index]
      if (!card) return
      const link = card.querySelector('.sc-frame')
      const thumb = link.querySelector('img')
      img.src = link.href
      img.alt = thumb.alt
      title.textContent = card.dataset.title + ' · ' + (card.dataset.os === 'macos' ? 'macOS' : 'Linux')
      cap.textContent = card.dataset.caption
      pos.textContent = (index + 1) + ' / ' + visible.length
    }
    const step = (delta) => {
      if (!visible.length) return
      index = (index + delta + visible.length) % visible.length
      render()
    }
    cards.forEach((card) => {
      const link = card.querySelector('.sc-frame')
      link.setAttribute('aria-haspopup', 'dialog')
      link.addEventListener('click', (event) => {
        if (event.button !== 0 || event.metaKey || event.ctrlKey || event.shiftKey || event.altKey) return
        event.preventDefault()
        visible = cards.filter((c) => !c.hidden)
        index = Math.max(0, visible.indexOf(card))
        opener = link
        render()
        dialog.showModal()
      })
    })
    dialog.querySelector('[data-dir="-1"]').addEventListener('click', () => step(-1))
    dialog.querySelector('[data-dir="1"]').addEventListener('click', () => step(1))
    dialog.querySelector('[data-close]').addEventListener('click', () => dialog.close())
    dialog.addEventListener('click', (event) => { if (event.target === dialog) dialog.close() })
    dialog.addEventListener('keydown', (event) => {
      if (event.key === 'ArrowLeft') { event.preventDefault(); step(-1) }
      if (event.key === 'ArrowRight') { event.preventDefault(); step(1) }
    })
    dialog.addEventListener('close', () => { if (opener) opener.focus() })
  })()
</script>"""


def build_screenshots(root, template, embed):
    """Build site/screenshots/index.html, site/screenshots/index.md, and WebP media."""
    root = Path(root)
    folder = root / 'screenshots'
    media_dir = folder / 'media'
    cache_dir = root / '.cache' / 'screenshots'
    if folder.exists():
        shutil.rmtree(folder)
    media_dir.mkdir(parents=True)
    cache_dir.mkdir(parents=True, exist_ok=True)

    all_shots = [shot for _, _, _, shots in GROUPS for shot in shots]
    with ThreadPoolExecutor() as pool:
        media_map = dict(zip(
            (shot['id'] for shot in all_shots),
            pool.map(lambda s: _emit_media(root, media_dir, cache_dir, s), all_shots),
        ))

    counts = {'all': 0, 'macos': 0, 'linux': 0}
    sections_html = []
    md_lines = [f'HTML: {URL}', '', f'# {TITLE}', '', LEDE, '']

    for slug, group_title, subtitle, shots in GROUPS:
        cards_html = []
        md_lines += [f'## {group_title}', '', subtitle, '']
        for shot in shots:
            href, w, h = media_map[shot['id']]
            counts['all'] += 1
            counts[shot['os']] += 1
            os_label = 'macOS' if shot['os'] == 'macos' else 'Linux'
            detail_badge = '<span class="sc-badge sc-badge-detail">Detail</span>' if shot['crop'] else ''
            alt = f'{shot["title"]} ({os_label}): {shot["caption"]}'
            cards_html.append(
                f'<figure class="sc-card" data-os="{shot["os"]}" data-crop="{str(shot["crop"]).lower()}" '
                f'data-title="{escape(shot["title"], quote=True)}" data-caption="{escape(shot["caption"], quote=True)}">'
                f'<a class="sc-frame" href="{escape(href, quote=True)}">'
                f'<img src="{escape(href, quote=True)}" alt="{escape(alt, quote=True)}" width="{w}" height="{h}" loading="lazy" decoding="async">'
                '</a>'
                '<figcaption class="sc-meta">'
                '<div class="sc-meta-top">'
                f'<h3>{escape(shot["title"])}</h3>'
                f'<span class="sc-badges">{detail_badge}<span class="sc-badge sc-badge-os">{os_label}</span></span>'
                '</div>'
                f'<p>{escape(shot["caption"])}</p>'
                '</figcaption>'
                '</figure>'
            )
            kind_note = ' (detail crop)' if shot['crop'] else ''
            md_lines.append(f'- **{shot["title"]}** [{os_label}{kind_note}]: {shot["caption"]}')
        md_lines.append('')
        sections_html.append(
            f'<section class="sc-group" id="{slug}" aria-labelledby="sc-{slug}">'
            f'<div class="sc-group-head"><h2 id="sc-{slug}">{escape(group_title)}</h2><p>{escape(subtitle)}</p></div>'
            f'<div class="sc-grid">{"".join(cards_html)}</div>'
            '</section>'
        )

    body = (
        '<div class="sc-hero">'
        f'<h1 class="rise">{TITLE}</h1>'
        f'<p class="sc-lede rise">{escape(LEDE)}</p>'
        '</div>'
        '<div class="sc-controls" role="region" aria-label="Filter screenshots by platform">'
        '<div class="sc-filters">'
        f'<button type="button" class="sc-filter" data-filter="all" aria-pressed="true">All <span class="sc-count">{counts["all"]}</span></button>'
        f'<button type="button" class="sc-filter" data-filter="macos" aria-pressed="false">macOS <span class="sc-count">{counts["macos"]}</span></button>'
        f'<button type="button" class="sc-filter" data-filter="linux" aria-pressed="false">Linux <span class="sc-count">{counts["linux"]}</span></button>'
        '</div>'
        '<span class="sc-hint">Click any screenshot to inspect full size</span>'
        '</div>'
        + ''.join(sections_html)
        + '<dialog class="sc-lightbox" id="sc-lightbox" aria-label="Full-size screenshot">'
        '<div class="sc-lb-head">'
        '<span class="sc-lb-title"></span>'
        '<div class="sc-lb-actions">'
        '<span class="sc-lb-pos"></span>'
        '<button type="button" class="sc-lb-btn" data-dir="-1" aria-label="Previous screenshot">&larr;</button>'
        '<button type="button" class="sc-lb-btn" data-dir="1" aria-label="Next screenshot">&rarr;</button>'
        '<button type="button" class="sc-lb-btn" data-close>Close</button>'
        '</div></div>'
        '<div class="sc-lb-stage"><img src="" alt=""></div>'
        '<p class="sc-lb-cap"></p>'
        '</dialog>'
    )

    page = page_shell(template, TITLE, SUMMARY, URL, body)
    schema = {'@context': 'https://schema.org', '@graph': [
        {'@type': 'WebPage', 'name': TITLE, 'description': SUMMARY, 'url': URL, 'inLanguage': 'en',
         'isPartOf': {'@type': 'WebSite', 'name': 'myArc', 'url': 'https://myarc.dev/'}},
        {'@type': 'BreadcrumbList', 'itemListElement': [
            {'@type': 'ListItem', 'position': 1, 'name': 'myArc', 'item': 'https://myarc.dev/'},
            {'@type': 'ListItem', 'position': 2, 'name': TITLE, 'item': URL}]}]}
    page = re.sub(
        r'(<script type="application/ld\+json">).*?(</script>)',
        lambda match: match[1] + json.dumps(schema).replace('<', '\\u003c') + match[2],
        page, count=1, flags=re.S,
    )
    page = page.replace(' aria-current="page"', '').replace(
        '<main id="main" class="journal">',
        '<main id="main" class="journal screenshots-page">',
        1,
    )
    page = page.replace('class="screenshots-link"', 'class="screenshots-link" aria-current="page"')
    page = page.replace('</style>', CSS + '  </style>', 1)
    page = page.replace('</body>', SCRIPT + '</body>', 1)
    (folder / 'index.html').write_text(embed(page, '../blog/'))
    (folder / 'index.md').write_text('\n'.join(md_lines) + '\n')
    print(f'Built screenshots gallery: {counts["all"]} shots ({counts["macos"]} macOS, {counts["linux"]} Linux)')
    return counts
