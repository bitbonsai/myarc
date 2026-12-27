#!/usr/bin/env python3
"""Self-contained tests for check_linux_parity.py, using synthetic sources."""

import contextlib
import io
from pathlib import Path
import tempfile
import unittest

import check_linux_parity as parity

PREFS = '''
constexpr int kNone = ui::EF_NONE;
constexpr int kCmd = ui::EF_COMMAND_DOWN;
constexpr int kCtrl = ui::EF_CONTROL_DOWN;
constexpr int kAlt = ui::EF_ALT_DOWN;
constexpr int kShift = ui::EF_SHIFT_DOWN;
constexpr int kCtrlShift = kCtrl | kShift;
constexpr int kCtrlAlt = kCtrl | kAlt;
constexpr ui::KeyboardCode kUnbound = ui::VKEY_UNKNOWN;
constexpr ShortcutSpec kCatalog[] = {
    // {"commented_out", IDC_FIND, u"No", ui::VKEY_F, kCmd, ui::VKEY_T, kCtrl},
    {"new_tab", IDC_NEW_TAB, u"New Tab // {1}",
     ui::VKEY_T, kCmd, ui::VKEY_T, kCtrl},
    {"clear_archive", IDC_MYARC_CLEAR_ARCHIVE, u"Clear Archive",
     kUnbound, kNone, kUnbound, kNone},
    {"copy_url", IDC_COPY_URL, u"Copy URL",
     ui::VKEY_C, kCmd, ui::VKEY_C, kCtrlShift},
    {"space_1", IDC_MYARC_SELECT_SPACE_0, u"Space 1",
     ui::VKEY_1, kCtrl, ui::VKEY_1, kAlt, 0},
    {"space_last", IDC_MYARC_SELECT_LAST_SPACE, u"Last Space",
     ui::VKEY_9, kCtrl, ui::VKEY_9, kAlt, 8},
    {"little_arc", IDC_MYARC_LITTLE_ARC_PICK_SPACE, u"Show \\"Open In\\" Menu",
     ui::VKEY_O, kCmd, ui::VKEY_O, kCtrlAlt},
    {"stop_loading", IDC_STOP, u"Stop",
     ui::VKEY_OEM_PERIOD, kCmd, ui::VKEY_ESCAPE, kNone},
    {"clear_today", IDC_MYARC_CLEAR_TODAY, u"Clear",
     ui::VKEY_K, kCmd, ui::VKEY_K, kCtrlShift},
    {"inspect", IDC_DEV_TOOLS_INSPECT, u"Inspect",
     ui::VKEY_C, kCmd, ui::VKEY_C, kCtrlAlt},
    {"library", IDC_MYARC_OPEN_LIBRARY, u"Library",
     ui::VKEY_L, kCmd, ui::VKEY_L, kCtrlShift},
};
'''

LIBRARY = 'bind(ui::VKEY_L, kCtrl | ui::EF_SHIFT_DOWN, IDC_MYARC_OPEN_LIBRARY);'
CLEAR = 'bind(ui::VKEY_K, kCtrl | ui::EF_SHIFT_DOWN,\n     IDC_MYARC_CLEAR_TODAY);'
INSPECT = 'bind(ui::VKEY_C, kCtrlAlt, IDC_DEV_TOOLS_INSPECT);'
ERASE = '''std::erase_if(*accelerators, [](const AcceleratorMapping& mapping) {
        return mapping.command_id == IDC_SHOW_BOOKMARK_BAR;
      });'''

BLOCK = f'''#if BUILDFLAG(IS_LINUX)
    if (command_line->HasSwitch("myarc-visual-parity")) {{
      const auto bind = [&](ui::KeyboardCode key, int modifiers, int command) {{
        std::erase_if(*accelerators, [&](const AcceleratorMapping& mapping) {{
          return mapping.keycode == key && mapping.modifiers == modifiers;
        }});
        accelerators->push_back({{key, modifiers, command}});
      }};
      constexpr int kCtrl = ui::EF_CONTROL_DOWN;
      constexpr int kCtrlAlt = kCtrl | ui::EF_ALT_DOWN;
      bind(ui::VKEY_C, kCtrl | ui::EF_SHIFT_DOWN, IDC_COPY_URL);
      {ERASE}
      if (command_line->HasSwitch("myarc-workspace-sidebar")) {{
        for (int i = 0; i < 9; ++i) {{
          const int command = i == 8 ? IDC_MYARC_SELECT_LAST_SPACE
                                     : IDC_MYARC_SELECT_SPACE_0 + i;
          bind(static_cast<ui::KeyboardCode>(ui::VKEY_1 + i), ui::EF_ALT_DOWN,
               command);
        }}
        bind(ui::VKEY_O, kCtrlAlt, IDC_MYARC_LITTLE_ARC_PICK_SPACE);
        {LIBRARY}
        {CLEAR}
        {INSPECT}
      }}
    }}
#endif  // BUILDFLAG(IS_LINUX)
'''

