"""Check the deployable file for complete markup and embedded resources."""
from html.parser import HTMLParser
from pathlib import Path
from urllib.parse import urlsplit
import json
import re

ROOT = Path(__file__).resolve().parent
CONTROLS_H = ROOT.parent / 'browser' / 'foundation' / 'controls.h'


class Page(HTMLParser):
    def __init__(self):
        super().__init__()
        self.ids = set()
        self.anchors = []
        self.assets = 0
        self.h1 = False
        self.headline = []

    def handle_starttag(self, tag, attrs):
        attrs = dict(attrs)
        if 'id' in attrs:
            assert attrs['id'] not in self.ids, f'Duplicate id: {attrs["id"]}'
            self.ids.add(attrs['id'])
        if tag == 'h1':
            self.h1 = True
        if self.h1 and tag == 'br':
            self.headline.append(' ')
        if tag == 'a':
            self.anchors.append(attrs.get('href', ''))
        assert tag not in ('iframe', 'base'), f'Unexpected {tag}'
        for key in ('src', 'srcset', 'poster'):
            if key in attrs:
                if tag == 'source' and key == 'src' and attrs[key].startswith('/') and not attrs[key].startswith('//'):
                    target = ROOT / urlsplit(attrs[key]).path.lstrip('/')
                    assert target.is_file(), f'Missing local media: {attrs[key]}'
                else:
                    assert attrs[key].startswith('data:'), f'External resource: {tag} {key}'
                self.assets += 1
        if tag == 'link' and attrs.get('rel') == 'alternate':
            assert attrs.get('type') in ('text/markdown', 'text/plain'), 'Unexpected alternate representation'
            assert attrs.get('href') in ('https://myarc.dev/index.md', 'https://myarc.dev/llms.txt'), 'Unexpected alternate URL'
        elif tag == 'link' and attrs.get('rel') != 'canonical':
            assert attrs.get('href', '').startswith('data:'), 'External link resource'
            self.assets += 1
        if tag == 'script':
            assert 'src' not in attrs, 'External script'

    def handle_endtag(self, tag):
        if tag == 'h1':
            self.h1 = False

    def handle_data(self, data):
        if self.h1:
            self.headline.append(data)


def check(html):
    assert len(html.encode()) < 5_000_000, 'Unexpectedly large standalone file'
    assert not re.search(r'@@[A-Z_]+@@', html), 'Unresolved template token'
    assert '<html lang="en"' in html and html.rstrip().endswith('</html>')
    page = Page()
    page.feed(html)
    assert ' '.join(''.join(page.headline).split()) == 'myArc, forever yours.'
    for href in page.anchors:
        assert href, 'Empty link'
        if href.startswith('#'):
            assert href[1:] in page.ids, f'Missing anchor: {href}'
        elif href.startswith('/') and not href.startswith('//'):
            target = ROOT / urlsplit(href).path.lstrip('/')
            if target.is_dir():
                target /= 'index.html'
            assert target.is_file(), f'Missing local page: {href}'
        else:
            assert urlsplit(href).scheme == 'https', f'Unexpected link: {href}'
    css = '\n'.join(re.findall(r'<style\b[^>]*>(.*?)</style>', html, re.S))
    for target in re.findall(r'url\([\s\'"]*([^\)\'"\s]+)', css):
        assert target.startswith(('data:', '#')), f'External CSS resource: {target}'
    site_css = re.sub(r'/\*\s*demo-window-css-start\s*\*/.*?/\*\s*demo-window-css-end\s*\*/', '', css, flags=re.S)
    for size in re.findall(r'font-size\s*:\s*([^;}]+)', css):
        size = size.strip()
        assert size == '100%' or re.fullmatch(r'\d*\.?\d+rem', size), f'Use rem: {size}'
    for size in re.findall(r'font-size\s*:\s*([^;}]+)', site_css):
        size = size.strip()
        # .625rem is only for the version under the download button, which repeats the download page.
        assert size == '100%' or float(size[:-3]) >= 0.875 or size == '.625rem', f'Tiny font: {size}'
    assert '@view-transition { navigation: auto }' in css, 'Cross-page transitions missing'
    assert re.search(r'@media\s*\(prefers-reduced-motion:\s*reduce\)\s*\{\s*@view-transition\s*\{\s*navigation:\s*none\s*\}', css), 'Reduced-motion navigation opt-out missing'
    assert '@import' not in css
    assert not re.search(r'\b(?:fetch|XMLHttpRequest|WebSocket|sendBeacon)\s*\(', html)
    assert 'href="https://myarc.dev/"' in html
    notices = re.search(r'<script type="application/json" id="asset-notices">(.*?)</script>', html, re.S)
    assert notices and {'Outfit', 'Lucide'} <= json.loads(notices.group(1)).keys()
    return page.assets, len(page.anchors)


def _css_vars(template):
    base = re.search(r':root\s*\{(.*?)\}', template, re.S).group(1)
    dark = re.search(r'prefers-color-scheme:\s*dark\)\s*\{\s*:root\s*\{(.*?)\}', template, re.S).group(1)
    light = dict(re.findall(r'(--[\w-]+)\s*:\s*([^;]+);', base))
    return light, {**light, **dict(re.findall(r'(--[\w-]+)\s*:\s*([^;]+);', dark))}


