# Working on myarc

Read [README.md](README.md), [.plans/INDEX.md](.plans/INDEX.md), [docs/GAPS.md](docs/GAPS.md) and [docs/ALPHA.md](docs/ALPHA.md) first. Current work is MA-007 native visual parity ([.plans/EXECUTION.md](.plans/EXECUTION.md)).

## Product guardrails

- No mandatory account, AI, subscription or hosted service for local browsing, migration, recovery and export.
- Animated onboarding is a release requirement ([docs/ONBOARDING.md](docs/ONBOARDING.md)); static screenshots do not close it.
- Spaces and Profiles stay distinct. Several Spaces may share one Profile.
- Boosts are in scope, Easels are out. Imported executable customization stays disabled until deliberately enabled.
- AI is off by default (off/local/user-key/hosted). No silent cloud fallback or background page uploads.
- CLI and MCP browser control are P0, built on shared scoped commands, not deferred behind AI or treated as test tooling.
- Keep real Chromium extension and browser services; no generic webview shortcut.

## Git identity

Commit as `bitbonsai <44185+bitbonsai@users.noreply.github.com>` (repo-local config). Verify author and committer before committing. No AI attribution lines.

## Architecture

Rust owns workspace, import, persistence and commands. Chromium C++/GN stays upstream style. Keep FFI minimal, no panics across FFI, no unsafe in core crates. First-party JS: arrow functions, single quotes, no semicolons.

Treat pages, exports, model output, Boosts and automation messages as untrusted: bound size, recursion, time and allocations, and return actionable errors instead of dropping user data. Use Chromium's sandbox and profile machinery; never duplicate credential stores or put secrets in workspace formats, logs or fixtures. Acknowledged workspace mutations must survive the documented crash model.

## Workflow

