#!/usr/bin/env python3
"""Check the static invariants that keep Linux myArc in step with its settings.

  check_linux_parity.py                       repository files only (CI)
  check_linux_parity.py --chromium-src SRC    read accelerator_table.cc from a
                                              patched Chromium checkout instead

1. No two Linux defaults in shortcut_prefs.cc share an accelerator.
2. Every Linux default runs its own command in Chromium's accelerator table.
3. The myArc accelerator block keeps IDC_SHOW_BOOKMARK_BAR erased.
4. packaging/linux/*.desktop launch /usr/bin/myarc directly, with its icon.

This reads source text; it does not compile Chromium or press any keys. Source
it cannot interpret is a failure, never a silent pass.
"""

import argparse
from pathlib import Path
import re
import sys

ROOT = Path(__file__).resolve().parents[1]
PREFS = 'browser/foundation/shortcut_prefs.cc'
TABLE = 'chrome/browser/ui/accelerator_table.cc'
PATCH = f'browser/patches/chromium/{TABLE}.patch'
DESKTOP = 'packaging/linux'

BOOKMARK_BAR = 'IDC_SHOW_BOOKMARK_BAR'
# Escape is bound to one Chromium command that closes find, else stops loading.
EQUIVALENT = {'IDC_STOP': 'IDC_CLOSE_FIND_OR_STOP'}