def _resolve(value, scope):
    while (m := re.search(r'var\((--[\w-]+)\)', value)):
        value = value[:m.start()] + scope[m.group(1)].strip() + value[m.end():]
    return value.strip()


def _argb(value):
    if (m := re.fullmatch(r'#([0-9a-fA-F]{6})', value)):
        return (255, *bytes.fromhex(m.group(1)))
    m = re.fullmatch(r'rgb\(\s*(\d+)\s+(\d+)\s+(\d+)\s*/\s*([\d.]+)\s*\)', value)
    assert m, f'Unparsed color: {value}'
    return (round(float(m.group(4)) * 255), *map(int, m.group(1, 2, 3)))


def _native(header):
    values = {}
    for name, body in re.findall(r'inline constexpr \w+ (k\w+)\s*=\s*([^;]+);', header):
        if (m := re.fullmatch(r'SkColorSetRGB\((.*)\)', body)):
            values[name] = (255, *(int(v, 16) for v in m.group(1).split(',')))
        elif (m := re.fullmatch(r'SkColorSetARGB\((.*)\)', body)):
            values[name] = tuple(int(v, 16) for v in m.group(1).split(','))
        elif body in values:
            values[name] = values[body]
        else:
            values[name] = float(body.rstrip('f').replace('0x', '')) if not body.startswith('0x') else int(body, 16)
    for name, body in re.findall(r'inline constexpr ButtonSize (k\w+)\{([^}]*)\}', header):
        values[name] = tuple(float(v.strip().rstrip('f')) for v in body.split(','))
    return values


def check_controls(template, header):
    light, dark = _css_vars(template)
    native = _native(header)
    color = lambda name, scope: _argb(_resolve(scope[name], scope))
    px = lambda name: float(_resolve(light[name], light).removesuffix('rem')) * 16
    pairs = [
        (color('--btn-fill', light), native['kPrimary'], '--btn-fill'),
        (color('--btn-fill-hover', light), native['kPrimaryHover'], '--btn-fill-hover'),
        (color('--btn-danger', light), native['kDanger'], '--btn-danger'),
        (color('--btn-secondary', light), native['kSecondaryFillLight'], '--btn-secondary (light)'),
        (color('--btn-secondary', dark), native['kSecondaryFillDark'], '--btn-secondary (dark)'),
        (color('--btn-secondary-hover', light), native['kSecondaryHoverLight'], '--btn-secondary-hover (light)'),
        (color('--btn-secondary-hover', dark), native['kSecondaryHoverDark'], '--btn-secondary-hover (dark)'),
        (color('--btn-secondary-text', light), native['kSecondaryTextLight'], '--btn-secondary-text (light)'),
        (color('--btn-secondary-text', dark), native['kSecondaryTextDark'], '--btn-secondary-text (dark)'),
        (round(float(light['--btn-disabled']) * 255), native['kDisabledAlpha'], '--btn-disabled'),
        (color('--switch-on', light), native['kSwitchOn'], '--switch-on'),
        (color('--switch-off', light), native['kSwitchOffLight'], '--switch-off (light)'),
        (color('--switch-off', dark), native['kSwitchOffDark'], '--switch-off (dark)'),
        (px('--switch-w'), native['kSwitchWidth'], '--switch-w'),
        (px('--switch-h'), native['kSwitchHeight'], '--switch-h'),
        (px('--switch-knob'), native['kSwitchKnob'], '--switch-knob'),
    ]
    for size, name in (('regular', 'kRegular'), ('large', 'kLarge'), ('hero', 'kHero')):
        height, radius, padding, _ = native[name]
        pairs += [(px(f'--btn-{size}-h'), height, f'--btn-{size}-h'),
                  (px(f'--btn-{size}-r'), radius, f'--btn-{size}-r'),
                  (px(f'--btn-{size}-pad'), padding, f'--btn-{size}-pad')]
    for site, app, name in pairs:
        assert site == app, f'{name} is {site} on the site but {app} in controls.h'
    return len(pairs)


if __name__ == '__main__':
    html = (ROOT / 'index.html').read_text()
    assets, anchors = check(html)
    # An accidental asset reference must fail before publication.
    try:
        check(html.replace('<body>', '<body><img src="https://example.invalid/asset.png">', 1))
    except AssertionError:
        pass
    else:
        raise AssertionError('Resource guard did not reject an external image')
    print(f'PASS: one complete HTML file, {assets} embedded resources, {anchors} valid links, rem typography and retained licenses')
    template, header = (ROOT / 'index.template.html').read_text(), CONTROLS_H.read_text()
    tokens = check_controls(template, header)
    try:
        check_controls(template.replace('--btn-fill: var(--blue);', '--btn-fill: #000000;', 1), header)
    except AssertionError:
        pass
    else:
        raise AssertionError('Control sync check did not reject a drifted token')
    print(f'PASS: {tokens} button and switch tokens match browser/foundation/controls.h')
