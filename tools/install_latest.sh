#!/bin/bash
# Replace /Applications/myArc.app with the latest packaged release build
# (not the raw dev build in out/MyarcRelease).
# Usage: tools/install_latest.sh
#   env: RELEASE_DIR=<dir of dated releases, default ~/.cache/myarc-m0/release>
#        DEST=<install path, default /Applications/myArc.app>
set -euo pipefail

RELEASE_DIR="${RELEASE_DIR:-$HOME/.cache/myarc-m0/release}"
DEST="${DEST:-/Applications/myArc.app}"
DEST_DIR="$(dirname "$DEST")"
DEST_NAME="$(basename "$DEST")"

[ -d "$RELEASE_DIR" ] || { echo "release directory missing: $RELEASE_DIR" >&2; exit 1; }

MOUNT_POINT=""
TMP_DST=""
OLD_DST=""
cleanup() {
  if [ -n "$MOUNT_POINT" ] && [ -d "$MOUNT_POINT" ]; then
    hdiutil detach "$MOUNT_POINT" -quiet 2>/dev/null || true
  fi
  if [ -n "$TMP_DST" ] && [ -e "$TMP_DST" ]; then
    rm -rf "$TMP_DST"
  fi
}
trap cleanup EXIT

# Pick the newest dated release directory that has a staged app or DMG.
SRC_APP=""
SRC_DESC=""
while IFS= read -r dir; do
  [ -d "$dir" ] || continue
  if [ -d "$dir/stage/myArc.app" ]; then
    SRC_APP="$dir/stage/myArc.app"
    SRC_DESC="$SRC_APP"
    break
  fi
  DMG=$(ls -t "$dir"/myArc-*-arm64.dmg 2>/dev/null | head -1 || true)
  if [ -n "$DMG" ]; then
    MOUNT_POINT=$(mktemp -d /tmp/myarc-install.XXXXXX)
    hdiutil attach -nobrowse -readonly -mountpoint "$MOUNT_POINT" "$DMG" >/dev/null
    if [ -d "$MOUNT_POINT/myArc.app" ]; then
      SRC_APP="$MOUNT_POINT/myArc.app"
      SRC_DESC="$DMG"
      break
    fi
    hdiutil detach "$MOUNT_POINT" -quiet 2>/dev/null || true
    MOUNT_POINT=""
  fi
done < <(find "$RELEASE_DIR" -mindepth 1 -maxdepth 1 -type d | sort -r)

[ -n "$SRC_APP" ] || { echo "no packaged release found in $RELEASE_DIR" >&2; exit 1; }

# Quit the installed browser if it is running before swapping the bundle.
if pgrep -f "^${DEST}/Contents/MacOS/myArc( |$)" >/dev/null 2>&1; then
  echo "quitting running myArc..."
  osascript -e 'tell application "myArc" to quit' >/dev/null 2>&1 || true
  for _ in $(seq 1 20); do
    pgrep -f "^${DEST}/Contents/MacOS/myArc( |$)" >/dev/null 2>&1 || break
    sleep 0.5
  done
  if pgrep -f "^${DEST}/Contents/MacOS/myArc( |$)" >/dev/null 2>&1; then
    echo "myArc is still running; quit it and re-run." >&2
    exit 1
  fi
fi

TMP_DST="${DEST_DIR}/.${DEST_NAME}.install.$$"
OLD_DST="${DEST_DIR}/.${DEST_NAME}.old.$$"

ditto "$SRC_APP" "$TMP_DST"
if [ -e "$DEST" ]; then
  mv "$DEST" "$OLD_DST"
fi
if ! mv "$TMP_DST" "$DEST"; then
  if [ -e "$OLD_DST" ]; then
    mv "$OLD_DST" "$DEST" || echo "failed to restore previous install from $OLD_DST" >&2
  fi
  exit 1
fi
TMP_DST=""
if [ -e "$OLD_DST" ]; then
  rm -rf "$OLD_DST"
fi

VERSION=$(/usr/libexec/PlistBuddy -c 'Print :MyarcVersion' "$DEST/Contents/Info.plist" 2>/dev/null || echo "unknown")
BUILD=$(/usr/libexec/PlistBuddy -c 'Print :CFBundleVersion' "$DEST/Contents/Info.plist" 2>/dev/null || echo "unknown")
echo "installed myArc $VERSION ($BUILD) -> $DEST"
echo "source: $SRC_DESC"
