#!/usr/bin/env python3
"""Check the Linux in-app update check against its source, then compile it.

The version comparison in browser/foundation/update_check_linux.h has no
Chromium dependencies on purpose, so this builds it with the host compiler and
runs the cases that matter. It also pins the pieces the toast must keep (the
release listing URL, the download page, the startup delay) and the GN wiring
that keeps macOS on Sparkle.

With a Chromium compile database it additionally runs -fsyntax-only over
update_check_linux.cc with the flags out/MyarcLinux builds it with, so a
signature drift in Chromium's headers shows up before a 40-minute build.
Set MYARC_COMPILE_DB to point at one; without it that part is skipped.
"""

import os
from pathlib import Path
import shlex
import shutil
import subprocess
import sys
import tempfile

HEADER = Path('browser/foundation/update_check_linux.h')
SOURCE = Path('browser/foundation/update_check_linux.cc')
VERSION_SOURCE = Path('browser/foundation/running_version.cc')
VERSION_HEADER = Path('browser/foundation/running_version.h')
SETTINGS = Path('browser/foundation/settings_window.cc')
BUILD = Path('browser/foundation/BUILD.gn')
RELEASE_GNI = Path('browser/foundation/release.gni')

VERSION_CASES = [
    # A newer date is newer, an older one is not, and the same one is not.
    ('2026.12.03', '2026.12.02', True),
    ('2026.12.02', '2026.12.03', False),
    ('2026.12.02', '2026.12.02', False),
    # The listing can carry a build suffix, as macOS releases do.
    ('2026.11.20.2', '2026.11.20', True),
    ('2026.11.20', '2026.11.20.2', False),
    # Leading zeros are the same version, not a newer one.
    ('2026.12.2', '2026.12.02', False),
    ('2026.9.01', '2026.10.01', False),
    # SemVer replaced dates, so any SemVer release beats any dated one.
    ('1.0.0', '2026.12.08', True),
    ('1.1.5', '2026.11.20.2', True),
    ('0.9.0', '2026.12.08', True),
    ('1.1.5', '2027.01.01', True),
    ('2026.12.08', '1.0.0', False),
    ('2026.11.20.2', '1.1.5', False),
    ('2027.01.01', '1.1.5', False),
    # SemVer against SemVer compares each number, not the text.
    ('1.1.5', '1.1.4', True),
    ('1.1.4', '1.1.5', False),
    ('1.1.5', '1.1.5', False),
    ('1.1.10', '1.1.9', True),
    ('1.10.0', '1.9.9', True),
    ('2.0.0', '1.99.99', True),
    ('1.1', '1.1.0', False),
    ('1.1.5', '', False),
    ('1.1.5-beta', '2026.12.08', False),
    # Malformed labels offer nothing instead of a downgrade.
    ('', '2026.12.02', False),
    ('2026.12.02', '', False),
    ('2027.01.01', '', False),
    ('next', '2026.12.02', False),
    ('2026.12.02', 'next', False),
    ('2026..02', '2026.12.02', False),
    ('2026.12.02.1.2.3.4.5.6', '2026.12.02', False),
]


def check_source(root: Path, failures: list[str]) -> None:
    source = (root / SOURCE).read_text(encoding='utf-8')
    build = (root / BUILD).read_text(encoding='utf-8')
    release = (root / RELEASE_GNI).read_text(encoding='utf-8')

    for needle in [
        'https://myarc.dev/download/release.json',
        'https://myarc.dev/download/#linux',
        'kStartupDelay = base::Seconds(15)',
        '"linux"',
        'is available',
        'primary_label = u"Download"',
        'show_close = true',
    ]:
        if needle not in source:
            failures.append(f'{SOURCE}: missing {needle!r}')

    # macOS keeps Sparkle: the source set must not exist there at all.
    guarded = 'if (!is_mac) {' in build and 'source_set("update_check")' in build
    if not guarded:
        failures.append(f'{BUILD}: update_check must be built only when !is_mac')
    # One target owns the release label; the toast and Settings both read it.
    if 'defines = [ "MYARC_VERSION=\\"$myarc_version\\"" ]' not in build:
        failures.append(f'{BUILD}: running_version must carry the release label')
    if 'return MYARC_VERSION;' not in (root / VERSION_SOURCE).read_text(
            encoding='utf-8'):
        failures.append(f'{VERSION_SOURCE}: must return MYARC_VERSION')
    if build.count('":running_version"') < 2:
        failures.append(f'{BUILD}: update_check and settings_window must depend '
                        'on running_version')
    settings = (root / SETTINGS).read_text(encoding='utf-8')
    for path, text in ((SOURCE, source), (SETTINGS, settings)):
        if 'RunningVersion()' not in text:
            failures.append(f'{path}: must read RunningVersion()')
    if 'myarc_version = ""' not in release:
        failures.append(f'{RELEASE_GNI}: myarc_version arg is missing')
    adapter = (root / 'browser/foundation/browser_workspace_adapter.cc').read_text(
        encoding='utf-8')
    if '#if !BUILDFLAG(IS_MAC)\n  // Once per run' not in adapter:
        failures.append('browser_workspace_adapter.cc: call site is not !IS_MAC')