# Linux entries of the unpatched accelerator_table.cc, so CI needs no checkout.
# After a Chromium roll, --chromium-src lists what to change here; the blob is
# the first hash on the `index` line of the patch.
UPSTREAM_BLOB = '894876ec16ae6c3361c12647f6f3dd256fe58531'
UPSTREAM_LINUX = """
F12 IDC_DEV_TOOLS_TOGGLE
Ctrl+Shift+I IDC_DEV_TOOLS
Ctrl+Shift+J IDC_DEV_TOOLS_CONSOLE
Ctrl+Shift+C IDC_DEV_TOOLS_INSPECT
Ctrl+U IDC_VIEW_SOURCE
F7 IDC_CARET_BROWSING_TOGGLE
ESCAPE IDC_CLOSE_FIND_OR_STOP
Ctrl+D IDC_BOOKMARK_THIS_TAB
Ctrl+Shift+D IDC_BOOKMARK_ALL_TABS
Ctrl+W IDC_CLOSE_TAB
Ctrl+Shift+W IDC_CLOSE_WINDOW
Ctrl+F IDC_FIND
Ctrl+Shift+A IDC_TAB_SEARCH
Ctrl+G IDC_FIND_NEXT
Ctrl+Shift+G IDC_FIND_PREVIOUS
Ctrl+L IDC_FOCUS_LOCATION
Ctrl+T IDC_NEW_TAB
Ctrl+O IDC_OPEN_FILE
Ctrl+P IDC_PRINT
Ctrl+R IDC_RELOAD
Ctrl+Shift+R IDC_RELOAD_BYPASSING_CACHE
Ctrl+S IDC_SAVE_PAGE
Ctrl+9 IDC_SELECT_LAST_TAB
Ctrl+NUMPAD9 IDC_SELECT_LAST_TAB
Ctrl+TAB IDC_CYCLE_TO_NEXT_TAB
Ctrl+NEXT IDC_SELECT_NEXT_TAB
Ctrl+Shift+TAB IDC_CYCLE_TO_PREV_TAB
Ctrl+PRIOR IDC_SELECT_PREVIOUS_TAB
Ctrl+1 IDC_SELECT_TAB_0
Ctrl+NUMPAD1 IDC_SELECT_TAB_0
Ctrl+2 IDC_SELECT_TAB_1
Ctrl+NUMPAD2 IDC_SELECT_TAB_1
Ctrl+3 IDC_SELECT_TAB_2
Ctrl+NUMPAD3 IDC_SELECT_TAB_2
Ctrl+4 IDC_SELECT_TAB_3
Ctrl+NUMPAD4 IDC_SELECT_TAB_3
Ctrl+5 IDC_SELECT_TAB_4
Ctrl+NUMPAD5 IDC_SELECT_TAB_4
Ctrl+6 IDC_SELECT_TAB_5
Ctrl+NUMPAD6 IDC_SELECT_TAB_5
Ctrl+7 IDC_SELECT_TAB_6
Ctrl+NUMPAD7 IDC_SELECT_TAB_6
Ctrl+8 IDC_SELECT_TAB_7
Ctrl+NUMPAD8 IDC_SELECT_TAB_7
Ctrl+Shift+B IDC_SHOW_BOOKMARK_BAR
Ctrl+OEM_MINUS IDC_ZOOM_MINUS
Ctrl+SUBTRACT IDC_ZOOM_MINUS
Ctrl+0 IDC_ZOOM_NORMAL
Ctrl+NUMPAD0 IDC_ZOOM_NORMAL
Ctrl+OEM_PLUS IDC_ZOOM_PLUS
Ctrl+ADD IDC_ZOOM_PLUS
F1 IDC_HELP_PAGE_VIA_KEYBOARD
F3 IDC_FIND_NEXT
Shift+F3 IDC_FIND_PREVIOUS
Ctrl+F4 IDC_CLOSE_TAB
Alt+F4 IDC_CLOSE_WINDOW
F5 IDC_RELOAD
Ctrl+F5 IDC_RELOAD_BYPASSING_CACHE
Shift+F5 IDC_RELOAD_BYPASSING_CACHE
F6 IDC_FOCUS_NEXT_PANE
Shift+F6 IDC_FOCUS_PREVIOUS_PANE
Ctrl+F6 IDC_FOCUS_WEB_CONTENTS_PANE
F10 IDC_FOCUS_MENU_BAR
F11 IDC_FULLSCREEN
Ctrl+Shift+N IDC_NEW_INCOGNITO_WINDOW
Ctrl+N IDC_NEW_WINDOW
Ctrl+Shift+T IDC_RESTORE_TAB
Alt+LEFT IDC_BACK
AltGr+LEFT IDC_BACK
Alt+Shift+B IDC_FOCUS_BOOKMARKS
Alt+D IDC_FOCUS_LOCATION
Ctrl+E IDC_FOCUS_SEARCH
Ctrl+K IDC_FOCUS_SEARCH
Alt+Shift+T IDC_FOCUS_TOOLBAR
Alt+RIGHT IDC_FORWARD
AltGr+RIGHT IDC_FORWARD
Alt+HOME IDC_HOME
Alt+E IDC_SHOW_APP_MENU
Alt+F IDC_SHOW_APP_MENU
Ctrl+Shift+O IDC_SHOW_BOOKMARK_MANAGER
Ctrl+J IDC_SHOW_DOWNLOADS
Ctrl+H IDC_SHOW_HISTORY
Ctrl+Shift+M IDC_SHOW_AVATAR_MENU
Ctrl+Shift+L IDC_TOGGLE_VERTICAL_TABS_COLLAPSE
Ctrl+Shift+P IDC_BASIC_PRINT
Alt+Shift+A IDC_FOCUS_INACTIVE_POPUP_FOR_ACCESSIBILITY
Alt+Shift+R IDC_SHOW_READING_MODE_KEYBOARD
LMENU IDC_FOCUS_MENU_BAR
MENU IDC_FOCUS_MENU_BAR
RMENU IDC_FOCUS_MENU_BAR
Ctrl+Shift+DELETE IDC_CLEAR_BROWSING_DATA
Shift+ESCAPE IDC_TASK_MANAGER_SHORTCUT
BROWSER_SEARCH IDC_FOCUS_SEARCH
Ctrl+Shift+OEM_MINUS IDC_ZOOM_MINUS
Ctrl+Shift+OEM_PLUS IDC_ZOOM_PLUS
BROWSER_BACK IDC_BACK
BROWSER_FORWARD IDC_FORWARD
BROWSER_HOME IDC_HOME
BROWSER_REFRESH IDC_RELOAD
Ctrl+BROWSER_REFRESH IDC_RELOAD_BYPASSING_CACHE
Shift+BROWSER_REFRESH IDC_RELOAD_BYPASSING_CACHE
CLOSE IDC_CLOSE_TAB
NEW IDC_NEW_TAB
Ctrl+Shift+NEXT IDC_MOVE_TAB_NEXT
Ctrl+Shift+PRIOR IDC_MOVE_TAB_PREVIOUS
Alt+Shift+N IDC_NEW_SPLIT_TAB
Alt+1 IDC_SELECT_TAB_0
Alt+NUMPAD1 IDC_SELECT_TAB_0
Alt+2 IDC_SELECT_TAB_1
Alt+NUMPAD2 IDC_SELECT_TAB_1
Alt+3 IDC_SELECT_TAB_2
Alt+NUMPAD3 IDC_SELECT_TAB_2
Alt+4 IDC_SELECT_TAB_3
Alt+NUMPAD4 IDC_SELECT_TAB_3
Alt+5 IDC_SELECT_TAB_4
Alt+NUMPAD5 IDC_SELECT_TAB_4
Alt+6 IDC_SELECT_TAB_5
Alt+NUMPAD6 IDC_SELECT_TAB_5
Alt+7 IDC_SELECT_TAB_6
Alt+NUMPAD7 IDC_SELECT_TAB_6
Alt+8 IDC_SELECT_TAB_7
Alt+NUMPAD8 IDC_SELECT_TAB_7
Alt+9 IDC_SELECT_LAST_TAB
Alt+NUMPAD9 IDC_SELECT_LAST_TAB
BROWSER_FAVORITES IDC_SHOW_BOOKMARK_BAR
Alt+Shift+C IDC_ADD_NEW_TAB_TO_GROUP
Alt+Shift+P IDC_CREATE_NEW_TAB_GROUP
Alt+Shift+X IDC_FOCUS_NEXT_TAB_GROUP
Alt+Shift+Z IDC_FOCUS_PREV_TAB_GROUP
Alt+Shift+W IDC_CLOSE_TAB_GROUP
"""

