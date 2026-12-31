"""Build approved Markdown posts using the website's shared HTML/CSS shell."""
from dataclasses import dataclass
from datetime import date
from html import escape
from itertools import islice
from pathlib import Path
from urllib.parse import quote, unquote, urlsplit
import io
import hashlib
import json
import re
import shutil

from markdown_it import MarkdownIt
from bs4 import BeautifulSoup
from PIL import Image, ImageSequence
import yaml

from highlight import highlight_code

MD = MarkdownIt('commonmark', {'html': False, 'maxNesting': 20, 'highlight': highlight_code}).enable('table')
MAX_POSTS = 200
MAX_IMAGE_BYTES = 10 * 1024 * 1024
MAX_VIDEO_BYTES = 20 * 1024 * 1024
MAX_TOTAL_IMAGE_BYTES = 256 * 1024 * 1024
SLUG = re.compile(r'[a-z0-9]+(?:-[a-z0-9]+)*')
IMAGE_FORMATS = {'.png': 'PNG', '.jpg': 'JPEG', '.jpeg': 'JPEG', '.webp': 'WEBP'}
# Raw HTML stays off. These two exact paragraph shapes are the only way to write a collapsed section.
DETAILS_OPEN = re.compile(r'&lt;details&gt;\s*&lt;summary&gt;(.+)&lt;/summary&gt;', re.S)
DETAILS_CLOSE = '&lt;/details&gt;'
# Lucide chevron-right (ISC), see ATTRIBUTION.md.
CHEVRON = {'xmlns': 'http://www.w3.org/2000/svg', 'viewBox': '0 0 24 24', 'fill': 'none', 'stroke': 'currentColor', 'stroke-width': '2',
           'stroke-linecap': 'round', 'stroke-linejoin': 'round', 'aria-hidden': 'true'}

