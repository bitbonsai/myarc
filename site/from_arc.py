"""Build the dedicated /from-arc/ landing page for people moving from Arc."""
from html import escape
from pathlib import Path
import json
import re

from blog import page_shell

URL = 'https://myarc.dev/from-arc/'
TITLE = 'Move from Arc to myArc'
SUMMARY = 'Bring your Arc Spaces, Profiles, Favorites, nested folders, and pinned tabs to myArc in one click. Open-source Chromium 159 for macOS and Linux with no account required.'

CSS = '''
    .journal.from-arc-page { max-width: 72rem; padding: 3rem 0 5rem }
    .from-arc-page { --fa-border: color-mix(in srgb, currentColor 12%, transparent) }
    .from-arc-hero { max-width: 50rem }
    .from-arc-page h1 { font-size: 3.5rem; line-height: 1.04; letter-spacing: -.045em }
    .from-arc-lede { margin-top: 1.125rem; max-width: 54ch; color: var(--quiet); font-size: 1.1875rem; line-height: 1.5 }
    .from-arc-ctas { display: flex; flex-wrap: wrap; gap: .85rem 1rem; margin-top: 1.75rem; align-items: center }
    .from-arc-badges { margin-top: 1.25rem; color: var(--quiet); font-size: 1rem; line-height: 1.5 }
    .from-arc-section { margin-top: 4rem }
    .from-arc-section > h2 { font-size: 2rem; letter-spacing: -.035em; line-height: 1.15 }
    .from-arc-section > p { margin-top: .75rem; max-width: 64ch; color: var(--quiet); font-size: 1rem; line-height: 1.6 }
    .from-arc-points { margin: 1.5rem 0 0; padding: 0; list-style: none; display: grid; gap: .85rem; max-width: 68ch }
    .from-arc-points li { position: relative; padding-left: 1.15rem; color: var(--quiet); font-size: 1rem; line-height: 1.6 }
    .from-arc-points li::before { content: ''; position: absolute; left: 0; top: .55rem; width: .38rem; height: .38rem; border-radius: 50%; background: var(--link-solid) }
    .from-arc-points strong { color: var(--text) }
    .from-arc-grid { display: grid; grid-template-columns: repeat(2, minmax(0, 1fr)); gap: 1.25rem; margin-top: 1.75rem }
    .from-arc-card { padding: 1.5rem; border-radius: 1.25rem; border: 1px solid var(--fa-border); background: color-mix(in srgb, var(--page) 84%, transparent) }
    .from-arc-card h3 { margin: 0; font-size: 1.375rem; letter-spacing: -.02em; line-height: 1.25 }
    .from-arc-card p { margin-top: .65rem; color: var(--quiet); font-size: 1rem; line-height: 1.55 }
    .from-arc-card code { padding: .05em .35em; border: 1px solid color-mix(in srgb, currentColor 18%, transparent); border-radius: .375rem; background: color-mix(in srgb, currentColor 6%, transparent); font-size: 1rem }
    .from-arc-page kbd { padding: .05em .35em; border: 1px solid color-mix(in srgb, currentColor 18%, transparent); border-bottom-width: 2px; border-radius: .375rem; background: color-mix(in srgb, currentColor 6%, transparent); font-family: inherit; font-size: 1rem; font-weight: 500; white-space: nowrap }
    .from-arc-table-wrap { margin-top: 1.5rem; overflow-x: auto; border-radius: 1rem; border: 1px solid var(--fa-border) }
    .from-arc-table { width: 100%; border-collapse: collapse; font-size: 1rem; text-align: left }
    .from-arc-table th, .from-arc-table td { padding: .9rem 1rem; border-bottom: 1px solid color-mix(in srgb, currentColor 10%, transparent) }
    .from-arc-table tr:last-child td { border-bottom: none }
    .from-arc-table th { font-weight: 600; background: color-mix(in srgb, currentColor 3%, transparent) }
    .from-arc-links { display: flex; flex-wrap: wrap; gap: 1rem 1.75rem; margin-top: 3.5rem; padding-top: 1.5rem; border-top: 1px solid var(--fa-border); font-size: 1rem; font-weight: 500 }
    @media (max-width: 760px) {
      .from-arc-page h1 { font-size: 2.5rem }
      .from-arc-grid { grid-template-columns: 1fr }
    }
'''


