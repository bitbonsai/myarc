#!/usr/bin/env bash
# Cut a myArc release for mac, linux, or both.
# Usage: tools/release.sh [mac|linux|both] [VERSION]
#   VERSION defaults to the first `## v...` entry in site/changelog.md.
#   Env:
#     DRY_RUN=1      Print what would run without building, committing, or publishing.
#     SKIP_BUILD=1   Skip Chromium autoninja builds and package existing outputs.
#     ALLOW_STALE=1  Pass through to tools/package_release.sh.
#     NOTARIZE=0|1   Pass through to tools/package_release.sh (default: 1).
#     BB8_HOST=bb8   SSH host for Linux builds/packaging.
#     REUPLOAD_DMG=1 Allow overwriting an existing macOS release DMG and update Homebrew cask.
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"

TARGET="${1:-both}"
VERSION="${2:-}"
DRY_RUN="${DRY_RUN:-0}"
SKIP_BUILD="${SKIP_BUILD:-0}"
BB8_HOST="${BB8_HOST:-bb8}"
PYTHON="$ROOT/.venv/bin/python"
[ -x "$PYTHON" ] || PYTHON="python3"

case "$TARGET" in
  mac|linux|both) ;;
  *)
    echo "Usage: $0 [mac|linux|both] [VERSION]" >&2
    exit 1
    ;;
esac

if [ -z "$VERSION" ]; then
  VERSION="$(awk '/^## v[0-9]+\.[0-9]+\.[0-9]+/ { sub(/^v/, "", $2); print $2; exit }' site/changelog.md)"
  if [ -z "$VERSION" ]; then
    echo "Could not infer VERSION from site/changelog.md; pass VERSION explicitly." >&2
    exit 1
  fi
fi
VERSION="${VERSION#v}"

if [[ ! "$VERSION" =~ ^([0-9]{4}\.[0-9]{2}\.[0-9]{2}(\.[0-9]+)?|[0-9]+\.[0-9]+\.[0-9]+)$ ]]; then
  echo "Invalid VERSION '$VERSION' (expected SemVer X.Y.Z or CalVer YYYY.MM.DD(.N))" >&2
  exit 1
fi

TAG="v$VERSION"
DATE="$(date +%F)"

if ! grep -q "^## ${TAG} " site/changelog.md; then
  echo "site/changelog.md is missing an entry for ${TAG}. Add it first." >&2
  exit 1
fi

echo "==> Release plan: target=${TARGET} version=${VERSION} tag=${TAG} (DRY_RUN=${DRY_RUN}, SKIP_BUILD=${SKIP_BUILD})"

if [ "$DRY_RUN" = "1" ]; then
  echo "[dry-run] Would run target=${TARGET} for ${TAG}."
  exit 0
fi

site_check_and_commit() {
  local msg="$1"
  "$PYTHON" site/build.py
  "$PYTHON" -m unittest discover -s site -p '*_test.py'
  node --test site/gallery.test.mjs
  "$PYTHON" site/check.py
  "$PYTHON" site/check_seo.py
  python3 tools/check_docs.py
  git add site/release.json site/index.html site/sitemap.xml
  if ! git diff --cached --quiet -- site/release.json site/index.html site/sitemap.xml; then
    git commit -m "$msg" -- site/release.json site/index.html site/sitemap.xml
    git push origin main
  fi
}

fail() {
  echo "$*" >&2
  exit 1
}

verify_chromium_checkout() {
  local src="$1" version="$2" stamp="$3"
  shift 3
  [ -d "$src" ] || fail "Chromium checkout missing: $src"
  local head myarc_head args_file
  head="$(git -C "$src" rev-parse HEAD 2>/dev/null)" || fail "Not a git checkout: $src"
  myarc_head="$(git -C "$src" rev-parse --verify myarc 2>/dev/null)" || fail "Chromium checkout has no myarc branch: $src"
  [ "$head" = "$myarc_head" ] || fail "Chromium checkout HEAD ${head} is not myarc branch ${myarc_head}"
  if [ -n "$(git -C "$src" status --porcelain --untracked-files=no)" ]; then
    fail "Chromium checkout has uncommitted tracked changes: $src"
  fi
  python3 "$ROOT/tools/export_patches.py" --check --src "$src"
  local check_args=(--release --version "$version")
  if [ "$stamp" = 1 ]; then
    check_args+=(--stamp-version "$version")
  fi
  for args_file in "$@"; do
    python3 "$ROOT/tools/check_args_gn.py" "$args_file" "${check_args[@]}"
  done
}

