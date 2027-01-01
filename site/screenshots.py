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
SUMMARY = 'Real screenshots of myArc on macOS, Linux, and iPadOS: Spaces, Profiles, Command Bar, Peek, Split View, Boosts, RSS, Agent Space, and verified Linux distros.'
LEDE = 'Real captures from macOS, Linux, and iPadOS, grouped by feature so the platforms sit side by side.'

# Each group is (slug, title, subtitle, features); each feature is (slug, title, shots).
# Group and feature slugs become anchor ids, so keep them unique and stable.
# Each shot dict, macOS before Linux inside a feature:
#   id: stable slug
#   os: 'macos' | 'linux'
#   crop: bool (True for zoomed detail shots)
#   caption: one line; the feature heading and the OS badge already name the feature and platform
#   src: either ('linux' | 'macos', 'filename.png') from site/screenshots-src/<os>/,
#        ('root', 'filename.webp') from site/,
#        or ('blog', 'post-slug/prefix') resolved to the full-size hashed WebP in site/blog/.
GROUPS = [
    (
        'workspace',
        'Workspace & Themes',
        'Sidebar-first browsing in light and dark mode, with a color gradient per Space.',
        [
            ('dark-mode', 'Dark mode', [
                    {'id': 'macos-dark', 'ver': 'v2026.12.12', 'os': 'macos', 'crop': False, 'src': ('macos', 'macos-dark.png'),
                     'caption': 'Dusk indigo-to-plum gradient behind a translucent Liquid Glass sidebar and a rounded page card.'},
                    {'id': 'linux-dark', 'ver': 'v2026.12.12', 'os': 'linux', 'crop': False, 'src': ('linux', 'linux-dark-wayland.png'),
                     'caption': 'Native Wayland with the same Dusk gradient and window controls built into the sidebar.'},
                    {'id': 'ipados-dark', 'ver': 'Public TestFlight', 'os': 'ipados', 'crop': False, 'src': ('ipados', 'ipados-dark.png'),
                     'caption': 'Native SwiftUI sidebar, Favorites, pinned folders and Dusk gradient around a rounded WebKit page card.'},
            ]),
            ('toolbar', 'Show Toolbar', [
                    {'id': 'macos-toolbar', 'ver': 'v1.1.3', 'os': 'macos', 'crop': False, 'src': ('macos', 'macos-toolbar.png'),
                     'caption': '⌘⇧D puts navigation, the address bar, and pinned extensions inside a card-wide top pill.'},
                    {'id': 'linux-toolbar', 'os': 'linux', 'crop': False, 'src': ('linux', 'linux-toolbar.png'),
                     'caption': 'Ctrl+Shift+D moves navigation above the page and leaves more room for tabs.'},
            ]),
            ('sidebar-on-right', 'Sidebar on Right', [
                    {'id': 'macos-sidebar-right', 'ver': 'v1.1.0', 'os': 'macos', 'crop': False, 'src': ('macos', 'macos-sidebar-right.png'),
                     'caption': 'Dock the sidebar on the right from Browser Layout; the setting is saved per Profile.'},
            ]),
            ('light-mode', 'Light mode', [
                    {'id': 'macos-light', 'ver': 'v2026.12.03', 'os': 'macos', 'crop': False, 'src': ('macos', 'macos-light.png'),
                     'caption': 'Pinned folders, Favorites and Spaces in light appearance.'},
                    {'id': 'linux-light', 'ver': 'v1.1.5', 'os': 'linux', 'crop': False, 'src': ('linux', 'linux-light-wayland.png'),
                     'caption': 'A pale lavender Space gradient runs from the sidebar around the page card.'},
                    {'id': 'ipados-light', 'ver': 'Public TestFlight', 'os': 'ipados', 'crop': False, 'src': ('ipados', 'ipados-light.png'),
                     'caption': 'The same lavender-to-blue Space gradient frames the sidebar and page card in light appearance.'},
            ]),
            ('space-themes', 'Space themes', [
                    {'id': 'macos-two-themes', 'ver': 'v2026.12.12', 'os': 'macos', 'crop': False, 'src': ('macos', 'macos-two-themes.png'),
                     'caption': 'A red Work Space. Each Space keeps its own tint and opacity, so you can tell at a glance which one you are in.'},
                    {'id': 'linux-space-theme', 'ver': 'v2026.12.13', 'os': 'linux', 'crop': False, 'src': ('linux', 'linux-space-theme.png'),
                     'caption': 'The same red runs through the sidebar and around the page card.'},
                    {'id': 'ipados-space-theme', 'ver': 'Public TestFlight', 'os': 'ipados', 'crop': False, 'src': ('ipados', 'ipados-space-theme.png'),
                     'caption': 'A crimson-to-plum Work Space using the same Rust workspace theme fields and grain as desktop.'},
                    {'id': 'macos-theme-picker', 'ver': 'v2026.12.12', 'os': 'macos', 'crop': True, 'src': ('macos', 'macos-theme-picker-crop.png'),
                     'caption': 'Drag dots on the spatial color pad to blend a two-stop gradient, set opacity, tilt the angle dial and add grain.'},
                    {'id': 'linux-theme-picker', 'ver': 'v2026.12.12', 'os': 'linux', 'crop': True, 'src': ('linux', 'linux-theme-picker-crop.png'),
                     'caption': 'Double-click the pad to add a second stop, flip the gradient, adjust opacity and grain, and watch the sidebar update live.'},
            ]),
        ],
    ),
    (
        'spaces-profiles',
        'Spaces & Profiles',
        'Keep work and personal cookies, logins and extensions apart inside one window.',
        [
            ('profiles', 'Profiles', [
                    {'id': 'macos-profile-menu', 'ver': 'v2026.12.12', 'os': 'macos', 'crop': True, 'src': ('macos', 'macos-profiles-crop.png'),
                     'caption': 'Assign any Space to a Profile without juggling separate browser windows.'},
                    {'id': 'linux-profiles', 'ver': 'v2026.12.12', 'os': 'linux', 'crop': True, 'src': ('linux', 'linux-profiles-crop.png'),
                     'caption': 'Each Profile isolates cookies and logins, and sets its own auto-archive time from 12 hours to 30 days.'},
            ]),
            ('space-menu', 'Space menu', [
                    {'id': 'linux-space-menu', 'ver': 'v2026.12.03', 'os': 'linux', 'crop': True, 'src': ('linux', 'linux-space-menu-crop.png'),
                     'caption': 'Change the icon, rename, edit the theme color, or export a Space as standard Netscape HTML.'},
            ]),
            ('space-icons', 'Space icons & emoji', [
                    {'id': 'macos-icon-picker', 'ver': 'v2026.12.13', 'os': 'macos', 'crop': True, 'src': ('macos', 'macos-icon-picker-crop.png'),
                     'caption': 'Choose from 45 filled icons, or search Unicode 15.1 emoji, for every Space.'},
                    {'id': 'linux-icon-picker', 'ver': 'v2026.12.13', 'os': 'linux', 'crop': True, 'src': ('linux', 'linux-icon-picker-crop.png'),
                     'caption': 'The same searchable icon and emoji picker in the sidebar.'},
            ]),
            ('library', 'Library', [
                    {'id': 'macos-library-spaces', 'ver': 'v2026.12.03', 'os': 'macos', 'crop': False, 'src': ('macos', 'macos-library-spaces.png'),
                     'caption': 'Jump between Spaces, inspect archived tabs and browse downloads.'},
                    {'id': 'linux-library-spaces', 'ver': 'v2026.12.07', 'os': 'linux', 'crop': False, 'src': ('linux', 'linux-library-spaces.png'),
                     'caption': 'Spaces, media, downloads, Boosts and archived tabs side by side.'},
            ]),
        ],
    ),
    (
        'navigation',
        'Navigation & Multitasking',
        'Keyboard-first Command Bar, Peek cards, Split View, Little Arc and folders.',
        [
            ('command-bar', 'Command Bar', [
                    {'id': 'macos-command-bar', 'ver': 'v2026.12.03', 'os': 'macos', 'crop': False, 'src': ('macos', 'macos-command-bar.png'),
                     'caption': 'Press ⌘L or ⌘T to jump to open tabs, search, switch Spaces or run browser actions.'},
                    {'id': 'linux-command-bar', 'ver': 'v2026.12.12', 'os': 'linux', 'crop': False, 'src': ('linux', 'linux-command-bar.png'),
                     'caption': 'Ctrl+L or Ctrl+T opens the same centered Command Bar to switch tabs or open URLs.'},
                    {'id': 'ipados-command-bar', 'ver': 'Public TestFlight', 'os': 'ipados', 'crop': False, 'src': ('ipados', 'ipados-command-bar.png'),
                     'caption': 'Tap the address pill or press ⌘L to jump across open tabs, pinned items, Favorites and slash commands.'},
            ]),
            ('favorite-badges', 'Favorite unread badges', [
                    {'id': 'macos-favorite-badges', 'ver': 'main', 'os': 'macos', 'crop': False, 'src': ('macos', 'macos-favorite-badges.png'),
                     'caption': 'Inbox shows six unread messages. Team chat shows a dot instead of its count.'},
            ]),
            ('peek', 'Peek', [
                    {'id': 'macos-peek', 'ver': 'v2026.12.03', 'os': 'macos', 'crop': False, 'src': ('macos', 'macos-peek.png'),
                     'caption': 'Links from pinned tabs and Favorites open in a card over the current page. Keep it, split it or dismiss it.'},
                    {'id': 'linux-peek', 'ver': 'v2026.12.07', 'os': 'linux', 'crop': False, 'src': ('linux', 'linux-peek.png'),
                     'caption': 'The Peek card floats over the page with expand and split controls.'},
            ]),
            ('split-view', 'Split View', [
                    {'id': 'macos-split-view', 'ver': 'v2026.12.12', 'os': 'macos', 'crop': False, 'src': ('macos', 'macos-split-view.png'),
                     'caption': 'Two tabs side by side or stacked in one pane, with shortcuts to swap or close them.'},
                    {'id': 'linux-split-view', 'ver': 'v2026.12.12', 'os': 'linux', 'crop': False, 'src': ('linux', 'linux-split-view.png'),
                     'caption': 'Each pane has its own URL bar, and a shortcut moves focus between them.'},
            ]),
            ('little-arc', 'Little Arc', [
                    {'id': 'macos-little-arc', 'ver': 'v2026.12.07', 'os': 'macos', 'crop': False, 'src': ('macos', 'macos-little-arc.png'),
                     'caption': 'Links from Slack, mail or a terminal open in a lightweight window you can move into any Space.'},
                    {'id': 'linux-little-arc', 'ver': 'v2026.12.07', 'os': 'linux', 'crop': False, 'src': ('linux', 'linux-little-arc.png'),
                     'caption': 'The window has its own Wayland app_id, so tiling compositors can float it.'},
            ]),
            ('mini-player', 'Mini Player', [
                    {'id': 'macos-mini-player', 'ver': 'v2026.12.13', 'os': 'macos', 'crop': False, 'src': ('macos', 'macos-mini-player.png'),
                     'caption': 'Playing tabs show an inline speaker icon and dock a compact media card above the footer. Hover to reveal the title, PiP and close controls.'},
                    {'id': 'linux-mini-player', 'ver': 'v2026.12.13', 'os': 'linux', 'crop': False, 'src': ('linux', 'linux-mini-player.png'),
                     'caption': 'The same inline speaker indicator and hover-expanded media controls docked at the bottom of the sidebar.'},
            ]),
            ('picture-in-picture', 'Picture-in-Picture', [
                    {'id': 'macos-pip', 'ver': 'v2026.12.13', 'os': 'macos', 'crop': False, 'src': ('macos', 'macos-pip.png'),
                     'caption': 'Switch away from a playing video or click the PiP button to keep it floating over any tab.'},
                    {'id': 'linux-pip', 'ver': 'v2026.12.13', 'os': 'linux', 'crop': False, 'src': ('linux', 'linux-pip.png'),
                     'caption': 'Floating video playback stays on top while you browse, with automatic handoff configurable in Settings.'},
            ]),
            ('folders', 'Folders', [
                    {'id': 'macos-folder-open-links', 'ver': 'v2026.12.12', 'os': 'macos', 'crop': False, 'src': ('macos', 'macos-folder-open-links.png'),
                     'caption': 'A collapsed folder keeps the link you are viewing in sight and tucks the rest away.'},
            ]),
            ('multi-select', 'Multi-select', [
                    {'id': 'macos-multi-select', 'ver': 'v2026.12.07', 'os': 'macos', 'crop': False, 'src': ('macos', 'macos-multi-select.png'),
                     'caption': 'Shift-click or Cmd-click tabs, then drag them into a folder together and they keep their order.'},
            ]),
        ],
    ),
    (
        'extras',
        'Boosts, RSS & Agents',
        'Page customization, feed reading, Arc import and opt-in agent control, all built in.',
        [
            ('boosts', 'Boosts', [
                    {'id': 'macos-boosts', 'ver': 'v2026.12.03', 'os': 'macos', 'crop': False, 'src': ('macos', 'macos-boosts.png'),
                     'caption': 'Restyle any site with custom colors, fonts and CSS, and zap elements you do not want. Saved locally.'},
                    {'id': 'linux-boosts', 'ver': 'v2026.12.07', 'os': 'linux', 'crop': False, 'src': ('linux', 'linux-boosts.png'),
                     'caption': 'The same editor opens from the sidebar.'},
            ]),
            ('rss', 'RSS reader', [
                    {'id': 'macos-rss', 'ver': 'v2026.12.03', 'os': 'macos', 'crop': False, 'src': ('macos', 'macos-rss.png'),
                     'caption': 'Subscribe to feeds in the sidebar and read clean articles without a third-party service.'},
                    {'id': 'linux-rss', 'ver': 'v2026.12.07', 'os': 'linux', 'crop': False, 'src': ('linux', 'linux-rss.png'),
                     'caption': 'The feed view filters posts as you type and subscribes in one click.'},
            ]),
            ('local-development', 'Local development', [
                    {'id': 'macos-local-dev', 'ver': 'v2026.12.07', 'os': 'macos', 'crop': False, 'src': ('macos', 'macos-local-dev.png'),
                     'caption': 'Pages on localhost get an amber address field, a hairline around the page and a chip with the port on every local tab.'},
                    {'id': 'linux-local-dev', 'ver': 'v2026.12.07', 'os': 'linux', 'crop': False, 'src': ('linux', 'linux-local-dev.png'),
                     'caption': 'The same amber marker and port chips, with three local servers open at once.'},
            ]),
            ('browser-control-approval', 'Browser control approval', [
                    {'id': 'macos-control-approval', 'ver': 'v1.1.0', 'os': 'macos', 'crop': False, 'src': ('macos', 'macos-control-approval.png'),
                     'caption': 'The first tool to connect names itself and waits for your answer before it can open tabs or read pages.'},
                    {'id': 'linux-control-approval', 'ver': 'v2026.12.13', 'os': 'linux', 'crop': False, 'src': ('linux', 'linux-control-approval.png'),
                     'caption': 'The same approval prompt over the current page, naming the connecting CLI or MCP client before granting access.'},
            ]),
            ('agent-space', 'Agent Space', [
                    {'id': 'macos-agent-space', 'ver': 'v2026.12.08', 'os': 'macos', 'crop': False, 'src': ('macos', 'macos-agent-space.png'),
                     'caption': 'A connected tool works in its own Space, with a crimson Stop beside the title that revokes access before the next request.'},
                    {'id': 'linux-agent-space', 'ver': 'v2026.12.13', 'os': 'linux', 'crop': False, 'src': ('linux', 'linux-agent-space.png'),
                     'caption': 'Isolated tabs for the connected agent with the same crimson Stop button in the sidebar header.'},
            ]),
            ('arc-import', 'Import from another browser', [
                    {'id': 'macos-import-picker', 'ver': 'v1.1.0', 'os': 'macos', 'crop': False, 'src': ('macos', 'macos-import-picker.png'),
                     'caption': 'Import Spaces, pinned tabs, and bookmarks from Arc, Chrome, Safari, Firefox, Brave, Zen, Dia, or HTML bookmarks.'},
                    {'id': 'linux-arc-import', 'ver': 'v2026.12.12', 'os': 'linux', 'crop': True, 'src': ('linux', 'linux-arc-import-crop.png'),
                     'caption': 'Preview Profiles, Spaces, folders and pinned tabs before importing. Importing again adds no duplicates.'},
            ]),
        ],
    ),
    (
        'settings',
        'Settings & Shortcuts',
        'Remap 84 commands, decide whether websites or myArc win a shortcut conflict, route links with Air Traffic Control and add Site Search shortcuts.',
        [
            ('direct-sync', 'Direct Sync', [
                    {'id': 'macos-direct-sync-open', 'ver': 'v1.2.3', 'os': 'macos', 'crop': False, 'src': ('macos', 'macos-direct-sync-open.png'),
                     'caption': 'Pair a Mac and a Linux computer, then see every synced computer and which one is Main.'},
                    {'id': 'macos-direct-sync', 'ver': 'v1.2.3', 'os': 'macos', 'crop': False, 'src': ('macos', 'macos-direct-sync.png'),
                     'caption': 'Once paired, it is one row. The badge counts your other computers and turns red when sync needs attention.'},
                    {'id': 'linux-direct-sync-open', 'ver': 'v1.2.3', 'os': 'linux', 'crop': False, 'src': ('linux', 'linux-direct-sync-open.png'),
                     'caption': 'The same pair seen from the other computer, with the Mac as Main.'},
                    {'id': 'linux-direct-sync', 'ver': 'v1.2.3', 'os': 'linux', 'crop': False, 'src': ('linux', 'linux-direct-sync.png'),
                     'caption': 'Click the heading to open or close the details.'},
            ]),
            ('shortcuts', 'Shortcuts', [
                    {'id': 'macos-shortcuts', 'ver': 'v2026.12.13.1', 'os': 'macos', 'crop': False, 'src': ('macos', 'macos-shortcuts.png'),
                     'caption': 'Rebind 84 commands and choose Prefer Websites or Prefer myArc per shortcut. A quick double press overrides the choice.'},
                    {'id': 'linux-shortcuts', 'ver': 'v2026.12.13.1', 'os': 'linux', 'crop': False, 'src': ('linux', 'linux-shortcuts.png'),
                     'caption': 'The same 84 commands and per-shortcut priority.'},
            ]),
            ('air-traffic-control', 'Air Traffic Control', [
                    {'id': 'macos-air-traffic-control', 'ver': 'v2026.12.07', 'os': 'macos', 'crop': False, 'src': ('blog', 'arc-parity/air-traffic-control'),
                     'caption': 'Route matching URLs to a Space or Profile, or send links straight to Little Arc.'},
            ]),
            ('site-search', 'Site Search', [
                    {'id': 'macos-site-search', 'ver': 'v2026.12.07', 'os': 'macos', 'crop': False, 'src': ('blog', 'arc-parity/search'),
                     'caption': 'Set up site shortcuts with %s queries and a Command Bar glow color per site.'},
            ]),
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
    if kind in ('linux', 'macos', 'ipados'):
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

    /* Compact category jump pills (no boxed TOC or dividers) */
    .sc-toc { margin-top: 1.5rem }
    .sc-toc-groups { display: flex; flex-wrap: wrap; gap: .5rem; margin: 0; padding: 0; list-style: none }
    .sc-toc-groups a { display: inline-flex; align-items: center; padding: .4rem .875rem; border-radius: 999px; border: 1px solid var(--sc-border); color: var(--quiet); font-size: .875rem; font-weight: 500; text-decoration: none; transition: border-color .15s ease, color .15s ease, background-color .15s ease }
    .sc-toc-groups a:hover, .sc-toc-groups a:focus-visible { border-color: var(--link-solid); color: var(--link-solid); background: rgb(var(--link-rgb) / .06) }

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
    .sc-group[hidden], .sc-feature[hidden] { display: none }
    .sc-head { display: flex; align-items: center; gap: .5rem; list-style: none; cursor: pointer; border-radius: .5rem }
    .sc-head::-webkit-details-marker { display: none }
    .sc-head:focus-visible { outline: 2px solid var(--link-solid); outline-offset: .25rem }
    .sc-head h2 { font-size: 2rem; letter-spacing: -.03em; line-height: 1.15 }
    .sc-head h3 { font-size: 1.375rem; font-weight: 600; letter-spacing: -.02em; line-height: 1.25 }
    .sc-chevron { flex: none; width: 1.125rem; height: 1.125rem; color: var(--quiet); transition: transform .2s var(--ease) }
    details[open] > .sc-head .sc-chevron { transform: rotate(90deg) }
    .sc-anchor { position: relative; display: inline-flex; align-items: center; justify-content: center; flex: none; width: 2rem; height: 2rem; border-radius: .5rem; color: var(--quiet); opacity: 0; transition: opacity .15s ease, color .15s ease, background-color .15s ease }
    .sc-anchor svg { width: 1.0625rem; height: 1.0625rem }
    .sc-head:hover .sc-anchor, .sc-head:focus-within .sc-anchor, .sc-anchor[data-copied] { opacity: 1 }
    .sc-anchor:hover, .sc-anchor:focus-visible { color: var(--link-solid); background: rgb(var(--link-rgb) / .1) }
    .sc-anchor[data-copied]::after { content: 'Copied'; position: absolute; left: calc(100% + .375rem); padding: .15rem .5rem; border-radius: 999px; background: var(--blue); color: #fff; font-size: .75rem; font-weight: 600; white-space: nowrap }
    @media (hover: none) { .sc-anchor { opacity: .6 } }
    .sc-sub { margin-top: .375rem; color: var(--quiet); font-size: 1.0625rem }
    .sc-feature { margin-top: 2rem }
    .sc-group, .sc-feature { scroll-margin-top: 1.5rem }
    .sc-grid { display: grid; grid-template-columns: repeat(2, minmax(0, 1fr)); gap: 1.5rem; margin-top: 1rem }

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
    .sc-badges { display: flex; align-items: center; gap: .375rem }
    .sc-ver { margin-left: auto; font-size: .75rem; color: var(--quiet); opacity: .65; font-variant-numeric: tabular-nums }
    .sc-badge { display: inline-block; padding: .15rem .55rem; border-radius: 999px; font-size: .75rem; font-weight: 600; letter-spacing: .01em; border: 1px solid var(--sc-border); color: var(--quiet) }
    .sc-badge-os { color: var(--text); background: color-mix(in srgb, currentColor 6%, transparent) }
    .sc-badge-detail { color: var(--link-solid); border-color: rgb(var(--link-rgb) / .35); background: rgb(var(--link-rgb) / .08) }
    .sc-meta p { margin-top: .625rem; color: var(--quiet); font-size: .9375rem; line-height: 1.48 }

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
      .sc-card, .sc-filter, .sc-chevron, .sc-anchor { transition: none }
    }
'''

# Lucide chevron-right and link, drawn in the text color.
CHEVRON = '<svg class="sc-chevron" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true"><path d="m9 18 6-6-6-6"/></svg>'
LINK_ICON = '<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true"><path d="M10 13a5 5 0 0 0 7.54.54l3-3a5 5 0 0 0-7.07-7.07l-1.72 1.71"/><path d="M14 11a5 5 0 0 0-7.54-.54l-3 3a5 5 0 0 0 7.07 7.07l1.71-1.71"/></svg>'

SCRIPT = """<script>
  (() => {
    const filters = [...document.querySelectorAll('.sc-filter')]
    const cards = [...document.querySelectorAll('.sc-card')]
    const groups = [...document.querySelectorAll('.sc-feature, .sc-group')]
    const applyFilter = (os) => {
      filters.forEach((btn) => btn.setAttribute('aria-pressed', String(btn.dataset.filter === os)))
      cards.forEach((card) => { card.hidden = os !== 'all' && card.dataset.os !== os })
      groups.forEach((group) => { group.hidden = !group.querySelector('.sc-card:not([hidden])') })
    }
    filters.forEach((btn) => btn.addEventListener('click', () => applyFilter(btn.dataset.filter)))
    const openTarget = () => {
      let node = location.hash.length > 1 ? document.getElementById(decodeURIComponent(location.hash.slice(1))) : null
      const target = node
      for (; node; node = node.parentElement) if (node.tagName === 'DETAILS') node.open = true
      if (target) target.scrollIntoView()
    }
    addEventListener('hashchange', openTarget)
    openTarget()
    document.querySelectorAll('.sc-anchor').forEach((anchor) => anchor.addEventListener('click', (event) => {
      if (event.button !== 0 || event.metaKey || event.ctrlKey || event.shiftKey || event.altKey) return
      event.preventDefault()
      history.replaceState(null, '', anchor.getAttribute('href'))
      if (!navigator.clipboard) return
      navigator.clipboard.writeText(anchor.href).then(() => {
        anchor.dataset.copied = 'true'
        setTimeout(() => { delete anchor.dataset.copied }, 1500)
      }, () => {})
    }))
    const param = new URLSearchParams(location.search).get('os')
    if (param === 'macos' || param === 'linux' || param === 'ipados') applyFilter(param)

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
      const osLabels = { macos: 'macOS', linux: 'Linux', ipados: 'iPadOS' }
      title.textContent = card.dataset.title + ' · ' + (osLabels[card.dataset.os] || card.dataset.os)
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

    all_shots = [shot for _, _, _, features in GROUPS for _, _, shots in features for shot in shots]
    with ThreadPoolExecutor() as pool:
        media_map = dict(zip(
            (shot['id'] for shot in all_shots),
            pool.map(lambda s: _emit_media(root, media_dir, cache_dir, s), all_shots),
        ))

    slugs = [slug for slug, _, _, features in GROUPS for slug in (slug, *(feature[0] for feature in features))]
    if len(slugs) != len(set(slugs)):
        raise ValueError('screenshots: group and feature slugs must be unique')

    def head(level, slug, title):
        """A summary row: chevron, heading and a link that copies the section's address."""
        return (
            f'<summary class="sc-head">{CHEVRON}<h{level} id="sc-{slug}">{escape(title)}</h{level}>'
            f'<a class="sc-anchor" href="#{slug}" aria-label="Copy link to {escape(title, quote=True)}">{LINK_ICON}</a>'
            '</summary>'
        )

    counts = {'all': 0, 'macos': 0, 'linux': 0, 'ipados': 0}
    os_labels = {'macos': 'macOS', 'linux': 'Linux', 'ipados': 'iPadOS'}
    sections_html = []
    md_lines = [f'HTML: {URL}', '', f'# {TITLE}', '', LEDE, '', '## Contents', '']
    for slug, group_title, _, features in GROUPS:
        md_lines.append(f'- [{group_title}](#{slug}): '
                        + ', '.join(f'[{feature[1]}](#{feature[0]})' for feature in features))
    md_lines.append('')
    toc_html = ['<nav class="sc-toc" aria-label="Screenshot categories">', '<ol class="sc-toc-groups">']
    for slug, group_title, _, _ in GROUPS:
        toc_html.append(f'<li><a href="#{slug}">{escape(group_title)}</a></li>')
    toc_html += ['</ol>', '</nav>']

    for slug, group_title, subtitle, features in GROUPS:
        features_html = []
        md_lines += [f'## {group_title}', '', subtitle, '']
        for feature_slug, feature_title, shots in features:
            cards_html = []
            md_lines += [f'### {feature_title}', '']
            for shot in shots:
                href, w, h = media_map[shot['id']]
                counts['all'] += 1
                counts[shot['os']] += 1
                os_label = os_labels[shot['os']]
                detail_badge = '<span class="sc-badge sc-badge-detail">Detail</span>' if shot['crop'] else ''
                ver_tag = f'<span class="sc-ver">{escape(shot["ver"])}</span>' if shot.get('ver') else ''
                alt = f'{feature_title} ({os_label}): {shot["caption"]}'
                cards_html.append(
                    f'<figure class="sc-card" data-os="{shot["os"]}" data-crop="{str(shot["crop"]).lower()}" '
                    f'data-title="{escape(feature_title, quote=True)}" data-caption="{escape(shot["caption"], quote=True)}">'
                    f'<a class="sc-frame" href="{escape(href, quote=True)}">'
                    f'<img src="{escape(href, quote=True)}" alt="{escape(alt, quote=True)}" width="{w}" height="{h}" loading="lazy" decoding="async">'
                    '</a>'
                    '<figcaption class="sc-meta">'
                    f'<span class="sc-badges"><span class="sc-badge sc-badge-os">{os_label}</span>{detail_badge}{ver_tag}</span>'
                    f'<p>{escape(shot["caption"])}</p>'
                    '</figcaption>'
                    '</figure>'
                )
                kind_note = ' (detail crop)' if shot['crop'] else ''
                md_lines.append(f'- {os_label}{kind_note}: {shot["caption"]}')
            md_lines.append('')
            features_html.append(
                f'<details class="sc-feature" id="{feature_slug}" open>'
                + head(3, feature_slug, feature_title)
                + f'<div class="sc-grid">{"".join(cards_html)}</div>'
                '</details>'
            )
        sections_html.append(
            f'<details class="sc-group" id="{slug}" open>'
            + head(2, slug, group_title)
            + f'<p class="sc-sub">{escape(subtitle)}</p>'
            + ''.join(features_html)
            + '</details>'
        )

    body = (
        '<div class="sc-hero">'
        f'<h1 class="rise">{TITLE}</h1>'
        f'<p class="sc-lede rise">{escape(LEDE)}</p>'
        '</div>'
        + ''.join(toc_html)
        + '<div class="sc-controls" role="region" aria-label="Filter screenshots by platform">'
        '<div class="sc-filters">'
        f'<button type="button" class="sc-filter" data-filter="all" aria-pressed="true">All <span class="sc-count">{counts["all"]}</span></button>'
        f'<button type="button" class="sc-filter" data-filter="macos" aria-pressed="false">macOS <span class="sc-count">{counts["macos"]}</span></button>'
        f'<button type="button" class="sc-filter" data-filter="linux" aria-pressed="false">Linux <span class="sc-count">{counts["linux"]}</span></button>'
        f'<button type="button" class="sc-filter" data-filter="ipados" aria-pressed="false">iPadOS <span class="sc-count">{counts["ipados"]}</span></button>'
        '</div>'
        '<span class="sc-hint">Click a screenshot to see it full size</span>'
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
    print(f'Built screenshots gallery: {counts["all"]} shots ({counts["macos"]} macOS, {counts["linux"]} Linux, {counts["ipados"]} iPadOS)')
    return counts
