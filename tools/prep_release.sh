#!/usr/bin/env bash
# Read-only release readiness report and ETA estimator for macOS and Linux.
# Usage: tools/prep_release.sh [VERSION]
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"

BB8_HOST="${BB8_HOST:-bb8}"
CHROMIUM_SRC="${CHROMIUM_SRC:-$HOME/.cache/myarc-m0/chromium/src}"
DEPOT_TOOLS="${DEPOT_TOOLS:-$HOME/.cache/myarc-m0/depot_tools}"

LAST_VERSION="$(python3 -c 'import json; print(json.load(open("site/release.json"))["version"])')"
LAST_TAG="v$LAST_VERSION"
CHANGELOG_VERSION="$(awk '/^## v[0-9]{4}\.[0-9]{2}\.[0-9]{2}/ { sub(/^v/, "", $2); print $2; exit }' site/changelog.md)"
TODAY_VERSION="$(date +%Y.%m.%d)"

if [ -n "${1:-}" ]; then
  NEXT_VERSION="${1#v}"
elif [ "$CHANGELOG_VERSION" != "$LAST_VERSION" ]; then
  NEXT_VERSION="$CHANGELOG_VERSION"
elif [[ "$LAST_VERSION" == "$TODAY_VERSION" ]]; then
  NEXT_VERSION="${TODAY_VERSION}.1"
elif [[ "$LAST_VERSION" == "${TODAY_VERSION}."* ]]; then
  suffix="${LAST_VERSION##*.}"
  NEXT_VERSION="${TODAY_VERSION}.$((suffix + 1))"
else
  NEXT_VERSION="$TODAY_VERSION"
fi

echo "=== myArc release prep ==="
echo "Last shipped:      ${LAST_TAG}"
echo "Changelog top:     v${CHANGELOG_VERSION}"
echo "Suggested next:    v${NEXT_VERSION}"
echo

# 1. Git status & commits since last tag
BRANCH="$(git rev-parse --abbrev-ref HEAD)"
DIRTY="$(git status --porcelain | wc -l | tr -d ' ')"
echo "Git:               branch=${BRANCH}, uncommitted=${DIRTY}"
if git rev-parse -q --verify "$LAST_TAG" >/dev/null 2>&1; then
  COMMIT_COUNT="$(git rev-list --count "${LAST_TAG}..HEAD")"
  echo "Commits since ${LAST_TAG}: ${COMMIT_COUNT}"
  if [ "$COMMIT_COUNT" -gt 0 ]; then
    git log "${LAST_TAG}..HEAD" --oneline | head -n 10 | sed 's/^/  - /'
    [ "$COMMIT_COUNT" -gt 10 ] && echo "  ... and $((COMMIT_COUNT - 10)) more"
  fi
fi
echo

# 2. Changelog readiness
if grep -q "^## v${NEXT_VERSION} " site/changelog.md; then
  echo "Changelog:         READY (v${NEXT_VERSION} entry present)"
else
  echo "Changelog:         MISSING (add \`## v${NEXT_VERSION} ($(date +%F))\` to site/changelog.md)"
fi

# 3. macOS build dry-run & ETA
MAC_MIN=0
MAC_MAX=0
if [ -d "$CHROMIUM_SRC/out/MyarcRelease" ]; then
  export PATH="$DEPOT_TOOLS:$PATH"
  MAC_DRY="$(cd "$CHROMIUM_SRC" && autoninja -n -C out/MyarcRelease chrome 2>&1 || true)"
  if echo "$MAC_DRY" | grep -q "no work to do"; then
    MAC_STEPS=0
    MAC_MIN=3; MAC_MAX=5
    echo "macOS build:       up to date (0 steps) -> ETA ~${MAC_MIN}-${MAC_MAX} min (package + notarize)"
  else
    MAC_STEPS="$(echo "$MAC_DRY" | grep -cE '^\[[0-9]+/[0-9]+\]' || true)"
    if [ "$MAC_STEPS" -le 5 ]; then
      MAC_MIN=5; MAC_MAX=9
    elif [ "$MAC_STEPS" -le 30 ]; then
      MAC_MIN=8; MAC_MAX=15
    else
      MAC_MIN=20; MAC_MAX=45
    fi
    echo "macOS build:       ~${MAC_STEPS} pending step(s) -> ETA ~${MAC_MIN}-${MAC_MAX} min (build + notarize)"
  fi
else
  echo "macOS build:       out/MyarcRelease missing"
fi

# 4. Linux (bb8) dry-run & ETA
LIN_MIN=0
LIN_MAX=0
if BB8_INFO="$(ssh -o ConnectTimeout=5 -o BatchMode=yes "$BB8_HOST" '
  export PATH="$HOME/myarc-linux/depot_tools:$PATH"
  cd "$HOME/myarc-linux/myarc"
  git fetch -q origin main || true
  behind=$(git rev-list --count HEAD..origin/main 2>/dev/null || echo "?")
  cd "$HOME/myarc-linux/src"
  x64=$(autoninja -n -C out/MyarcLinux chrome 2>&1 | grep -cE "^\[[0-9]+/[0-9]+\]" || true)
  arm=$(autoninja -n -C out/MyarcLinuxArm64 chrome 2>&1 | grep -cE "^\[[0-9]+/[0-9]+\]" || true)
  echo "$behind $x64 $arm"
' 2>/dev/null)"; then
  read -r BB8_BEHIND X64_STEPS ARM_STEPS <<< "$BB8_INFO"
  TOTAL_LIN=$((X64_STEPS + ARM_STEPS))
  if [ "$BB8_BEHIND" = "0" ] && [ "$TOTAL_LIN" -eq 0 ]; then
    LIN_MIN=4; LIN_MAX=6
    echo "Linux (${BB8_HOST}):       synced, 0 build steps -> ETA ~${LIN_MIN}-${LIN_MAX} min (package + upload)"
  elif [ "$TOTAL_LIN" -le 40 ]; then
    LIN_MIN=8; LIN_MAX=14
    echo "Linux (${BB8_HOST}):       ${BB8_BEHIND} commit(s) behind, ~${X64_STEPS} x64 + ${ARM_STEPS} arm64 steps -> ETA ~${LIN_MIN}-${LIN_MAX} min"
  else
    LIN_MIN=20; LIN_MAX=45
    echo "Linux (${BB8_HOST}):       ${BB8_BEHIND} commit(s) behind, ~${X64_STEPS} x64 + ${ARM_STEPS} arm64 steps -> ETA ~${LIN_MIN}-${LIN_MAX} min"
  fi
else
  echo "Linux (${BB8_HOST}):       unreachable (SSH timed out or offline)"
fi

echo
echo "Total ETA (both):  ~$((MAC_MIN + LIN_MIN))-$((MAC_MAX + LIN_MAX)) min"
echo
echo "When ready:"
echo "  just release mac ${NEXT_VERSION}"
echo "  just release linux ${NEXT_VERSION}"
echo "  just release both ${NEXT_VERSION}"
