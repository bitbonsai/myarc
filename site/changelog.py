"""Read site/changelog.md and render the homepage's Recent updates dialog and /changelog/ page."""
from datetime import date
from html import escape
from pathlib import Path
import json
import re

from markdown_it import MarkdownIt

REPO = 'https://github.com/bitbonsai/myarc'
CHANGELOG_URL = 'https://myarc.dev/changelog/'
CHANGELOG_TITLE = 'Changelog'
CHANGELOG_SUMMARY = 'Release notes for myArc on macOS and Linux, newest first.'
HEADING = re.compile(r'## v((?:\d{4}\.\d{2}\.\d{2}(?:\.\d+)?|\d+\.\d+\.\d+)) \((\d{4}-\d{2}-\d{2})\)')
MD = MarkdownIt('commonmark', {'html': False, 'maxNesting': 20})
MAX_ENTRIES = 200
MAX_BODY = 600

PAGE_CSS = '''
    .journal.changelog-page { max-width: 58rem; padding: 3rem 0 5rem }
    .changelog-page { --cl-border: color-mix(in srgb, currentColor 12%, transparent) }
    .changelog-page h1 { font-size: 3.25rem; line-height: 1.06; letter-spacing: -.045em }
    .changelog-lede { margin-top: 1rem; max-width: 54ch; color: var(--quiet); font-size: 1.125rem; line-height: 1.55 }
    .changelog-next { margin-top: 2rem; padding: 1.35rem 1.6rem; border-radius: 1.25rem; border: 1px dashed color-mix(in srgb, var(--link-solid) 40%, transparent); background: color-mix(in srgb, var(--link-solid) 5%, transparent) }
    .changelog-next-head { display: flex; align-items: center; justify-content: space-between; flex-wrap: wrap; gap: .75rem; margin-bottom: .75rem }
    .changelog-next h2 { margin: 0; font-size: 1.125rem; letter-spacing: -.015em; display: inline-flex; align-items: center; gap: .55rem }
    .changelog-next-pill { padding: .1rem .55rem; border-radius: 999px; background: rgb(var(--link-rgb) / .16); color: var(--link-solid); font-size: .875rem; font-weight: 600 }
    .changelog-next ul { margin: 0; padding-left: 1.25rem; display: grid; gap: .4rem; color: var(--quiet); font-size: 1rem; line-height: 1.55 }
    .changelog-feed { margin: 2.25rem 0 0; padding: 0; list-style: none; display: grid; gap: 1.5rem }
    .changelog-entry { padding: 1.5rem 1.75rem; border-radius: 1.25rem; border: 1px solid var(--cl-border); background: color-mix(in srgb, var(--page) 84%, transparent) }
    .changelog-entry-head { display: flex; align-items: center; justify-content: space-between; flex-wrap: wrap; gap: .75rem; margin-bottom: .9rem }
    .changelog-entry-left { display: inline-flex; align-items: center; gap: .75rem; flex-wrap: wrap }
    .changelog-entry h2 { margin: 0; font-size: 1.375rem; letter-spacing: -.02em; line-height: 1.2 }
    .changelog-entry h2 a { text-decoration: none; color: inherit }
    .changelog-entry h2 a:hover { color: var(--link-solid) }
    .changelog-gh { font-size: .9375rem; font-weight: 500; text-decoration: none }
    .changelog-entry p { margin: 0; color: var(--quiet); font-size: 1rem; line-height: 1.65 }
    .changelog-entry .changelog-bullets { margin: 0; padding-left: 1.25rem; display: grid; gap: .55rem; color: var(--quiet); font-size: 1rem; line-height: 1.6 }
    .changelog-entry code { padding: .05em .35em; border: 1px solid color-mix(in srgb, currentColor 18%, transparent); border-radius: .375rem; background: color-mix(in srgb, currentColor 6%, transparent); font-size: .9375rem }
    .changelog-foot { display: flex; flex-wrap: wrap; gap: 1rem 1.75rem; margin-top: 3rem; padding-top: 1.5rem; border-top: 1px solid var(--cl-border); font-size: 1rem; font-weight: 500 }
    @media (max-width: 760px) {
      .changelog-page h1 { font-size: 2.35rem }
      .changelog-entry { padding: 1.25rem }
    }
'''


