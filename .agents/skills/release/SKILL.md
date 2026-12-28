---
name: release
description: Cut, hotfix, or prep a myArc release across macOS and Linux (and future Windows). Use whenever the user says "release", "cut", "cut a version", "ship", "prep release", or "hotfix release". Always audits docs, homepage copy, known limitations, comparison pages, and screenshots before cutting so nothing on myarc.dev claims a shipped feature is still future work.
---

# Releasing myArc

Follow this checklist whenever cutting or hotfixing a myArc release.

## 1. Readiness & scope

Run `bash tools/prep_release.sh` to see:
- Last shipped tag (`site/release.json`) and commits since the last tag
- Choose the next **SemVer** version (`MAJOR.MINOR.PATCH`):
  - **PATCH (`1.x.Y`)**: bugfixes, crash fixes, performance tuning, or polish only (no new user-facing features).
  - **MINOR (`1.X.0`)**: any new user-facing feature (e.g. FairPlay DRM playback, new CLI/MCP commands, new UI capabilities).
  - **MAJOR (`X.0.0`)**: breaking workspace/CLI changes or major product milestones.
- macOS and Linux (`bb8`) build step counts and ETAs

Check whether `~/.cache/myarc-m0/chromium/src` has unexported or unsynced commits on branch `myarc`.

## 2. Docs, Site & Copy Freshness Audit (Mandatory)

2. **Docs, Site & Copy Freshness Audit (Mandatory)** — for a full multi-page docs sweep across all pages in `site/docs-src/` (including comparison pages, IA review, and `diataxis`/`clarity`/`unslop` pass), use the **`docs-sync`** skill (`.agents/skills/docs-sync/SKILL.md`) in a dedicated Rex worker tab. Before writing the changelog or cutting the release, inspect the commits since the last tag and audit every user-facing page so the site never claims an already-shipped feature is "coming next", "planned", or "not yet supported":

1. **Homepage (`site/build.py`)**: check the **"Works now"** vs **"Next"** sections, hero copy, and feature highlights. Move newly shipped features from "Next" into "Works now".
2. **Known limitations (`site/docs-src/known-limitations/index.md`)**: remove or narrow any limitation resolved in this release.
3. **Comparison & landing pages**: check `site/docs-src/arc-browser-alternative/index.md` and `site/docs-src/arc-alternative-linux/index.md` (feature tables, parity claims, platform notes).
4. **Feature docs & Welcome page (`site/docs-src/*/index.md`, `site/welcome.py`, `site/index.template.html`)**: update any affected guide (`spaces-and-profiles`, `shortcuts`, `import-from-arc`, `cli-and-mcp`, `install`, `peek`, `ad-blocking`, `your-data`, `design-system`), and verify `/welcome/` and the cross-platform shortcut translator in `site/index.template.html` match `browser/foundation/shortcut_prefs.cc` on both macOS and Linux.
5. **Repo docs**: check `README.md`, `ROADMAP.md`, `docs/ALPHA.md`, and `docs/GAPS.md` for stale "planned / missing" items.
6. **Screenshots (`site/screenshots.py`)**: note any new or visually changed UI that needs 1:1 macOS + Linux captures (2880x1800 full-window shots, macOS first then Linux, `'ver': 'v<VERSION>'`).
7. **Changelog (`site/changelog.md`)**: add `## v<VERSION> (YYYY-MM-DD)` at the top. **Must be a bullet list (`- `) or single paragraph of at most 600 characters** or `site/build.py` fails. Always run `diataxis` and `unslop` (plus `clarity`) on it.

## 3. Patch Sync & Pre-Release Checks