cut_mac() {
  echo "==> [mac] Building and packaging ${TAG}..."

  local release_exists=0
  if gh release view "$TAG" --repo bitbonsai/myarc >/dev/null 2>&1; then
    release_exists=1
    if [ "${REUPLOAD_DMG:-0}" != 1 ]; then
      fail "GitHub release ${TAG} already exists. Refusing to overwrite its published DMG without updating the Homebrew cask. Bump VERSION, or set REUPLOAD_DMG=1 to overwrite it and update the cask."
    fi
  fi

  local chromium_src="${CHROMIUM_SRC:-$HOME/.cache/myarc-m0/chromium/src}"
  local stamp_args=1
  if [ "$SKIP_BUILD" = 1 ]; then
    stamp_args=0
  fi
  verify_chromium_checkout "$chromium_src" "$VERSION" "$stamp_args" \
    "$chromium_src/out/MyarcRelease/args.gn"

  if [ "$SKIP_BUILD" != "1" ]; then
    /usr/bin/lockf -k /tmp/myarc-build.lock sh -c '
      export PATH="$HOME/.cache/myarc-m0/depot_tools:$PATH"
      cd "$1"
      autoninja -C out/MyarcRelease chrome
    ' sh "$chromium_src"
  fi

  local out_dir="$HOME/.cache/myarc-m0/release/$DATE"
  local pkg_log
  pkg_log="$(mktemp /tmp/myarc-pkg.XXXXXX)"
  trap 'rm -f "$pkg_log"' RETURN

  VERSION="$VERSION" TAG="$TAG" DATE="$DATE" OUT="$out_dir" \
    CHROMIUM_SRC="$chromium_src" \
    APP_SRC="${APP_SRC:-$chromium_src/out/MyarcRelease/myArc.app}" \
    ALLOW_STALE="${ALLOW_STALE:-0}" NOTARIZE="${NOTARIZE:-1}" \
    bash "$ROOT/tools/package_release.sh" | tee "$pkg_log"

  local dmg_path="$out_dir/myArc-$VERSION-arm64.dmg"
  [ -f "$dmg_path" ] || { echo "Missing packaged DMG: $dmg_path" >&2; exit 1; }

  local size_bytes sha256 ed_sig
  size_bytes="$(stat -f%z "$dmg_path")"
  sha256="$(shasum -a 256 "$dmg_path" | awk '{print $1}')"
  ed_sig="$(awk -F'"' '/"ed_signature"/ {print $4; exit}' "$pkg_log" || true)"

  "$PYTHON" - "$ROOT/site/release.json" "$VERSION" "$DATE" "$TAG" "$size_bytes" "$sha256" "$ed_sig" <<'PY'
import json, sys
path, version, date_str, tag, size_bytes, sha256, ed_sig = sys.argv[1:]
with open(path) as f:
    data = json.load(f)
data["published"] = True
data["version"] = version
data["date"] = date_str
data["dmg_url"] = f"https://github.com/bitbonsai/myarc/releases/download/{tag}/myArc-{version}-arm64.dmg"
data["size_bytes"] = int(size_bytes)
data["sha256"] = sha256
data["release_url"] = f"https://github.com/bitbonsai/myarc/releases/tag/{tag}"
if ed_sig:
    data["ed_signature"] = ed_sig
with open(path, "w") as f:
    json.dump(data, f, indent=2)
    f.write("\n")
PY

  # Push site/release.json to main BEFORE creating the GitHub release so the Homebrew workflow reads it.
  site_check_and_commit "Release ${TAG}"

  local notes
  notes="$(awk -v tag="$TAG" '
    $0 ~ "^## " tag " " { found=1; next }
    found && /^## / { exit }
    found { print }
  ' site/changelog.md | sed '/./,$!d')"

  if [ "$release_exists" = 1 ]; then
    echo "==> [mac] Release ${TAG} already exists; uploading DMG with --clobber and updating the Homebrew cask..."
    gh release upload "$TAG" "$dmg_path" --repo bitbonsai/myarc --clobber
    bash "$ROOT/tools/update_homebrew_cask.sh"
  else
    echo "==> [mac] Creating GitHub release ${TAG}..."
    gh release create "$TAG" "$dmg_path" \
      --repo bitbonsai/myarc \
      --target main \
      --title "myArc ${TAG}" \
      --notes "$notes"
  fi

  "$PYTHON" site/publish.py
  echo "==> [mac] Released ${TAG} cleanly."
}

