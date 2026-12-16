#!/usr/bin/env bash
# Builds crates/ipados-ffi for iPadOS and packages it as
# apple/ipados/Frameworks/MyArcCore.xcframework (device + Simulator slices).
#
# Usage: tools/build_ipados_xcframework.sh [--sim-only] [--install-targets]
#   --sim-only         build only the Simulator slice, for fast local iteration
#   --install-targets  rustup-install missing iOS targets instead of failing
set -euo pipefail

root="$(cd "$(dirname "$0")/.." && pwd)"
cd "$root"

sim_only=0
install_targets=0
for arg in "$@"; do
  case "$arg" in
    --sim-only) sim_only=1 ;;
    --install-targets) install_targets=1 ;;
    -h|--help) sed -n '2,8p' "$0"; exit 0 ;;
    *) echo "error: unknown option $arg (see --help)" >&2; exit 2 ;;
  esac
done

device_target=aarch64-apple-ios
sim_target=aarch64-apple-ios-sim
if [[ $sim_only -eq 1 ]]; then
  targets=("$sim_target")
else
  targets=("$device_target" "$sim_target")
fi

installed="$(rustup target list --installed)"
missing=()
for target in "${targets[@]}"; do
  grep -qx "$target" <<<"$installed" || missing+=("$target")
done
if [[ ${#missing[@]} -gt 0 ]]; then
  if [[ $install_targets -eq 1 ]]; then
    rustup target add "${missing[@]}"
  else
    echo "error: missing Rust targets: ${missing[*]}" >&2
    echo "  run: rustup target add ${missing[*]}" >&2
    echo "  or rerun with --install-targets" >&2
    exit 1
  fi
fi

command -v xcodebuild >/dev/null || {
  echo "error: xcodebuild not found; install Xcode and run xcode-select" >&2
  exit 1
}

target_dir="$(
  cargo metadata --no-deps --format-version 1 \
    | python3 -c 'import json, sys; print(json.load(sys.stdin)["target_directory"])'
)"
library_args=()
for target in "${targets[@]}"; do
  echo "==> cargo build -p myarc-ipados-ffi --release --target $target"
  cargo build -p myarc-ipados-ffi --release --locked --target "$target"
  lib="$target_dir/$target/release/libmyarc_ipados_ffi.a"
  [[ -f "$lib" ]] || { echo "error: $lib was not built" >&2; exit 1; }
  library_args+=(-library "$lib" -headers "$root/crates/ipados-ffi/include")
done

out="$root/apple/ipados/Frameworks/MyArcCore.xcframework"
rm -rf "$out"
mkdir -p "$(dirname "$out")"
echo "==> xcodebuild -create-xcframework"
xcodebuild -create-xcframework "${library_args[@]}" -output "$out"
echo "==> $out"
