"""Export the same visible content for readers and machine clients."""
from urllib.parse import urljoin

from bs4 import BeautifulSoup
from markdownify import markdownify


def markdown_page(html, url):
    soup = BeautifulSoup(html, 'html.parser')
    main = soup.find('main')
    if main is None:
        raise ValueError(f'Missing main content: {url}')
    for element in main.select('[aria-hidden="true"], .mark, .docs-banner, .docs-eyebrow'):
        element.decompose()
    for image in list(main.find_all('img')):
        if not image.get('alt') or image.get('src', '').startswith('data:'):
            image.decompose()
        else:
            image['src'] = urljoin(url, image['src'])
    for link in main.find_all('a', href=True):
        link['href'] = urljoin(url, link['href'])
    for br in main.select('h1 br'):
        br.replace_with(' ')
    for element in main.find_all('dt'):
        element.name = 'h3'
    for element in main.find_all('dd'):
        element.name = 'p'
    content = markdownify(str(main), heading_style='ATX', bullets='-', escape_misc=True).strip()
    return f'HTML: {url}\n\n{content}\n'


def build_discovery(root, homepage, posts, docs=()):
    documents = [('https://myarc.dev/', root / 'index.md', homepage)]
    documents.append(('https://myarc.dev/blog/', root / 'blog/index.md', (root / 'blog/index.html').read_text()))
    if (root / 'download/index.html').is_file():
        documents.append(('https://myarc.dev/download/', root / 'download/index.md', (root / 'download/index.html').read_text()))
    if (root / 'ipad/index.html').is_file():
        documents.append(('https://myarc.dev/ipad/', root / 'ipad/index.md', (root / 'ipad/index.html').read_text()))
    if (root / 'benchmarks/index.html').is_file():
        documents.append(('https://myarc.dev/benchmarks/', root / 'benchmarks/index.md', (root / 'benchmarks/index.html').read_text()))
    if (root / 'from-arc/index.html').is_file():
        documents.append(('https://myarc.dev/from-arc/', root / 'from-arc/index.md', (root / 'from-arc/index.html').read_text()))
    if (root / 'changelog/index.html').is_file():
        documents.append(('https://myarc.dev/changelog/', root / 'changelog/index.md', (root / 'changelog/index.html').read_text()))
    if docs:
        documents.append(('https://myarc.dev/docs/', root / 'docs/index.md', (root / 'docs/index.html').read_text()))
    for doc in docs:
        folder = root / 'docs' / doc.slug
        documents.append((doc.url, folder / 'index.md', (folder / 'index.html').read_text()))
    for post in posts:
        folder = root / 'blog' / post.slug
        documents.append((post.url, folder / 'index.md', (folder / 'index.html').read_text()))
    full = []
    for url, target, html in documents:
        markdown = markdown_page(html, url)
        target.write_text(markdown)
        full.append(markdown)
    index = '# myArc\n\n> An open-source browser bringing back Arc, built on Chromium with a Rust-owned workspace core.\n\n'
    index += 'myArc is available now for macOS (Apple silicon, macOS 15+, signed and notarized) and Linux (x86_64 and ARM64, as Arch, deb, rpm and tarball packages). One-click import brings over Favorites, Spaces, nested folders, pinned tabs and Profiles from Arc, Dia, Chrome, Safari, Firefox, Brave, Zen, and HTML bookmarks. Built-in ad blocking (uBlock Origin Lite), Chromium extensions, animated Browser Layout (left/right sidebar and top-toolbar address bar), two-pane Split View, Peek, Little Arc, custom shortcuts, the Mini Player, CSS Boosts, an RSS reader, in-tab FairPlay DRM on macOS (opt-in Widevine on Linux), Linux Omarchy theme colour support, workspace export, opt-in per-Profile macOS iCloud Drive Sync, an animated welcome, and opt-in CLI/MCP agent control (with single-tab Share with Agent and opt-in JS eval) ship today. Also available: Bonsai Browser for iPadOS on [Public TestFlight](https://myarc.dev/ipad/). Next: Windows support and optional built-in AI.\n\n'
    index += '## Project\n\n- [Overview](https://myarc.dev/index.md): Markdown equivalent of the homepage.\n- [Progress journal](https://myarc.dev/blog/index.md): Published development updates.\n- [Download](https://myarc.dev/download/index.md): myArc 1.0 downloads, requirements and known limitations.\n- [Bonsai Browser for iPadOS](https://myarc.dev/ipad/index.md): Public TestFlight companion app with Spaces, Profiles, and iCloud Drive Sync with macOS.\n- [Benchmarks](https://myarc.dev/benchmarks/index.md): Reproducible CLI/MCP payload efficiency and browser performance baselines.\n- [Move from Arc](https://myarc.dev/from-arc/index.md): One-click Arc sidebar import, browser comparison, and familiar features.\n- [Changelog](https://myarc.dev/changelog/index.md): Release notes for macOS and Linux, newest first.\n- [Community (Reddit)](https://www.reddit.com/r/myArcBrowser/): Discussions, tips and feedback on r/myArcBrowser.\n- [Repository](https://github.com/bitbonsai/myarc): Public source and plans.\n\n'
    if docs:
        index += '## Docs\n\n- [Docs index](https://myarc.dev/docs/index.md): User guides for people moving from Arc.\n'
        for doc in docs:
            index += f'- [{doc.title}]({doc.url}index.md): {doc.summary}\n'
        index += '\n'
    index += '## Posts\n\n'
    for post in posts:
        index += f'- [{post.title}]({post.url}index.md): {post.summary}\n'
    index += '\n## Optional\n\n- [Complete published text](https://myarc.dev/llms-full.txt): Homepage, docs, journal index and approved posts, generated from their HTML.\n- [Sitemap](https://myarc.dev/sitemap.xml): Canonical HTML routes.\n'
    (root / 'llms.txt').write_text(index)
    (root / 'llms-full.txt').write_text('# myArc published content\n\n' + '\n\n---\n\n'.join(full))