cut_linux() {
  echo "==> [linux] Building and packaging ${TAG} on ${BB8_HOST}..."
  if ! gh release view "$TAG" --repo bitbonsai/myarc >/dev/null 2>&1; then
    echo "GitHub release ${TAG} does not exist yet. Cut mac first (or use \`just release both ${VERSION}\`)." >&2
    exit 1
  fi

  local hashes_json
  hashes_json="$(ssh "$BB8_HOST" "bash -s" -- "$VERSION" "$TAG" "$SKIP_BUILD" <<'REMOTE'
set -euo pipefail
VERSION="$1"
TAG="$2"
SKIP_BUILD="$3"

export PATH="$HOME/myarc-linux/depot_tools:$HOME/.cargo/bin:$PATH"
REPO="$HOME/myarc-linux/myarc"
SRC="$HOME/myarc-linux/src"
OUT="$HOME/.cache/myarc-linux-release/$TAG"

cd "$REPO"
if [ -n "$(git status --porcelain)" ]; then
  echo "myarc checkout has uncommitted changes: $REPO" >&2
  exit 1
fi
git fetch --force origin "refs/tags/$TAG:refs/tags/$TAG" >&2
RELEASE_SHA="$(git rev-parse --verify "$TAG^{commit}")"
echo "==> [linux] Pinned myarc checkout to ${TAG} (${RELEASE_SHA})" >&2
git checkout --detach "$RELEASE_SHA" >&2

[ -d "$SRC" ] || { echo "Chromium checkout missing: $SRC" >&2; exit 1; }
HEAD_SHA="$(git -C "$SRC" rev-parse HEAD 2>/dev/null)" || { echo "Not a git checkout: $SRC" >&2; exit 1; }
MYARC_SHA="$(git -C "$SRC" rev-parse --verify myarc 2>/dev/null)" || { echo "Chromium checkout has no myarc branch: $SRC" >&2; exit 1; }
if [ "$HEAD_SHA" != "$MYARC_SHA" ]; then
  echo "Chromium checkout HEAD ${HEAD_SHA} is not myarc branch ${MYARC_SHA}" >&2
  exit 1
fi
if [ -n "$(git -C "$SRC" status --porcelain --untracked-files=no)" ]; then
  echo "Chromium checkout has uncommitted tracked changes: $SRC" >&2
  exit 1
fi
SRC_MYARC="$(readlink -f "$SRC/myarc")" || { echo "Cannot resolve $SRC/myarc" >&2; exit 1; }
REPO_MYARC="$(readlink -f "$REPO/browser/foundation")" || { echo "Cannot resolve $REPO/browser/foundation" >&2; exit 1; }
if [ "$SRC_MYARC" != "$REPO_MYARC" ]; then
  echo "$SRC/myarc points to ${SRC_MYARC}, expected ${REPO_MYARC}" >&2
  exit 1
fi
python3 "$REPO/tools/export_patches.py" --check --src "$SRC" >&2
args_flags=(--release --version "$VERSION")
if [ "$SKIP_BUILD" != "1" ]; then
  args_flags+=(--stamp-version "$VERSION")
fi
for outdir in out/MyarcLinux out/MyarcLinuxArm64; do
  python3 "$REPO/tools/check_args_gn.py" "$SRC/$outdir/args.gn" "${args_flags[@]}" >&2
done

if [ "$SKIP_BUILD" != "1" ]; then
  # Three idle-priority jobs: bb8 has 30 GB RAM (~14 GB in use) and OOMs above -j 3.
  (cd "$SRC" && nice -n 19 ionice -c 3 autoninja -j 3 -C out/MyarcLinux chrome &&
    nice -n 19 ionice -c 3 autoninja -j 3 -C out/MyarcLinuxArm64 chrome) >&2
fi
# Always rebuild the helpers so their bundled version matches VERSION even with SKIP_BUILD=1.
MYARC_VERSION="$VERSION" cargo build --release --locked -p myarc-cli -p myarc-sync >&2
# The crypto in myarc-sync (ring, blake3) compiles C and assembly, so the C
# compiler needs the same target and sysroot as the linker.
ARM64_SYSROOT="$SRC/build/linux/debian_bullseye_arm64-sysroot"
[ -d "$ARM64_SYSROOT" ] || { echo "arm64 sysroot missing: $ARM64_SYSROOT" >&2; exit 1; }
MYARC_VERSION="$VERSION" \
  CC_aarch64_unknown_linux_gnu="$SRC/third_party/llvm-build/Release+Asserts/bin/clang" \
  AR_aarch64_unknown_linux_gnu="$SRC/third_party/llvm-build/Release+Asserts/bin/llvm-ar" \
  CFLAGS_aarch64_unknown_linux_gnu="--target=aarch64-unknown-linux-gnu --sysroot=$ARM64_SYSROOT" \
  CARGO_TARGET_AARCH64_UNKNOWN_LINUX_GNU_LINKER="$SRC/third_party/llvm-build/Release+Asserts/bin/clang" \
  CARGO_TARGET_AARCH64_UNKNOWN_LINUX_GNU_RUSTFLAGS="-C link-arg=--target=aarch64-unknown-linux-gnu -C link-arg=--sysroot=$ARM64_SYSROOT -C link-arg=-fuse-ld=lld" \
  cargo build --release --locked -p myarc-cli -p myarc-sync --target aarch64-unknown-linux-gnu >&2

CREDITS="$OUT/credits.html"
mkdir -p "$OUT"
if [ ! -f "$CREDITS" ]; then
  python3 "$SRC/tools/licenses/licenses.py" credits "$CREDITS" >&2
fi

CLI_X64="$REPO/target/release/myarc"
CLI_ARM64="$REPO/target/aarch64-unknown-linux-gnu/release/myarc"
[ -x "$CLI_X64" ] || { echo "Missing x86_64 myarc CLI at $CLI_X64" >&2; exit 1; }
[ -x "$CLI_ARM64" ] || { echo "Missing arm64 myarc CLI at $CLI_ARM64" >&2; exit 1; }
CLI_X64_VER="$("$CLI_X64" --version)"
case "$CLI_X64_VER" in
  "myarc ${VERSION} "*) ;;
  *) echo "x86_64 CLI version mismatch: got '${CLI_X64_VER}', expected 'myarc ${VERSION} ...'" >&2; exit 1 ;;
