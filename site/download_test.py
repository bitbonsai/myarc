"""The downloads page links a release asset only when release.json is published and valid."""
from html import unescape
from pathlib import Path
import json
import tempfile
import unittest

import xml.etree.ElementTree as ET

from download import OS_SCRIPT, appcast, apply_release, build_download, bundle_version, content, limitations, os_ctas, read_release, release_notes

TEMPLATE = (Path(__file__).parent / 'index.template.html').read_text()
SAMPLE = {'published': True, 'version': '0.0.0-fake.1', 'date': '2099-01-02', 'size_bytes': 123456789,
          'dmg_url': 'https://github.com/bitbonsai/myarc/releases/download/fake-tag/myArc-Fake.dmg',
          'sha256': 'ab' * 32, 'release_url': 'https://github.com/bitbonsai/myarc/releases/tag/fake-tag',
          'min_macos': '26', 'proprietary_codecs': True}


def load(data):
    with tempfile.TemporaryDirectory() as directory:
        if data is not None:
            (Path(directory) / 'release.json').write_text(json.dumps(data))
        return read_release(directory)


class DownloadTests(unittest.TestCase):
    def test_absent_or_unpublished_release_has_no_download(self):
        self.assertIsNone(load(None))
        self.assertIsNone(load({**SAMPLE, 'published': False, 'sha256': '', 'size_bytes': 0}))
        html = content(None)
        self.assertIn('First 1.0 release coming soon', html)
        self.assertNotIn('.dmg', html)
        self.assertNotIn('brew install --cask', html)
        self.assertNotIn('Download for macOS', html)
        self.assertIn('Binaries have not been published yet', html)
        self.assertIn('href="#linux"', html)
        self.assertNotIn('First launch', html)

    def test_published_release_must_be_complete(self):
        self.assertEqual(load(SAMPLE), SAMPLE)
        for change in ({'sha256': 'AB' * 32}, {'sha256': ''}, {'dmg_url': 'https://example.com/a.dmg'},
                       {'dmg_url': SAMPLE['dmg_url'][:-4] + '.zip'}, {'date': '2099-13-01'}, {'size_bytes': 0},
                       {'min_macos': 'latest'}, {'proprietary_codecs': 'yes'}, {'published': 'true'}):
            with self.assertRaises(ValueError, msg=change):
                load({**SAMPLE, **change})
        with self.assertRaises(ValueError):
            load({**SAMPLE, 'extra': 1})

    def test_appcast_lists_only_a_signed_release(self):
        sparkle = '{http://www.andymatuschak.org/xml-namespaces/sparkle}'
        self.assertEqual(ET.fromstring(appcast(SAMPLE)).findall('channel/item'), [])
        self.assertEqual(ET.fromstring(appcast(None)).findall('channel/item'), [])
        signed = {**SAMPLE, 'version': '2099.01.02.3', 'ed_signature': 'A' * 86 + '=='}
        self.assertEqual(load(signed), signed)
        item = ET.fromstring(appcast(signed)).find('channel/item')
        self.assertEqual(item.find(sparkle + 'version').text, '20990102.3')
        enclosure = item.find('enclosure')
        self.assertEqual(enclosure.get('url'), SAMPLE['dmg_url'])
        self.assertEqual(enclosure.get('length'), str(SAMPLE['size_bytes']))
        self.assertEqual(enclosure.get(sparkle + 'edSignature'), signed['ed_signature'])
        self.assertEqual(bundle_version('2026.11.20'), '20261120.0')
        for change in ({'ed_signature': 'short=='}, {'version': '0.0.0-fake.1'}):
            with self.assertRaises(ValueError, msg=change):
                load({**signed, **change})

    def test_published_page_shows_values_and_steps(self):
        html = content(SAMPLE)
        self.assertIn(f'href="{SAMPLE["dmg_url"]}"', html)
        self.assertIn('Download for macOS', html)
        for value in ('0.0.0-fake.1', 'January 2, 2099', '123.5 MB', SAMPLE['sha256'], 'shasum -a 256 ~/Downloads/myArc-Fake.dmg',
                      'brew install --cask bitbonsai/tap/myarc', 'Apple has notarized each build'):
            self.assertIn(value, html)
        self.assertIn('H.264 and AAC are included', release_notes(SAMPLE))
        self.assertIn('H.264 and AAC are not included', release_notes({**SAMPLE, 'proprietary_codecs': False}))

    def test_linux_beta_does_not_invent_assets_or_aur_availability(self):
        html = content(SAMPLE)
        self.assertIn('href="#linux"', html)
        self.assertIn('/releases?q=linux', html)
        self.assertIn('yay -S myarc-bin', html)
        self.assertIn('After myarc-bin is published', html)
        self.assertIn('<h2 id="linux-title">Linux</h2>', html)
        self.assertNotIn('preview', html.lower())
        self.assertIn('notifies you in-app', html)
        self.assertNotIn('sudo pacman -U', html)
        self.assertNotIn('apt install', html)

    def test_linux_release_has_an_independent_asset_and_checksum(self):
        linux = {'tarball_url': 'https://github.com/bitbonsai/myarc/releases/download/v2099.01.02-linux.1/myArc-2099.01.02-linux-x86_64.tar.xz',
                 'sha256': 'cd' * 32, 'aur_published': True}
        release = {**SAMPLE, 'linux': linux}
        self.assertEqual(load(release), release)
        html = content(release)
        self.assertIn(f'href="{linux["tarball_url"]}"', html)
        self.assertIn(linux['sha256'], html)
        self.assertIn('Other Linux distros', html)
        self.assertIn('tar -xf myArc-2099.01.02-linux-x86_64.tar.xz && ./myArc-2099.01.02-linux-x86_64/myarc', unescape(html))
        self.assertIn('Or install myarc-bin from the AUR', html)
        self.assertIn('yay -S myarc-bin', html)
        self.assertNotIn('After myarc-bin is published', html)
        self.assertEqual(appcast(release), appcast(SAMPLE))
        for change in ({'tarball_url': 'https://evil.example/myArc.tar.xz'},
                       {'tarball_url': linux['tarball_url'] + '?bad'},
                       {'sha256': 'SKIP'}, {'sha256': None}, {'aur_published': 'yes'}):
            with self.assertRaises(ValueError, msg=change):
                load({**SAMPLE, 'linux': {**linux, **change}})
        for bad in (None, {}, []):
            with self.assertRaises(ValueError):
                load({**SAMPLE, 'linux': bad})

    def test_linux_distro_packages_render_per_distro(self):
        tag = 'https://github.com/bitbonsai/myarc/releases/download/v2099.01.02-linux.1/'
        linux = {'tarball_url': tag + 'myArc-2099.01.02-linux-x86_64.tar.xz', 'sha256': 'cd' * 32,
                 'arch_pkg_url': tag + 'myarc-bin-2099.01.02-1-x86_64.pkg.tar.zst', 'arch_pkg_sha256': 'ef' * 32,
                 'deb_url': tag + 'myArc-2099.01.02-linux-amd64.deb', 'deb_sha256': '01' * 32,
                 'aur_published': False}
        release = {**SAMPLE, 'linux': linux}
        self.assertEqual(load(release), release)
        html = content(release)
        self.assertIn('Arch Linux / Omarchy', html)
        self.assertIn('Debian / Ubuntu', html)
        self.assertIn('class="dl-linux-toc"', html)
        self.assertIn('href="#linux-arch"', html)
        self.assertIn('href="#linux-deb"', html)
        self.assertIn('href="#linux-tar"', html)
        self.assertIn('id="linux-arch"', html)
        self.assertIn('id="linux-deb"', html)
        self.assertIn('id="linux-tar"', html)
        self.assertIn(f'href="{linux["arch_pkg_url"]}"', html)
        self.assertIn(f'href="{linux["deb_url"]}"', html)
        self.assertIn(f'href="{linux["tarball_url"]}"', html)
        self.assertIn(f'curl -fLO {linux["arch_pkg_url"]} && sudo pacman -U ./myarc-bin-2099.01.02-1-x86_64.pkg.tar.zst', unescape(html))
        self.assertIn(f'curl -fLO {linux["deb_url"]} && sudo apt install ./myArc-2099.01.02-linux-amd64.deb', unescape(html))
        for digest in (linux['sha256'], linux['arch_pkg_sha256'], linux['deb_sha256']):
            self.assertIn(digest, html)
        self.assertIn('notifies you in-app', html)
        self.assertNotIn('yay -S myarc-bin', html)
        self.assertEqual(appcast(release), appcast(SAMPLE))
        for change in ({'arch_pkg_url': 'https://evil.example/a.pkg.tar.zst'},
                       {'arch_pkg_url': tag + 'myarc-bin-2099.01.02-1-x86_64.zip'},
                       {'arch_pkg_sha256': 'SKIP'}, {'arch_pkg_url': None},
                       {'deb_url': tag + 'myArc-2099.01.02-linux-amd64.tar.xz'},
                       {'deb_sha256': 'AB' * 32}, {'deb_sha256': None}):
            with self.assertRaises(ValueError, msg=change):
                load({**SAMPLE, 'linux': {**linux, **change}})
        # Each optional pair goes together, in either direction.
        for drop in (('arch_pkg_url', 'arch_pkg_sha256'), ('deb_url', 'deb_sha256')):
            for key in drop:
                with self.assertRaises(ValueError, msg=key):
                    load({**SAMPLE, 'linux': {k: v for k, v in linux.items() if k != key}})
        tarball_only = {k: linux[k] for k in ('tarball_url', 'sha256', 'aur_published')}
        self.assertIn('The Arch package is not published yet', content({**SAMPLE, 'linux': tarball_only}))
        self.assertIn('The .deb package is not published yet', content({**SAMPLE, 'linux': tarball_only}))

    def test_platform_ctas_follow_visitor_os_and_linux_panel_is_collapsible(self):
        html = content(SAMPLE)
        buttons = html.split('<div class="dl-ctas">')[1].split('</div>')[0]
        self.assertLess(buttons.index('data-os="macos"'), buttons.index('data-os="linux"'), 'macOS stays first without JavaScript')
        self.assertIn('data-os="macos" data-primary', buttons)
        self.assertNotIn('data-os="linux" data-primary', buttons)
        self.assertIn(f'href="{SAMPLE["dmg_url"]}"', buttons)
        self.assertIn('href="#linux">', buttons)
        self.assertIn('<details class="dl-linux-details">', html)
        self.assertNotIn('<details class="dl-linux-details" open', html)
        self.assertIn('.button.os-cta:not([data-primary])', TEMPLATE)
        self.assertIn("navigator.userAgentData?.platform", OS_SCRIPT)
        self.assertIn('insertBefore(linux, mac)', OS_SCRIPT)
        # The homepage carries the same pair, so the visitor's own platform leads there too.
        home = apply_release(TEMPLATE, SAMPLE)
        self.assertIn(os_ctas('/download/', '/download/#linux'), home)
        self.assertIn(OS_SCRIPT, home)
        with tempfile.TemporaryDirectory() as directory:
            build_download(directory, apply_release(TEMPLATE, SAMPLE), lambda html, prefix: html, SAMPLE)
            page = (Path(directory) / 'download/index.html').read_text()
            self.assertIn(OS_SCRIPT, page)
            self.assertIn('linuxDetails.open = true', page)

    def test_release_notes_share_the_page_warnings(self):
        notes = release_notes(SAMPLE)
        self.assertIn(SAMPLE['sha256'], notes)
        self.assertIn('Apple has notarized each build', notes)
        self.assertNotIn('xattr', notes)
        for line in limitations(SAMPLE):
            self.assertIn(line, notes)

    def test_template_links_download_only_when_published(self):
        off, on = apply_release(TEMPLATE, None), apply_release(TEMPLATE, SAMPLE)
        self.assertNotIn('href="/download/"', off)
        self.assertIn('href="/download/#linux"', off)
        self.assertIn('Follow development', off)
        self.assertIn('See what works', off)
        self.assertNotIn('<!--', off.split('<body>')[1])
        self.assertEqual(on.count('href="/download/"'), 4)
        self.assertIn(f"Download myArc 1.0 ({SAMPLE['version']})", on)
        self.assertIn('>Download</a>', on)
        self.assertIn('>Download for macOS</a>', on)
        self.assertIn('>Download for Linux</a>', on)
        self.assertIn(f">v{SAMPLE['version']}</a>", on)
        self.assertNotIn('See what works', on)

    def test_page_uses_site_shell_and_marks_itself_current(self):
        with tempfile.TemporaryDirectory() as directory:
            build_download(directory, apply_release(TEMPLATE, SAMPLE), lambda html, prefix: html, SAMPLE)
            page = (Path(directory) / 'download/index.html').read_text()
        self.assertIn('rel="canonical" href="https://myarc.dev/download/"', page)
        self.assertIn('"@type": "WebPage"', page)
        self.assertIn('class="button download-link" aria-current="page"', page)
        self.assertNotIn('class="blog-link" aria-current', page)
        self.assertIn('>myArc 1.0</h1>', page)

    def test_linux_arch_toggle_renders_when_arm64_assets_exist(self):
        sample = {
            **SAMPLE,
            'linux': {
                'tarball_url': 'https://github.com/bitbonsai/myarc/releases/download/v2026.12.03/myArc-2026.12.03-linux-x86_64.tar.xz',
                'sha256': 'a' * 64,
                'arch_pkg_url': 'https://github.com/bitbonsai/myarc/releases/download/v2026.12.03/myarc-bin-2026.12.03-1-x86_64.pkg.tar.zst',
                'arch_pkg_sha256': 'c' * 64,
                'arm64_tarball_url': 'https://github.com/bitbonsai/myarc/releases/download/v2026.12.03/myArc-2026.12.03-linux-aarch64.tar.xz',
                'arm64_tarball_sha256': 'b' * 64,
                'arm64_arch_pkg_url': 'https://github.com/bitbonsai/myarc/releases/download/v2026.12.03/myarc-bin-2026.12.03-1-aarch64.pkg.tar.zst',
                'arm64_arch_pkg_sha256': 'd' * 64,
                'aur_published': True,
            },
        }
        with tempfile.TemporaryDirectory() as directory:
            build_download(directory, apply_release(TEMPLATE, sample), lambda html, prefix: html, sample)
            page = (Path(directory) / 'download/index.html').read_text()
        self.assertIn('data-arch-pick="x86_64"', page)
        self.assertIn('data-arch-pick="arm64"', page)
        self.assertIn('data-arch="x86_64"', page)
        self.assertIn('data-arch="arm64"', page)
        self.assertIn('myarc-bin-2026.12.03-1-aarch64.pkg.tar.zst', page)


if __name__ == '__main__':
    unittest.main()
