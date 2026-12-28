#!/bin/bash
# Package the release build as a signed, optionally notarized DMG outside the repository.
# Signs with a Developer ID or Apple Development identity when the keychain has one, then
# "myArc Local Signing", then ad-hoc. SIGN_ID overrides the choice.
# Strips local symbols from the main and framework binaries before signing.
# Builds the myarc CLI in release mode and bundles it as Contents/Helpers/myarc.
# It reports VERSION through MYARC_VERSION, so the approval card shows the
# release label. Bundles the myarc-sync helper the same way, as
# Contents/Helpers/myarc-sync.
# Signs inside out with the hardened runtime, a secure timestamp and Chromium's
# own entitlements from chrome/app (JIT for the renderer and GPU helpers).
# With a Developer ID and the notarytool keychain profile NOTARY_PROFILE, it
# notarizes and staples the app, then the DMG. NOTARIZE=0 skips that.
# Embeds Sparkle 2 (tools/fetch_sparkle.sh) for in-app updates, sets
# CFBundleVersion from VERSION so Sparkle can compare builds, and signs the
# DMG with the EdDSA key that generate_keys keeps in the login keychain under
# the account myarc-sparkle. tools/make_dmg.sh builds the styled DMG.
# Usage: tools/package_release.sh
#   env: APP_SRC=<built myArc.app> DATE=YYYY-MM-DD VERSION=<label> TAG=<release tag>
#        OUT=<output dir, default ~/.cache/myarc-m0/release/DATE>
#        NOTARIZE=0|1 NOTARY_PROFILE=<keychain profile, default myarc-notary>
#        ENTITLEMENTS=<dir with Chromium's entitlement plists>
#        CHROMIUM_SRC=<checkout>
#        ALLOW_STALE=1 (skip the stale build check)
# Prints the DMG path, size, SHA-256 and the site/release.json values.
set -euo pipefail

