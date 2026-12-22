"""Validate generated metadata and local discovery resources before publishing."""
from pathlib import Path
from urllib.parse import unquote, urljoin, urlsplit
import json
import xml.etree.ElementTree as ET

from bs4 import BeautifulSoup
from PIL import Image

from download import read_release

ROOT = Path(__file__).resolve().parent


def local_file(url):
    parsed = urlsplit(url)
    if parsed.scheme != 'https' or parsed.netloc != 'myarc.dev':
        raise ValueError(f'Expected canonical HTTPS site URL: {url}')
    path = ROOT / unquote(parsed.path).lstrip('/')
    path.resolve().relative_to(ROOT)
    if path.is_dir():
        path /= 'index.html'
    if not path.is_file():
        raise ValueError(f'Missing generated resource: {url}')
    return path


def is_redirect(path):
    return 'http-equiv="refresh"' in path.read_text()


def check():
    titles = set()
    articles = sorted((ROOT / 'blog').glob('*/index.html'))
    doc_pages = sorted((ROOT / 'docs').glob('*/index.html'))
    top_redirects = [p for p in (ROOT / 'release-notes/index.html', ROOT / 'cli/index.html') if p.is_file() and is_redirect(p)]
    redirects = [path for path in (*articles, *doc_pages) if is_redirect(path)] + top_redirects
    docs = [ROOT / 'docs/index.html', *(path for path in doc_pages if path not in redirects)]
    pages = [ROOT / 'index.html', ROOT / 'blog/index.html', ROOT / 'download/index.html', ROOT / 'screenshots/index.html', ROOT / 'ipad/index.html', ROOT / 'benchmarks/index.html', ROOT / 'from-arc/index.html', ROOT / 'changelog/index.html', *docs, *(path for path in articles if path not in redirects)]
    for path in pages:
        soup = BeautifulSoup(path.read_text(), 'html.parser')
        expected = 'https://myarc.dev/' + path.relative_to(ROOT).as_posix().removesuffix('index.html')
        canonical = soup.select_one('link[rel="canonical"]')['href']
        assert canonical == expected, f'Canonical mismatch: {path}'
        assert soup.html['lang'] == 'en' and len(soup.select('h1')) == 1
        title = soup.title.get_text()
        assert title and title not in titles, f'Duplicate/empty title: {path}'
        titles.add(title)
        for selector in ('meta[name="description"]', 'meta[property="og:title"]', 'meta[property="og:description"]', 'meta[name="twitter:title"]', 'meta[name="twitter:description"]'):
            assert soup.select_one(selector)['content'].strip(), f'Empty metadata: {selector}'
        assert soup.select_one('meta[property="og:url"]')['content'] == canonical
        assert soup.select_one('meta[name="twitter:card"]')['content'] == 'summary_large_image'
        assert soup.select_one('meta[name="robots"]')['content'].startswith('index, follow')
        markdown = soup.select_one('link[rel="alternate"][type="text/markdown"]')['href']
        assert local_file(markdown).read_text().startswith('HTML: ' + canonical)
        schema = json.loads(soup.select_one('script[type="application/ld+json"]').string)
        nodes = schema.get('@graph', [schema])
        assert any(node.get('@type') in ('WebSite', 'WebPage', 'Blog', 'BlogPosting') for node in nodes)
        if path.parent != ROOT:
            assert any(node.get('@type') == 'BreadcrumbList' for node in nodes)
        if path.relative_to(ROOT).parts[0] == 'blog':
            author = {'@type': 'Person', 'name': 'Mauricio Wolff', 'url': 'https://github.com/bitbonsai'}
            blog = next(node for node in nodes if node.get('@type') in ('Blog', 'BlogPosting'))
            assert blog['publisher'] == author
            if blog['@type'] == 'BlogPosting':
                assert blog['author'] == author
                assert soup.select_one('meta[name="author"]')['content'] == author['name']
                row = soup.select_one('.post-author')
                assert row.a.get_text(strip=True) == author['name'] and row.a['href'] == author['url']
                assert row.img['alt'] == '' and row.img['width'] == row.img['height'] == '28'
                assert row.select_one('.post-read-time').get_text(strip=True).endswith(' min read')
            else:
                assert all(post['author'] == author for post in blog['blogPost'])
        image_url = soup.select_one('meta[property="og:image"]')['content']
        assert soup.select_one('meta[name="twitter:image"]')['content'] == image_url
        with Image.open(local_file(image_url)) as image:
            assert int(soup.select_one('meta[property="og:image:width"]')['content']) == image.width
            assert int(soup.select_one('meta[property="og:image:height"]')['content']) == image.height
            assert soup.select_one('meta[property="og:image:type"]')['content'] == Image.MIME[image.format]
        preloads = soup.select('link[rel="preload"][as="image"]')
        for preload in preloads:
            assert preload.get('fetchpriority') == 'low', 'Zoom preload must not outrank visible content'
            local_file(urljoin(canonical, preload['href']))
        zoom_sources = {image['src'] for image in soup.select('.post-body img') if image.find_parent('a') and image.find_parent('a').get('href') == image['src']}
        assert {preload['href'] for preload in preloads} == zoom_sources, f'Zoom preload mismatch: {path}'
        for image in soup.select('.post-body img'):
            figure = image.find_parent('figure')
            caption = figure.find('figcaption', recursive=False) if figure else None
            assert caption and caption.get_text(strip=True), f'Article image needs an explicit caption: {path} ({image.get("alt")})'
            assert image['src'].endswith('.webp') and image.get('alt')
            assert image.get('width') and image.get('height') and image.get('decoding') == 'async'
        for element in soup.select('[src], source[srcset]'):
            if element.get('src', '').startswith('data:') or element.get('srcset', '').startswith('data:'):
                continue
            if element.get('src'):
                local_file(urljoin(canonical, element['src']))
            for candidate in element.get('srcset', '').split(','):
                if candidate.strip():
                    local_file(urljoin(canonical, candidate.strip().split()[0]))
    release = read_release(ROOT)
    page = BeautifulSoup((ROOT / 'download/index.html').read_text(), 'html.parser')
    links = {link['href'] for path in pages for link in BeautifulSoup(path.read_text(), 'html.parser').select('a[href$=".dmg"]')}
    if release:
        assert [button['href'] for button in page.select('.download-box a.button')] == [release['dmg_url'], '#linux', '/ipad/'] and links == {release['dmg_url']}, 'Download buttons must be the macOS asset, Linux steps, and iPadOS beta'
        assert release['sha256'] in page.get_text() and page.select_one('a.download-link[href="/download/"]') and '>Download for macOS</a>' in (ROOT / 'index.html').read_text() and f'v{release["version"]}' in (ROOT / 'index.html').read_text()
        assert [button['data-os'] for button in page.select('.download-box a.button')] == ['macos', 'linux', 'ipados'], 'macOS leads without JavaScript'
    else:
        assert not links and not page.select('.download-box a.button') and 'First 1.0 release coming soon' in page.get_text(), 'Unpublished release must not link a download'
        assert not (ROOT / 'index.html').read_text().count('href="/download/"'), 'Unpublished release must not be linked from the homepage'
    sitemap = ET.parse(ROOT / 'sitemap.xml')
    listed = {node.text for node in sitemap.findall('.//{http://www.sitemaps.org/schemas/sitemap/0.9}loc')}
    assert listed == {'https://myarc.dev/' + path.relative_to(ROOT).as_posix().removesuffix('index.html') for path in pages}
    assert (ROOT / 'robots.txt').read_text().startswith('User-agent: *\nAllow: /')
    for name in ('llms.txt', 'llms-full.txt'):
        assert (ROOT / name).read_text().startswith('# myArc')
    for page in (ROOT / 'blog').glob('*/index.html'):
        assert not list(page.parent.rglob('*.png')), 'Original PNG screenshots leaked into output'
    for path in redirects:
        soup = BeautifulSoup(path.read_text(), 'html.parser')
        canonical = soup.select_one('link[rel="canonical"]')['href']
        assert canonical in listed and soup.select_one('meta[name="robots"]')['content'] == 'noindex', f'Redirect stub must point at a listed page: {path}'
        assert soup.select_one('meta[http-equiv="refresh"]')['content'] == '0; url=' + urlsplit(canonical).path, f'Redirect target mismatch: {path}'
    welcome = BeautifulSoup((ROOT / 'welcome/index.html').read_text(), 'html.parser')
    assert welcome.select_one('link[rel="canonical"]')['href'] == 'https://myarc.dev/welcome/' and len(welcome.select('h1')) == 1
    assert welcome.select_one('meta[name="robots"]')['content'] == 'noindex' and 'https://myarc.dev/welcome/' not in listed, 'Welcome page must stay noindex and out of the sitemap'
    assert not BeautifulSoup((ROOT / 'index.html').read_text(), 'html.parser').select('a[href="/welcome/"]'), 'Welcome page stays out of the nav'
    for link in welcome.select('main a[href^="/"]'):
        local_file('https://myarc.dev' + link['href'].split('#')[0])
    print(f'PASS: {len(pages)} canonical pages, {len(redirects)} redirects, metadata, schemas, WebP images and Markdown/discovery routes')


if __name__ == '__main__':
    check()
