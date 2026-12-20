"""The iPadOS page shows four captures, honest pricing and a build-time TestFlight toggle."""
from pathlib import Path
import unittest

from bs4 import BeautifulSoup

from ipad import SHOTS, TESTFLIGHT_LIVE, TESTFLIGHT_URL, URL, content

ROOT = Path(__file__).resolve().parent
MEDIA = {name: ('media/fake.webp', 1400, 1050) for name, _, _ in SHOTS}


class IPadTests(unittest.TestCase):
    def test_testflight_toggle_only_links_when_live(self):
        waiting = content(MEDIA, testflight_live=False)
        self.assertIn('In Apple Beta App Review', waiting)
        self.assertNotIn(TESTFLIGHT_URL, waiting)
        live = content(MEDIA, testflight_live=True)
        self.assertIn(f'href="{TESTFLIGHT_URL}"', live)
        self.assertIn('Free during the public TestFlight beta', live)

    def test_copy_states_pricing_and_has_no_em_dash(self):
        html = content(MEDIA, testflight_live=TESTFLIGHT_LIVE)
        for text in ('$2.99', 'one-time on the App Store', 'No subscription', 'No account',
                     '$99/year Apple Developer Program', 'macOS and Linux stay 100% free', 'GPL-3.0',
                     'deterministic 3-way merge', 'no myArc account, server or hosted service',
                     'Collapse the sidebar', 'left edge', 'Command Bar'):
            self.assertIn(text, html)
        self.assertNotIn('\u2014', html)

    def test_generated_page_has_four_local_webp_captures_and_canonical(self):
        page = ROOT / 'ipad/index.html'
        self.assertTrue(page.is_file(), 'Build site/ipad/index.html before running tests')
        soup = BeautifulSoup(page.read_text(), 'html.parser')
        self.assertEqual(soup.select_one('link[rel="canonical"]')['href'], URL)
        self.assertEqual(1, len(soup.select('h1')))
        self.assertEqual(4, len(soup.select('.ipad-gallery figure')))
        images = soup.select('.ipad-gallery img')
        self.assertEqual(4, len(images))
        for image in images:
            self.assertTrue(image['src'].endswith('.webp'))
            self.assertTrue((page.parent / image['src']).resolve().is_file(), image['src'])
        self.assertTrue((ROOT / 'ipad/index.md').is_file())
        self.assertNotIn(' aria-current="page"', page.read_text().split('<header class="top">')[1].split('</header>')[0])


if __name__ == '__main__':
    unittest.main()