FLAGS = {
    'EF_NONE': (), 'EF_COMMAND_DOWN': ('Meta',), 'EF_CONTROL_DOWN': ('Ctrl',),
    'EF_ALT_DOWN': ('Alt',), 'EF_ALTGR_DOWN': ('AltGr',),
    'EF_SHIFT_DOWN': ('Shift',), 'EF_PLATFORM_ACCELERATOR': ('Ctrl',),
}
MODIFIERS = ('Meta', 'Ctrl', 'Alt', 'AltGr', 'Shift')
TRUE_BUILDFLAGS = {'IS_LINUX', 'ENABLE_PRINTING'}
STRING = r'"(?:[^"\\\n]|\\.)*"'


class ParseError(Exception):
    """The source no longer has a shape this checker understands."""


def show(accelerator):
    key, modifiers = accelerator
    return '+'.join([m for m in MODIFIERS if m in modifiers] + [key])


def parse_snapshot(text):
    table = {}
    for line in text.split('\n'):
        if line.strip():
            accelerator, command = line.split()
            *modifiers, key = accelerator.split('+')
            table[key, frozenset(modifiers)] = command
    return table


# C++ text helpers.

def strip_comments(text):
    return re.sub(rf'({STRING})|//[^\n]*|/\*.*?\*/',
                  lambda m: m.group(1) or ' ', text, flags=re.S)


