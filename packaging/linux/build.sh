#!/usr/bin/env bash
# Package an existing out/MyarcLinux. Never builds Chromium or publishes.
# Usage: VERSION=2026.11.30.4 BUILD_DIR=/path/to/out/MyarcLinux packaging/linux/build.sh
# MYARC_CLI and MYARC_SYNC optionally name helper binaries for helpers/.
# FORMATS=tar,deb,appimage (default tar,deb); AppImage needs APPIMAGETOOL=/path/to/appimagetool.
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
: "${VERSION:?Set VERSION=X.Y.Z or YYYY.MM.DD[.N]}"
[[ "$VERSION" =~ ^([0-9]{4}\.[0-9]{2}\.[0-9]{2}(\.[0-9]+)?|[0-9]+\.[0-9]+\.[0-9]+)$ ]] || { echo 'Invalid VERSION' >&2; exit 1; }
BUILD_DIR=$(realpath "${BUILD_DIR:-$ROOT/../../src/out/MyarcLinux}")
CHROMIUM_SRC=${CHROMIUM_SRC:-$(realpath "$BUILD_DIR/../..")}
TAG=${TAG:-v$VERSION}
[[ "$TAG" =~ ^[a-zA-Z0-9._-]+$ ]] || { echo 'Invalid TAG' >&2; exit 1; }
OUT=$(realpath -m "${OUT:-$HOME/.cache/myarc-linux-release/$TAG}")
python3 "$ROOT/tools/check_args_gn.py" "$BUILD_DIR/args.gn" --release --version "$VERSION"
# Do not stage inside any checkout or copy over the build input.
case "$OUT/" in "$ROOT/"*|"$CHROMIUM_SRC/"*) echo 'OUT must be outside the repositories' >&2; exit 1;; esac
FORMATS=${FORMATS:-tar,deb}
IFS=, read -ra formats <<< "$FORMATS"
for format in "${formats[@]}"; do
  case "$format" in tar) ;; deb) command -v ar >/dev/null;; appimage) : "${APPIMAGETOOL:?Set APPIMAGETOOL to a trusted appimagetool executable}"; test -x "$APPIMAGETOOL";; *) echo "Unknown format: $format" >&2; exit 1;; esac
done
command -v makepkg >/dev/null
command -v magick >/dev/null
mkdir -p "$OUT"
# Serialize packaging without touching the Chromium checkout.
exec 9>"$OUT/.lock"
flock 9
WORK=$(mktemp -d "$OUT/.stage.XXXXXX")
trap 'rm -rf "$WORK"' EXIT
ARCH="${ARCH:-x86_64}"
case "$ARCH" in
  x86_64|amd64) ARCH=x86_64; DEB_ARCH=amd64; ELF_RE='ELF 64-bit.*x86-64' ;;
  arm64|aarch64) ARCH=arm64; DEB_ARCH=arm64; ELF_RE='ELF 64-bit.*ARM aarch64' ;;
  *) echo "Unknown ARCH: $ARCH (expected x86_64 or arm64)" >&2; exit 1 ;;
esac
NAME=myArc-$VERSION-linux-$ARCH
BUNDLE="$WORK/$NAME"
mkdir -p "$BUNDLE/licenses"
# An allowlist avoids shipping profiles, test binaries, symbols and build logs.
for file in chrome chrome_crashpad_handler chrome_100_percent.pak chrome_200_percent.pak resources.pak icudtl.dat v8_context_snapshot.bin; do
  test -f "$BUILD_DIR/$file" || { echo "Missing runtime file: $file" >&2; exit 1; }
  cp -L "$BUILD_DIR/$file" "$BUNDLE/"
done
# Fail on a different architecture without launching the browser.
file "$BUNDLE/chrome" | grep -q "$ELF_RE" || { echo "Expected an $ARCH ELF browser" >&2; exit 1; }
for file in snapshot_blob.bin libEGL.so libGLESv2.so libvk_swiftshader.so libvulkan.so.1 vk_swiftshader_icd.json libqt5_shim.so libqt6_shim.so; do
  if test -f "$BUILD_DIR/$file"; then cp -L "$BUILD_DIR/$file" "$BUNDLE/"; fi
