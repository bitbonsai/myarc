#!/usr/bin/env python3
"""Generate a checksum-pinned AUR submission from a local release tarball."""
import argparse
import hashlib
from pathlib import Path
import re
import subprocess


ARCH_MAP = {
    'x86_64': ('x86_64', 'linux-x86_64'),
    'arm64': ('aarch64', 'linux-arm64'),
}


def generate(archive, version, tag, output, arch='x86_64'):
    if not re.fullmatch(r'(?:\d{4}\.\d{2}\.\d{2}(?:\.\d+)?|\d+\.\d+\.\d+)', version):
        raise ValueError('version must be SemVer X.Y.Z or CalVer YYYY.MM.DD(.N)')
    if not re.fullmatch(r'[A-Za-z0-9._-]+', tag):
        raise ValueError('tag must contain only letters, numbers, dots, underscores or hyphens')
    if arch not in ARCH_MAP:
        raise ValueError(f'unsupported arch: {arch}')
    pkgarch, suffix = ARCH_MAP[arch]
    with archive.open('rb') as stream:
        digest = hashlib.file_digest(stream, 'sha256').hexdigest()
    text = Path(__file__).with_name('PKGBUILD').read_text()
    text = re.sub(r'^pkgver=.*$', f'pkgver={version}', text, flags=re.M)
    text = re.sub(r'^arch=.*$', f"arch=('{pkgarch}')", text, flags=re.M)
    text = re.sub(r"^sha256sums=.*$", f"sha256sums=('{digest}')", text, flags=re.M)
    source = f'source=("https://github.com/bitbonsai/myarc/releases/download/{tag}/myArc-${{pkgver}}-{suffix}.tar.xz")'
    text = re.sub(r'^source=.*$', source, text, flags=re.M)
    text = text.replace('myArc-${pkgver}-linux-x86_64', f'myArc-${{pkgver}}-{suffix}')
    output.mkdir(parents=True, exist_ok=True)
    (output / 'PKGBUILD').write_text(text)
    srcinfo = subprocess.check_output(['makepkg', '--printsrcinfo'], cwd=output, text=True)
    (output / '.SRCINFO').write_text(srcinfo)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('archive', type=Path)
    parser.add_argument('version')
    parser.add_argument('tag')
    parser.add_argument('output', type=Path)
    parser.add_argument('--arch', default='x86_64', choices=sorted(ARCH_MAP))
    args = parser.parse_args()
    generate(args.archive, args.version, args.tag, args.output, arch=args.arch)
