#!/usr/bin/env bash
# Build an .rpm from a packaged myArc Linux tarball using podman + Fedora rpmbuild.
# Usage: VERSION=2026.12.02 ARCH=x86_64 TARBALL=/path/to/myArc-...tar.xz OUT=/path/to/out packaging/linux/build-rpm.sh
set -euo pipefail

: "${VERSION:?Set VERSION=YYYY.MM.DD[.N]}"
: "${TARBALL:?Set TARBALL=/path/to/myArc-VERSION-linux-ARCH.tar.xz}"
ARCH="${ARCH:-x86_64}"
OUT="${OUT:-$(dirname "$TARBALL")}"
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
RPM_ARCH="$ARCH"
[[ "$ARCH" == "arm64" ]] && RPM_ARCH="aarch64"

TARBALL=$(realpath "$TARBALL")
OUT=$(realpath -m "$OUT")
mkdir -p "$OUT"

WORK=$(mktemp -d "${TMPDIR:-/tmp}/myarc-rpm.XXXXXX")
trap 'rm -rf "$WORK"' EXIT

cp "$TARBALL" "$WORK/myArc.tar.xz"
cp "$ROOT/packaging/linux/myarc.desktop" "$WORK/myarc.desktop"
cp "$ROOT/packaging/linux/myarc-little-arc.desktop" "$WORK/myarc-little-arc.desktop"

RPM_EPOCH_LINE=""
if [[ "$VERSION" =~ ^([0-9]+)\.[0-9]+\.[0-9]+$ ]] && [ "${BASH_REMATCH[1]}" -lt 2000 ]; then
  RPM_EPOCH_LINE="Epoch:          1"
fi
cat > "$WORK/myarc.spec" <<EOF
%global debug_package %{nil}
%global __brp_strip %{nil}
%global __brp_strip_static_archive %{nil}
%global __brp_strip_comment_note %{nil}
%global _build_id_links none

Name:           myarc
${RPM_EPOCH_LINE}
Version:        ${VERSION}
Release:        1
Summary:        Arc-style open-source browser on Chromium
License:        GPL-3.0-only
URL:            https://myarc.dev/

Requires:       gtk3
Requires:       nss
Requires:       alsa-lib
Requires:       cups-libs
Requires:       mesa-libgbm
Requires:       libxkbcommon-x11
Requires:       libsecret
Requires:       libXcomposite
Requires:       libXdamage
Requires:       libXrandr
Requires:       libXfixes
Requires:       libxshmfence
Requires:       libva

AutoReqProv:    no

%description
myArc brings Arc's sidebar-first workflow (Spaces, Profiles, Command Bar,
Peek, Split View, Little Arc, Boosts, and built-in RSS) to an open-source
Chromium build with ungoogled-chromium privacy patches and uBlock Origin Lite.

%install
rm -rf %{buildroot}
mkdir -p %{buildroot}/opt/myarc
mkdir -p %{buildroot}/usr/bin
mkdir -p %{buildroot}/usr/share/applications
mkdir -p %{buildroot}/usr/share/icons/hicolor/256x256/apps
tar -xf /work/myArc.tar.xz --strip-components=1 -C %{buildroot}/opt/myarc
ln -s /opt/myarc/myarc %{buildroot}/usr/bin/myarc
install -m 644 /work/myarc.desktop %{buildroot}/usr/share/applications/myarc.desktop
install -m 644 /work/myarc-little-arc.desktop %{buildroot}/usr/share/applications/myarc-little-arc.desktop
if [ -f %{buildroot}/opt/myarc/share/icons/hicolor/256x256/apps/myarc.png ]; then
  install -m 644 %{buildroot}/opt/myarc/share/icons/hicolor/256x256/apps/myarc.png %{buildroot}/usr/share/icons/hicolor/256x256/apps/myarc.png
elif [ -f %{buildroot}/opt/myarc/product_logo_256.png ]; then
  install -m 644 %{buildroot}/opt/myarc/product_logo_256.png %{buildroot}/usr/share/icons/hicolor/256x256/apps/myarc.png
fi

%files
/opt/myarc
/usr/bin/myarc
/usr/share/applications/myarc.desktop
/usr/share/applications/myarc-little-arc.desktop
/usr/share/icons/hicolor/256x256/apps/
EOF

RUNTIME="${CONTAINER_RUNTIME:-$(command -v podman || command -v docker)}"
"$RUNTIME" run --rm \
  -v "$WORK:/work:Z" \
  -v "$OUT:/out:Z" \
  fedora:42 \
  bash -c "
    set -euo pipefail
    dnf install -y -q rpm-build tar xz
    mkdir -p /root/rpmbuild/{BUILD,RPMS,SOURCES,SPECS,SRPMS}
    rpmbuild -bb --target ${RPM_ARCH}-linux /work/myarc.spec
    cp -f /root/rpmbuild/RPMS/${RPM_ARCH}/myarc-${VERSION}-1.${RPM_ARCH}.rpm /out/myArc-${VERSION}-linux-${RPM_ARCH}.rpm
  "

ls -lh "$OUT/myArc-${VERSION}-linux-${RPM_ARCH}.rpm"