def condition(expression):
    text = re.sub(r'BUILDFLAG\((\w+)\)',
                  lambda m: f' {m.group(1) in TRUE_BUILDFLAGS} ', expression)
    text = re.sub(r'DCHECK_IS_ON\(\)|defined\(\w+\)', ' False ', text)
    text = text.replace('&&', ' and ').replace('||', ' or ')
    text = text.replace('!', ' not ')
    if not re.fullmatch(r'(?:\s|\(|\)|\b(?:True|False|and|or|not)\b)+', text):
        raise ParseError(f'cannot evaluate "#if {expression.strip()}"')
    return bool(eval(text.strip(), {'__builtins__': {}}))


def preprocess(text):
    """Strip comments and keep only the lines a Linux build compiles."""
    lines, stack = [], []  # stack: [active now, some branch already taken]
    for line in strip_comments(text).split('\n'):
        directive = re.match(r'\s*#\s*(\w+)(.*)', line)
        if not directive:
            if all(active for active, _ in stack):
                lines.append(line)
            continue
        name, rest = directive.groups()
        if name in ('if', 'ifdef', 'ifndef'):
            value = condition(rest) if name == 'if' else name == 'ifndef'
            stack.append([value, value])
        # A patch hunk can start inside a conditional, so allow a stray end.
        elif name == 'elif' and stack:
            value = not stack[-1][1] and condition(rest)
            stack[-1] = [value, stack[-1][1] or value]
        elif name == 'else' and stack:
            stack[-1] = [not stack[-1][1], True]
        elif name == 'endif' and stack:
            stack.pop()
    return '\n'.join(lines)


def closing(text, start):
    """Index just past the bracket that closes the one at `start`."""
    depth = 0
    for match in re.compile(rf'{STRING}|[(){{}}\[\]]').finditer(text, start):
        if match.group() in '({[':
            depth += 1
        elif match.group() in ')}]':
            depth -= 1
            if depth == 0:
                return match.end()
    raise ParseError(f'unbalanced brackets after "{text[start:start + 40]}"')


def arguments(text):
    parts, depth, last = [], 0, 0
    for index, char in enumerate(text):
        depth += (char in '({[') - (char in ')}]')
        if char == ',' and depth == 0:
            parts.append(text[last:index])
            last = index + 1
    return [part.strip() for part in parts + [text[last:]] if part.strip()]


def modifiers_of(expression, constants):
    result = set()
    for name in expression.replace('(', ' ').replace(')', ' ').split('|'):
        name = name.strip().removeprefix('ui::')
        if name in FLAGS:
            result.update(FLAGS[name])
        elif name in constants:
            result |= constants[name]
        else:
            raise ParseError(f'unknown modifier "{name}" in "{expression}"')
    return frozenset(result)


def read_constants(text):
    constants = {}
    for name, value in re.findall(r'constexpr int (k\w+)\s*=\s*([^;]+);', text):
        try:
            constants[name] = modifiers_of(value, constants)
        except ParseError:
            pass  # Not a modifier; using it as one still fails above.
    return constants


# Source readers.

def parse_catalog(source):
    """Return [(shortcut id, command, Linux accelerator or None)]."""
    text = preprocess(source)
    start = re.search(r'\bkCatalog\[\]\s*=\s*\{', text)
    if not start:
        raise ParseError('kCatalog not found')
    body = text[start.end():closing(text, start.end() - 1) - 1]
    constants = read_constants(text)
    entries = re.findall(
        rf'\{{\s*"([^"]+)",\s*(IDC_\w+),\s*(?:u{STRING}\s*)+,'
        r'\s*[\w:]+,[^,{}]+,\s*([\w:]+),([^,{}]+)(?:,\s*\d+\s*)?,?\s*\}', body)
    outside = re.sub(STRING, '', body)
    if not entries or len(entries) != outside.count('{'):
        raise ParseError(f'read {len(entries)} of {outside.count("{")} kCatalog '
                         'entries; update parse_catalog()')
    catalog = []
    for name, command, key, modifiers in entries:
        key = key.removeprefix('ui::')
        if key in ('kUnbound', 'VKEY_UNKNOWN'):
            catalog.append((name, command, None))
        elif key.startswith('VKEY_'):
            catalog.append((name, command, (key.removeprefix('VKEY_'),
                                            modifiers_of(modifiers, constants))))
        else:
            raise ParseError(f'unknown key "{key}" for {name}')
    return catalog


