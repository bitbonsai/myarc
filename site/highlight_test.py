"""Fenced code highlighting keeps the text intact and escapes it."""
import re
import unittest

from markdown_it import MarkdownIt

from highlight import highlight_code


def plain(html):
    return re.sub(r'<[^>]+>', '', html).replace('&lt;', '<').replace('&gt;', '>').replace('&amp;', '&')


class HighlightTests(unittest.TestCase):
    def test_shell_tokens(self):
        code = 'sudo ln -sf "/Applications/myArc.app" $HOME/bin  # link it\nmyarc open <url> && echo done\n'
        html = highlight_code(code, 'sh')
        self.assertEqual(plain(html), code)
        self.assertIn('<span class="tk-k">sudo</span>', html)
        self.assertIn('<span class="tk-k">ln</span>', html)
        self.assertIn('<span class="tk-v">-sf</span>', html)
        self.assertIn('<span class="tk-s">"/Applications/myArc.app"</span>', html)
        self.assertIn('<span class="tk-v">$HOME</span>', html)
        self.assertIn('<span class="tk-c"># link it</span>', html)
        self.assertIn('<span class="tk-k">echo</span>', html)
        self.assertIn('&lt;url&gt;', html)

    def test_json_and_ini_tokens(self):
        html = highlight_code('{"command": "myarc", "args": ["mcp"], "n": 2, "on": true}', 'json')
        self.assertIn('<span class="tk-k">"command"</span>', html)
        self.assertIn('<span class="tk-s">"myarc"</span>', html)
        self.assertIn('<span class="tk-v">2</span>', html)
        self.assertIn('<span class="tk-v">true</span>', html)
        ini = '# rule\n[section]\nwindowrule = float on\nfor_window [app_id="myarc-little-arc"] floating enable\n'
        html = highlight_code(ini, 'ini')
        self.assertEqual(plain(html), ini)
        self.assertIn('<span class="tk-c"># rule</span>', html)
        self.assertIn('<span class="tk-k">[section]</span>', html)
        self.assertIn('<span class="tk-k">windowrule</span>', html)
        self.assertIn('<span class="tk-s">"myarc-little-arc"</span>', html)

    def test_sway_lua_and_kdl_tokens(self):
        sway = 'for_window [app_id="myarc-little-arc"] floating enable\n'
        html = highlight_code(sway, 'sway')
        self.assertEqual(plain(html), sway)
        self.assertIn('<span class="tk-k">for_window</span>', html)
        self.assertIn('<span class="tk-v">app_id</span>', html)
        self.assertIn('<span class="tk-s">"myarc-little-arc"</span>', html)
        lua = 'hl.window_rule({ match = { class = "^myarc-little-arc$" }, float = true })\n'
        html = highlight_code(lua, 'lua')
        self.assertEqual(plain(html), lua)
        self.assertIn('<span class="tk-k">hl.window_rule</span>', html)
        self.assertIn('<span class="tk-v">match</span>', html)
        self.assertIn('<span class="tk-v">float</span>', html)
        self.assertIn('<span class="tk-v">true</span>', html)
        self.assertIn('<span class="tk-s">"^myarc-little-arc$"</span>', html)
        kdl = 'window-rule {\n    match app-id="myarc-little-arc"\n    open-floating true\n}\n'
        html = highlight_code(kdl, 'kdl')
        self.assertEqual(plain(html), kdl)
        self.assertIn('<span class="tk-k">window-rule</span>', html)
        self.assertIn('<span class="tk-k">match</span>', html)
        self.assertIn('<span class="tk-v">app-id</span>', html)
        self.assertIn('<span class="tk-k">open-floating</span>', html)
        self.assertIn('<span class="tk-v">true</span>', html)

    def test_unknown_language_and_markup_stay_plain(self):
        self.assertEqual(highlight_code('<b>x</b>', 'text'), '')
        self.assertEqual(highlight_code('x', ''), '')
        md = MarkdownIt('commonmark', {'html': False, 'highlight': highlight_code})
        self.assertIn('&lt;b&gt;x&lt;/b&gt;', md.render('```text\n<b>x</b>\n```\n'))
        rendered = md.render('```sh\necho "<b>"\n```\n')
        self.assertIn('<span class="tk-k">echo</span>', rendered)
        self.assertNotIn('<b>', rendered)


if __name__ == '__main__':
    unittest.main()