REPO=https://github.com/bitbonsai/myarc
ROOT=$(cd "$(dirname "$0")/.." && pwd)
APP_SRC=${APP_SRC:-$HOME/.cache/myarc-m0/chromium/src/out/MyarcRelease/myArc.app}
DATE=${DATE:-$(date +%F)}
VERSION=${VERSION:-${DATE//-/.}}
TAG=${TAG:-v$VERSION}
OUT=${OUT:-$HOME/.cache/myarc-m0/release/$DATE}
NAME="myArc-$VERSION-arm64.dmg"
# Sparkle compares CFBundleVersion monotonically. CalVer YYYY.MM.DD(.N) maps to
# YYYYMMDD.N; SemVer X.Y.Z maps to 20270000 + X*10000 + Y*100 + Z (e.g. 1.0.3 ->
# 20280003) so macOS users on 2026.12.x auto-update cleanly. site/download.py
# derives the appcast's sparkle:version with the same formula.
if [[ "$VERSION" =~ ^([0-9]{4})\.([0-9]{2})\.([0-9]{2})(\.([0-9]+))?$ ]]; then
  BUNDLE_VERSION="${BASH_REMATCH[1]}${BASH_REMATCH[2]}${BASH_REMATCH[3]}.${BASH_REMATCH[5]:-0}"
elif [[ "$VERSION" =~ ^([0-9]+)\.([0-9]+)\.([0-9]+)$ ]] && [ "${BASH_REMATCH[1]}" -lt 2000 ] && [ "${BASH_REMATCH[2]}" -lt 100 ] && [ "${BASH_REMATCH[3]}" -lt 100 ]; then
  BUNDLE_VERSION="$((20270000 + 10#${BASH_REMATCH[1]} * 10000 + 10#${BASH_REMATCH[2]} * 100 + 10#${BASH_REMATCH[3]}))"
else
  echo "VERSION must be SemVer X.Y.Z (e.g. 1.0.3) or CalVer YYYY.MM.DD(.N)" >&2; exit 1
fi
SPARKLE_PUBLIC_KEY=FmqrueFbhFEei7eqJscw8wxH3pJ8aVwf0lZYVgf1MnY=
SPARKLE_ACCOUNT=myarc-sparkle
ENTITLEMENTS=${ENTITLEMENTS:-$HOME/.cache/myarc-m0/chromium/src/chrome/app}
NOTARY_PROFILE=${NOTARY_PROFILE:-myarc-notary}
STAGE="$OUT/stage"
APP="$STAGE/myArc.app"

[ -d "$APP_SRC" ] || { echo "built app missing: $APP_SRC" >&2; exit 1; }
for plist in app helper-renderer helper-gpu; do
  [ -f "$ENTITLEMENTS/$plist-entitlements.plist" ] || { echo "entitlements missing: $ENTITLEMENTS/$plist-entitlements.plist" >&2; exit 1; }
done
case "$OUT" in "$ROOT"*) echo "OUT must be outside the repository" >&2; exit 1;; esac

CHROMIUM_SRC=${CHROMIUM_SRC:-$HOME/.cache/myarc-m0/chromium/src}
ARGS_GN=$(dirname "$APP_SRC")/args.gn
python3 "$ROOT/tools/check_args_gn.py" "$ARGS_GN" --release --version "$VERSION"

# Only package a checkout whose committed patches match the exported patches.
[ -d "$CHROMIUM_SRC" ] || { echo "Chromium checkout missing: $CHROMIUM_SRC" >&2; exit 1; }
HEAD_SHA="$(git -C "$CHROMIUM_SRC" rev-parse HEAD 2>/dev/null)" || { echo "Not a git checkout: $CHROMIUM_SRC" >&2; exit 1; }
MYARC_SHA="$(git -C "$CHROMIUM_SRC" rev-parse --verify myarc 2>/dev/null)" || { echo "Chromium checkout has no myarc branch: $CHROMIUM_SRC" >&2; exit 1; }
[ "$HEAD_SHA" = "$MYARC_SHA" ] || { echo "Chromium checkout HEAD ${HEAD_SHA} is not myarc branch ${MYARC_SHA}" >&2; exit 1; }
if [ -n "$(git -C "$CHROMIUM_SRC" status --porcelain --untracked-files=no)" ]; then
  echo "Chromium checkout has uncommitted tracked changes: $CHROMIUM_SRC" >&2
  exit 1
fi
python3 "$ROOT/tools/export_patches.py" --check --src "$CHROMIUM_SRC" >/dev/null

# A failed build leaves the previous app in place. Refuse a framework older than
# the Chromium checkout's last commit. ALLOW_STALE=1 skips this check.
if [ "${ALLOW_STALE:-0}" != 1 ] && git -C "$CHROMIUM_SRC" rev-parse -q --verify HEAD >/dev/null 2>&1; then
  FRAMEWORK=$(find "$APP_SRC/Contents/Frameworks" -maxdepth 4 -type f -name '* Framework' | head -1)
  BUILT=$(stat -f %m "$FRAMEWORK")
  HEAD_TIME=$(git -C "$CHROMIUM_SRC" log -1 --format=%ct)
  if [ "$BUILT" -lt "$HEAD_TIME" ]; then
    echo "built app is older than Chromium HEAD $(git -C "$CHROMIUM_SRC" log -1 --format=%h); did the build fail?" >&2
    exit 1
  fi
fi

mkdir -p "$OUT"
rm -rf "$STAGE"
mkdir -p "$STAGE"
ditto "$APP_SRC" "$APP"
SPARKLE=$("$ROOT/tools/fetch_sparkle.sh")
ditto "$SPARKLE/Sparkle.framework" "$APP/Contents/Frameworks/Sparkle.framework"
# Sparkle's MIT notice ships with the framework.
cp "$SPARKLE/LICENSE" "$APP/Contents/Frameworks/Sparkle.framework/Versions/B/Resources/LICENSE"
xattr -cr "$APP"

# The CLI and MCP server and the sync helper ship inside the bundle and get the
# app's signature.
MYARC_VERSION="$VERSION" cargo build --manifest-path "$ROOT/Cargo.toml" --release --locked -p myarc-cli -p myarc-sync --target aarch64-apple-darwin
CTL="$APP/Contents/Helpers/myarc"
mkdir -p "$APP/Contents/Helpers"
cp "$ROOT/target/aarch64-apple-darwin/release/myarc" "$CTL"
"$CTL" --help >/dev/null
case "$("$CTL" --version)" in "myarc $VERSION "*) ;; *) echo "myarc does not report $VERSION" >&2; exit 1;; esac
SYNC="$APP/Contents/Helpers/myarc-sync"
cp "$ROOT/target/aarch64-apple-darwin/release/myarc-sync" "$SYNC"
[ "$("$SYNC" --version)" = "myarc-sync $VERSION" ] || { echo "myarc-sync does not report $VERSION" >&2; exit 1; }

