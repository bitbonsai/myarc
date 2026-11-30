#!/bin/bash
# Build the styled installer DMG from a folder that holds myArc.app.
# Usage: tools/make_dmg.sh <folder with myArc.app> <out.dmg>
#
# Creates a read-write HFS+ image of the folder, mounts it without Finder
# (-nobrowse, at a private mount point), then adds the Applications link, the
# Retina background (tools/dmg/background.png and @2x, joined by tiffutil into
# .background/bg.tiff), the volume icon (.VolumeIcon.icns from the app icon,
# with the volume root's custom-icon Finder flag) and the .DS_Store from
# tools/make_dmg_layout.py. Then it detaches and converts to compressed ULFO.
# No Finder window opens at any step. Regenerate the background with
# tools/make_dmg_background.py.
set -euo pipefail

ROOT=$(cd "$(dirname "$0")/.." && pwd)
SRC=${1:?usage: make_dmg.sh <folder with myArc.app> <out.dmg>}
DMG=${2:?usage: make_dmg.sh <folder with myArc.app> <out.dmg>}
ICON="$ROOT/browser/foundation/release/app.icns"
[ -d "$SRC/myArc.app" ] || { echo "myArc.app missing in $SRC" >&2; exit 1; }

WORK=$(mktemp -d /tmp/myarc-dmg.XXXXXX)
MNT="$WORK/mnt"
RW="$WORK/rw.dmg"
cleanup() {
  if [ -d "$MNT" ] && mount | grep -qF " on $MNT "; then
    hdiutil detach -quiet "$MNT" || hdiutil detach -quiet -force "$MNT" || true
  fi
  rm -rf "$WORK"
}
trap cleanup EXIT

# Room for the source plus the background, icon and HFS+ overhead. Free space
# compresses away in ULFO.
MB=$(( $(du -sm "$SRC" | cut -f1) * 11 / 10 + 32 ))
hdiutil create -quiet -fs HFS+ -volname myArc -srcfolder "$SRC" -format UDRW -size "${MB}m" "$RW"
mkdir "$MNT"
hdiutil attach -quiet -nobrowse -noautoopen -noverify -readwrite -mountpoint "$MNT" "$RW"

ln -s /Applications "$MNT/Applications"
mkdir "$MNT/.background"
tiffutil -cathidpicheck "$ROOT/tools/dmg/background.png" "$ROOT/tools/dmg/background@2x.png" \
  -out "$MNT/.background/bg.tiff" 2>/dev/null
cp "$ICON" "$MNT/.VolumeIcon.icns"
python3 "$ROOT/tools/make_dmg_layout.py" "$MNT" >/dev/null

# Finder info is 32 bytes; byte 8 bit 0x04 is kHasCustomIcon on the root,
# and 0x40 (kIsInvisible) hides the background folder and the icon file
# alongside their leading dots.
xattr -wx com.apple.FinderInfo 0000000000000000040000000000000000000000000000000000000000000000 "$MNT"
xattr -wx com.apple.FinderInfo 0000000000000000400000000000000000000000000000000000000000000000 "$MNT/.background"
xattr -wx com.apple.FinderInfo 0000000000000000400000000000000000000000000000000000000000000000 "$MNT/.VolumeIcon.icns"
rm -rf "$MNT/.fseventsd" "$MNT/.Trashes"

hdiutil detach -quiet "$MNT"
rm -f "$DMG"
hdiutil convert -quiet "$RW" -format ULFO -o "$DMG"
echo "$DMG"
