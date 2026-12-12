#!/bin/bash
# Launch the local MyarcRelease build (or a specific packaged release version)
# with its own isolated profile directory so it runs side by side with
# production /Applications/myArc.app without colliding on user data or
# Chromium's ProcessSingleton lock.
#
# Usage:
#   tools/run_dev.sh [extra chrome args...]
#   VERSION=2026.12.10.3 tools/run_dev.sh [extra chrome args...]
set -euo pipefail

VERSION="${VERSION:-}"
VERSION="${VERSION#v}"

if [ -n "$VERSION" ]; then
  if [[ ! "$VERSION" =~ ^[0-9]{4}\.[0-9]{2}\.[0-9]{2}(\.[0-9]+)?$ ]]; then
    echo "Invalid VERSION '$VERSION' (expected YYYY.MM.DD or YYYY.MM.DD.N)" >&2
    exit 1
  fi
  RELEASE_DIR="${RELEASE_DIR:-$HOME/.cache/myarc-m0/release}"
  SANDBOX_CACHE="${SANDBOX_CACHE:-$HOME/.cache/myarc-m0/sandbox}"
  APP="$SANDBOX_CACHE/myArc-$VERSION.app"
  DEV_PROFILE="${DEV_PROFILE:-$HOME/Library/Application Support/myArc Sandbox $VERSION}"

  if [ ! -d "$APP" ]; then
    mkdir -p "$SANDBOX_CACHE"
    DMG="$(find "$RELEASE_DIR" -maxdepth 2 -type f -name "myArc-$VERSION-arm64.dmg" 2>/dev/null | head -1 || true)"
    TMP_DMG=""
    if [ -z "$DMG" ]; then
      echo "v$VERSION not cached locally; downloading from GitHub Releases..."
      TMP_DMG="$SANDBOX_CACHE/myArc-$VERSION-arm64.dmg"
      gh release download "v$VERSION" --repo bitbonsai/myarc --pattern "myArc-$VERSION-arm64.dmg" --output "$TMP_DMG" --clobber
      DMG="$TMP_DMG"
    fi

    MOUNT_POINT="$(mktemp -d /tmp/myarc-sandbox.XXXXXX)"
    cleanup() {
      hdiutil detach "$MOUNT_POINT" -quiet 2>/dev/null || true
      rm -rf "$MOUNT_POINT"
      [ -n "$TMP_DMG" ] && rm -f "$TMP_DMG"
    }
    trap cleanup EXIT

    hdiutil attach -nobrowse -readonly -mountpoint "$MOUNT_POINT" "$DMG" >/dev/null
    [ -d "$MOUNT_POINT/myArc.app" ] || { echo "myArc.app missing in $DMG" >&2; exit 1; }
    ditto "$MOUNT_POINT/myArc.app" "$APP"
    cleanup
    trap - EXIT
  fi
else
  APP="${APP:-$HOME/.cache/myarc-m0/chromium/src/out/MyarcRelease/myArc.app}"
  DEV_PROFILE="${DEV_PROFILE:-$HOME/Library/Application Support/myArc Dev}"
  if [ ! -d "$APP" ]; then
    echo "missing local build: $APP" >&2
    exit 1
  fi
fi

mkdir -p "$DEV_PROFILE"

# Launch in background (-g) as a separate instance (-n) with its own data dir.
exec /usr/bin/lockf -k /tmp/myarc-build.lock \
  open -g -n -a "$APP" --args \
  --user-data-dir="$DEV_PROFILE" \
  --no-first-run \
  --no-default-browser-check \
  --myarc-visual-parity \
  --myarc-workspace-sidebar \
  "$@"