# The app menu shows this label above About. CFBundleShortVersionString
# stays Chromium's. Sparkle reads the feed, key and automatic checks from here.
PLIST="$APP/Contents/Info.plist"
set_plist() {
  /usr/libexec/PlistBuddy -c "Delete :$1" "$PLIST" 2>/dev/null || true
  /usr/libexec/PlistBuddy -c "Add :$1 $2 $3" "$PLIST"
}
set_plist MyarcVersion string "$VERSION"
set_plist CFBundleVersion string "$BUNDLE_VERSION"
set_plist LSMinimumSystemVersion string 15.0
set_plist SUFeedURL string https://myarc.dev/appcast.xml
set_plist SUPublicEDKey string "$SPARKLE_PUBLIC_KEY"
set_plist SUEnableAutomaticChecks bool true
echo "MyarcVersion: $(/usr/libexec/PlistBuddy -c 'Print :MyarcVersion' "$PLIST"), CFBundleVersion: $BUNDLE_VERSION"

# The bundle must not load anything from the build tree.
BIN="$APP/Contents/MacOS/myArc"
FRAMEWORK=$(find "$APP/Contents/Frameworks/myArc Framework.framework/Versions" -maxdepth 2 -type f -name 'myArc Framework' | head -1)
[ -n "$FRAMEWORK" ] || { echo "framework binary missing in $APP" >&2; exit 1; }
# symbol_level = 0 still leaves local symbols in the framework, about 230 MB of
# a 600 MB binary. strip -x drops them and keeps the exported ones. Sparkle and
# the myarc helpers ship as built. Signing below replaces the linker's signature.
strip -x "$BIN" "$FRAMEWORK"
if otool -XL "$BIN" "$FRAMEWORK" "$CTL" "$SYNC" | grep -E '/out/|/Users/' ; then
  echo "binary references the build tree" >&2; exit 1
fi
echo "otool: no build-tree references in $(basename "$BIN"), $(basename "$FRAMEWORK"), myarc or myarc-sync"
CTL_VER="$("$CTL" --version)"
case "$CTL_VER" in
  "myarc ${VERSION} "*) ;;
  *) echo "bundled CLI version mismatch: got '${CTL_VER}', expected 'myarc ${VERSION} ...'" >&2; exit 1 ;;
esac

# The Keychain pins Safe Storage access to the signer's Team ID when the cert
# has one, so an Apple Development cert keeps Always Allow across builds. A
# self-signed or ad-hoc signature gets pinned to each build's hash instead,
# and every new build asks for the password again.
if [ -z "${SIGN_ID:-}" ]; then
  IDS=$(security find-identity -v -p codesigning)
  SIGN_ID=$(sed -n 's/.*"\(Developer ID Application: [^"]*\)".*/\1/p' <<<"$IDS" | head -1)
  [ -n "$SIGN_ID" ] || SIGN_ID=$(sed -n 's/.*"\(Apple Development: [^"]*\)".*/\1/p' <<<"$IDS" | head -1)
  SIGN_ID=${SIGN_ID:-myArc Local Signing}
fi
security find-identity -p codesigning | grep -qF "\"$SIGN_ID\"" || SIGN_ID=-
echo "signing with: $SIGN_ID"

# Same parts and options as Chromium's chrome/installer/mac/signing/parts.py.
# Library validation needs a Team ID, and the JIT helpers can't have it.
TIMESTAMP=--timestamp
FULL=runtime,restrict,kill
case "$SIGN_ID" in
  "Developer ID Application: "*|"Apple Development: "*) FULL=$FULL,library;;
  *) TIMESTAMP=--timestamp=none;;