def parse_static_table(source):
    """Read the arrays Chromium registers on Linux, before the myArc block."""
    text = preprocess(source)
    tables = re.search(r'\bkAcceleratorTables\[\]\s*=\s*\{([^}]*)\}', text)
    if not tables:
        raise ParseError('kAcceleratorTables not found')
    constants, result = read_constants(text), {}
    for name in arguments(tables.group(1)):
        array = re.search(rf'\b{name}\[\]\s*=\s*\{{', text)
        if not array:
            raise ParseError(f'{name} not found')
        body = text[array.end():closing(text, array.end() - 1) - 1]
        for entry in arguments(body):
            fields = arguments(entry[1:-1])
            if len(fields) != 3 or not fields[0].startswith('ui::VKEY_'):
                raise ParseError(f'unexpected entry in {name}: {entry}')
            result[fields[0].removeprefix('ui::VKEY_'),
                   modifiers_of(fields[1], constants)] = fields[2]
    return result


def patched_text(patch):
    """The new side of the patch: context plus added lines."""
    if f'+++ b/{TABLE}\n' not in patch:
        raise ParseError(f'not a patch of {TABLE}')
    changed = re.search(r'^[-+]\s*\{?\s*ui::VKEY_\w+,.*\},?$', patch, re.M)
    if changed:
        raise ParseError(
            f'the patch edits a stock Chromium entry ("{changed.group()}"); '
            'use bind() in the myArc block, which this checker can follow')
    hunks = patch[patch.index('\n@@') + 1:]
    return '\n'.join(line[1:] for line in hunks.split('\n')
                     if line[:1] in (' ', '+'))


def number(expression, index):
    """Evaluate `NAME_<n>` or `NAME_<n> + i` to a name."""
    match = re.fullmatch(r'(?:ui::)?((?:VKEY|IDC)_\w*?)(\d*)(\s*\+\s*i)?',
                         expression.strip())
    if not match or match.group(3) and (index is None or not match.group(2)):
        raise ParseError(f'cannot evaluate "{expression}"')
    name, digits, offset = match.groups()
    if not offset:
        return name + digits
    value = int(digits) + index
    if name in ('VKEY_', 'VKEY_NUMPAD') and value > 9:
        raise ParseError(f'"{expression}" runs past the 9 key at i = {index}')
    return f'{name}{value}'


def command_of(expression, index, names):
    expression = names.get(expression, expression)
    ternary = re.fullmatch(r'i\s*==\s*(\d+)\s*\?(.*):(.*)', expression, re.S)
    if ternary and index is not None:
        expression = ternary.group(2 if index == int(ternary.group(1)) else 3)
    return number(expression, index)