BLOG_CSS = '''
    .journal { max-width: 68ch; margin-inline: auto; padding: 4rem 0 6rem }
    .journal > header { margin-bottom: 3rem }
    .journal h1 { font-size: 3.5rem; line-height: 1.1; max-width: 24ch }
    .journal .visually-hidden { position: absolute; width: 1px; height: 1px; overflow: hidden; clip-path: inset(50%); white-space: nowrap }
    .post-list, .post-body { max-width: 68ch }
    .post-body { display: flow-root }
    .post-month { margin: 3rem 0 1rem; color: #5f6b76; font-size: 1rem }
    .post-month:first-child { margin-top: 0 }
    .post-preview { display: flex; align-items: center; gap: 1.5rem }
    .post-preview + .post-preview { margin-top: 3rem }
    .post-preview-copy { flex: 1; min-width: 0 }
    .post-preview h2 { font-size: 2rem; overflow-wrap: anywhere }
    .post-preview .post-date { margin-top: .375rem }
    .post-summary { margin-top: .375rem; white-space: nowrap; overflow: hidden; text-overflow: ellipsis }
    .post-thumb { display: block; width: 8rem; flex: none }
    .post-thumb img { width: 100%; aspect-ratio: 8 / 5; object-fit: cover; border-radius: .75rem; background: transparent }
    .post-date { display: block; color: var(--quiet); font-size: 1rem }
    .post-header .post-date { margin-top: 1rem }
    .post-author { display: flex; flex-wrap: wrap; align-items: center; gap: .75rem; margin-top: .5rem; color: var(--quiet); font-size: 1rem }
    .post-author a { display: inline-flex; align-items: center; gap: .5rem }
    .post-author img { width: 1.75rem; height: 1.75rem; border-radius: 50%; object-fit: cover; flex: none }
    .post-read-time { white-space: nowrap }
    .post-back { display: inline-block; margin-bottom: 2rem }
    .post-body > * + * { margin-top: 1.5rem }
    .post-body h2 { clear: both; font-size: 2rem; margin-top: 3rem }
    .post-body h3 { margin-top: 2.5rem }
    .post-body ul { padding-left: 1.5rem; list-style: disc }
    .post-body ol { padding-left: 1.5rem }
    .post-body li + li { margin-top: .5rem }
    .post-body img { border-radius: 1rem; margin: 2rem 0; max-width: 100% }
    .post-body video { display: block; width: 100%; height: auto; border-radius: 1rem }
    .post-body figure { margin: 2rem 0 }
    .post-body > figure.portrait { float: right; width: 9rem; margin: 0 0 1.5rem 1.5rem }
    .post-body > figure.portrait:first-child + p { margin-top: 0 }
    .post-body figure > a { display: block; cursor: zoom-in }
    .post-body .image-grid { display: grid; grid-template-columns: repeat(2, minmax(0, 1fr)); gap: 1.5rem; margin: 2rem 0 }
    .post-body .image-grid figure { margin: 0; min-width: 0 }
    .post-body .image-grid img { width: 100%; aspect-ratio: 16 / 10; object-fit: contain }
    html:has(.image-lightbox[open]) { overflow: hidden }
    .image-lightbox { width: min(75rem, calc(100% - 2rem)); max-width: none; max-height: calc(100dvh - 2rem); padding: 1rem; border: 0; border-radius: 1rem; background: transparent; color: var(--text); font: inherit }
    .lightbox-content { opacity: 0; transform: scale(.96); transition: opacity .3s ease, transform .3s var(--ease) }
    .image-lightbox.is-visible .lightbox-content { opacity: 1; transform: scale(1) }
    .image-lightbox:not([open]) { display: none }
    .image-lightbox::backdrop { background: transparent; -webkit-backdrop-filter: blur(2rem); backdrop-filter: blur(2rem) }
    .image-lightbox button { display: grid; place-items: center; margin: 0 0 1rem auto; width: 2.75rem; height: 2.75rem; padding: .625rem; border: 0; border-radius: 50%; background: var(--page); color: inherit; font: inherit; cursor: pointer }
    .image-lightbox button svg { width: 1.25rem; height: 1.25rem }
    .image-lightbox img { max-height: calc(100dvh - 10rem); width: 100%; object-fit: contain }
    .image-lightbox p { display: table; max-width: 100%; margin: .75rem auto 0; padding: .5rem 1rem; border-radius: 999rem; background: var(--page); font-size: 1rem; text-align: center }
    .image-lightbox img, .image-lightbox p { transition: opacity .15s ease, filter .15s ease }
    .image-lightbox.is-swapping img, .image-lightbox.is-swapping p { opacity: 0; filter: blur(.75rem) }
    .post-body figure img { margin: 0; opacity: .9; transition: opacity .15s ease }
    .post-body figcaption { margin-top: .5rem; color: var(--quiet); font-size: 1rem; line-height: 1.4; font-style: normal; text-align: center; transition: color .15s ease }
    .post-body figure:hover img, .post-body figure:focus-within img { opacity: 1 }
    .post-body figure:hover figcaption, .post-body figure:focus-within figcaption { color: var(--text) }
    @media (prefers-reduced-motion: reduce) {
      .post-body figure img, .post-body figcaption, .lightbox-content, .image-lightbox img, .image-lightbox p { transition: none }
    }
    .post-body blockquote { margin: 2rem 0; padding: 1.125rem 1.5rem; border-left: 3px solid rgb(var(--link-rgb) / .75); border-radius: 0 .75rem .75rem 0; background: color-mix(in srgb, var(--text) 4.5%, transparent); color: color-mix(in srgb, var(--text) 88%, transparent); font-style: italic }
    .post-body blockquote > :first-child { margin-top: 0 }
    .post-body blockquote > :last-child { margin-bottom: 0 }
    .post-body .table-wrap { margin: 2rem 0; max-width: 100%; overflow-x: auto; -webkit-overflow-scrolling: touch }
    .post-body table { width: 100%; border-collapse: collapse; font-size: 1rem; line-height: 1.45; font-variant-numeric: tabular-nums }
    .post-body th, .post-body td { padding: .625rem .75rem; border-bottom: 1px solid color-mix(in srgb, var(--text) 14%, transparent); text-align: left; vertical-align: top }
    .post-body th:first-child, .post-body td:first-child { padding-left: 0 }
    .post-body th:last-child, .post-body td:last-child { padding-right: 0 }
    .post-body thead th { border-bottom-width: 2px; border-bottom-color: color-mix(in srgb, var(--text) 24%, transparent); font-weight: 600; white-space: nowrap }
    .post-body tbody tr:last-child td { border-bottom: 0 }
    .post-body details > * + * { margin-top: 1.5rem }
    .post-body summary { display: flex; align-items: center; gap: .5rem; cursor: pointer; list-style: none }
    .post-body summary::marker { content: '' }
    .post-body summary::-webkit-details-marker { display: none }
    .post-body summary svg { flex: none; width: 1.25rem; height: 1.25rem; color: var(--quiet); transition: transform .15s ease }
    .post-body details[open] > summary svg { transform: rotate(90deg) }
    @media (prefers-reduced-motion: reduce) {
      .post-body summary svg { transition: none }
    }
    .post-body pre { font-family: inherit; padding: 1.25rem; overflow-x: auto; background: var(--panel); color: var(--ivory); border-radius: 1rem }
    .post-body code { font-family: inherit; font-size: 1rem; overflow-wrap: anywhere }
    .post-body pre .tk-c { color: color-mix(in srgb, var(--ivory) 58%, transparent) }
    .post-body pre .tk-s { color: #FFAF8E }
    .post-body pre .tk-k { color: #6CCBFF }
    .post-body pre .tk-v { color: #C7A6FF }
    .post-body :not(pre) > code { padding: .05em .4em; border: 1px solid color-mix(in srgb, currentColor 18%, transparent); border-bottom-width: 2px; border-radius: .375rem; background: color-mix(in srgb, currentColor 6%, transparent); font-size: 1rem; font-weight: 500; white-space: nowrap }
    .post-body :is(h1, h2, h3, h4) > code { padding: .04em .28em; border-color: color-mix(in srgb, currentColor 14%, transparent); border-bottom-width: 1px; border-radius: .35em; background: color-mix(in srgb, currentColor 7%, transparent); font-size: .88em; font-weight: inherit; letter-spacing: -.01em }
    .post-body a, .post-body p { overflow-wrap: anywhere }
    @media (prefers-color-scheme: dark) {
      .post-month { color: #8794a3 }
    }
    .fireworks-canvas { position: fixed; inset: 0; width: 100%; height: 100%; pointer-events: none; z-index: 40 }
    .fireworks-trigger { margin-top: 1.5rem }
    .fireworks-btn { display: inline-flex; align-items: center; gap: .45rem; padding: .5rem .9rem; border-radius: 999px; border: 1px solid var(--line, rgba(128,128,128,.28)); background: transparent; color: inherit; font: inherit; font-size: .9rem; cursor: pointer; transition: border-color .15s ease, transform .15s ease }
    .fireworks-btn:hover { border-color: currentColor; transform: translateY(-1px) }
    .fireworks-btn:active { transform: translateY(0) }
    @media (max-width: 48rem) {
      .journal { padding: 2.5rem 0 4rem }
      .journal h1 { font-size: 2.5rem }
      .post-body > figure.portrait { width: 6rem; margin-left: 1rem }
      .post-body .image-grid { gap: 1rem }
      .post-body :not(pre) > code { white-space: normal }
      .post-preview { gap: 1rem }
      .post-preview h2 { font-size: 1.5rem }
      .post-thumb { width: 5.5rem }
    }
'''