DESKTOP = '''[Desktop Entry]
Name=myArc
# Exec=env FOO=1 /usr/bin/myarc
Exec=/usr/bin/myarc %U
Icon=myarc

[Desktop Action new-window]
Exec=/usr/bin/myarc
'''


def patch(block=BLOCK, blob=parity.UPSTREAM_BLOB):
    added = ''.join(f'+{line}\n' for line in block.splitlines())
    return (f'diff --git a/{parity.TABLE} b/{parity.TABLE}\n'
            f'index {blob}..{"0" * 40} 100644\n'
            f'--- a/{parity.TABLE}\n+++ b/{parity.TABLE}\n'
            f'@@ -1,3 +1,9 @@ namespace\n #endif\n     }}\n{added} \n')


def checkout(block=BLOCK, extra=''):
    """A synthetic accelerator_table.cc whose stock entries are the snapshot."""
    flags = {'Ctrl': 'ui::EF_PLATFORM_ACCELERATOR', 'Alt': 'ui::EF_ALT_DOWN',
             'AltGr': 'ui::EF_ALTGR_DOWN', 'Shift': 'ui::EF_SHIFT_DOWN'}
    entries = ''.join(
        '    {ui::VKEY_%s, %s,\n     %s},\n' % (
            key, ' | '.join(flags[m] for m in sorted(modifiers))
            or 'ui::EF_NONE', command)
        for (key, modifiers), command
        in parity.parse_snapshot(parity.UPSTREAM_LINUX).items())
    return f'''
constexpr AcceleratorMapping kMain[] = {{
{entries}{extra}#if BUILDFLAG(IS_MAC) || !BUILDFLAG(IS_LINUX)
    {{ui::VKEY_T, ui::EF_PLATFORM_ACCELERATOR, IDC_WRONG}},
#endif
}};
constexpr AcceleratorMapping kDebug[] = {{
    {{ui::VKEY_T, ui::EF_CONTROL_DOWN, IDC_DEBUG}},
}};
    constexpr base::span<const AcceleratorMapping> kAcceleratorTables[] = {{
#if BUILDFLAG(IS_CHROMEOS)
        kMissing,
#else
        kMain,
#endif
    }};
{block}'''


