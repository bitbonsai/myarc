# M0 foundation experiment

Status: unmodified Chromium built and launched; a Rust-owned rename command works through a native toolbar test control. The integration builds and passes its core/bridge checks on two upstream revisions. Foundation acceptance remains open. [upstream.json](upstream.json) pins the base revision and branch for the [patch exports](#chromium-branch-and-patch-exports); [initial build evidence](evidence/foundation.json) and [later runtime evidence](evidence/runtime.json) record their separate scope and outstanding checks. This development build is not a myarc release.

## Bounded outcomes

MA-002.a completed the unmodified `chrome` build and disposable-profile launch. MA-002.b proves one transient Rust workspace command through Cxx and a native Views control. MA-002.c reapplies that patch and runs the integrated checks on a second revision. These bounded slices leave the full [MA-002 gate](../.plans/EXECUTION.md) open for extension lifecycle, isolation/recovery, licensing and maintenance evidence.

MA-001.a has an independent [onboarding motion study](../design/onboarding/README.md). It cannot substitute for native build evidence.

## Native visual iteration

Current work prioritizes [MA-007.a, the native shell experiment](experiments/native-shell.md). Its separate, optional patch adds full-window AppKit material, a translucent empty canvas and sidebar address controls. Native keyboard navigation passed; Arc sidebar structure and command-bar parity remain incomplete. It does not close foundation or release acceptance.

## Candidate workspace lifecycle hooks

[Patch 0011](patches/legacy/0011-native-workspace-lifecycle.patch) connects native startup/restore and shutdown to the Profile-owned adapter. Its base-only [dispatch boundary](foundation/workspace_lifecycle.h) avoids a reverse dependency from sessions/lifetime to the adapter. With optional 0020 applied, each opted-in normal window registers its adapter during BrowserView initialization, before native restore hints, even while horizontal. Sidebar presentation still waits for vertical mode. Keep `--myarc-workspace-sidebar` disabled until command safety and native restoration checks pass.

The canonical foundation payload now includes 16 owned files. Patch 0011 contains upstream hooks only; its owned helper and adapter changes live in that payload. After applying the optional native stack through 0011, run from Chromium's source root:

```sh
gn gen out/MyarcM0
autoninja -C out/MyarcM0 -j 8 workspace_lifecycle_check
out/MyarcM0/workspace_lifecycle_check
```

The executable checks exact-Profile registration, retained metadata and startup/restore/recovery-choice counters using opaque identity tokens. It creates no real Profile and establishes no browser recovery or quit durability. Affected native objects and the later 0018 full relink pass; fresh recovery runtime acceptance remains pending. Verify first-adapter/hint ordering, late first-window creation and reset re-emission with 200 or more tabs before enabling the renderer.

[Pending recovery choice candidate 0018](experiments/native-recovery-lifecycle.md) extends that shared barrier across consent, dialog deletion and native Restore handoff. Its helper, native fixture syntax/GN checks and full `chrome` link pass. Fresh actual Restore/discard acceptance remains with the parent; the prior process-crash failure stays recorded.

[Runtime mode bootstrap candidate 0019](experiments/native-workspace-mode-bootstrap.md) initializes opted-in controls when an existing horizontal window switches vertical, returns toolbar ownership on horizontal exit, and retains bindings across further toggles. Warm native switching passed; clean horizontal restore then late activation lost workspace identity. [Late-binding candidate 0020](experiments/native-late-workspace-bindings.md) separates adapter lifetime from sidebar presentation so native restore hints have a consumer. Its full build passes; fresh native acceptance remains pending. Renderer stays default OFF.

[AI Mode entrypoint candidate 0021](experiments/native-ai-entrypoints-off.md) suppresses unsupported native AI Mode controls only when both prototype switches are present. Its shared eligibility gate also omits the associated context-menu toggle. Full build and source checks pass; native acceptance remains pending. This does not implement provider modes or prove AI network/privacy enforcement.

[Palette intent candidate 0022](experiments/native-palette-intent.md) reuses the live palette for shortcut intent changes, preserves same-intent drafts and applies the empty-Space guard before reuse. Source checks and the full build pass; native fixtures and desktop acceptance remain UNRUN.

[Storage retry candidate 0023](experiments/native-storage-retry.md) exposes state-specific Retry loading/saving actions through the existing Profile-owned service. Its unavailable warning scrolls while native tabs remain available. Source checks and the full build pass; native fixtures and desktop acceptance remain UNRUN. Canonical 0001 carries the two SidebarView changes; apply 0023 after the unchanged optional stack through 0022.

[Current-address submission candidate 0024](experiments/native-palette-intent.md#candidate-0024-current-address-literal-submission) follows frozen 0023. Current intent leaves matches unselected until deliberate choice; new intent retains default selection. Full build, real-context syntax and fresh 83-file stack replay pass. Added native fixtures and fresh desktop acceptance remain UNRUN; canonical16 and all prior patch bytes are unchanged.

[Palette hover-focus candidate 0025](experiments/native-palette-hover-focus.md#candidate-0025-palette-local-hover-focus) follows frozen 0024. Palette results retain standard LabelButton state painting without menu-style hover focus changes. Full build, real-context syntax and fresh 83-file stack replay pass; added native fixtures and final-build desktop acceptance remain UNRUN. Shared HoverButton, canonical16, prior patches and baseline evidence are unchanged.

On every Chromium rebase, compare `PreserveUnknownData` against the producers in `BrowserLiveTabContext` and consumers in `browser_tabrestore`, including private glic/send-tab keys. Cleared known fields must stay absent; unrelated historical keys must survive.

## Local build recipe

Reviewed upstream instructions at `7ae71de816ba32868ff9f974c2716f04ebd9b860`: [Mac build](https://chromium.googlesource.com/chromium/src/+/7ae71de816ba32868ff9f974c2716f04ebd9b860/docs/mac_build_instructions.md), [Apple Silicon](https://chromium.googlesource.com/chromium/src/+/7ae71de816ba32868ff9f974c2716f04ebd9b860/docs/mac_arm64.md), and [Rust FFI](https://chromium.googlesource.com/chromium/src/+/7ae71de816ba32868ff9f974c2716f04ebd9b860/docs/rust/ffi.md).

Prerequisites: Apple Silicon Mac, APFS volume, Xcode with accepted license/first-launch setup and the Metal Toolchain component, Git, Python and `git-lfs` when LFS filters are configured. The candidate's official SDK setting is 27.0. Install Apple's missing Metal component with `xcodebuild -downloadComponent MetalToolchain`; verify `xcrun --find metal`. Use Chromium's fetched toolchains for the integrated build rather than substituting system Rust.

Run from the myarc repository root. Choose a new external checkout path with no spaces. These commands acquire large dependencies and run upstream hooks. Keep local logs, profiles and source outside this repository.

```sh
set -eu
REPO="$PWD"
WORK="$HOME/.cache/myarc-m0"
REV=8d208f20744ac6d4ce00cc3f9de6a14a9b8b926d  # "revision" in browser/upstream.json

mkdir -p "$WORK"
git clone https://chromium.googlesource.com/chromium/tools/depot_tools.git "$WORK/depot_tools"
git -C "$WORK/depot_tools" checkout dbc99f8b5b88e43a2b907d8ddd93c269d24c287e
export PATH="$PATH:$WORK/depot_tools"
export DEPOT_TOOLS_UPDATE=0
export DEPOT_TOOLS_METRICS=0
"$WORK/depot_tools/ensure_bootstrap" > "$WORK/bootstrap.log" 2>&1

mkdir -p "$WORK/chromium"
cd "$WORK/chromium"
gclient config --name src https://chromium.googlesource.com/chromium/src.git
# LiteRT's mirror has no LFS service. The macOS GN build uses its sources,
# not its prebuilt libraries. Keep this setting scoped to dependency checkout.
GIT_LFS_SKIP_SMUDGE=1 gclient sync --no-history --nohooks --revision "src@$REV" --jobs 8 > "$WORK/sync.log" 2>&1
# Stop on failure. Resume with this same sync command after fixing its cause.
test "$(git -C src rev-parse HEAD)" = "$REV"
test "$(git -C src/third_party/litert/src rev-parse HEAD)" = "86ae38de889076209e2eb71d9ac43f243226cb3a"
gclient runhooks > "$WORK/hooks.log" 2>&1
cd src
mkdir -p out/MyarcM0
cp "$REPO/browser/args.gn" out/MyarcM0/args.gn
gn gen out/MyarcM0 > "$WORK/generate.log" 2>&1
autoninja -C out/MyarcM0 -j 8 chrome > "$WORK/build.log" 2>&1
```

Execute each stage only after the preceding command succeeds. The checked-in [args.gn](args.gn) requests an arm64 release component build without debug symbols or remote execution. It is a development configuration, not signing/update configuration. It sets `myarc_app_icon = true`, which takes the release's myArc icon (`foundation/release/app.icns` and `Assets.car`), and `myarc_app_name = true`, which sets `CFBundleName` so the menu bar says myArc. It also sets `myarc_test_hooks = true`, which compiles the page-driven test hook that `tools/check_profile_isolation.sh` needs. Release builds never set it, and `BUILD.gn` refuses the two together. The dev bundle stays `Chromium.app` with Chromium's executable, bundle id and profile directory, and the About and Quit items still say Chromium.

Monitor free disk during checkout, hooks and compilation. The first local attempt used a 40 GiB free-space stop reserve, checked every five seconds; this is a local safety policy, not an upstream capacity guarantee. Do not delete unrelated files or disable browser security to finish a build. The successful resumed baseline segment took 2h 22m 37s. A later snapshot measured 37.6 GiB for source plus build output and 0.7 GiB for depot_tools. Fresh-build total time, peak storage/RAM and recurring runner cost remain unmeasured.

Once compilation succeeds, launch with a new disposable profile outside the repository:

```sh
out/MyarcM0/Chromium.app/Contents/MacOS/Chromium \
  --user-data-dir="$WORK/test-profile"
```

Do not point the experiment at an existing Chrome, Arc or Helium profile. Installation of an existing browser is not evidence that this source build works.

## Build the Rust/native experiment

From this repository, standalone checks need no Chromium checkout:

```sh
cargo fmt --all -- --check
rustfmt --check --edition 2024 browser/foundation/bridge.rs
cargo clippy --workspace --all-targets --locked -- -D warnings
cargo test --workspace --locked
```

Cargo uses pinned Rust 1.96.1. Chromium GN uses its fetched toolchain. The GitHub workflow covers standalone checks, not the external Chromium build.

### Chromium branch and patch exports

The `myarc` branch in the external checkout is the source of truth for upstream-file changes. It starts at the `revision` in [upstream.json](upstream.json). myarc-owned code is linked, not copied: `src/myarc` is an untracked symlink to [browser/foundation](foundation/BUILD.gn), whose `workspace` and `LICENSE` entries link to [crates/workspace](../crates/workspace/src/lib.rs) and the repository license. Edits in this repository take effect on the next build with no copy step. The checkout's `.git/info/exclude` hides the link from Chromium diffs.

`browser/patches/chromium/` holds one generated patch per changed upstream file, at the file's Chromium path plus `.patch`. The numbered stack in [patches/legacy](patches/legacy/README.md) is historical and no longer applied.

After the unmodified build, set up a checkout at the pinned base:

```sh
SRC="$WORK/chromium/src"
git -C "$SRC" config --local user.name bitbonsai
git -C "$SRC" config --local user.email 44185+bitbonsai@users.noreply.github.com
python3 tools/export_patches.py --apply "$SRC"
git -C "$SRC" switch -c myarc
git -C "$SRC" commit -m "Apply myarc patch exports"
cd "$SRC"
gn gen out/MyarcM0
autoninja -C out/MyarcM0 -j 8 chrome myarc:bridge_check myarc:workspace_unittests
out/MyarcM0/bridge_check
out/MyarcM0/workspace_unittests
out/MyarcM0/Chromium.app/Contents/MacOS/Chromium \
  --user-data-dir="$WORK/native-test-profile" \
  --no-first-run --no-default-browser-check --myarc-foundation
```

The flag adds `Test Space: Everyday`. Activating it runs `rename_space` in Rust and changes the label to Research, then back on the next activation. Each toolbar owns one transient workspace; closing it discards that state. Browser Spaces, import and persistence remain unimplemented. The control is omitted without the flag.

`--apply` refuses a checkout whose HEAD is not the base revision. It applies every export with `git apply --index`, then creates the symlink and its exclude entry.

Commit upstream-file changes on the `myarc` branch, then regenerate and check the exports from this repository:

```sh
python3 tools/export_patches.py
python3 tools/export_patches.py --check
```

The first command rewrites `browser/patches/chromium/` and deletes stale patches. `--check` fails when an export differs from the branch or fails `git apply --cached --check` against a clean base tree in a temporary index. Both read committed branch state, so uncommitted checkout edits are not exported. They use `~/.cache/myarc-m0/chromium/src` unless `--src` names another checkout, so CI cannot run them.

MA-002.c reapplied the legacy 0001 patch on a new branch at `8d208f20744ac6d4ce00cc3f9de6a14a9b8b926d`, then ran dependency sync/hooks, GN generation and the build/check commands again. Keep the root checkout unmanaged during sync, as in the generated `.gclient`, so sync preserves applied changes. Verify the checked-out commit and identity before compiling. The recorded run reused the output directory; it was an incremental rebuild, not a second fresh-output timing measurement. This immediate-child revision rolls a PHP test dependency and is a weak measure of future browser/security-update porting cost.

## Release build

The myArc release build is a static release build from [args-release.gn](args-release.gn): arm64, no symbols, H.264/AAC (`proprietary_codecs`, `ffmpeg_branding = "Chrome"`), no Widevine, no UnRAR (its license conflicts with GPL-3.0). Its GN arg `myarc_release` does three things, and dev builds without it are unchanged:

- Branding: `branding_file_path` selects [release/BRANDING](foundation/release/BRANDING), so the build produces `myArc.app` with bundle id `dev.myarc.browser`. A merged plist key sets the profile directory to `~/Library/Application Support/myArc`, apart from Chromium and dev builds. The icon comes from `design/brand/assets/myarc-matte.png`; regenerate it with `tools/make_app_icons.sh`. Menus and settings still say Chromium, since those strings come from Chromium's resources.
- myArc mode: at startup, before features load, [release_switches.cc](foundation/release_switches.cc) migrates a legacy `myArc Nightly` profile directory if present and adds `--myarc-visual-parity`, `--myarc-workspace-sidebar`, `GlassFrame`, disabled `InitialWebUI` and `--no-first-run` to the browser command line unless already given. Skipping first run hides Chromium's branded welcome page. With both myArc switches, a new profile starts with vertical tabs, so the sidebar shows on first launch.
- Packaging: `tools/package_release.sh` copies the app to `~/.cache/myarc-m0/release/<date>/stage/myArc.app`, checks `otool -L` for build-tree paths, signs and verifies it, then writes a compressed DMG with `tools/make_dmg.sh`: an Applications link, the Retina background from `tools/dmg/`, a fixed icon layout from `tools/make_dmg_layout.py` and the app icon as the volume icon. It prints the size, SHA-256 and the `site/release.json` values.

From Chromium's source root:

```sh
mkdir -p out/MyarcRelease
cp "$REPO/browser/args-release.gn" out/MyarcRelease/args.gn
gn gen out/MyarcRelease
nice -n 10 autoninja -C out/MyarcRelease -j 14 chrome
"$REPO/tools/package_release.sh"
```

The build uses its own output directory, so it does not take `/tmp/myarc-build.lock`. With a Developer ID and the `myarc-notary` notarytool keychain profile, the script signs with the hardened runtime, has Apple notarize the app and the DMG and staples both; `NOTARIZE=0` skips that. It embeds [Sparkle](https://sparkle-project.org) 2.10.1, which `tools/fetch_sparkle.sh` downloads and checks against a pinned SHA-256, signs Sparkle's helpers, writes `CFBundleVersion` as `YYYYMMDD.N` from the release label, and signs the DMG with the EdDSA key that Sparkle's `generate_keys` keeps in the login keychain under the account `myarc-sparkle`. Its public half is `SUPublicEDKey` in the script. At startup the release build loads Sparkle from the bundle ([updater_mac.mm](foundation/updater_mac.mm)), checks `https://myarc.dev/appcast.xml` once a day and adds Check for Updates… to the myArc menu. Dev builds have no Sparkle. Chromium's own updater stays off, since `enable_updater` needs Chrome branding. Hooks builds take `--myarc-test-update-feed=<URL>`, which `tools/check_updates.sh` uses to test updates against a local appcast.

Only static builds check for dangling pointers. On macOS, `build_overrides/partition_alloc.gni` turns PartitionAlloc off in component builds, so `out/MyarcM0` has `enable_backup_ref_ptr_support` and `enable_dangling_raw_ptr_checks` off and never sees a `raw_ptr` outlive its object. The release build has both on, and the first dangling pointer crashes it. To run the hook-driven checks such as `tools/check_onboarding.sh` with those checks on, add `myarc_test_hooks = true` and `myarc_release = false` to `out/MyarcRelease/args.gn` (BUILD.gn refuses hooks in a release build), build under the lock and pass `out/MyarcRelease/myArc.app`. Only myArc's own targets rebuild. Copy `args-release.gn` back and build again before packaging.

## Runtime regression checks

The [native fixture instructions](../tests/fixtures/browser/README.md) cover marked disposable profiles, expected-PID/version checks, causal extension on/off probes, process-restart verification and renderer/private-storage smoke checks. `tools/check_browser_foundation.mjs` is a privileged developer test client. It is separate from product CLI/MCP authorization and runs manually against the external browser build.

## Run record, 2026-10-24

- Host preflight: macOS 26.7, arm64, 48 GiB RAM, 15 logical CPUs, APFS, Xcode 27.0 (`27A266a`), macOS SDK 27.0. Initial available disk was approximately 220 GiB. Signing identities and credentials were not inspected.
- Candidate: Chromium `158.0.8122.0`, revision in the pin. Source checkout reached that exact revision.
- First sync ran from 06:20:05 to 06:30:05 UTC and failed in LiteRT checkout: `git-lfs: command not found`. No hooks, compilation or launch occurred in that attempt. Partial dependencies were retained.
- Installed Git LFS 3.8.1 and resumed the same pinned sync. Dependency sync and upstream hooks passed. First GN invocation failed because pinned depot_tools lacked bootstrapped Python (`python3_bin_reldir.txt not found`). Ran its supported `ensure_bootstrap` without updating the pin, then generation passed.
- First build scheduled at 06:36:24 UTC and failed before compilation because LiteRT's earlier failed checkout had no valid HEAD and lacked `tflite/converter/schema/schema.fbs`. A direct repair then reached the mirror's LFS endpoint, which returned HTTP 405. Restored only this generated dependency at its pinned revision with process-scoped `GIT_LFS_SKIP_SMUDGE=1`; its Git tree is clean, required source exists, and generated Ninja files contain no references to its prebuilt-library paths. No global LFS configuration or upstream source was changed.
- Second build completed 1,155 steps before ANGLE failed on missing Metal Toolchain. Apple's `xcodebuild -downloadComponent MetalToolchain` installed component `27A266a`; `xcrun --find metal` then succeeded. Incremental build resumed at 06:40 UTC with eight jobs.
- The resumed unmodified build passed at 09:03:03 UTC after starting at 06:40:26 UTC. Launched the resulting Chrome 158 binary and exercised a synthetic local form. A saved localStorage value survived reload and was absent from a separate user-data directory. This is a narrow smoke check, not browser-Profile/private-mode isolation evidence.
- Initial native integration passed six core tests under Cargo and GN, seven C++/Rust checks including 1,000 construction/rename/destruction cycles, and an accessibility click followed by focused Space-key activation of the toolbar control. Keyboard access needed explicit `FocusBehavior::ALWAYS`. No sanitizer or cross-thread violation test was run.
- The packaged patch applied without conflicts at both pins. GN generation, `chrome`, six GN Rust tests and seven bridge checks passed on each. Dependency sync/hooks passed after the second application. The native accessibility-click/Space-key sequence also passed on the rebuilt second revision. Exact build commits and limits are in [initial evidence](evidence/foundation.json); later runtime cases are [recorded separately](evidence/runtime.json).
- Fresh native-profile retest: the user installed uBlock Origin Lite `2026.1021.1354`, ID `ddkjiahejlhfcafbddmgiahcphecmpfh`, through Chrome Web Store; native management reported FROM_STORE. Enabled/re-enabled requests returned an extension-local empty resource, while the disabled control reached the expected advertising origin/path. A normal browser close and changed-PID restart preserved the enabled state and filtering. Version-changing updates, removal and native messaging remain untested. Earlier stock-Chrome fallback and missing-file attempts remain invalid compatibility evidence.
- Renderer crash/reload preserved acknowledged localStorage while the browser PID stayed unchanged. Off-the-record storage was separate from normal storage and absent in a fresh private context after disposal. These are narrow browser checks; production workspace durability, full persistent-Profile/cookie/history isolation and private-data disk forensics remain unverified.
- A default-context `Target.createTarget` request aborted the browser on a blocking-disallowed assertion in `Profile::CreateProfile`. Isolated on Chromium 159: upstream `chrome/browser/devtools/protocol/target_handler.cc` (and `ChromeDevToolsManagerDelegate::CreateNewTarget` for `/json/new`) called `ProfileManager::GetLastUsedProfile()`, which re-creates an unloaded Profile synchronously on the UI thread; on macOS the Profile unloads about 50 ms after its last window closes. No myArc patch was involved. Both now use `GetLastUsedProfileIfLoaded()`, like `Target.getBrowserContexts`, and fail with `Default browser context is not loaded` instead of doing blocking disk work; thread checks stay on. The regression client still reuses an existing normal tab. Launch also emits the unresolved duplicate `ANGLESwapCGLLayer` warning. Signed updates, maintenance owner, backup runner and recurring budget remain open.

## Rust and page-control findings

The pinned [Rust guide](https://chromium.googlesource.com/chromium/src/+/7ae71de816ba32868ff9f974c2716f04ebd9b860/docs/rust/README.md) documents `rust_static_library` and Cxx. The experiment now uses that route with upstream Cxx 1.0.202. Safe core code forbids unsafe. Cxx-generated interoperation is isolated in the GN bridge target.

C++ owns a `rust::Box` for the control's lifetime. Borrowed strings last only through the synchronous call; results own their strings. Names are limited to 128 UTF-8 bytes, with explicit validation errors and no mutation on rejection. Views callbacks stay on the UI sequence, with debug sequence assertions. There is no asynchronous work or cancellation queue in this bounded command. It has no explicit panic path; this is not a general thread-safety, sanitizer or durability proof.

For MA-011, inspected these upstream interfaces at the same revision:

- [`DevToolsAgentHost`](https://chromium.googlesource.com/chromium/src/+/7ae71de816ba32868ff9f974c2716f04ebd9b860/content/public/browser/devtools_agent_host.h) supports attaching an in-process client to selected `WebContents` and dispatching protocol messages without starting a remote debugging server.
- [`DevToolsAgentHostClient`](https://chromium.googlesource.com/chromium/src/+/7ae71de816ba32868ff9f974c2716f04ebd9b860/content/public/browser/devtools_agent_host_client.cc) defaults to trusted access, permitted URL/frame attachment and local-file reads/writes. A restricted adapter must override those permissive defaults. Raw protocol forwarding is unsuitable for the product.
- The upstream extension debugger implementation uses this attachment route. Its presence establishes an integration candidate, not sufficient authorization for myarc.

Proposed narrow experiment: browser-owned grant selects one ordinary tab/Profile and origin; a restricted in-process client obtains bounded semantic observation, resolves a current element reference, performs one synthetic-site action, then observes the changed result. Map typed commands to an allowlist, reject arbitrary evaluation/target attachment, and keep document revision and scope checks inside the browser. Recheck redirects/frames; Stop must revoke queued/new actions and detach the client. External IPC still needs authenticated same-user access. Test both permitted and denied contexts before claiming feasibility.

This product-adapter proposal remains source-level investigation. Agent-browser checks the motion study; a separate developer CDP client now checks bounded native runtime cases in disposable profiles. Neither implements or proves myarc's scoped adapter, CLI, MCP, consent UI or Stop behavior. See the [control contract](../docs/CONTROL-PROTOCOL.md).

## Export and maintenance blockers

MA-003.a now has one privately supplied Markdown export and an [invented structural counterpart](../tests/fixtures/arc-markdown/README.md). Space labels, named groups and ordered URL lists are observed. The built-in export action is user-confirmed. Producing-build binding, Favorites ownership and nested-folder representation remain unverified. The sample omits Profile identities and tab titles. Raw data, fingerprints, screenshots and reference media stay outside the repository. The motion study remains separate from export-format evidence. Follow [migration boundaries](../docs/MIGRATION.md).

The [dependency/license inventory](evidence/dependency-licenses.json) lists 318 metadata entries discovered for `//chrome:chrome` at Chromium `dddaafb376caed960222ec039fe068737c3bb2db`, including optional version and revision fields. Every entry carries a license and a license file path. The collector still reports eight directories without metadata, and `unresolvedErrors` is empty: each collector error is classified in `metadataErrorResolutions` with the evidence behind it. Catapult ships its tracing JavaScript with a BSD-3-Clause notice but has no top-level metadata file, Crashpad's nested zlib is one Apache-2.0 header pointing at the `third_party/zlib` entry, Perfetto's proto subdirectories are schemas covered by the Perfetto entry, `third_party/rust` is a grouping directory whose crates are listed individually, Crubit is build-only, and SwiftShader's LLVM 10 and marl sources compile into the shipped `libvk_swiftshader`.

Four points stay open. `Shipped: yes` is upstream metadata rather than a check of a packaged bundle. The graph follows the macOS arm64 GN args and includes build-only tooling. Chromium's development credits are still a sample page: set `generate_about_credits=true` for real notices, and treat a successful generation as no proof that metadata errors are gone. The inventory covers Chromium only; third-party code **myArc** itself bundles is recorded in [ATTRIBUTION.md](../ATTRIBUTION.md).

The current component app has an ad-hoc linker signature, no team identifier or sealed resources, and fails strict bundle verification with `code has no resources but signature indicates they must be present`. It is a local development build, unsuitable for distribution. Signing/notarization and authenticated update rehearsal remain open; signing identities were not inspected.

Before accepting the foundation, identify security triage and signing/update owners, primary/backup build capacity, recurring costs and absence coverage. An available workstation establishes neither funding nor ownership. Upstream licenses remain separate from this repository's GPL-3.0 license. Helium, native messaging, DRM and codecs remain unevaluated.