@dataclass
class Post:
    slug: str
    published: date
    title: str
    summary: str
    html: str
    images: dict
    cover_alt: str = ''
    source_bytes: int = 0
    thumbnail: bytes = b''
    redirect_from: tuple = ()
    media: dict = None
    fireworks: bool = False

    @property
    def url(self):
        return f'https://myarc.dev/blog/{self.slug}/'

    @property
    def reading_minutes(self):
        body = BeautifulSoup(self.html, 'html.parser')
        for element in body.select('img, figcaption'):
            element.decompose()
        words = len(body.get_text(' ', strip=True).split())
        return max(1, (words + 199) // 200)

    @property
    def cover(self):
        if not self.images:
            return None
        name, data = next(iter(self.images.items()))
        with Image.open(io.BytesIO(data)) as image:
            return {'url': self.url + quote(name, safe='/'), 'width': image.width,
                    'height': image.height, 'type': Image.MIME[image.format], 'alt': self.cover_alt}


def screenshot(folder, source, animated=False):
    url = urlsplit(source)
    if url.scheme or url.netloc or url.query or url.fragment:
        raise ValueError(f'Screenshots must be local files: {source}')
    relative = Path(unquote(url.path))
    if relative.is_absolute() or '..' in relative.parts or '\\' in str(relative) or relative.suffix.lower() not in IMAGE_FORMATS:
        raise ValueError(f'Use a relative PNG/JPEG/WebP screenshot: {source}')
    path = (folder / relative).resolve()
    try:
        path.relative_to(folder.resolve())
    except ValueError:
        raise ValueError(f'Screenshot escapes its post folder: {source}') from None
    if path.stat().st_size > MAX_IMAGE_BYTES:
        raise ValueError(f'Screenshot exceeds 10 MiB: {source}')
    data = path.read_bytes()
    with Image.open(io.BytesIO(data)) as image:
        if image.format != IMAGE_FORMATS[relative.suffix.lower()]:
            raise ValueError(f'Screenshot format does not match extension: {source}')
        if image.width * image.height > 24_000_000 or (getattr(image, 'is_animated', False) and not (animated and image.format == 'WEBP')):
            raise ValueError(f'Use a static screenshot under 24 megapixels: {source}')
        image.verify()
    return relative.as_posix(), data


REDUCED_MOTION_SCRIPT = ("<script>if (matchMedia('(prefers-reduced-motion: reduce)').matches) "
                         "for (const v of document.querySelectorAll('video[autoplay]')) { v.removeAttribute('autoplay'); v.pause(); v.currentTime = 0 }</script>")


def video(folder, source):
    """Validate a local MP4 and its required same-name -poster.png beside it."""
    url = urlsplit(source)
    if url.scheme or url.netloc or url.query or url.fragment:
        raise ValueError(f'Videos must be local files: {source}')
    relative = Path(unquote(url.path))
    if relative.is_absolute() or '..' in relative.parts or '\\' in str(relative) or relative.suffix.lower() != '.mp4':
        raise ValueError(f'Use a relative MP4 video: {source}')
    path = folder / relative
    if path.is_symlink():
        raise ValueError(f'Video cannot be a symlink: {source}')
    try:
        path.resolve().relative_to(folder.resolve())
    except ValueError:
        raise ValueError(f'Video escapes its post folder: {source}') from None
    if path.stat().st_size > MAX_VIDEO_BYTES:
        raise ValueError(f'Video exceeds 20 MiB: {source}')
    data = path.read_bytes()
    if data[4:8] != b'ftyp':
        raise ValueError(f'Video is not an MP4 file: {source}')
    poster = relative.with_name(relative.stem + '-poster.png')
    if (folder / poster).is_symlink() or not (folder / poster).is_file():
        raise ValueError(f'Video needs a poster at {poster.as_posix()}: {source}')
    _, poster_data = screenshot(folder, quote(poster.as_posix()))
    name = (relative.parent / (relative.stem + '.' + hashlib.sha256(data).hexdigest()[:12] + '.mp4')).as_posix()
    return name, data, poster.as_posix(), poster_data


CACHE_DIR = Path(__file__).resolve().parent / '.cache' / 'blog'


def webp_images(name, data):
    path = Path(name)
    key = hashlib.sha256(data).hexdigest()[:20]
    cache_meta = CACHE_DIR / f'img-{key}.json'
    cache_full = CACHE_DIR / f'img-{key}.webp'
    cache_960 = CACHE_DIR / f'img-{key}.960.webp'
    if cache_meta.is_file() and cache_full.is_file():
        meta = json.loads(cache_meta.read_text())
        encoded = cache_full.read_bytes()
        out_name = (path.parent / (path.stem + '.' + meta['digest'] + '.webp')).as_posix()
        files = {out_name: encoded}
        if meta['has_960'] and cache_960.is_file():
            files[str(Path(out_name).with_suffix('.960.webp'))] = cache_960.read_bytes()
        return out_name, files, meta['width'], meta['height']
    files = {}
    with Image.open(io.BytesIO(data)) as original:
        image = original.convert('RGBA')
        image.thumbnail((2400, 2400), Image.Resampling.LANCZOS)
        width, height = image.size
        output = io.BytesIO()
        image.save(output, format='WEBP', quality=90, method=6, icc_profile=original.info.get('icc_profile', b''))
        encoded = output.getvalue()
        digest = hashlib.sha256(encoded).hexdigest()[:12]
        out_name = (path.parent / (path.stem + '.' + digest + '.webp')).as_posix()
        files[out_name] = encoded
        encoded_960 = None
        if width > 960:
            image.thumbnail((960, 2400), Image.Resampling.LANCZOS)
            output = io.BytesIO()
            image.save(output, format='WEBP', quality=90, method=6, icc_profile=original.info.get('icc_profile', b''))
            encoded_960 = output.getvalue()
            files[str(Path(out_name).with_suffix('.960.webp'))] = encoded_960
    CACHE_DIR.mkdir(parents=True, exist_ok=True)
    cache_full.write_bytes(encoded)
    if encoded_960 is not None:
        cache_960.write_bytes(encoded_960)
    cache_meta.write_text(json.dumps({'digest': digest, 'width': width, 'height': height, 'has_960': encoded_960 is not None}))
    return out_name, files, width, height


def load_post(path):
    if path.is_symlink() or path.parent.is_symlink():
        raise ValueError(f'Post sources cannot be symlinks: {path}')
    if path.stat().st_size > 128 * 1024:
        raise ValueError(f'Post exceeds 128 KiB: {path}')
    text = path.read_text()
    if not text.startswith('---\n') or '\n---\n' not in text[4:]:
        raise ValueError(f'Post needs YAML front matter: {path}')
    front, body = text[4:].split('\n---\n', 1)
    if len(front.encode()) > 4096:
        raise ValueError(f'Front matter exceeds 4 KiB: {path}')
    try:
        node = yaml.compose(front, Loader=yaml.SafeLoader)
        if isinstance(node, yaml.MappingNode):
            if any(not isinstance(key, yaml.ScalarNode) for key, _ in node.value):
                raise ValueError(f'Metadata keys must be plain field names: {path}')
            keys = [key.value for key, _ in node.value]
            if len(keys) != len(set(keys)):
                raise ValueError(f'Duplicate metadata field: {path}')
        meta = yaml.safe_load(front)
    except yaml.YAMLError:
        raise ValueError(f'Invalid YAML front matter: {path}') from None
    if not isinstance(meta, dict) or set(meta) - {'title', 'summary', 'date', 'draft', 'thumbnail', 'redirect_from', 'fireworks', 'typora-copy-images-to', 'typora-root-url'}:
        raise ValueError(f'Use only title, summary, date, draft, thumbnail, redirect_from, fireworks and typora image metadata: {path}')
    if type(meta.get('fireworks', False)) is not bool:
        raise ValueError(f'fireworks must be true or false: {path}')
    if type(meta.get('draft', True)) is not bool:
        raise ValueError(f'draft must be true or false: {path}')
    if meta.get('draft', True):
        return None
    slug = path.parent.name
    if not SLUG.fullmatch(slug):
        raise ValueError(f'Use lowercase hyphenated folder names: {path}')
    published = meta.get('date')
    if type(published) is not date:
        raise ValueError(f'date must be YYYY-MM-DD: {path}')
    redirect_from = meta.get('redirect_from', [])
    if not isinstance(redirect_from, list) or not all(isinstance(old, str) and SLUG.fullmatch(old) and old != slug for old in redirect_from):
        raise ValueError(f'redirect_from lists earlier folder names: {path}')
    for field, maximum in (('title', 160), ('summary', 360)):
        value = meta.get(field)
        if not isinstance(value, str) or not value.strip() or len(value) > maximum:
            raise ValueError(f'{field} needs 1–{maximum} characters: {path}')
    if not body.strip():
        raise ValueError(f'Published post has no body: {path}')
    tokens = MD.parse(body)
    images = {}
    media = {}
    videos = {}
    cover_alt = ''
    replacements = {}
    thumbnail = b''
    if 'thumbnail' in meta:
        if not isinstance(meta['thumbnail'], str) or not meta['thumbnail'].strip():
            raise ValueError(f'thumbnail needs a local image path: {path}')
        _, thumbnail = screenshot(path.parent, meta['thumbnail'], animated=True)
    source_bytes = len(thumbnail)
    count = 0
    for token in tokens:
        if token.type == 'heading_open' and token.tag == 'h1':
            raise ValueError(f'Title comes from metadata; use ## section headings: {path}')
        for child in token.children or []:
            if child.type == 'image':
                if not child.content.strip():
                    raise ValueError(f'Screenshot needs descriptive alt text: {path}')
                count += 1
                if count > 20:
                    raise ValueError(f'Maximum 20 screenshots per post: {path}')
                source = child.attrGet('src')
                if urlsplit(source).path.lower().endswith('.mp4'):
                    name, data, poster, poster_data = video(path.parent, source)
                    poster, files, width, height = webp_images(poster, poster_data)
                    source_bytes += len(data) + len(poster_data)
                    media[name] = data
                    media[poster] = files[poster]
                    destination = quote(name, safe='/')
                    videos[destination] = (quote(poster, safe='/'), width, height)
                    child.attrSet('src', destination)
                    continue
                name, data = screenshot(path.parent, source)
                source_bytes += len(data)
                first = not images
                if first:
                    cover_alt = child.content.strip()
                name, files, width, height = webp_images(name, data)
                images.update(files)
                destination = quote(name, safe='/')
                replacements[source] = destination
                child.attrSet('src', destination)
                child.attrSet('width', str(width))
                child.attrSet('height', str(height))
                child.attrSet('decoding', 'async')
                child.attrSet('loading', 'eager' if first else 'lazy')
                if first:
                    child.attrSet('fetchpriority', 'high')
                variant = str(Path(name).with_suffix('.960.webp'))
                if variant in files:
                    child.attrSet('srcset', f'{quote(variant, safe="/")} 960w, {destination} {width}w')
                    child.attrSet('sizes', '(max-width: 48rem) calc(100vw - 3rem), 50rem')
    for token in tokens:
        for child in token.children or []:
            if child.type == 'link_open' and child.attrGet('href') in replacements:
                child.attrSet('href', replacements[child.attrGet('href')])
    rendered = BeautifulSoup(MD.renderer.render(tokens, MD.options, {}), 'html.parser')
    for table in list(rendered.find_all('table')):
        table.wrap(rendered.new_tag('div', attrs={'class': 'table-wrap'}))
    for paragraph in list(rendered.find_all('p', recursive=False)):
        opening = DETAILS_OPEN.fullmatch(paragraph.decode_contents().strip())
        if not opening:
            continue
        details = rendered.new_tag('details')
        summary = rendered.new_tag('summary')
        chevron = rendered.new_tag('svg', attrs=CHEVRON)
        chevron.append(rendered.new_tag('path', d='m9 18 6-6-6-6'))
        summary.append(chevron)
        label = rendered.new_tag('span')
        label.append(BeautifulSoup(opening.group(1).strip(), 'html.parser'))
        summary.append(label)
        details.append(summary)
        following = paragraph.find_next_sibling()
        while following is not None and not (following.name == 'p' and following.decode_contents().strip() == DETAILS_CLOSE):
            if following.name == 'p' and DETAILS_OPEN.fullmatch(following.decode_contents().strip()):
                raise ValueError(f'Collapsed sections cannot nest: {path}')
            after = following.find_next_sibling()
            details.append(following.extract())
            following = after
        if following is None:
            raise ValueError(f'Collapsed section needs a closing </details> line: {path}')
        following.decompose()
        paragraph.replace_with(details)
    for image in rendered.find_all('img', src=lambda src: src in videos):
        poster, width, height = videos[image['src']]
        player = rendered.new_tag('video', attrs={'controls': '', 'autoplay': '', 'muted': '', 'loop': '', 'playsinline': '', 'preload': 'metadata', 'poster': poster,
                                                  'width': str(width), 'height': str(height), 'aria-label': image['alt']})
        player.append(rendered.new_tag('source', src=image['src'], type='video/mp4'))
        image.replace_with(player)
    for paragraph in list(rendered.find_all('p')):
        if len(paragraph.find_all(['img', 'video'])) != 1 or paragraph.get_text(strip=True):
            continue
        caption = paragraph.find_next_sibling()
        paragraph.name = 'figure'
        if caption is not None and caption.name == 'p':
            content = [child for child in caption.contents if str(child).strip()]
            if len(content) == 1 and getattr(content[0], 'name', None) == 'em':
                caption.name = 'figcaption'
                content[0].unwrap()
                paragraph.append(caption.extract())
    for figure in rendered.find_all('figure'):
        image = figure.find('img')
        if image is None:
            continue
        if int(image['height']) > int(image['width']) * 1.25:
            figure['class'] = ['portrait']
            image['sizes'] = '(max-width: 48rem) 6rem, 9rem'
        if not image.find_parent('a'):
            image.wrap(rendered.new_tag('a', href=image['src']))
    for figure in list(rendered.find_all('figure')):
        if 'image-grid' in figure.parent.get('class', []):
            continue
        following = figure.find_next_sibling()
        if figure.img is None or following is None or following.name != 'figure' or following.img is None:
            continue
        grid = rendered.new_tag('div', attrs={'class': 'image-grid'})
        figure.insert_before(grid)
        while figure is not None and figure.name == 'figure' and figure.img is not None:
            following = figure.find_next_sibling()
            figure.img['sizes'] = '(max-width: 48rem) calc((100vw - 4rem) / 2), 24rem'
            grid.append(figure.extract())
            figure = following
    return Post(slug, published, meta['title'].strip(), meta['summary'].strip(), str(rendered), images, cover_alt, source_bytes, thumbnail, tuple(redirect_from), media, meta.get('fireworks', False))


def redirect_page(post):
    """Small page left at a renamed post's earlier URL, since GitHub Pages has no redirects."""
    canonical = escape(post.url, quote=True)
    target = f'/blog/{post.slug}/'
    return ('<!doctype html>\n<html lang="en">\n<head>\n<meta charset="utf-8">\n<title>' + escape(post.title) + '</title>\n'
            f'<link rel="canonical" href="{canonical}">\n<meta name="robots" content="noindex">\n'
            f'<meta http-equiv="refresh" content="0; url={target}">\n</head>\n'
            f'<body><p>This post moved to <a href="{target}">{escape(post.title)}</a>.</p></body>\n</html>\n')


def page_shell(template, title, summary, url, content, published=None, cover=None, posts=None):
    head, body = template.split('<body>', 1)
    header = re.search(r'<header class="top">.*?</header>', body, re.S).group()
    footer = re.search(r'<footer class="end">.*?</footer>', body, re.S).group()
    head = re.sub(r'<title>.*?</title>', lambda _: f'<title>{escape(title)} | myArc</title>', head, count=1)
    for key in ('name="description"', 'property="og:title"', 'property="og:description"', 'name="twitter:title"', 'name="twitter:description"'):
        value = title if 'title' in key else summary
        head = re.sub(r'(<meta ' + key + r' content=")[^"]*', lambda match: match[1] + escape(value, quote=True), head, count=1)
    head = head.replace('rel="canonical" href="https://myarc.dev/"', f'rel="canonical" href="{url}"')
    head = head.replace('property="og:url" content="https://myarc.dev/"', f'property="og:url" content="{url}"')
    head = head.replace('https://myarc.dev/og-image.png', 'https://myarc.dev/og-image.webp')
    head = head.replace('property="og:image:type" content="image/png"', 'property="og:image:type" content="image/webp"')
    if published:
        head = head.replace('property="og:type" content="website"', 'property="og:type" content="article"')
    schema = {'@context': 'https://schema.org', '@type': 'BlogPosting' if published else 'Blog', 'name': title, 'description': summary, 'url': url}
    author = {'@type': 'Person', 'name': 'Mauricio Wolff', 'url': 'https://github.com/bitbonsai'}
    schema.update(inLanguage='en', publisher=author)
    if published:
        schema.update(headline=title, datePublished=published.isoformat(), author=author,
                      mainEntityOfPage=url, isPartOf={'@type': 'Blog', 'name': 'myArc Blog', 'url': 'https://myarc.dev/blog/'})
    if posts is not None:
        schema['blogPost'] = [{'@type': 'BlogPosting', 'headline': post.title, 'url': post.url, 'datePublished': post.published.isoformat(), 'description': post.summary, 'author': author} for post in posts]
    if cover:
        for key, value in (('property="og:image"', cover['url']),
                           ('property="og:image:secure_url"', cover['url']),
                           ('property="og:image:type"', cover['type']),
                           ('property="og:image:width"', str(cover['width'])),
                           ('property="og:image:height"', str(cover['height'])),
                           ('property="og:image:alt"', cover['alt']),
                           ('name="twitter:image"', cover['url']),
                           ('name="twitter:image:alt"', cover['alt'])):
            head = re.sub(r'(<meta ' + key + r' content=")[^"]*', lambda match: match[1] + escape(value, quote=True), head, count=1)
        schema['image'] = cover['url']
    crumbs = [{'@type': 'ListItem', 'position': 1, 'name': 'myArc', 'item': 'https://myarc.dev/'},
              {'@type': 'ListItem', 'position': 2, 'name': 'Blog', 'item': 'https://myarc.dev/blog/'}]
    if published:
        crumbs.append({'@type': 'ListItem', 'position': 3, 'name': title, 'item': url})
    schema.pop('@context')
    structured = json.dumps({'@context': 'https://schema.org', '@graph': [schema, {'@type': 'BreadcrumbList', 'itemListElement': crumbs}]}).replace('<', '\\u003c')
    head = re.sub(r'(<script type="application/ld\+json">).*?(</script>)', lambda match: match[1] + structured + match[2], head, count=1, flags=re.S)
    head = head.replace('</style>', BLOG_CSS + '\n  </style>', 1)
    alternates = f'<link rel="alternate" type="text/markdown" href="{url}index.md" title="Markdown">\n<link rel="alternate" type="text/plain" href="https://myarc.dev/llms.txt" title="Site context">\n'
    if published:
        alternates += f'<meta name="author" content="Mauricio Wolff">\n<meta property="article:published_time" content="{published.isoformat()}">\n'
    head = head.replace('</head>', alternates + '</head>', 1)
    # Off the homepage the header logo stays on phones as the way home.
    header = header.replace(' home-mark', '').replace('href="#main"', 'href="/"')
    if published is None:
        header = header.replace('class="blog-link"', 'class="blog-link" aria-current="page"').replace('class="quick-blog"', 'class="quick-blog" aria-current="page"')
    return head + '<body><a class="skip" href="#main">Skip to content</a><div class="wrap">' + header + '<main id="main" class="journal">' + content + '</main>' + footer + '</div></body></html>\n'


def build_blog(root, template, embed, extra_urls=()):
    paths = list(islice((root / 'posts').glob('*/index.md'), MAX_POSTS + 1))
    if len(paths) > MAX_POSTS:
        raise ValueError(f'Maximum {MAX_POSTS} posts per build')
    posts = []
    total = 0
    for path in sorted(paths):
        post = load_post(path)
        if post:
            total += max(post.source_bytes, sum(map(len, [*post.images.values(), *(post.media or {}).values()])))
            if total > MAX_TOTAL_IMAGE_BYTES:
                raise ValueError('Published screenshots exceed the 256 MiB site budget')
            posts.append(post)
    posts.sort(key=lambda post: (post.published, post.slug), reverse=True)
    output = root / 'blog'
    if output.is_symlink():
        raise ValueError('Generated blog output cannot be a symlink')
    if output.exists():
        shutil.rmtree(output)
    output.mkdir()
    avatar_name = None
    if posts:
        avatar = (Path(__file__).parent / 'assets/mauricio-wolff.webp').read_bytes()
        avatar_name = 'mauricio-wolff.' + hashlib.sha256(avatar).hexdigest()[:12] + '.webp'
        (output / '_assets').mkdir()
        (output / '_assets' / avatar_name).write_bytes(avatar)
    gallery_name = None
    if any(post.images for post in posts):
        script = Path(__file__).with_name('gallery.js').read_bytes()
        gallery_name = 'gallery.' + hashlib.sha256(script).hexdigest()[:12] + '.js'
        (output / '_assets').mkdir(exist_ok=True)
        (output / '_assets' / gallery_name).write_bytes(script)
        close_icon = (Path(__file__).resolve().parents[1] / 'design/brand/assets/x.svg').read_text().replace('<svg\n', '<svg aria-hidden="true" focusable="false"\n', 1)
    fireworks_name = None
    if any(post.fireworks for post in posts):
        fw_script = Path(__file__).with_name('fireworks.js').read_bytes()
        fireworks_name = 'fireworks.' + hashlib.sha256(fw_script).hexdigest()[:12] + '.js'
        (output / '_assets').mkdir(exist_ok=True)
        (output / '_assets' / fireworks_name).write_bytes(fw_script)
    listing = ''
    last_month = None
    for post in posts:
        month = post.published.strftime('%B %Y')
        if month != last_month:
            listing += f'<p class="post-month">{month}</p>'
            last_month = month
        thumb = ''
        if post.thumbnail or post.images:
            thumbnails = output / '_thumbnails'
            thumbnails.mkdir(exist_ok=True)
            raw_thumb = post.thumbnail or next(iter(post.images.values()))
            tkey = hashlib.sha256(raw_thumb).hexdigest()[:20]
            tmeta_path = CACHE_DIR / f'thumb-{tkey}.json'
            if tmeta_path.is_file():
                tmeta = json.loads(tmeta_path.read_text())
                names = []
                for idx, digest in enumerate(tmeta['digests']):
                    fname = f'{post.slug}.{digest}.webp'
                    (thumbnails / fname).write_bytes((CACHE_DIR / f'thumb-{tkey}.{idx}.webp').read_bytes())
                    names.append(fname)
                tw, th = tmeta['w'], tmeta['h']
            else:
                with Image.open(io.BytesIO(raw_thumb)) as source:
                    frames = [frame.convert('RGBA') for frame in ImageSequence.Iterator(source)] if getattr(source, 'is_animated', False) else [source.convert('RGBA')]
                    for frame in frames:
                        frame.thumbnail((384, 240), Image.Resampling.LANCZOS)
                    names = []
                    digests = []
                    CACHE_DIR.mkdir(parents=True, exist_ok=True)
                    for idx, images in enumerate([frames[:1]] + ([frames] if len(frames) > 1 else [])):
                        buffer = io.BytesIO()
                        images[0].save(buffer, format='WEBP', quality=85, method=6, save_all=len(images) > 1, append_images=images[1:], duration=source.info.get('duration', 50), loop=0)
                        data = buffer.getvalue()
                        digest = hashlib.sha256(data).hexdigest()[:12]
                        digests.append(digest)
                        (CACHE_DIR / f'thumb-{tkey}.{idx}.webp').write_bytes(data)
                        names.append(post.slug + '.' + digest + '.webp')
                        (thumbnails / names[-1]).write_bytes(data)
                    tw, th = images[0].width, images[0].height
                    tmeta_path.write_text(json.dumps({'digests': digests, 'w': tw, 'h': th}))
            img = f'<img src="_thumbnails/{names[-1]}" alt="" width="{tw}" height="{th}" loading="lazy">'
            if len(names) > 1:
                img = f'<picture><source media="(prefers-reduced-motion: reduce)" srcset="_thumbnails/{names[0]}">{img}</picture>'
            thumb = f'<a class="post-thumb" href="{post.slug}/" aria-hidden="true" tabindex="-1">{img}</a>'
        listing += f'<article class="post-preview">{thumb}<div class="post-preview-copy"><h2><a href="{post.slug}/">{escape(post.title)}</a></h2><time class="post-date" datetime="{post.published.isoformat()}">{post.published.strftime("%B %d, %Y")}</time><p class="post-summary">{escape(post.summary)}</p></div></article>'
    if not listing:
        listing = '<p class="quiet">Progress notes will appear here once published.</p>'
    content = '<h1 class="visually-hidden">Blog</h1><div class="post-list">' + listing + '</div>'
    (output / 'index.html').write_text(embed(page_shell(template, 'Development blog', 'Follow myArc development: Chromium and Rust experiments, design decisions, obstacles, and verified progress toward an open-source Arc-inspired browser.', 'https://myarc.dev/blog/', content, posts=posts), ''))
    for post in posts:
        folder = output / post.slug
        folder.mkdir()
        content = '<a class="post-back" href="/blog/">All posts</a><header class="post-header"><h1>' + escape(post.title) + '</h1><time class="post-date" datetime="' + post.published.isoformat() + '">' + post.published.strftime('%B %d, %Y') + '</time><p class="post-author"><a rel="author" href="https://github.com/bitbonsai"><img src="../_assets/' + avatar_name + '" alt="" width="28" height="28">Mauricio Wolff</a><span class="post-read-time">' + str(post.reading_minutes) + ' min read</span></p></header><article class="post-body">' + post.html + '</article>'
        page = page_shell(template, post.title, post.summary, post.url, content, post.published, post.cover)
        if post.images:
            zoom_sources = []
            for image in BeautifulSoup(post.html, 'html.parser').find_all('img'):
                link = image.find_parent('a')
                if link and link.get('href') == image['src'] and image['src'] not in zoom_sources:
                    zoom_sources.append(image['src'])
            preloads = ''.join(f'<link rel="preload" as="image" href="{escape(source, quote=True)}" fetchpriority="low">\n' for source in zoom_sources)
            page = page.replace('</head>', preloads + '</head>')
            lightbox = '<dialog id="image-lightbox" class="image-lightbox" aria-labelledby="lightbox-caption"><div class="lightbox-content"><button type="button" aria-label="Close image" autofocus>' + close_icon + '</button><img alt=""><p id="lightbox-caption"></p></div></dialog>'
            page = page.replace('</body>', lightbox + f'<script defer src="../_assets/{gallery_name}"></script></body>')
        if '<video' in post.html:
            page = page.replace('</body>', REDUCED_MOTION_SCRIPT + '</body>')
        if post.fireworks and fireworks_name:
            trigger = '<div class="fireworks-trigger"><button type="button" class="fireworks-btn">Launch fireworks</button></div>'
            page = page.replace('</article>', trigger + '</article>', 1)
            page = page.replace('</body>', f'<script defer src="../_assets/{fireworks_name}"></script></body>')
        (folder / 'index.html').write_text(embed(page, '../'))
        for name, data in {**post.images, **(post.media or {})}.items():
            target = folder / name
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes(data)
    slugs = {post.slug for post in posts}
    for post in posts:
        for old in post.redirect_from:
            if old in slugs or old.startswith('_'):
                raise ValueError(f'redirect_from {old} collides with another page: {post.slug}')
            slugs.add(old)
            (output / old).mkdir()
            (output / old / 'index.html').write_text(redirect_page(post))
    urls = ['https://myarc.dev/', 'https://myarc.dev/blog/', *extra_urls] + [post.url for post in posts]
    covers = {post.url: post.cover for post in posts}
    rows = []
    for url in urls:
        image = covers.get(url)
        image_entry = '<image:image><image:loc>' + escape(image['url']) + '</image:loc></image:image>' if image else ''
        rows.append('<url><loc>' + url + '</loc>' + image_entry + '</url>')
    (root / 'sitemap.xml').write_text('<?xml version="1.0" encoding="UTF-8"?>\n<urlset xmlns="http://www.sitemaps.org/schemas/sitemap/0.9" xmlns:image="http://www.google.com/schemas/sitemap-image/1.1">' + ''.join(rows) + '</urlset>\n')
    print(f'Built blog index and {len(posts)} approved posts')
    return posts
