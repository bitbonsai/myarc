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

- `autoninja` can compile new includes with missing GN deps. From Chromium `src`, run `buildtools/mac/gn check out/MyarcRelease //myarc:<target>` for each changed target.

- Glass ScrollViews: `SetBackgroundColor(SK_ColorTRANSPARENT)` still marks viewport/content layers opaque and paints black. Use `std::nullopt`. Install-dialog buttons do not exist during contents `AddedToWidget`; attach badges on first visible notification.

- `RenderWidgetHostView::CopyFromSurface` callback: `viz::CopyOutputBitmapWithMetadata` is forward-declared in `render_widget_host_view.h` and breaks `base::BindPostTask`. Include `components/viz/common/frame_sinks/copy_output_result.h` (`//components/viz/common`), extract value in callback, then `PostTask` to UI runner.
- Release builds (`myarc_release = true`) strip `MYARC_TEST_HOOKS` (`--myarc-test-onboarding`); pass `--myarc-skip-onboarding` on short-lived captures/checks so onboarding + desktop dim never flash over the desktop.
- `SplitPaneHeader` sits above `WebView` (`y = 0..34`), not over it: translucent fill bleeds window frame, not page content; floating it covers fixed navbars (`ft.com`, `iana.org`).
- `autoninja` via siso can leave untracked `siso_result.json` in repo root; remove before committing.
- `HasMyarcTestSwitch` is false in release builds: every `--myarc-capture-*` switch and `capture_native.sh` ACTIVATE/PALETTE/LITTLE_ARC/AGENT_SPACE need a test-hooks build (`out/MyarcHooks`: release args with `myarc_release = false`, `myarc_test_hooks = true`). Release also keeps restored Favorites dormant, so a seeded `windows[].selected_item_id` shows the blank canvas.
- `bgcapture.swift key` posts to the PID, but a background app has no key window: menu shortcuts (Cmd+number) never fire. Stage state with capture switches instead.
- Release builds can open most native UI without a hooks build. Run `capture_native.sh` with `ARGS=--myarc-skip-onboarding SCRIPT=<file>`; the script drives the background app through Accessibility with `tools/bgcapture.swift` (compile it once with `swiftc -O` so shots land in time), then takes `bgcapture.swift shot "$PID" out.png [title]`. `menu "$PID" "Settings…"` opens Settings (its window title is the section name, e.g. `General`); `press "$PID" "View Library"` (then `"Boosts"`) presses sidebar buttons by accessible name, and `press "$PID" dump` prints the tree. For the agent prompt, pass `CONTROL=<dir>` and run `target/release/myarc open <url>` in the script. Window-scoped menu commands (New Space…, Copy URL) do nothing in a background app, and the sidebar's Create menu exposes no items, so the Create Space panel and toasts still need a hooks build. Never clone an `out/` dir to make one: siso keeps trusting the copied state, and deleting it forces a full rebuild.
- Unloaded Chromium tab: `FaviconStatus.image` is the default globe with `valid = false`. Test `.valid`, never `image.IsEmpty()`.
- `site/changelog.md` entry must be bullet list (`- `) or one paragraph of at most 600 characters, or `site/build.py` fails. Always run `diataxis`, `clarity`, and `unslop` on release notes, and post a `diataxis` + `unslop` thank-you note when closing GitHub issues.
- Patches exported on Linux can drop macOS-only hunks (`4b813db` removed the macOS 15 glass fallback from `browser_native_widget_mac.mm.patch`). On Mac, read `git diff --cached` after applying; keep only wanted hunks, re-export from Mac.
- Building a worktree branch: Chromium sees only `src/myarc` symlink. Repoint it at the worktree's `browser/foundation`, build, then point it back and rebuild. Never leave it repointed.
- Little Arc capture needs test hooks: in `out/MyarcRelease/args.gn` set `myarc_release = false` + `myarc_test_hooks = true`, build, `LITTLE_ARC=open` (opens blank with command bar; activate app and type a URL to load a page), then restore `browser/args-release.gn` and rebuild. A URL passed on the command line opens a Today tab, not a Little Arc.
- Workspace seed (`WORKSPACE=`): `file://` URLs or a missing `windows[].selected_item_id` make the sidebar show "Workspace unavailable". Use `http://127.0.0.1:<port>` pages from a local server; `selected_item_id: "0"` is fine.
- Synthetic keys (CGEvent to PID) reach a page only when the app is frontmost, and carry no key repeat. Mouse drags need `.cghidEventTap` events at AX positions in a foreground window.
- `capture_native.sh` with any `ONBOARDING=` value drops `--myarc-skip-onboarding`: fresh profile shows welcome, which dims whole desktop. For real onboarding path without welcome, seed `LOCAL_STATE` with `{"myarc":{"onboarding":{"tour":"{\"v\":2,\"state\":\"complete\",\"import\":null}"}}}`. Note: `--myarc-skip-onboarding` also suppresses the command bar that opens by itself on an empty Space.
- `bgcapture press <pid> dump` lists native UI only, no page content. Count page elements from a screenshot; a dump count of 0 proves nothing.
- Keyboard-level test keys: post to `.cghidEventTap` from a `.privateState` source with explicit flags, only while test app is frontmost. `postToPid` typing is lost after a HID key; `.hidSystemState` source leaks Cmd into later keys (Cmd+H hides app).
- Location pill hover (`reveal_myarc_actions`) swaps trailing views. A control there needs a real pointer hover+click check; Accessibility press skips hover and passes anyway.
- Each Profile has own window in a window group; command bar is a child window of its own. Swapped-out or never-shown window that opens a bar leaves it on screen over the visible window, keyboard goes to wrong bar. Gate bubbles on `myarc_swapped_out_` / `IsVisible()`.
- `package_release.sh` refuses app older than Chromium HEAD. Commit in checkout before building; or confirm `autoninja` says nothing to do, then `ALLOW_STALE=1`.
- `export_patches.py` rewrites whole per-file patch: 30-line `browser_view.cc` edit gives ~2000-line patch diff (shifted hunks). Review `git diff` in Chromium checkout, not patch diff.
- Posts with same `date` sort by slug (`site/blog.py`, `sync-myarc.ts` part numbers): newer same-day post can land below older. First image in a post becomes Open Graph image and index thumbnail. Every new blog post under `site/posts/` must set `typora-copy-images-to: ./` in YAML frontmatter and go through both `diataxis` and `unslop` passes.
- `site/publish.py` pushes `gh-pages`, then fails if Pages build takes over 180 s (Actions stalled) or API call times out. Push already landed; rerun once Actions runs again.
- Never fall back to a full `chrome` build when a targeted `autoninja` fails (no `|| autoninja ... chrome`), and never pass a leading `//` on Ninja/Siso target names (use `myarc:<target>`, not `//myarc:<target>`). If a targeted build fails or triggers an unexpected multi-thousand-target rebuild, stop and ask the user before running a full rebuild.
- Non-Mac `VerticalTabStripRegionView` transparency: `browser_view_tabbed_layout_impl.cc` `CHECK(vertical_tabs_background)` crashes if `CustomCornersBackground` removed. Keep it; set docked `vertical_tabs_background_color.opacity = 0.0f` instead.
- Linux capture quirks: `MYARC_CONTROL_DIR` needs `chmod 700` + `--myarc-enable-control`; headless Sway (`WLR_LIBINPUT_NO_DEVICES=1`) ignores clicks/`wtype`, so use Hyprland `hl.dsp.*` + `omarchy-notification-dismiss "Process crashed: chrome"` for interactive shots.
- Chromium 159 `RootView::SetContentsView` deletes non-Mac `AnnounceTextView` while leaving `announce_view_` dangling; never call `SetContentsView` twice on a `views::Widget` that calls `AnnounceText` (recreate widget).
- `FeedsService::OnFetched`: call `CacheFeedBody` before `NotifyUnreadChanged()`, and skip write/notify when fetched bytes match cache; otherwise observer reloads read stale cache.