def load_changelog(root):
    """Return [(version, date, body markdown)], newest first, from changelog.md."""
    path = Path(root) / 'changelog.md'
    if not path.is_file():
        return []
    entries = []
    for block in re.split(r'^(?=## )', path.read_text(), flags=re.M)[1:]:
        heading, _, body = block.partition('\n')
        match = HEADING.fullmatch(heading.strip())
        if not match:
            raise ValueError(f'changelog.md: heading must look like "## v1.0.3 (2026-12-20)" or "## v2026.11.25 (2026-11-25)", got {heading.strip()!r}')
        try:
            day = date.fromisoformat(match[2])
        except ValueError:
            raise ValueError(f'changelog.md: {heading.strip()} has an invalid date') from None
        lines = [line.strip() for line in body.strip().splitlines() if line.strip()]
        if lines and all(line.startswith('- ') for line in lines):
            body = '\n'.join(f'- {" ".join(line[2:].split())}' for line in lines)
        else:
            body = ' '.join(body.split())
        if not body or len(body) > MAX_BODY:
            raise ValueError(f'changelog.md: v{match[1]} needs 1 to {MAX_BODY} characters')
        entries.append((match[1], day, body))
    if len(entries) > MAX_ENTRIES:
        raise ValueError(f'changelog.md: at most {MAX_ENTRIES} entries')
    if len({version for version, _, _ in entries}) != len(entries):
        raise ValueError('changelog.md: each version appears once')
    if [day for _, day, _ in entries] != sorted((day for _, day, _ in entries), reverse=True):
        raise ValueError('changelog.md: entries go newest first')
    return entries


def check_release(entries, release):
    """A published release needs the newest entry, so no build ships without its notes."""
    if release and (not entries or entries[0][0] != release['version']):
        raise ValueError(f'changelog.md: the first entry must be v{release["version"]}, the version in release.json')


def render_body(body):
    lines = body.splitlines()
    if lines and all(line.startswith('- ') for line in lines):
        bullets = ''.join(f'<li>{MD.renderInline(line[2:])}</li>' for line in lines)
        return f'<ul class="changelog-bullets">{bullets}</ul>'
    return f'<p>{MD.renderInline(body)}</p>'


def dialog(entries, release):
    """The Recent updates dialog for a published release, else nothing."""
    if not release:
        return ''
    items = ''.join(
        f'<li><div class="changelog-head"><span class="version-pill">v{escape(version)}</span>'
        f'<time class="changelog-date" datetime="{day.isoformat()}">{day:%B} {day.day}, {day.year}</time></div>'
        f'{render_body(body)}</li>'
        for version, day, body in entries)
    close = ('<form method="dialog"><button class="works-close" aria-label="Close"><svg viewBox="0 0 24 24" fill="none" '
             'stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true" '
             'focusable="false"><path d="M18 6 6 18"/><path d="m6 6 12 12"/></svg></button></form>')
    return (f'<dialog id="changelog" class="works changelog" aria-labelledby="changelog-title">{close}'
            f'<h2 id="changelog-title">Recent updates</h2>'
            f'<ul class="changelog-list">{items}</ul>'
            f'<div class="works-actions"><a class="works-link" href="/changelog/">Full changelog →</a>'
            f'<a href="{REPO}/releases">All releases on GitHub →</a></div></dialog>')


def _write_redirect(root, slug, canonical_url, title):
    target_path = '/' + canonical_url.split('myarc.dev/', 1)[1]
    folder = Path(root) / slug
    folder.mkdir(parents=True, exist_ok=True)
    html = (
        '<!doctype html>\n<html lang="en">\n<head>\n<meta charset="utf-8">\n'
        '<meta name="robots" content="noindex">\n'
        f'<title>{escape(title)} · myArc</title>\n'
        f'<link rel="canonical" href="{escape(canonical_url, quote=True)}">\n'
        f'<meta http-equiv="refresh" content="0; url={escape(target_path, quote=True)}">\n'
        '</head>\n<body>\n'
        f'<p>Moved to <a href="{escape(target_path, quote=True)}">{escape(canonical_url)}</a>.</p>\n'
        '</body>\n</html>\n'
    )
    (folder / 'index.html').write_text(html)