esac
JIT=runtime,restrict,kill
sign() { codesign --force "$TIMESTAMP" --sign "$SIGN_ID" "$@"; }
FW="$APP/Contents/Frameworks/myArc Framework.framework"
FWV=$(dirname "$FRAMEWORK")
for lib in "$FWV"/Libraries/*.dylib; do sign "$lib"; done
for tool in chrome_crashpad_handler app_mode_loader web_app_shortcut_copier; do
  if [ -e "$FWV/Helpers/$tool" ]; then sign --options "$FULL" "$FWV/Helpers/$tool"; fi
done
for helper in "$FWV"/Helpers/*.app; do
  case "$helper" in
    *Renderer\).app) sign --options "$JIT" --entitlements "$ENTITLEMENTS/helper-renderer-entitlements.plist" "$helper";;
    *GPU\).app) sign --options "$JIT" --entitlements "$ENTITLEMENTS/helper-gpu-entitlements.plist" "$helper";;
    *) sign --options "$FULL" "$helper";;
  esac
done
sign "$FW"
# Sparkle's helpers, as in Sparkle's own signing instructions. The downloader
# keeps its sandbox entitlements.
SP="$APP/Contents/Frameworks/Sparkle.framework/Versions/B"
sign --options runtime "$SP/XPCServices/Installer.xpc"
sign --options runtime --preserve-metadata=entitlements "$SP/XPCServices/Downloader.xpc"
sign --options runtime "$SP/Autoupdate"
sign --options runtime "$SP/Updater.app"
sign "$APP/Contents/Frameworks/Sparkle.framework"
sign --options "$FULL" "$CTL"
sign --options "$FULL" "$SYNC"
sign --options "$FULL" --entitlements "$ENTITLEMENTS/app-entitlements.plist" "$APP"
codesign --verify --deep --strict --verbose=2 "$APP"
codesign --verify --strict "$CTL"
codesign --verify --strict "$SYNC"
echo "myarc: $(codesign -dvv "$CTL" 2>&1 | sed -n 's/^Authority=//p' | head -1)"

# Notarize only with a Developer ID and a working keychain profile.
if [ -z "${NOTARIZE:-}" ]; then
  NOTARIZE=0
  case "$SIGN_ID" in "Developer ID Application: "*)
    xcrun notarytool history --keychain-profile "$NOTARY_PROFILE" >/dev/null 2>&1 && NOTARIZE=1;;
  esac
fi
notarize() {
  local out id
  out=$(xcrun notarytool submit "$1" --keychain-profile "$NOTARY_PROFILE" --wait --output-format plist || true)
  id=$(plutil -extract id raw -o - - <<<"$out" 2>/dev/null || true)
  [ -n "$id" ] || { echo "notarytool submit failed for $(basename "$1")" >&2; exit 1; }
  if [ "$(plutil -extract status raw -o - - <<<"$out")" != Accepted ]; then
    echo "notarization failed for $(basename "$1"), submission $id:" >&2
    xcrun notarytool log "$id" --keychain-profile "$NOTARY_PROFILE" >&2
    exit 1
  fi
  echo "notarized: $(basename "$1") ($id)"
}
if [ "$NOTARIZE" = 1 ]; then
  # The app gets its own ticket so it opens offline after leaving the DMG.
  ZIP="$OUT/notarize-app.zip"
  rm -f "$ZIP"
  ditto -c -k --keepParent "$APP" "$ZIP"
  notarize "$ZIP"
  rm "$ZIP"
  xcrun stapler staple "$APP"
  xcrun stapler validate "$APP"
else
  echo "notarization skipped"
fi

# The styled installer: background, icon layout and volume icon.
"$ROOT/tools/make_dmg.sh" "$STAGE" "$OUT/$NAME" >/dev/null
if [ "$NOTARIZE" = 1 ]; then
  sign "$OUT/$NAME"
  notarize "$OUT/$NAME"
  xcrun stapler staple "$OUT/$NAME"
  xcrun stapler validate "$OUT/$NAME"
  spctl -a -vvv -t install "$OUT/$NAME"
  spctl -a -vvv "$APP"
fi

# Sparkle installs an update only when this signature matches the DMG.
ED_SIGNATURE=$("$SPARKLE/bin/sign_update" --account "$SPARKLE_ACCOUNT" -p "$OUT/$NAME")
"$SPARKLE/bin/sign_update" --account "$SPARKLE_ACCOUNT" --verify "$OUT/$NAME" "$ED_SIGNATURE"
echo "ed_signature: $ED_SIGNATURE"

SIZE=$(stat -f %z "$OUT/$NAME")
SHA=$(shasum -a 256 "$OUT/$NAME" | cut -d' ' -f1)
echo "$SHA  $NAME" > "$OUT/$NAME.sha256"
echo "dmg: $OUT/$NAME"
echo "size: $SIZE"
echo "sha256: $SHA"
echo "bundle id: $(/usr/libexec/PlistBuddy -c 'Print :CFBundleIdentifier' "$APP/Contents/Info.plist")"
echo "profile dir: ~/Library/Application Support/$(/usr/libexec/PlistBuddy -c 'Print :CrProductDirName' "$APP/Contents/Info.plist")"
echo "site/release.json (set published after the upload):"
cat <<EOF
{
  "published": true,
  "version": "$VERSION",
  "date": "$DATE",
  "dmg_url": "$REPO/releases/download/$TAG/$NAME",
  "size_bytes": $SIZE,
  "sha256": "$SHA",
  "release_url": "$REPO/releases/tag/$TAG",
  "min_macos": "15",
  "proprietary_codecs": true,
  "ed_signature": "$ED_SIGNATURE"
}
EOF
