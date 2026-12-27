#!/bin/bash
# Update PKGBUILD and .SRCINFO in AUR (myarc-bin) from site/release.json.
# Usage: tools/update_aur.sh [--dry-run]
#   env: AUR_REPO (default ssh://aur@aur.archlinux.org/myarc-bin.git)
set -euo pipefail

ROOT=$(cd "$(dirname "$0")/.." && pwd)
RELEASE_JSON="$ROOT/site/release.json"
AUR_REPO=${AUR_REPO:-ssh://aur@aur.archlinux.org/myarc-bin.git}
DRY_RUN=0
if [ "${1:-}" = "--dry-run" ]; then
  DRY_RUN=1
fi

TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT

OUT_DIR="$TMP/aur"
if [ "$DRY_RUN" = 1 ]; then
  mkdir -p "$OUT_DIR"
else
  git clone --depth 1 "$AUR_REPO" "$OUT_DIR"
fi

VERSION=$(python3 - "$RELEASE_JSON" "$OUT_DIR" <<'PY'
import json
from pathlib import Path
import sys

data = json.load(open(sys.argv[1]))
linux = data.get('linux') or {}
version = linux.get('version')
x64_url = linux.get('tarball_url')
x64_sha = linux.get('sha256')
arm_url = linux.get('arm64_tarball_url')
arm_sha = linux.get('arm64_tarball_sha256')
if not all([version, x64_url, x64_sha, arm_url, arm_sha]):
    raise SystemExit('site/release.json is missing Linux x86_64 or arm64 tarball metadata')

depends = [
    'gtk3', 'nss', 'alsa-lib', 'libcups', 'libdrm', 'mesa', 'libxkbcommon',
    'libxkbcommon-x11', 'pango', 'cairo', 'expat', 'libxcomposite',
    'libxdamage', 'libxrandr', 'libxfixes', 'libxext', 'libx11', 'libxcb',
    'libxshmfence', 'libpipewire', 'libsecret', 'harfbuzz', 'fontconfig',
    'dbus', 'libva', 'xdg-utils',
]
optdepends = [
    'xdg-desktop-portal: screen sharing and global shortcuts '
    '(also needs a backend for your desktop)',
]
pkgdesc = 'myArc browser: Spaces, Profiles and Boosts on Chromium'

pkgbuild = f"""# Maintainer: bitbonsai <44185+bitbonsai@users.noreply.github.com>
pkgname=myarc-bin
epoch=1
pkgver={version}
pkgrel=1
pkgdesc='{pkgdesc}'
arch=('x86_64' 'aarch64')
url='https://github.com/bitbonsai/myarc'
license=('GPL-3.0-only' 'BSD-3-Clause')
depends=({' '.join(repr(d) for d in depends)})
optdepends=({' '.join(repr(d) for d in optdepends)})
provides=('myarc')
conflicts=('myarc')
options=('!strip' '!debug')
source_x86_64=("{x64_url}")
sha256sums_x86_64=('{x64_sha}')
source_aarch64=("{arm_url}")
sha256sums_aarch64=('{arm_sha}')

package() {{
  local suffix='linux-x86_64'
  if [[ "$CARCH" == 'aarch64' ]]; then
    suffix='linux-arm64'
  fi
  local bundle="$srcdir/myArc-${{pkgver}}-${{suffix}}"
  install -dm755 "$pkgdir/opt/myarc" "$pkgdir/usr/bin"
  cp -a "$bundle/." "$pkgdir/opt/myarc/"
  ln -s /opt/myarc/myarc "$pkgdir/usr/bin/myarc"
  install -Dm644 "$bundle/myarc.desktop" "$pkgdir/usr/share/applications/myarc.desktop"
  install -Dm644 "$bundle/myarc-little-arc.desktop" "$pkgdir/usr/share/applications/myarc-little-arc.desktop"
  install -Dm644 "$bundle/myarc.png" "$pkgdir/usr/share/icons/hicolor/256x256/apps/myarc.png"
  install -dm755 "$pkgdir/usr/share/licenses/myarc-bin"
  cp -a "$bundle/licenses/." "$pkgdir/usr/share/licenses/myarc-bin/"
}}
"""

srcinfo_lines = [
    'pkgbase = myarc-bin',
    f'\tpkgdesc = {pkgdesc}',
    f'\tpkgver = {version}',
    '\tpkgrel = 1',
    '\tepoch = 1',
    '\turl = https://github.com/bitbonsai/myarc',
    '\tarch = x86_64',
    '\tarch = aarch64',
    '\tlicense = GPL-3.0-only',
    '\tlicense = BSD-3-Clause',
]
srcinfo_lines.extend(f'\tdepends = {d}' for d in depends)
srcinfo_lines.extend(f'\toptdepends = {d}' for d in optdepends)
srcinfo_lines.extend([
    '\tprovides = myarc',
    '\tconflicts = myarc',
    '\toptions = !strip',
    '\toptions = !debug',
    f'\tsource_x86_64 = {x64_url}',
    f'\tsha256sums_x86_64 = {x64_sha}',
    f'\tsource_aarch64 = {arm_url}',
    f'\tsha256sums_aarch64 = {arm_sha}',
    '',
    'pkgname = myarc-bin',
    '',
])

out = Path(sys.argv[2])
(out / 'PKGBUILD').write_text(pkgbuild)
(out / '.SRCINFO').write_text('\n'.join(srcinfo_lines))
print(version)
PY
)

if [ "$DRY_RUN" = 1 ]; then
  echo "=== PKGBUILD ==="
  cat "$OUT_DIR/PKGBUILD"
  echo "=== .SRCINFO ==="
  cat "$OUT_DIR/.SRCINFO"
  echo "dry-run: skipping commit and push"
  exit 0
fi

if git -C "$OUT_DIR" diff --quiet && [ -z "$(git -C "$OUT_DIR" status --porcelain)" ]; then
  echo "AUR myarc-bin already at v$VERSION"
  exit 0
fi

git -C "$OUT_DIR" config user.name "bitbonsai"
git -C "$OUT_DIR" config user.email "44185+bitbonsai@users.noreply.github.com"
git -C "$OUT_DIR" add PKGBUILD .SRCINFO
git -C "$OUT_DIR" commit -m "Update myarc-bin to v$VERSION"
git -C "$OUT_DIR" push origin HEAD:master
echo "Pushed AUR myarc-bin v$VERSION"