done
test -f "$BUILD_DIR/locales/en-US.pak"
cp -rL "$BUILD_DIR/locales" "$BUNDLE/"
install -m755 "$ROOT/packaging/linux/myarc" "$BUNDLE/myarc"
install -m644 "$ROOT/packaging/linux/myarc.desktop" "$BUNDLE/"
install -m644 "$ROOT/packaging/linux/myarc-little-arc.desktop" "$BUNDLE/"
magick "$ROOT/design/brand/assets/myarc-matte.png" -resize 256x256 "$BUNDLE/myarc.png"
BLOCKER_ZIP=$(ls "$ROOT"/browser/foundation/blocker/uBOLite_*.chromium.zip | head -n 1)
test -f "$BLOCKER_ZIP" || { echo 'Missing bundled blocker zip' >&2; exit 1; }
install -Dm644 "$BLOCKER_ZIP" "$BUNDLE/resources/ublock_origin_lite.zip"
cp "$ROOT/LICENSE" "$BUNDLE/licenses/myarc-LICENSE"
cp "$ROOT/ATTRIBUTION.md" "$BUNDLE/licenses/"
cp "$CHROMIUM_SRC/LICENSE" "$BUNDLE/licenses/Chromium-LICENSE"
cp "$ROOT/browser/evidence/dependency-licenses.json" "$BUNDLE/licenses/"
if test -f "${CREDITS_FILE:-$BUILD_DIR/credits.html}"; then
  cp "${CREDITS_FILE:-$BUILD_DIR/credits.html}" "$BUNDLE/licenses/credits.html"
else
  test "${ALLOW_MISSING_CREDITS:-0}" = 1 || { echo 'Missing Chromium credits.html. Set CREDITS_FILE, or ALLOW_MISSING_CREDITS=1 for local testing only.' >&2; exit 1; }
  echo 'WARNING: Chromium third-party credits missing; resolve license inventory before public distribution.' >&2
fi
# Usage: install_helper <variable name> <binary> <name in helpers/>
install_helper() {
  if command -v file >/dev/null 2>&1; then
    local info
    info="$(file -b "$2")"
    case "$ARCH" in
      x86_64) echo "$info" | grep -qi 'x86-64\|x86_64' || { echo "$1 arch mismatch for $ARCH: $info" >&2; exit 1; } ;;
      arm64)  echo "$info" | grep -qi 'aarch64\|arm64' || { echo "$1 arch mismatch for $ARCH: $info" >&2; exit 1; } ;;
    esac
  fi
  install -Dm755 "$2" "$BUNDLE/helpers/$3"
}
if test -n "${MYARC_CLI:-}"; then install_helper MYARC_CLI "$MYARC_CLI" myarc; fi
if test -n "${MYARC_SYNC:-}"; then install_helper MYARC_SYNC "$MYARC_SYNC" myarc-sync; fi
cat > "$BUNDLE/README.txt" <<EOF
myArc Linux $VERSION ($ARCH), tag $TAG
Run ./myarc, not chrome. Uses Chromium's sandbox; never add --no-sandbox.
Requires unprivileged user namespaces. No setuid sandbox helper is installed.
Tarball/AppImage require host GTK3, NSS, ALSA, CUPS, Mesa and X11/Wayland libraries.
AppImage is not a fully static bundle and needs FUSE or --appimage-extract-and-run.
No Linux automatic updater. Install each new release manually.
The browser launcher is myarc; CLI/MCP, if supplied, is helpers/myarc.
Device sync, if supplied, is helpers/myarc-sync; the browser runs it.
Linux parity, bundled ad blocking and distro compatibility are not verified.
Source: https://github.com/bitbonsai/myarc (GPL-3.0); see licenses/.
EOF
# Remove writable-by-everyone modes inherited from the local build.
chmod -R u=rwX,go=rX "$BUNDLE"
EPOCH=${SOURCE_DATE_EPOCH:-$(git -C "$ROOT" log -1 --format=%ct)}
TAR="$OUT/$NAME.tar.xz"
tar --sort=name --mtime="@$EPOCH" --owner=0 --group=0 --numeric-owner -cJf "$WORK/$NAME.tar.xz" -C "$WORK" "$NAME"
mv "$WORK/$NAME.tar.xz" "$TAR"
if [ "$ARCH" = x86_64 ]; then
  python3 "$ROOT/packaging/linux/generate-aur.py" "$TAR" "$VERSION" "$TAG" "$OUT/aur" --arch x86_64
elif [ "$ARCH" = arm64 ]; then
  python3 "$ROOT/packaging/linux/generate-aur.py" "$TAR" "$VERSION" "$TAG" "$OUT/aur-arm64" --arch arm64
fi
for format in "${formats[@]}"; do
  case "$format" in
    deb)
      DEB="$WORK/deb"
      mkdir -p "$DEB/opt/myarc" "$DEB/usr/bin" "$DEB/usr/share/applications" "$DEB/usr/share/icons/hicolor/256x256/apps" "$DEB/etc/apparmor.d" "$WORK/control"
      cp -a "$BUNDLE/." "$DEB/opt/myarc/"
      ln -s /opt/myarc/myarc "$DEB/usr/bin/myarc"
      cp "$BUNDLE/myarc.desktop" "$DEB/usr/share/applications/"
      cp "$BUNDLE/myarc-little-arc.desktop" "$DEB/usr/share/applications/"
      cp "$BUNDLE/myarc.png" "$DEB/usr/share/icons/hicolor/256x256/apps/"
      cat > "$DEB/etc/apparmor.d/myarc" <<'PROFILE'