class ParityTest(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.root = Path(directory.name)
        self.write(parity.PREFS, PREFS)
        self.write(parity.PATCH, patch())
        self.write('packaging/linux/myarc.desktop', DESKTOP)

    def write(self, name, text):
        path = self.root / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text, encoding='utf-8')

    def replace(self, text, old, new):
        self.assertIn(old, text)
        return text.replace(old, new)

    def run_check(self, *arguments):
        out, err = io.StringIO(), io.StringIO()
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
            code = parity.main(['--root', str(self.root), *arguments])
        return code, out.getvalue(), err.getvalue()

    def assert_passes(self, *arguments):
        code, _, err = self.run_check(*arguments)
        self.assertEqual((0, ''), (code, err))

    def assert_fails(self, *expected, count=None, arguments=()):
        code, _, err = self.run_check(*arguments)
        self.assertEqual(1, code, err)
        for text in expected:
            self.assertIn(text, err)
        self.assertEqual(count or len(expected), len(err.splitlines()) - 1, err)

    def test_consistent_sources_pass(self):
        self.assert_passes()

    # Invariant 1.

    def test_duplicate_default(self):
        self.write(parity.PREFS, self.replace(
            PREFS, 'ui::VKEY_C, kCmd, ui::VKEY_C, kCtrlAlt',
            'ui::VKEY_C, kCmd, ui::VKEY_C, kShift | kCtrl'))
        self.assert_fails(
            'Ctrl+Shift+C is the Linux default of copy_url (IDC_COPY_URL) and '
            'inspect (IDC_DEV_TOOLS_INSPECT)',
            'runs IDC_DEV_TOOLS_INSPECT, but in accelerator_table.cc it runs '
            'IDC_COPY_URL')

    def test_unreadable_catalog_entry(self):
        self.write(parity.PREFS, self.replace(
            PREFS, 'ui::VKEY_K, kCtrlShift', 'MakeKey(), kCtrlShift'))
        self.assert_fails('[1 and 2 not checked]')

    # Invariant 2.

    def test_state_before_t024(self):
        self.write(parity.PREFS, self.replace(
            PREFS, 'ui::VKEY_C, kCtrlAlt', 'ui::VKEY_C, kCtrlShift'))
        block = BLOCK
        for line in (LIBRARY, CLEAR, INSPECT):
            block = self.replace(block, line, '')
        self.write(parity.PATCH, patch(block))
        self.assert_fails(
            '[1 duplicate default] Ctrl+Shift+C',
            'Ctrl+Shift+K runs IDC_MYARC_CLEAR_TODAY, but in '
            'accelerator_table.cc it is not bound',
            'Ctrl+Shift+C runs IDC_DEV_TOOLS_INSPECT, but in '
            'accelerator_table.cc it runs IDC_COPY_URL',
            'Ctrl+Shift+L runs IDC_MYARC_OPEN_LIBRARY, but in '
            'accelerator_table.cc it runs IDC_TOGGLE_VERTICAL_TABS_COLLAPSE')

    def test_commented_out_and_other_platform_binds_do_not_count(self):
        for old, new in ((LIBRARY, '// ' + LIBRARY),
                         (LIBRARY, f'#if BUILDFLAG(IS_WIN)\n{LIBRARY}\n#endif')):
            with self.subTest(new):
                self.write(parity.PATCH, patch(self.replace(BLOCK, old, new)))
                self.assert_fails('library: ')

    def test_later_bind_wins(self):
        self.write(parity.PATCH, patch(self.replace(
            BLOCK, INSPECT,
            INSPECT + '\nbind(ui::VKEY_T, kCtrl, IDC_MYARC_NEW_SPACE);')))
        self.assert_fails('new_tab: ')

    def test_loop_range(self):
        self.write(parity.PATCH, patch(self.replace(BLOCK, 'i < 9', 'i < 8')))
        self.assert_fails('it runs IDC_SELECT_LAST_TAB')

    def test_unreadable_block(self):
        for new in ('bind(PickKey(), kCtrl, IDC_NEW_TAB);',
                    'for (int key : keys) { bind(key, kCtrl, IDC_NEW_TAB); }',
                    'bind(ui::VKEY_L, kMystery, IDC_MYARC_OPEN_LIBRARY);'):
            with self.subTest(new):
                self.write(parity.PATCH, patch(self.replace(BLOCK, LIBRARY, new)))
                self.assert_fails('[2 and 3 not checked]')

    def test_missing_block(self):
        self.write(parity.PATCH, patch(''))
        self.assert_fails('myarc-visual-parity block is missing')

    def test_patch_edits_stock_entry(self):
        self.write(parity.PATCH, patch() +
                   '-    {ui::VKEY_T, ui::EF_PLATFORM_ACCELERATOR, IDC_NEW_TAB},\n')
        self.assert_fails('the patch edits a stock Chromium entry')

    def test_chromium_roll_needs_new_snapshot(self):
        self.write(parity.PATCH, patch(blob='1' * 40))
        self.assert_fails('[2 stale snapshot] the patch is based on 1111')

    # Invariant 3.

    def test_bookmark_bar_erase_removed(self):
        self.write(parity.PATCH, patch(self.replace(BLOCK, ERASE, '')))
        self.assert_fails('no longer erases IDC_SHOW_BOOKMARK_BAR')

    def test_bookmark_bar_bound_again(self):
        self.write(parity.PATCH, patch(self.replace(
            BLOCK, INSPECT,
            INSPECT + '\nbind(ui::VKEY_B, kCtrl, IDC_SHOW_BOOKMARK_BAR);')))
        self.assert_fails('Ctrl+B still runs IDC_SHOW_BOOKMARK_BAR')

    # Invariant 4.

    def test_desktop_files(self):
        name = 'packaging/linux/other.desktop'
        cases = (
            ('Exec=/usr/bin/myarc %U', 'Exec=env A=1 /usr/bin/myarc %U'),
            ('Exec=/usr/bin/myarc %U', 'Exec=/usr/bin/myarc'),
            ('Exec=/usr/bin/myarc %U\n', ''),
            ('Icon=myarc', 'Icon=chromium'),
            ('Exec=/usr/bin/myarc\n', 'Exec=env A=1 /usr/bin/myarc\n'),
        )
        for old, new in cases:
            with self.subTest(new):
                self.write(name, self.replace(DESKTOP, old, new))
                self.assert_fails(f'[4 desktop file] {name}: ')

    def test_no_desktop_files(self):
        (self.root / 'packaging/linux/myarc.desktop').unlink()
        self.assert_fails('no .desktop files')

    def test_flatpak_entry_is_separate(self):
        self.write('packaging/linux/flatpak/x.desktop', 'Exec=myarc-flatpak\n')
        self.assert_passes()

    # --chromium-src.

    def test_checkout(self):
        self.write(f'src/{parity.TABLE}', checkout())
        self.write(parity.PATCH, 'not read')
        self.assert_passes('--chromium-src', str(self.root / 'src'))

    def test_checkout_mismatches(self):
        arguments = ('--chromium-src', str(self.root / 'src'))
        self.assert_fails('[2 and 3 not checked]', arguments=arguments)
        self.write(f'src/{parity.TABLE}',
                   checkout(self.replace(BLOCK, LIBRARY, '')))
        self.assert_fails('library: ', arguments=arguments)
        self.write(f'src/{parity.TABLE}', checkout(
            extra='    {ui::VKEY_Y, ui::EF_CONTROL_DOWN, IDC_NEW_THING},\n'))
        self.assert_fails('[2 stale snapshot] Ctrl+Y: UPSTREAM_LINUX has '
                          'nothing, the checkout has IDC_NEW_THING',
                          arguments=arguments)


if __name__ == '__main__':
    unittest.main()
