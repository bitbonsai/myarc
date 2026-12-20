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
  if ! git diff --cached --quiet; then
    git commit -m "$msg"
    git push origin main
  fi
}

cut_mac() {
  echo "==> [mac] Building and packaging ${TAG}..."
  if [ "$SKIP_BUILD" != "1" ]; then
    /usr/bin/lockf -k /tmp/myarc-build.lock sh -c '
      export PATH="$HOME/.cache/myarc-m0/depot_tools:$PATH"
      cd "$HOME/.cache/myarc-m0/chromium/src"
      autoninja -C out/MyarcRelease chrome
    '
  fi

  local out_dir="$HOME/.cache/myarc-m0/release/$DATE"
  local pkg_log
  pkg_log="$(mktemp /tmp/myarc-pkg.XXXXXX)"
  trap 'rm -f "$pkg_log"' RETURN

  VERSION="$VERSION" TAG="$TAG" DATE="$DATE" OUT="$out_dir" \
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

  if gh release view "$TAG" --repo bitbonsai/myarc >/dev/null 2>&1; then
    echo "==> [mac] Release ${TAG} already exists; uploading DMG with --clobber..."
    gh release upload "$TAG" "$dmg_path" --repo bitbonsai/myarc --clobber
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
git fetch origin main >&2
git checkout main >&2
git reset --hard origin/main >&2

if [ "$SKIP_BUILD" != "1" ]; then
  for outdir in out/MyarcLinux out/MyarcLinuxArm64; do
    args_file="$SRC/$outdir/args.gn"
    if [ -f "$args_file" ]; then
      python3 - "$args_file" "$VERSION" <<'STAMP' >&2
import pathlib, re, sys
p = pathlib.Path(sys.argv[1])
ver = sys.argv[2]
text = p.read_text()
line = f'myarc_version = "{ver}"'
if re.search(r'^myarc_version\s*=', text, flags=re.M):
    text = re.sub(r'^myarc_version\s*=.*$', line, text, flags=re.M)
else:
    text = text.rstrip('\n') + '\n' + line + '\n'
p.write_text(text)
STAMP
    fi
  done
  (cd "$SRC" && autoninja -C out/MyarcLinux chrome && autoninja -C out/MyarcLinuxArm64 chrome) >&2
  MYARC_VERSION="$VERSION" cargo build --release --locked -p myarc-cli >&2
  MYARC_VERSION="$VERSION" \
    CARGO_TARGET_AARCH64_UNKNOWN_LINUX_GNU_LINKER="$SRC/third_party/llvm-build/Release+Asserts/bin/clang" \
    CARGO_TARGET_AARCH64_UNKNOWN_LINUX_GNU_RUSTFLAGS="-C link-arg=--target=aarch64-unknown-linux-gnu -C link-arg=--sysroot=$SRC/build/linux/debian_bullseye_arm64-sysroot -C link-arg=-fuse-ld=lld" \
    cargo build --release --locked -p myarc-cli --target aarch64-unknown-linux-gnu >&2
fi

CREDITS="$OUT/credits.html"
mkdir -p "$OUT"
if [ ! -f "$CREDITS" ]; then
  python3 "$SRC/tools/licenses/licenses.py" credits "$CREDITS" >&2
fi

CLI_X64="$REPO/target/release/myarc"
CLI_ARM64="$REPO/target/aarch64-unknown-linux-gnu/release/myarc"
[ -x "$CLI_X64" ] || { echo "Missing x86_64 myarc CLI at $CLI_X64" >&2; exit 1; }
[ -x "$CLI_ARM64" ] || { echo "Missing arm64 myarc CLI at $CLI_ARM64" >&2; exit 1; }

# x86_64 tar + deb + rpm + arch pkg
VERSION="$VERSION" TAG="$TAG" ARCH=x86_64 BUILD_DIR="$SRC/out/MyarcLinux" \
  CREDITS_FILE="$CREDITS" MYARC_CLI="$CLI_X64" OUT="$OUT" \
  bash "$REPO/packaging/linux/build.sh" >&2

VERSION="$VERSION" ARCH=x86_64 TARBALL="$OUT/myArc-$VERSION-linux-x86_64.tar.xz" OUT="$OUT" \
  bash "$REPO/packaging/linux/build-rpm.sh" >&2

# arm64 tar + deb + rpm + arch pkg
VERSION="$VERSION" TAG="$TAG" ARCH=arm64 BUILD_DIR="$SRC/out/MyarcLinuxArm64" \
  CREDITS_FILE="$CREDITS" MYARC_CLI="$CLI_ARM64" OUT="$OUT" \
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