abi <abi/4.0>,
include <tunables/global>
profile myarc /opt/myarc/chrome flags=(unconfined) {
  userns,
  include if exists <local/myarc>
}
PROFILE
      printf '/etc/apparmor.d/myarc\n' > "$WORK/control/conffiles"
      cat > "$WORK/control/postinst" <<'POSTINST'
#!/bin/sh
set -e
if [ "$1" = "configure" ] && command -v apparmor_parser >/dev/null 2>&1 && [ -f /etc/apparmor.d/myarc ]; then
  apparmor_parser -r /etc/apparmor.d/myarc || true
fi
POSTINST
      chmod 755 "$WORK/control/postinst"
      DEB_VERSION="$VERSION-1"
      if [[ "$VERSION" =~ ^([0-9]+)\.[0-9]+\.[0-9]+$ ]] && [ "${BASH_REMATCH[1]}" -lt 2000 ]; then
        DEB_VERSION="1:$VERSION-1"
      fi
      cat > "$WORK/control/control" <<EOF
Package: myarc-bin
Version: $DEB_VERSION
Architecture: $DEB_ARCH
Maintainer: bitbonsai <44185+bitbonsai@users.noreply.github.com>
Depends: libgtk-3-0, libnss3, libasound2t64 | libasound2 (>= 1.0.16), libcups2, libdrm2, libgbm1, libxkbcommon0, libxkbcommon-x11-0, libpango-1.0-0, libcairo2, libexpat1, libxcomposite1, libxdamage1, libxrandr2, libxfixes3, libxext6, libx11-6, libxcb1, libxshmfence1, libsecret-1-0, libharfbuzz0b, libfontconfig1, libdbus-1-3, libva2, xdg-utils
Recommends: xdg-desktop-portal
Provides: myarc
Conflicts: myarc
Section: web
Priority: optional
Homepage: https://github.com/bitbonsai/myarc
Description: myArc browser on Chromium (Linux Beta)
EOF
      printf '2.0\n' > "$WORK/debian-binary"
      tar --sort=name --mtime="@$EPOCH" --owner=0 --group=0 --numeric-owner -cJf "$WORK/control.tar.xz" -C "$WORK/control" .
      tar --sort=name --mtime="@$EPOCH" --owner=0 --group=0 --numeric-owner -cJf "$WORK/data.tar.xz" -C "$DEB" .
      (cd "$WORK"; ar crD myarc.deb debian-binary control.tar.xz data.tar.xz)
      mv "$WORK/myarc.deb" "$OUT/myArc-$VERSION-linux-$DEB_ARCH.deb"
      ;;
    appimage)
      APPDIR="$WORK/myArc.AppDir"
      mkdir -p "$APPDIR/opt/myarc"
      cp -a "$BUNDLE/." "$APPDIR/opt/myarc/"
      cp "$BUNDLE/myarc.png" "$APPDIR/myarc.png"
      sed 's@/usr/bin/myarc@myarc@g' "$BUNDLE/myarc.desktop" > "$APPDIR/myarc.desktop"
      # An AppImage installs nothing in /usr/bin, so a leftover path would start
      # a missing file or another installed myArc.
      if grep -n '/usr/bin/' "$APPDIR/myarc.desktop" >&2; then
        echo 'AppImage desktop entry still points at /usr/bin' >&2
        exit 1
      fi
      printf '#!/bin/sh\nHERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)\nexec "$HERE/opt/myarc/myarc" "$@"\n' > "$APPDIR/AppRun"
      chmod 755 "$APPDIR/AppRun"
      ARCH="$ARCH" "$APPIMAGETOOL" --appimage-extract-and-run "$APPDIR" "$OUT/$NAME.AppImage"
      ;;
  esac
done
(cd "$OUT"; sha256sum "$NAME.tar.xz" > "SHA256SUMS-$ARCH"; for asset in "myArc-$VERSION-linux-$DEB_ARCH.deb" "$NAME.AppImage"; do if test -f "$asset"; then sha256sum "$asset" >> "SHA256SUMS-$ARCH"; fi; done; if [ "$ARCH" = x86_64 ]; then cp "SHA256SUMS-$ARCH" SHA256SUMS; fi)
python3 - "$OUT" "$TAG" "$NAME" <<'PY'
import hashlib, json, pathlib, sys
out, tag, name = sys.argv[1:]
archive = pathlib.Path(out) / (name + '.tar.xz')
with archive.open('rb') as stream:
    digest = hashlib.file_digest(stream, 'sha256').hexdigest()
# Merge this object into site/release.json ONLY after upload and verification.
data = {'tarball_url': f'https://github.com/bitbonsai/myarc/releases/download/{tag}/{archive.name}', 'sha256': digest, 'aur_published': False}
(pathlib.Path(out) / 'linux-release.json').write_text(json.dumps({'linux': data}, indent=2) + '\n')
PY
printf 'Artifacts and AUR submission: %s\n' "$OUT"
