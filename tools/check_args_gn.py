#!/usr/bin/env python3
"""Validate a GN args.gn before building or packaging a release."""
import argparse
from pathlib import Path
import re


def read_values(path: Path) -> dict[str, tuple[str, int]]:
    if not path.is_file():
        raise SystemExit(f'GN args file missing: {path}')
    values: dict[str, tuple[str, int]] = {}
    for lineno, raw in enumerate(path.read_text(encoding='utf-8').splitlines(), 1):
        line = raw.strip()
        if not line or line.startswith('#'):
            continue
        match = re.match(r'^([A-Za-z_][A-Za-z0-9_]*)\s*=\s*(.*?)\s*$', line)
        if not match:
            continue
        key, value = match.groups()
        value = re.sub(r'\s+#.*$', '', value).strip()
        if key in ('myarc_release', 'myarc_test_hooks', 'myarc_version'):
            if key in values:
                raise SystemExit(f'{path}:{lineno}: duplicate {key}')
            values[key] = (value, lineno)
    return values


def check_release(path: Path, values: dict[str, tuple[str, int]]) -> None:
    release = values.get('myarc_release')
    if release is None:
        raise SystemExit(f'{path}: missing myarc_release = true')
    if release[0] != 'true':
        raise SystemExit(
            f'{path}:{release[1]}: myarc_release must be true for a release build, found {release[0]!r}')
    hooks = values.get('myarc_test_hooks')
    if hooks is not None and hooks[0] != 'false':
        raise SystemExit(
            f'{path}:{hooks[1]}: myarc_test_hooks must not be true in a release build, found {hooks[0]!r}')


def stamp_version(path: Path, version: str) -> None:
    if not path.is_file():
        raise SystemExit(f'GN args file missing: {path}')
    text = path.read_text(encoding='utf-8')
    line = f'myarc_version = "{version}"'
    if re.search(r'^myarc_version\s*=', text, flags=re.M):
        updated = re.sub(r'^myarc_version\s*=.*$', line, text, count=1, flags=re.M)
    else:
        prefix = text if not text or text.endswith('\n') else text + '\n'
        updated = prefix + line + '\n'
    if updated != text:
        path.write_text(updated, encoding='utf-8')


def check_version(path: Path, values: dict[str, tuple[str, int]], version: str) -> None:
    wanted = f'"{version}"'
    actual = values.get('myarc_version')
    if actual is None:
        raise SystemExit(f'{path}: missing myarc_version = {wanted}')
    if actual[0] != wanted:
        raise SystemExit(
            f'{path}:{actual[1]}: myarc_version must be {wanted}, found {actual[0]}')


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument('args_file', type=Path)
    parser.add_argument('--release', action='store_true',
                        help='require production release arguments')
    parser.add_argument('--version', metavar='VERSION',
                        help='require myarc_version = "VERSION"')
    parser.add_argument('--stamp-version', metavar='VERSION',
                        help='write myarc_version = "VERSION" before checking')
    args = parser.parse_args()

    values = read_values(args.args_file)
    if args.release:
        check_release(args.args_file, values)
    if args.stamp_version:
        stamp_version(args.args_file, args.stamp_version)
        values = read_values(args.args_file)
    if args.version:
        check_version(args.args_file, values, args.version)
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
