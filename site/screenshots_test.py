"""Verify the /screenshots/ gallery builds cleanly with macOS, Linux, and detail crops."""
from pathlib import Path
import unittest

from bs4 import BeautifulSoup

ROOT = Path(__file__).resolve().parent


class ScreenshotsTests(unittest.TestCase):
    def test_screenshots_page_has_platforms_crops_and_lightbox(self):
        page = ROOT / 'screenshots/index.html'
        self.assertTrue(page.is_file(), 'Build site/screenshots/index.html before running tests')
        soup = BeautifulSoup(page.read_text(), 'html.parser')
        self.assertEqual(soup.select_one('link[rel="canonical"]')['href'], 'https://myarc.dev/screenshots/')
        self.assertEqual([b['data-filter'] for b in soup.select('.sc-filter')], ['all', 'macos', 'linux'])
        cards = soup.select('.sc-card')
        macos = [c for c in cards if c.get('data-os') == 'macos']
        linux = [c for c in cards if c.get('data-os') == 'linux']
        crops = [c for c in cards if c.get('data-crop') == 'true']
        self.assertGreaterEqual(len(macos), 10)
        self.assertGreaterEqual(len(linux), 5)
        self.assertGreaterEqual(len(crops), 5)
        self.assertIsNotNone(soup.select_one('dialog#sc-lightbox'))
        for card in cards:
            img = card.select_one('img')
            self.assertTrue(img and img['src'].endswith('.webp'))
            resolved = (page.parent / img['src']).resolve()
            self.assertTrue(resolved.is_file(), f'Missing screenshot image {resolved}')
        self.assertTrue((ROOT / 'screenshots/index.md').is_file())

    def test_groups_and_features_collapse_and_link_to_themselves(self):
        soup = BeautifulSoup((ROOT / 'screenshots/index.html').read_text(), 'html.parser')
        sections = soup.select('details.sc-group, details.sc-feature')
        self.assertGreaterEqual(len(soup.select('details.sc-group')), 5)
        self.assertGreaterEqual(len(soup.select('details.sc-feature')), 15)
        ids = [section['id'] for section in sections]
        self.assertEqual(len(ids), len(set(ids)))
        for section in sections:
            self.assertTrue(section.has_attr('open'))
            summary = section.find('summary', recursive=False)
            self.assertIsNotNone(summary.find(['h2', 'h3']))
            self.assertEqual(summary.select_one('a.sc-anchor')['href'], '#' + section['id'])
            self.assertTrue(section.select('.sc-card'))
        self.assertIsNone(soup.select_one('.sc-card h3'))

    def test_contents_lists_every_section_it_links_to(self):
        soup = BeautifulSoup((ROOT / 'screenshots/index.html').read_text(), 'html.parser')
        toc = soup.select_one('nav.sc-toc[aria-label="Screenshot categories"]')
        self.assertIsNotNone(toc, 'the gallery needs a contents list')
        ids = {section['id'] for section in soup.select('details.sc-group, details.sc-feature')}
        links = [a['href'] for a in toc.select('a')]
        self.assertEqual(len(links), len(ids))
        self.assertEqual({link.lstrip('#') for link in links}, ids)


if __name__ == '__main__':
    unittest.main()
