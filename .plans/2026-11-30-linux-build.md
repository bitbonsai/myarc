# Linux build on bb8

Goal: get a first Linux x86_64 build of myArc and learn what breaks. This is a feasibility build. Packaging, updates and QA come later, as docs/PRODUCT.md says.

## Machine

`bb8`: Omarchy (Arch Linux), x86_64, 16 threads, 30 GB RAM, 819 GB free. Rex host `bb8`, SSH host `bb8`.

## Steps

1. Clone depot_tools at the revision in `browser/upstream.json` and this repository into `~/myarc-linux`.
2. `fetch --nohooks --no-history chromium`, then `gclient sync -r src@<revision> --nohooks --no-history -D` and `gclient runhooks`, with the revision from `browser/upstream.json`.
3. `python3 tools/export_patches.py --apply ~/myarc-linux/chromium/src` applies the patches and links `src/myarc`.
4. `gn gen out/MyarcLinux` with the macOS release args minus `target_cpu`, with `target_cpu = "x64"`.
5. `autoninja -C out/MyarcLinux chrome`, logging to `~/myarc-linux/build.log`.
6. List every compile or link error by file, and group them: macOS-only code that needs a Linux branch, missing Linux implementations, and GN gaps.

## Estimate

Sync and hooks take about 1.5 hours and a clean build about 5 hours on 16 threads, so about 6.5 hours if nothing fails. myArc's foundation code was written for macOS, so the build will most likely stop with errors in `src/myarc` first. Fixing those is the next plan.

## Status

- 2026-11-30: started on bb8.