def parse_block(source):
    """Return the myArc block as ordered ('bind'|'erase', ...) operations."""
    text = preprocess(source)
    gate = re.search(r'HasSwitch\("myarc-visual-parity"\)\)\s*\{', text)
    if not gate:
        raise ParseError('the Linux myarc-visual-parity block is missing')
    block = text[gate.end():closing(text, gate.end() - 1) - 1]
    helper = re.search(r'const auto bind\s*=', block)
    if not helper:
        raise ParseError('the bind() helper is missing')
    end = closing(block, block.index('{', helper.end()))
    block = block[:helper.start()] + block[end:]
    constants = {**read_constants(text), **read_constants(block)}
    operations = []

    def run(code, index=None):
        names = dict(re.findall(r'const int (\w+)\s*=\s*([^;]+);', code))
        position = 0
        step = re.compile(r'\bfor\s*\(|\bbind\s*\(|\berase_if\s*\(')
        while match := step.search(code, position):
            position = closing(code, match.end() - 1)
            inside = code[match.end():position - 1]
            if match.group().startswith('for'):
                loop = re.fullmatch(
                    r'int i = (\d+); i < (\d+); (?:\+\+i|i\+\+)', inside.strip())
                brace = re.compile(r'\s*\{').match(code, position)
                if not loop or not brace or index is not None:
                    raise ParseError(f'cannot follow loop "for ({inside})"')
                position = closing(code, brace.end() - 1)
                for i in range(int(loop.group(1)), int(loop.group(2))):
                    run(code[brace.end():position - 1], i)
            elif match.group().startswith('bind'):
                fields = arguments(inside)
                if len(fields) != 3:
                    raise ParseError(f'cannot read bind({inside})')
                key = re.sub(r'^static_cast<ui::KeyboardCode>\((.*)\)$', r'\1',
                             fields[0], flags=re.S)
                operations.append((
                    'bind', (number(key, index).removeprefix('VKEY_'),
                             modifiers_of(fields[1], constants)),
                    command_of(fields[2], index, names)))
            else:
                test = re.search(r'\{\s*return ([^;]+);\s*\}\s*$', inside)
                clauses = test.group(1).split('||') if test else ['']
                for clause in clauses:
                    command = re.fullmatch(
                        r'\s*\w+\.command_id\s*==\s*(IDC_\w+)\s*', clause)
                    if not command:
                        raise ParseError(f'cannot read erase_if({inside})')
                    operations.append(('erase', command.group(1)))

    run(block)
    return operations


def apply_block(table, operations):
    table = dict(table)
    for operation in operations:
        if operation[0] == 'bind':
            table[operation[1]] = operation[2]
        else:
            table = {accelerator: command for accelerator, command
                     in table.items() if command != operation[1]}
    return table


# Invariants. Each returns a list of messages.

def check_duplicates(catalog):
    owners = {}
    for name, command, accelerator in catalog:
        if accelerator:
            owners.setdefault(accelerator, []).append(f'{name} ({command})')
    return [f'[1 duplicate default] {show(accelerator)} is the Linux default of '
            f'{" and ".join(names)}. Give each its own key in {PREFS}, or '
            'kUnbound.'
            for accelerator, names in owners.items() if len(names) > 1]


def check_bindings(catalog, table):
    failures = []
    for name, command, accelerator in catalog:
        if not accelerator:
            continue
        actual = table.get(accelerator)
        if actual in (command, EQUIVALENT.get(command, command)):
            continue
        problem = f'runs {actual}' if actual else 'is not bound'
        failures.append(
            f'[2 binding mismatch] {name}: {PREFS} says {show(accelerator)} runs '
            f'{command}, but in accelerator_table.cc it {problem}. Add a bind() '
            'for it to the Linux myArc block, or change the default.')
    return failures


def check_bookmark_bar(table, operations):
    failures = []
    if ('erase', BOOKMARK_BAR) not in operations:
        failures.append(
            f'[3 bookmarks bar] the Linux myArc block no longer erases '
            f'{BOOKMARK_BAR}. Restore its std::erase_if.')
    failures += [
        f'[3 bookmarks bar] {show(accelerator)} still runs {BOOKMARK_BAR}. '
        'Erase it after every bind() that adds it, or drop that bind().'
        for accelerator, command in table.items()
        if command == BOOKMARK_BAR and ('erase', BOOKMARK_BAR) in operations]
    return failures