esac
SYNC_X64="$REPO/target/release/myarc-sync"
SYNC_ARM64="$REPO/target/aarch64-unknown-linux-gnu/release/myarc-sync"
[ -x "$SYNC_X64" ] || { echo "Missing x86_64 myarc-sync at $SYNC_X64" >&2; exit 1; }
[ -x "$SYNC_ARM64" ] || { echo "Missing arm64 myarc-sync at $SYNC_ARM64" >&2; exit 1; }
SYNC_X64_VER="$("$SYNC_X64" --version)"
[ "$SYNC_X64_VER" = "myarc-sync ${VERSION}" ] || { echo "x86_64 myarc-sync version mismatch: got '${SYNC_X64_VER}', expected 'myarc-sync ${VERSION}'" >&2; exit 1; }

# x86_64 tar + deb + rpm + arch pkg
VERSION="$VERSION" TAG="$TAG" ARCH=x86_64 BUILD_DIR="$SRC/out/MyarcLinux" \
  CREDITS_FILE="$CREDITS" MYARC_CLI="$CLI_X64" MYARC_SYNC="$SYNC_X64" OUT="$OUT" \
  bash "$REPO/packaging/linux/build.sh" >&2

VERSION="$VERSION" ARCH=x86_64 TARBALL="$OUT/myArc-$VERSION-linux-x86_64.tar.xz" OUT="$OUT" \
  bash "$REPO/packaging/linux/build-rpm.sh" >&2

# arm64 tar + deb + rpm + arch pkg
VERSION="$VERSION" TAG="$TAG" ARCH=arm64 BUILD_DIR="$SRC/out/MyarcLinuxArm64" \
  CREDITS_FILE="$CREDITS" MYARC_CLI="$CLI_ARM64" MYARC_SYNC="$SYNC_ARM64" OUT="$OUT" \
  bash "$REPO/packaging/linux/build.sh" >&2

VERSION="$VERSION" ARCH=arm64 TARBALL="$OUT/myArc-$VERSION-linux-arm64.tar.xz" OUT="$OUT" \
  bash "$REPO/packaging/linux/build-rpm.sh" >&2

# Build Arch .pkg.tar.zst packages locally from generated PKGBUILDs
for pair in "x86_64:aur:x86_64" "arm64:aur-arm64:aarch64"; do
  IFS=: read -r arch aurdir pkgarch <<< "$pair"
  if [ -d "$OUT/$aurdir" ]; then
    work="$(mktemp -d "$OUT/.pkg-${arch}.XXXXXX")"
    cp "$OUT/$aurdir/PKGBUILD" "$work/"
    ln -s "$OUT/myArc-$VERSION-linux-$arch.tar.xz" "$work/myArc-$VERSION-linux-$arch.tar.xz"
    (cd "$work" && CARCH="$pkgarch" PKGDEST="$OUT" makepkg -f --nodeps --skipchecksums --noconfirm) >&2
    # makepkg prefixes the filename with `1:` when PKGBUILD sets epoch=1; strip
    # the colon for clean GitHub release asset names (pacman reads .PKGINFO).
    if [ -f "$OUT/myarc-bin-1:$VERSION-1-$pkgarch.pkg.tar.zst" ]; then
      mv -f "$OUT/myarc-bin-1:$VERSION-1-$pkgarch.pkg.tar.zst" "$OUT/myarc-bin-$VERSION-1-$pkgarch.pkg.tar.zst"
    fi
    rm -rf "$work"
  fi