def build_changelog_page(root, template, embed, entries, release=None):
    from blog import page_shell
    root = Path(root)
    folder = root / 'changelog'
    folder.mkdir(parents=True, exist_ok=True)
    latest = f' Latest release: v{escape(release["version"])}.' if release else ''
    items = ''.join(
        f'<li class="changelog-entry" id="v{escape(version)}">'
        '<div class="changelog-entry-head">'
        '<div class="changelog-entry-left">'
        f'<h2><a href="#v{escape(version)}">v{escape(version)}</a></h2>'
        f'<time class="changelog-date" datetime="{day.isoformat()}">{day:%B} {day.day}, {day.year}</time>'
        '</div>'
        f'<a class="changelog-gh" href="{REPO}/releases/tag/v{escape(version)}">GitHub release →</a>'
        '</div>'
        f'{render_body(body)}</li>'
        for version, day, body in entries
    )
    up_next = (
        '<section class="changelog-next" aria-labelledby="up-next-title">'
        '<div class="changelog-next-head">'
        '<h2 id="up-next-title"><span class="changelog-next-pill">Up next</span> v1.1.0</h2>'
        f'<a class="changelog-gh" href="{REPO}/blob/main/ROADMAP.md">Full roadmap →</a>'
        '</div>'
        '<ul>'
        '<li><strong>Browser Layout &amp; Sidebar on Right:</strong> dock the sidebar on the left or right edge, switch address bar placement, and close duplicate or Today tabs from one layout menu.</li>'
        '<li><strong>Universal browser import:</strong> one consolidated importer in Welcome onboarding and Settings for Arc, Chrome, Safari, Firefox, Brave, Zen, Dia, and HTML bookmarks.</li>'
        '<li><strong>Opt-in CLI &amp; MCP card in Welcome:</strong> one-click CLI and agent skill install with docs link during first run.</li>'
        '</ul>'
        '</section>'
    )
    body = (
        '<h1>Changelog</h1>'
        f'<p class="changelog-lede">Release notes for myArc on macOS (Apple silicon) and Linux (x86_64 &amp; ARM64).{latest}</p>'
        f'{up_next}'
        f'<ol class="changelog-feed">{items}</ol>'
        '<p class="changelog-foot">'
        '<a href="/download/">Download myArc</a>'
        f'<a href="{REPO}/releases">All GitHub releases</a>'
        '<a href="/benchmarks/">Benchmarks</a>'
        '<a href="/docs/cli/">CLI &amp; MCP</a>'
        '</p>'
    )
    page = page_shell(template, CHANGELOG_TITLE, CHANGELOG_SUMMARY, CHANGELOG_URL, body)
    schema = {'@context': 'https://schema.org', '@graph': [
        {'@type': 'WebPage', 'name': CHANGELOG_TITLE, 'description': CHANGELOG_SUMMARY, 'url': CHANGELOG_URL, 'inLanguage': 'en', 'isPartOf': {'@type': 'WebSite', 'name': 'myArc', 'url': 'https://myarc.dev/'}},
        {'@type': 'BreadcrumbList', 'itemListElement': [{'@type': 'ListItem', 'position': 1, 'name': 'myArc', 'item': 'https://myarc.dev/'}, {'@type': 'ListItem', 'position': 2, 'name': 'Changelog', 'item': CHANGELOG_URL}]}]}
    page = re.sub(r'(<script type="application/ld\+json">).*?(</script>)', lambda m: m[1] + json.dumps(schema).replace('<', '\\u003c') + m[2], page, count=1, flags=re.S)
    page = page.replace('<main id="main" class="journal">', '<main id="main" class="journal changelog-page">', 1)
    page = page.replace('</style>', PAGE_CSS + '  </style>', 1)
    page = page.replace('</head>', '<link rel="alternate" type="text/markdown" href="https://myarc.dev/changelog/index.md" title="Markdown">\n</head>', 1)
    (folder / 'index.html').write_text(embed(page))
    _write_redirect(root, 'release-notes', CHANGELOG_URL, 'Release notes')
    _write_redirect(root, 'cli', 'https://myarc.dev/docs/cli/', 'CLI reference')
    print(f'Built /changelog/ ({len(entries)} releases) + /release-notes/ & /cli/ redirects')