- If Chromium files changed in `~/.cache/myarc-m0/chromium/src`, commit them on branch `myarc`, export patches with `python3 tools/export_patches.py`, and verify with `python3 tools/export_patches.py --check`.
- Sync new Chromium commits to `bb8:~/myarc-linux/src` (`git format-patch` piped to `ssh bb8 'cd ~/myarc-linux/src && git am --3way'`).
- Remove any untracked `siso_result.json` before committing.
- Run checks:
  ```bash
  python3 tools/check_docs.py
  python3 tools/check_linux_parity.py
  .venv/bin/python site/build.py
  .venv/bin/python -m unittest discover -s site -p '*_test.py'
  node --test site/gallery.test.mjs
  .venv/bin/python site/check.py
  .venv/bin/python site/check_seo.py
  ```
  (Also run `cargo fmt --all -- --check`, `cargo clippy --workspace --all-targets --locked -- -D warnings`, and `cargo test --workspace --locked` if Rust code changed.)
- Commit all docs/site/changelog/patch updates to `main` as `bitbonsai <44185+bitbonsai@users.noreply.github.com>` (no AI attribution lines) and push `origin main`.

## 4. Cut & Smoke-Test

- Use `bash tools/release.sh both <VERSION>` (or `mac` then `linux`).
  - macOS and Linux **always share one tag and GitHub release** (`v<VERSION>`). Never create `-linux.1` tags or republish an existing release (republishing re-fires the Homebrew workflow).
  - Never wrap `tools/release.sh` or `tools/capture_native.sh` in an extra `lockf`; they take `/tmp/myarc-build.lock` themselves.
  - Never use bare `ninja` (always `autoninja`), and stop and ask before triggering an unexpected multi-thousand-target rebuild.
- **Linux smoke check**: if Chromium C++ patches changed, run `tools/smoke_linux.sh` on `bb8` (real Hyprland/Omarchy) before uploading, and keep `bb8` builds capped at `nice -n 19 ionice -c 3 autoninja -j 3` (never `-j 6+` or concurrent x86_64 + arm64).
- **Hotfixing an existing release** (when the user explicitly asks to replace assets in the current tag):
  - Upload replacement assets with `gh release upload v<VERSION> --clobber ...`.
  - If the macOS DMG changed, update `site/release.json` (`sha256`, `size_bytes`, `ed_signature`), push to `main`, run `.venv/bin/python site/publish.py`, and update `bitbonsai/homebrew-tap` via `tools/update_homebrew_cask.sh`.

## 5. Post-Release Verification & Comms

1. `gh release view v<VERSION> --json assets --jq '.assets[].name'` — confirm macOS DMG plus all 8 Linux assets (`x86_64` and `arm64`/`aarch64` `.tar.xz`, `.deb`, `.rpm`, `.pkg.tar.zst`).
2. Confirm `https://myarc.dev/` and `https://myarc.dev/download/` serve `v<VERSION>` and working download links.
3. Confirm `bitbonsai/homebrew-tap` `Casks/myarc.rb` matches `site/release.json` version and SHA-256.
4. If new UI shipped without updated 1:1 macOS + Linux screenshots, capture and publish them to `/screenshots/`.
5. **Release comms (`r/myArcBrowser`, GitHub issues, Slirc):**
   - Run `diataxis` (Reference mode) + `unslop` (zero em dashes) on every release note, Reddit post, and issue-closing reply.
   - **Reddit (`https://www.reddit.com/r/myArcBrowser/`):** use `myarc` CLI to open `https://www.reddit.com/r/myArcBrowser/submit?type=TEXT` (in Agent Space or a shared tab) and post the release announcement (title + concise changelog bullets + download/release links). If not signed in to Reddit in Agent Space, bring the window forward (`myarc show`) or ask the user to share their signed-in Reddit tab via **Share with Agent**.
   - **Resolved GitHub issues:** for every `#<N>` issue resolved in the release, post a `diataxis` + `unslop` thank-you comment referencing `v<VERSION>` and close the issue (`gh issue close <N> --comment ...`).
   - **Slirc:** post a concise release notice in `#myarc-general` (and close out any reported bugs in `#myarc-issues`).