def check_versions(failures: list[str]) -> None:
    compiler = shutil.which('g++') or shutil.which('clang++')
    if not compiler:
        print('No C++ compiler: version comparison not run', file=sys.stderr)
        return
    with tempfile.TemporaryDirectory() as temp:
        program = Path(temp) / 'check.cc'
        binary = Path(temp) / 'check'
        cases = '\n'.join(
            '  Check("%s", "%s", %s);'
            % (candidate, running, 'true' if expected else 'false')
            for candidate, running, expected in VERSION_CASES
        )
        program.write_text(
            '#include <cstdio>\n'
            '#include <string_view>\n'
            '#include "update_check_linux.h"\n'
            'int failures = 0;\n'
            'void Check(std::string_view candidate, std::string_view running,\n'
            '           bool expected) {\n'
            '  if (myarc::IsNewerVersion(candidate, running) == expected) return;\n'
            '  std::fprintf(stderr, "case failed: %.*s vs %.*s\\n",\n'
            '               static_cast<int>(candidate.size()), candidate.data(),\n'
            '               static_cast<int>(running.size()), running.data());\n'
            '  ++failures;\n'
            '}\n'
            'int main() {\n'
            f'{cases}\n'
            '  return failures;\n'
            '}\n',
            encoding='utf-8')
        build = subprocess.run(
            [compiler, '-std=c++20', '-Wall', '-Wextra', '-Werror', '-I',
             str(HEADER.parent), str(program), '-o', str(binary)],
            capture_output=True, text=True)
        if build.returncode != 0:
            failures.append(f'version comparison does not compile:\n{build.stderr}')
            return
        run = subprocess.run([str(binary)], capture_output=True, text=True)
        if run.returncode != 0:
            failures.append(f'version comparison:\n{run.stderr}')


def check_syntax(root: Path, failures: list[str]) -> None:
    database = os.environ.get('MYARC_COMPILE_DB')
    if not database:
        chromium = Path(os.environ.get('MYARC_CHROMIUM', '~/myarc-linux/src'))
        candidate = chromium.expanduser() / 'out/MyarcLinux/compile_commands.json'
        database = str(candidate) if candidate.exists() else ''
    if not database or not Path(database).exists():
        print('No compile database: -fsyntax-only not run', file=sys.stderr)
        return
    import json
    entries = json.loads(Path(database).read_text(encoding='utf-8'))
    # Any entry from the same target the check is linked into carries the flags
    # and include paths it will build with.
    entry = next(
        (e for e in entries
         if Path(e['file']).name in ('toast.cc', 'browser_workspace_adapter.cc')),
        None)
    if not entry:
        print('Compile database has no foundation entry: -fsyntax-only not run',
              file=sys.stderr)
        return
    command = shlex.split(entry.get('command') or ' '.join(entry['arguments']))
    unit = Path(entry['file']).name
    with tempfile.TemporaryDirectory() as temp:
        # The file includes myarc/update_check_linux.h, so our own headers sit
        # in a myarc/ directory of their own; every other myarc header comes
        # from the checkout the flags already point at.
        staged = Path(temp) / 'myarc'
        staged.mkdir()
        for path in (HEADER, SOURCE, VERSION_HEADER):
            (staged / path.name).write_text((root / path).read_text(encoding='utf-8'),
                                            encoding='utf-8')
        rewritten = [command[0], f'-I{temp}', '-fsyntax-only']
        index = 1
        while index < len(command):
            argument = command[index]
            if argument in ('-c', '-o', '-MF'):
                index += 2
                continue
            if argument == '-MMD' or argument.startswith('-MF'):
                index += 1
                continue
            if Path(argument).name != unit:
                rewritten.append(argument)
            index += 1
        rewritten.append(str(staged / SOURCE.name))
        compile_check = subprocess.run(rewritten, cwd=entry['directory'],
                                       capture_output=True, text=True)
    if compile_check.returncode != 0:
        failures.append(f'{SOURCE} does not compile:\n{compile_check.stderr}')


def main() -> int:
    root = Path(__file__).resolve().parents[1]
    failures: list[str] = []
    check_source(root, failures)
    check_versions(failures)
    check_syntax(root, failures)
    if failures:
        print('\n'.join(failures), file=sys.stderr)
        return 1
    print(f'Checked the Linux update toast and {len(VERSION_CASES)} version cases')
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