done

artifacts=(
  "$OUT/myArc-$VERSION-linux-x86_64.tar.xz"
  "$OUT/myArc-$VERSION-linux-amd64.deb"
  "$OUT/myArc-$VERSION-linux-x86_64.rpm"
  "$OUT/myarc-bin-$VERSION-1-x86_64.pkg.tar.zst"
  "$OUT/myArc-$VERSION-linux-arm64.tar.xz"
  "$OUT/myArc-$VERSION-linux-arm64.deb"
  "$OUT/myArc-$VERSION-linux-aarch64.rpm"
  "$OUT/myarc-bin-$VERSION-1-aarch64.pkg.tar.zst"
)
for f in "${artifacts[@]}"; do
  [ -s "$f" ] || { echo "Missing or empty Linux release artifact: $f" >&2; exit 1; }
done

# Upload all 8 Linux artifacts to the existing GitHub release (never create -linux.1)
gh release upload "$TAG" "${artifacts[@]}" --repo bitbonsai/myarc --clobber >&2

python3 - "$OUT" "$VERSION" "$TAG" <<'PY'
import hashlib, json, pathlib, sys
out, version, tag = pathlib.Path(sys.argv[1]), sys.argv[2], sys.argv[3]
base = f"https://github.com/bitbonsai/myarc/releases/download/{tag}"
def h(name):
    return hashlib.sha256((out / name).read_bytes()).hexdigest()
files = {
    "tarball_url": f"myArc-{version}-linux-x86_64.tar.xz",
    "arch_pkg_url": f"myarc-bin-{version}-1-x86_64.pkg.tar.zst",
    "deb_url": f"myArc-{version}-linux-amd64.deb",
    "rpm_url": f"myArc-{version}-linux-x86_64.rpm",
    "arm64_tarball_url": f"myArc-{version}-linux-arm64.tar.xz",
    "arm64_arch_pkg_url": f"myarc-bin-{version}-1-aarch64.pkg.tar.zst",
    "arm64_deb_url": f"myArc-{version}-linux-arm64.deb",
    "arm64_rpm_url": f"myArc-{version}-linux-aarch64.rpm",
}
print(json.dumps({
    "version": version,
    "tarball_url": f"{base}/{files['tarball_url']}",
    "sha256": h(files["tarball_url"]),
    "arch_pkg_url": f"{base}/{files['arch_pkg_url']}",
    "arch_pkg_sha256": h(files["arch_pkg_url"]),
    "deb_url": f"{base}/{files['deb_url']}",
    "deb_sha256": h(files["deb_url"]),
    "rpm_url": f"{base}/{files['rpm_url']}",
    "rpm_sha256": h(files["rpm_url"]),
    "arm64_tarball_url": f"{base}/{files['arm64_tarball_url']}",
    "arm64_tarball_sha256": h(files["arm64_tarball_url"]),
    "arm64_arch_pkg_url": f"{base}/{files['arm64_arch_pkg_url']}",
    "arm64_arch_pkg_sha256": h(files["arm64_arch_pkg_url"]),
    "arm64_deb_url": f"{base}/{files['arm64_deb_url']}",
    "arm64_deb_sha256": h(files["arm64_deb_url"]),
    "arm64_rpm_url": f"{base}/{files['arm64_rpm_url']}",
    "arm64_rpm_sha256": h(files["arm64_rpm_url"]),
    "aur_published": False,
}))
PY
REMOTE
)"

  "$PYTHON" - "$ROOT/site/release.json" "$hashes_json" <<'PY'
import json, sys
path, linux_json = sys.argv[1], sys.argv[2]
with open(path) as f:
    data = json.load(f)
data["linux"] = json.loads(linux_json)
with open(path, "w") as f:
    json.dump(data, f, indent=2)
    f.write("\n")
PY

  site_check_and_commit "Publish Linux packages for ${TAG}"
  "$PYTHON" site/publish.py
  echo "==> [linux] Uploaded and published Linux packages for ${TAG}."
}

case "$TARGET" in
  mac)
    cut_mac
    ;;
  linux)
    cut_linux
    ;;
  both)
    cut_mac
    cut_linux
    ;;
esac