The loop: the lead picks the next Arc screenshot from `research-private/arc/` (or a logic task), gives one agent that one task with its acceptance check, reviews the side-by-side and checks, commits to `main`, and moves on. [docs/WORKFLOW.md](docs/WORKFLOW.md) explains the loop and its four rules. Lanes:
- Chromium: one task at a time in the shared checkout `~/.cache/myarc-m0/chromium/src` on branch `myarc`, no worktrees. myarc code is symlinked from `browser/foundation`; export upstream edits per file with `python3 tools/export_patches.py`.
- Off-Chromium: Rust core, CLI/MCP, site, docs, each in its own worktree (`wt`), so they run alongside the Chromium task.
- Rex worker tabs: run **interactive** worker tabs (no `-p`) so the user can watch live and steer, using `pi -e tools/pi-rex-status.ts` (or native OSC 7501 in `agy`/`claude`/`codex`) and event-driven `WATCH_BLOCK="$block_id" rex do -s "$REX_BLOCK" tools/wait_turn.lua` (never poll or scrape scrollback), run a cross-model read-only review tab (`openai/gpt-6.3-astra` or `gemini-4-neon-high`), and close idle finished tabs once committed — never auto-close a tab the user is currently focused on/interacting with; warn them first and ask before closing ([docs/WORKFLOW.md](docs/WORKFLOW.md#rex-orchestration)).
- Screenshots gallery: for every new feature that can be screenshotted, add clean macOS and Linux captures to `site/screenshots-src/{macos,linux}/` and register them in `site/screenshots.py` under a feature inside a category (macOS first, then Linux) so `/screenshots/` stays current on both platforms. The feature heading and the OS badge name the shot, so captions never repeat the feature or say "on Linux". Full-window shots are 2880x1800 px (1440x900 at 2x) on both platforms. Screenshots are marketing: the page area shows myarc.dev or another real, good-looking site, and tab titles read like real pages.
- Cross-platform parity handoff: whenever Linux work needs macOS parity (build, runtime verification, screenshot capture, or release packaging), write a concise handoff prompt, `scp` it to `m5`, and tell the user the exact path on `m5`.

Wrap builds and browser launches in `/usr/bin/lockf -k /tmp/myarc-build.lock`. Build with `autoninja` (from `~/.cache/myarc-m0/depot_tools`), never bare `ninja`: bare `ninja` runs as many jobs as it likes and makes the Mac unusable while Mauricio works on it. `tools/capture_native.sh` takes that lock itself, so don't wrap it again, or it waits on itself forever. Launch the native build only in the background (`open -g`, as in `tools/capture_native.sh`) and capture with `tools/bgcapture.swift`; never run the binary directly or activate it, because windows pop over the user's work. The same goes for `browser_tests`, `interactive_ui_tests` and other test binaries that open browser windows: don't run them unless the user asks. Never `git fetch` in the Chromium checkout. Run builds and captures in the foreground and never end a turn while one is running or waiting on the lock; `lockf` blocks until it's free. Each task logs 3 lines in [log/DEVLOG.md](log/DEVLOG.md). Update `.plans/INDEX.md` at most daily.

Drive the app with the bundled `myarc` CLI first (`Contents/Helpers/myarc`; the `myarc` on PATH may be another script). Fall back to agent-browser over the debug port only for what the CLI can't do yet: tabs outside the Agent Space, hover, and running JavaScript in a page. Name the missing CLI feature in your report.

## Distribution

Since `v2026.12.08`, macOS and Linux share one tag and GitHub release. Package Linux with `TAG=v$VERSION` and use `gh release upload` on the existing release; do not create a `-linux.1` tag/release or republish the release (which would fire the Homebrew workflow).

Homebrew installs use `bitbonsai/homebrew-tap` (`Casks/myarc.rb`), auto-updated on GitHub Releases via `.github/workflows/homebrew.yml` (push `site/release.json` to `main` before publishing the release, or run `tools/update_homebrew_cask.sh` locally). Submit `Casks/myarc.rb` upstream to `Homebrew/homebrew-cask` for plain `brew install --cask myarc` once `bitbonsai/myarc` reaches 75+ stars or 30+ forks/watchers.

## Commands

`python3 tools/check_docs.py`, `cargo fmt --all -- --check`, `rustfmt --check --edition 2024 browser/foundation/bridge.rs` (cargo fmt skips it), `cargo clippy --workspace --all-targets --locked -- -D warnings`, `cargo test --workspace --locked`, `python3 tools/export_patches.py --check`, `node --test design/onboarding/state.test.mjs`. Native runtime checks and evidence rules: [docs/VERIFY.md](docs/VERIFY.md).

## Hygiene

No proprietary source, brand assets, browsing screenshots, real profiles, exports, cookies or keys in the repo. Synthetic fixtures only. Third-party code and assets go in `ATTRIBUTION.md`.

## Gotchas

- `autoninja` misses undeclared GN deps. Run `buildtools/mac/gn check out/MyarcRelease //myarc:<target>` per target. Ninja/Siso uses `myarc:<target>` without `//`. On failure or unexpected multi-thousand-target rebuild, stop and ask before full build. Never use `|| autoninja ... chrome`.
- Chromium builds only through `src/myarc` symlink. For worktrees, point at worktree `browser/foundation`, then restore and rebuild. Check for stray `siso_result.json` before committing.
- Linux patch exports can drop macOS hunks (glass fallback, `4b813db`). Review `git diff --cached` in Chromium on Mac and re-export wanted hunks there. `export_patches.py` shifts whole-file hunks, obscuring actual diff.
- Glass ScrollViews: `SetBackgroundColor(SK_ColorTRANSPARENT)` leaves opaque black layers; use `std::nullopt`. `SplitPaneHeader` sits above `WebView` (y=0..34); translucency shows frame, floating covers fixed page navbars.
- `RenderWidgetHostView::CopyFromSurface` callback: `viz::CopyOutputBitmapWithMetadata` is forward-declared in `render_widget_host_view.h` and breaks `base::BindPostTask`. Include `components/viz/common/frame_sinks/copy_output_result.h` (`//components/viz/common`), extract value in callback, then `PostTask` to UI runner.
- Non-Mac: `browser_view_tabbed_layout_impl.cc` CHECKs `vertical_tabs_background`; keep `CustomCornersBackground`, set docked `vertical_tabs_background_color.opacity = 0.0f`. Chromium 159 `SetContentsView` deletes `AnnounceTextView` without clearing `announce_view_`; recreate announcing widget on replacement.
- Unloaded tab: default globe has `FaviconStatus.valid = false`; check validity, not `image.IsEmpty()`. Swapped-out Profile windows can steal keys through child command bars; gate bubbles on `myarc_swapped_out_` / `IsVisible()`.
- macOS session restore vs quit: whenever changing startup/window-restore behavior, also test **quit** (Dock logs). Chromium replays `NSKeyedArchiver` state from `params.initial_workspace` via `restoreStateWithCoder:`, which can park a background Profile window in a hidden Full Screen Space that only flashes on quit.
- `myarc_release = true` strips `MYARC_TEST_HOOKS` and keeps restored Favorites dormant. `--myarc-test-onboarding`, `--myarc-capture-*`, ACTIVATE/PALETTE/LITTLE_ARC/AGENT_SPACE require `out/MyarcHooks` (`myarc_release = false`, `myarc_test_hooks = true`). Never clone `out/`: siso trusts copied state; clearing forces full rebuild.
- Background `capture_native.sh`: use `ARGS=--myarc-skip-onboarding SCRIPT=<file>` with `bgcapture.swift` compiled `swiftc -O`. AX `menu` opens Settings (title = section); `press` opens Library. Agent prompt needs `CONTROL=<dir>` + `target/release/myarc open <url>`. Window commands, Create menu and toasts need hooks. `LITTLE_ARC=open` starts blank; enter URL there, CLI URL opens Today tab.
- `WORKSPACE=` needs HTTP pages and `windows[].selected_item_id` (`"0"` OK) or shows “Workspace unavailable”. Any `ONBOARDING=` drops `--myarc-skip-onboarding`, dimming desktop on fresh profiles. Skip also suppresses empty-Space command bar. For real path without welcome, seed `LOCAL_STATE` with `{"myarc":{"onboarding":{"tour":"{\"v\":2,\"state\":\"complete\",\"import\":null}"}}}`.
- PID keys miss background menus and lack repeat. For explicitly approved foreground tests, use `.cghidEventTap` with `.privateState` and explicit flags; `.hidSystemState` leaks Cmd, `postToPid` loses typing after HID keys. Drag at AX positions. Otherwise stage via capture switches.
- `bgcapture press <pid> dump` sees native UI only. Count page elements from screenshots. AX press skips `reveal_myarc_actions` hover swap; test actual hover + click. Install-dialog buttons appear after `AddedToWidget`; attach badges on first visible notification.
- `package_release.sh` refuses app older than Chromium HEAD. Commit in checkout before building; or confirm `autoninja` says nothing to do, then `ALLOW_STALE=1`.
- Linux capture quirks: `MYARC_CONTROL_DIR` needs `chmod 700` + `--myarc-enable-control`; headless Sway (`WLR_LIBINPUT_NO_DEVICES=1`) ignores clicks/`wtype`, so use Hyprland `hl.dsp.*`. Over non-login SSH, `omarchy-notification-dismiss` fails silently without `OMARCHY_PATH`; run `bash -lc "omarchy-shell notifications dismissAll"` with Wayland/DBus env.
- `iroh-docs` 0.101 `drop_doc`: call `leave()`, `close()`, and drop `ActiveDoc` before `docs.drop_doc(id)`, or the actor channel closes and subsequent `start()` fails.
- `FeedsService::OnFetched`: call `CacheFeedBody` before `NotifyUnreadChanged()`, and skip write/notify when fetched bytes match cache; otherwise observer reloads read stale cache.
- `site/changelog.md` entry must be bullet list (`- `) or one paragraph of at most 600 characters, or `site/build.py` fails. Always run `diataxis`, `clarity`, and `unslop` on release notes, and post a `diataxis` + `unslop` thank-you note when closing GitHub issues.
- Posts with same `date` sort by slug (`site/blog.py`, `sync-myarc.ts` part numbers): newer same-day post can land below older. First image in a post becomes Open Graph image and index thumbnail. Local `.mp4` videos require a `<stem>-poster.png` beside them (`draft: true` skips validation). Every new blog post under `site/posts/` must set `typora-copy-images-to: ./` in YAML frontmatter and go through both `diataxis` and `unslop` passes.
- `site/publish.py` pushes `gh-pages`, then fails if Pages build takes over 180 s (Actions stalled) or API call times out. Push already landed; rerun once Actions runs again.
- Site film: CDN can cache bare MP4 for four hours. Verify live player and fallback use same `?v=` digest; compare served bytes with supplied export.
- Browser checks: `<video>` fallback links stay hidden in Chrome. Exclude from transition checks. First captioned blog figure can contain video; `querySelector("img")` returns null before `getAnimations()`.
- `bgcapture.swift burst` filters by app, so it records the user's installed myArc (same bundle ID) over the test window; filter by `SCContentFilter(desktopIndependentWindow:)` with `scalesToFit = true` for 2x Retina and init `NSApplication.shared` + `CGMainDisplayID()` to avoid `CGS_REQUIRE_INIT`. While a stream runs macOS covers traffic lights with a sharing badge; stills don't. Run `shot` serially: parallel calls deadlock ScreenCaptureKit.
- `bgcapture menu` returns success for View/window commands in a background app but does nothing (no key window). Use `--myarc-test-command=<id>:<ms>` (hooks build), and compare shots before trusting a baseline.
- `--ui-slow-animations` slows `gfx::LinearAnimation` and layer animations 4x in release builds too; no hook needed for mid-animation frames.
- `export_patches.py` reads the committed `myarc` branch, not the working tree. Commit in Chromium first. Linux builds with `myarc_version` below the live release show an update toast 15-30 s after launch; capture outside that window.
- `bb8` Linux builds (30 GB RAM): before compiling, clear stale `/tmp` test profiles/siso logs and orphaned headless/webdriver `chromium`/`myarc` processes backed by `/tmp/*` profiles (leaving any live interactive browser alone), then check `free -h`; if still `< 12 GiB` available or swap is full, stop and ask before building. Always run `nice -n 19 ionice -c 3 autoninja -j 2` (`-j 3` only if `>= 16 GiB` available) and never run x86_64 and arm64 concurrently. Never `git reset --hard` + `export_patches.py --apply` on `bb8` for incremental updates (it rewrites all 258 patched headers and triggers a 3,500-target rebuild) — sync only new Chromium commits via `git format-patch` + `git am --3way`. Never unpack test builds/QA profiles into `/tmp` on `bb8` (`/tmp` is RAM-backed `tmpfs`) — use `~/.cache/myarc-tmp/` and delete after use.