def _content(bench: dict | None) -> str:
    myarc = next((b for b in bench['browsers']['browsers'] if b['id'] == 'myarc'), None) if bench else None
    cold = f'{myarc["cold_launch_ms"]:.1f} ms' if myarc else 'Measured locally'
    mem = f'{myarc["idle_1_tab"]["memory_mib"]:.1f} MiB' if myarc else 'Low footprint'
    idle = f'{myarc["idle_1_tab"]["cpu_pct"]:.1f}% CPU' if myarc else 'Low idle CPU'
    return (
        '<section class="from-arc-hero">'
        '<h1>Bring your Arc sidebar.</h1>'
        '<p class="from-arc-lede">Arc’s desktop app shuts down on December 22, 2026, and its source was never open. Keep Arc installed while you move: myArc reads Arc’s <code>StorableSidebar.json</code> directly on disk, previews every Profile, Space, Favorite, folder, and pinned tab before writing, and requires no account.</p>'
        '<div class="from-arc-ctas">'
        '<a class="button" href="/download/">Download myArc</a>'
        '<a class="button secondary" href="/docs/import-from-arc/">Read the import guide</a>'
        '</div>'
        '<p class="from-arc-badges">macOS 15+ (Apple silicon) · Linux (x86_64 &amp; ARM64) · Bonsai Browser for iPadOS on <a href="/ipad/">Public TestFlight</a> · GPL-3.0 open source</p>'
        '</section>'
        '<section class="from-arc-section"><h2>What myArc imports</h2>'
        '<p>Non-destructive by default. Run it from the animated welcome screen, from <code>Settings &gt; Advanced</code>, or from the terminal: preview with <code>myarc import --from arc</code>, then write with <code>myarc import --from arc --apply</code> after quitting myArc.</p>'
        '<div class="from-arc-grid">'
        '<div class="from-arc-card"><h3>Profiles and Spaces</h3><p>Spaces and Profiles stay distinct just like Arc. Multiple Spaces can share one Profile’s cookies and extensions, or isolate logins in their own Profile.</p></div>'
        '<div class="from-arc-card"><h3>Favorites, Pins, and nested folders</h3><p>Brings over your top Favorite tiles, pinned tabs, and folders nested up to 9 levels deep, keeping order and custom titles.</p></div>'
        '<div class="from-arc-card"><h3>Safe preview and instant undo</h3><p>See exact counts before anything writes. Re-running adds only new links without duplicates, and <code>myarc import --undo</code> restores your pre-import snapshot.</p></div>'
        '<div class="from-arc-card"><h3>Dia and standard browsers too</h3><p>Also imports Dia live profiles and pinned tabs on macOS (bookmarks on Linux), plus Chrome, Safari, Firefox, and Netscape HTML bookmark exports.</p></div>'
        '</div></section>'
        '<section class="from-arc-section"><h2>Compare browsers</h2>'
        '<p>Chromium 159 (ungoogled-chromium) with Chrome Web Store extensions, a local JSON workspace, and no account required. <a href="/benchmarks/">See verified benchmarks &rarr;</a></p>'
        '<div class="from-arc-table-wrap"><table class="from-arc-table">'
        '<thead><tr><th>Feature</th><th>myArc</th><th>Arc</th><th>Ardia</th><th>Dia</th><th>Zen</th></tr></thead>'
        '<tbody>'
        '<tr><td>Vertical Arc sidebar &amp; Spaces</td><td><strong>Yes</strong></td><td>Sunsetting</td><td>Yes</td><td>No</td><td>Yes</td></tr>'
        '<tr><td>One-click Arc sidebar import</td><td><strong>Yes (preview + undo)</strong></td><td>—</td><td>Arc import</td><td>Partial</td><td>Manual</td></tr>'
        '<tr><td>Browser engine</td><td><strong>ungoogled-chromium 159</strong></td><td>Chromium</td><td>Chromium</td><td>Chromium</td><td>Gecko (Firefox)</td></tr>'
        '<tr><td>Account required</td><td><strong>No</strong></td><td>Yes</td><td>No</td><td>Yes</td><td>No</td></tr>'
        '<tr><td>Built-in ad &amp; tracker blocking</td><td><strong>Yes (uBlock Origin Lite)</strong></td><td>Extension</td><td>Extension</td><td>Extension</td><td>Extension</td></tr>'
        '<tr><td>AI &amp; coding agents</td><td><strong>Off by default · isolated Agent Space CLI &amp; MCP</strong></td><td>Arc Max</td><td>No built-in CLI/MCP</td><td>Built-in cloud AI</td><td>No built-in CLI/MCP</td></tr>'
        f'<tr><td>Measured performance (macOS)</td><td><strong>{escape(cold)} cold launch · {escape(mem)} · {escape(idle)}</strong></td><td>—</td><td>—</td><td>—</td><td>—</td></tr>'
        '<tr><td>Platforms</td><td><strong>macOS, Linux</strong>; Bonsai Browser for iPadOS on <a href="/ipad/">Public TestFlight</a>; Windows next</td><td>macOS, Windows, iOS</td><td>macOS primary; community Linux, Windows and mobile builds</td><td>macOS</td><td>macOS, Windows, Linux</td></tr>'
        '<tr><td>License</td><td><strong>Free · GPL-3.0 open source</strong></td><td>Closed source</td><td>GPL-3.0 / Apache-2.0</td><td>Closed source</td><td>Open source</td></tr>'
        '</tbody></table></div>'
        '</section>'
        '<section class="from-arc-section"><h2>Four differences that matter</h2>'
        '<p>myArc keeps the sidebar workflow open source and adds four practical differences:</p>'
        '<ul class="from-arc-points">'
        '<li><strong>Spaces are not Profiles.</strong> Several Spaces can share one Profile’s cookies, logins, and extensions, or use separate Profiles when you want isolation. You choose the boundary.</li>'
        '<li><strong>Zero telemetry.</strong> myArc collects no analytics and records no session replays, and no telemetry is enabled by default.</li>'
        '<li><strong>Linux is a first-class stable platform.</strong> Releases ship x86_64 and ARM64 <code>.deb</code>, <code>.rpm</code>, and <code>.pkg.tar.zst</code> packages alongside macOS, with opt-in Widevine DRM on Linux x86_64.</li>'
        '<li><strong>Isolated agents on your terms.</strong> The optional <code>myarc</code> CLI and <code>myarc mcp</code> run in a dedicated Agent Space with its own Profile and cookies. Share with Agent exposes one tab at a time, and Stop revokes access immediately.</li>'
        '</ul>'
        '</section>'
        '<section class="from-arc-section"><h2>Where to find familiar features</h2>'
        '<div class="from-arc-grid">'
        '<div class="from-arc-card"><h3>The sidebar &amp; hover peek</h3><p>Favorites at top with live Gmail, Calendar, and HEY hover previews, pinned folders below, and Today tabs underneath. Press <kbd>⌘S</kbd> to collapse and brush the left edge to peek it back.</p></div>'
        '<div class="from-arc-card"><h3>Split View, Peek, and Little Arc</h3><p>Put two pages side by side in one sidebar row. Click a link in a Favorite or Pin to open Peek, or press <kbd>⌥⌘N</kbd> for a Little Arc quick window.</p></div>'
        '<div class="from-arc-card"><h3>Command Bar &amp; shortcuts</h3><p>Press <kbd>⌘T</kbd> or <kbd>⌘L</kbd> to jump to tabs, search, or run actions. Customize every shortcut in <code>Settings &gt; Shortcuts</code>.</p></div>'
        '<div class="from-arc-card"><h3>Themes, Boosts, and RSS</h3><p>Per-Space gradients and grain, CSS Boosts with element zapping, sidebar Mini Player with automatic PiP, and an integrated RSS reader.</p></div>'
        '</div></section>'
        '<p class="from-arc-links">'
        '<a href="/download/">Download myArc</a>'
        '<a href="/docs/import-from-arc/">Import from Arc guide</a>'
        '<a href="/docs/myarc-vs-dia/">myArc vs Dia</a>'
        '<a href="/docs/myarc-vs-zen/">myArc vs Zen</a>'
        '<a href="/benchmarks/">Benchmarks</a>'
        '</p>'
    )