def check_desktop(name, text):
    failures, section, found = [], None, {}
    for line in text.splitlines():
        line = line.strip()
        if line.startswith('['):
            section = line.strip('[]')
        elif '=' in line and not line.startswith('#'):
            key, value = (part.strip() for part in line.split('=', 1))
            if section == 'Desktop Entry':
                found.setdefault(key, []).append(value)
            elif key == 'Exec' and value.split()[:1] != ['/usr/bin/myarc']:
                failures.append(
                    f'[4 desktop file] {name}: [{section}] has Exec={value}. '
                    'It must start with /usr/bin/myarc, without a wrapper.')
    for key, wanted in (('Exec', '/usr/bin/myarc %U'), ('Icon', 'myarc')):
        values = found.get(key, [])
        if values != [wanted]:
            actual = ', '.join(f'{key}={v}' for v in values) or f'no {key}'
            failures.append(f'[4 desktop file] {name}: found {actual}, '
                            f'expected {key}={wanted}.')
    return failures


def check_snapshot(live):
    snapshot = parse_snapshot(UPSTREAM_LINUX)
    return [
        f'[2 stale snapshot] {show(accelerator)}: UPSTREAM_LINUX has '
        f'{snapshot.get(accelerator, "nothing")}, the checkout has '
        f'{live.get(accelerator, "nothing")}. Update tools/check_linux_parity.py.'
        for accelerator in sorted(snapshot.keys() | live.keys(), key=show)
        if snapshot.get(accelerator) != live.get(accelerator)]


def check(root, chromium_src=None):
    failures, catalog, stock, operations = [], None, None, None
    try:
        catalog = parse_catalog((root / PREFS).read_text(encoding='utf-8'))
        failures += check_duplicates(catalog)
    except (OSError, ParseError) as error:
        failures.append(f'[1 and 2 not checked] {PREFS}: {error}')

    path = chromium_src / TABLE if chromium_src else root / PATCH
    try:
        source = path.read_text(encoding='utf-8')
        if chromium_src:
            stock = parse_static_table(source)
            failures += check_snapshot(stock)
        else:
            stock = parse_snapshot(UPSTREAM_LINUX)
            base = re.search(r'^index (\w+)\.\.', source, re.M)
            if not base or base.group(1) != UPSTREAM_BLOB:
                failures.append(
                    '[2 stale snapshot] the patch is based on '
                    f'{base.group(1) if base else "an unknown blob"}, not '
                    f'{UPSTREAM_BLOB}. Run this with --chromium-src, then update '
                    'UPSTREAM_LINUX and UPSTREAM_BLOB.')
            source = patched_text(source)
        operations = parse_block(source)
    except (OSError, ParseError) as error:
        failures.append(f'[2 and 3 not checked] {path}: {error}')
    if operations is not None:
        table = apply_block(stock, operations)
        if catalog is not None:
            failures += check_bindings(catalog, table)
        failures += check_bookmark_bar(table, operations)

    # Not recursive: the Flatpak entry has its own launcher and icon name.
    desktops = sorted((root / DESKTOP).glob('*.desktop'))
    if not desktops:
        failures.append(f'[4 desktop file] no .desktop files in {DESKTOP}')
    for desktop in desktops:
        failures += check_desktop(f'{DESKTOP}/{desktop.name}',
                                  desktop.read_text(encoding='utf-8'))
    bound = sum(1 for entry in catalog or [] if entry[2])
    return failures, f'{bound} Linux shortcuts and {len(desktops)} desktop files'


def main(argv=None):
    parser = argparse.ArgumentParser(
        description='Check static Linux parity invariants.')
    parser.add_argument('--chromium-src', type=Path, metavar='SRC',
                        help='patched Chromium src/ to read instead of the patch')
    parser.add_argument('--root', type=Path, default=ROOT,
                        help='repository to check (default: this one)')
    options = parser.parse_args(argv)
    failures, summary = check(options.root, options.chromium_src)
    if failures:
        print(f'Linux parity: {len(failures)} problem(s)', file=sys.stderr)
        print('\n'.join(failures), file=sys.stderr)
        return 1
    print(f'Linux parity: checked {summary}')
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
