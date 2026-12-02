#!/usr/bin/env python3
"""Check local artifacts without opening a browser: python3 packaging/linux/check.py OUT."""
import hashlib
from pathlib import Path
import subprocess
import sys
import tarfile
import tempfile

out = Path(sys.argv[1]).resolve()
archive, = out.glob('myArc-*-linux-x86_64.tar.xz')
with archive.open('rb') as stream:
    digest = hashlib.file_digest(stream, 'sha256').hexdigest()
assert f'{digest}  {archive.name}' in (out / 'SHA256SUMS').read_text()
pkg = (out / 'aur/PKGBUILD').read_text()
assert digest in pkg and "'SKIP'" not in pkg
assert (out / 'aur/.SRCINFO').read_text() == subprocess.check_output(
    ['makepkg', '--printsrcinfo'], cwd=out / 'aur', text=True)
with tarfile.open(archive) as tar:
    members = tar.getmembers()
    root = archive.name.removesuffix('.tar.xz')
    paths = {m.name for m in members}
    for member in members:
        assert member.name == root or member.name.startswith(root + '/')
        assert '..' not in Path(member.name).parts
        assert not member.issym() and not member.islnk()
        assert not member.mode & 0o6002, member.name
    for name in ('chrome', 'myarc', 'myarc.desktop', 'myarc.png', 'locales/en-US.pak', 'licenses/myarc-LICENSE'):
        assert f'{root}/{name}' in paths, name
    launcher = tar.extractfile(f'{root}/myarc').read()
    assert b'--no-sandbox' not in launcher
# Check launcher argument forwarding with a stub, not the native browser.
with tempfile.TemporaryDirectory() as directory:
    folder = Path(directory)
    (folder / 'myarc').write_bytes(launcher)
    (folder / 'myarc').chmod(0o755)
    (folder / 'chrome').write_text('#!/bin/sh\nprintf "%s\\n" "$CHROME_DESKTOP" "$@"\n')
    (folder / 'chrome').chmod(0o755)
    args = subprocess.check_output([str(folder / 'myarc'), 'https://example.test/a b', '--incognito'], text=True).splitlines()
    assert args == ['myarc.desktop', '--class=myarc', '--myarc-visual-parity', '--myarc-workspace-sidebar', 'https://example.test/a b', '--incognito']
for deb in out.glob('*.deb'):
    assert subprocess.check_output(['ar', 't', str(deb)], text=True).splitlines() == ['debian-binary', 'control.tar.xz', 'data.tar.xz']
    assert subprocess.check_output(['ar', 'p', str(deb), 'debian-binary']) == b'2.0\n'
    with tempfile.TemporaryFile() as stream:
        subprocess.run(['ar', 'p', str(deb), 'data.tar.xz'], stdout=stream, check=True)
        stream.seek(0)
        with tarfile.open(fileobj=stream) as tar:
            link = tar.getmember('./usr/bin/myarc')
            assert link.issym() and link.linkname == '/opt/myarc/myarc'
            assert tar.getmember('./opt/myarc/chrome').size > 0
with tempfile.TemporaryDirectory() as directory:
    generated = Path(directory) / 'aur'
    subprocess.run([sys.executable, str(Path(__file__).with_name('generate-aur.py')),
                    str(archive), '2099.01.02', 'v2099.01.02-linux.2', str(generated)], check=True)
    updated = (generated / 'PKGBUILD').read_text()
    assert 'pkgver=2099.01.02\n' in updated
    assert '/download/v2099.01.02-linux.2/myArc-${pkgver}-linux-x86_64.tar.xz' in updated
    assert digest in updated
print('PASS: checksums, AUR metadata/regeneration, runtime files, modes, launcher arguments and Debian archive')