def build_from_arc(root, template, embed, bench_results=None):
    root = Path(root)
    folder = root / 'from-arc'
    folder.mkdir(parents=True, exist_ok=True)
    page = page_shell(template, TITLE, SUMMARY, URL, _content(bench_results))
    schema = {'@context': 'https://schema.org', '@graph': [
        {'@type': 'WebPage', 'name': TITLE, 'description': SUMMARY, 'url': URL, 'inLanguage': 'en', 'isPartOf': {'@type': 'WebSite', 'name': 'myArc', 'url': 'https://myarc.dev/'}},
        {'@type': 'BreadcrumbList', 'itemListElement': [{'@type': 'ListItem', 'position': 1, 'name': 'myArc', 'item': 'https://myarc.dev/'}, {'@type': 'ListItem', 'position': 2, 'name': 'From Arc', 'item': URL}]}]}
    page = re.sub(r'(<script type="application/ld\+json">).*?(</script>)', lambda match: match[1] + json.dumps(schema).replace('<', '\\u003c') + match[2], page, count=1, flags=re.S)
    page = page.replace(' aria-current="page"', '').replace('<main id="main" class="journal">', '<main id="main" class="journal from-arc-page">', 1)
    page = page.replace('</style>', CSS + '  </style>', 1)
    (folder / 'index.html').write_text(embed(page, '../blog/'))
    print('Built /from-arc/ migration page')
