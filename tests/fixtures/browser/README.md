# Native Chromium regression fixture

[index.html](index.html) is an original local form that writes one invented note to browser localStorage. It implements no myarc workspace rules. The [developer test client](../../../tools/check_browser_foundation.mjs) exercises real browser behavior, separate from production CLI/MCP control.

## Run

Requires Node 22+, Python 3 and the compiled Chromium candidate from [the foundation recipe](../../../browser/README.md). Use a fresh, disposable profile and keep an ordinary test tab open. The client checks the candidate version and expected browser PID before navigation. A marker prevents accidental use of an unmarked profile; these privileged checks remain developer tooling, not an authorization system.

From the repository root, with `WORK` and `SRC` from that recipe:

```sh
PROFILE=$(mktemp -d "$WORK/runtime-profile.XXXXXX")
printf 'Owned synthetic M0 browser test profile\n' > "$PROFILE/.myarc-m0-test-profile"
python3 -m http.server 8766 --bind 127.0.0.1 --directory tests/fixtures/browser &
SERVER_PID=$!
"$SRC/out/MyarcM0/Chromium.app/Contents/MacOS/Chromium" \
  --user-data-dir="$PROFILE" --no-first-run --no-default-browser-check \
  --myarc-foundation --remote-debugging-address=127.0.0.1 \
  --remote-debugging-port=0 http://127.0.0.1:8766/ &
BROWSER_PID=$!
```

Wait for the native window. Install uBlock Origin Lite `2026.1021.1354`, ID `ddkjiahejlhfcafbddmgiahcphecmpfh`, through Chrome Web Store in that test profile. The tested configuration grants its website access. Neither the extension nor its code is bundled here. Keep personal browsing out of this profile.

```sh
node tools/check_browser_foundation.mjs "$PROFILE" "$BROWSER_PID" extension
node tools/check_browser_foundation.mjs "$PROFILE" "$BROWSER_PID" runtime
```

The extension scenario temporarily disables and re-enables the named extension. It visits the public example.com page and fetches an advertising resource without executing it or sending credentials. This negative control requires internet access. Enabled filtering must return an extension-local replacement or a blocked-client error; disabled filtering must produce a response from the expected advertising origin/path. A resolved fetch alone proves neither network access nor blocking.

Quit only the test Chromium instance normally, then repeat its launch command with the same `PROFILE` and flags. Set `BROWSER_PID=$!` to the new process before running:

```sh
node tools/check_browser_foundation.mjs "$PROFILE" "$BROWSER_PID" restart
```

The extension scenario saves its browser PID in the marked profile. The restart scenario rejects the unchanged PID and verifies the enabled state and filtering effect. It leaves the extension installed. Stop the owned fixture server afterward with `kill "$SERVER_PID"`, and quit the test browser to close its developer debugging endpoint.

## Workspace generic Unpin probe

`workspace-pin` exercises the established generic extension Unpin contract through the original [MV3 fixture manifest](workspace-pin-extension/manifest.json) and [worker](workspace-pin-extension/worker.js). It requires the current native stack, including command-safety 0012 and recovery-anchor 0016. The workspace renderer stays off by default; these flags enable it only in this disposable test browser. One real Chromium run passed; see [bounded native evidence](../../../browser/evidence/workspace-saved-identity.json).

Use a fresh marked profile with exactly one ordinary tab, opened on the standard loopback fixture. Seed the real vertical-tabs preference **before startup**; changing it in an already running window does not construct the adapter. Run from the repository root, with no existing process using this new profile:

```sh
REPO="$PWD"
WORK="$HOME/.cache/myarc-m0"
SRC="$WORK/chromium/src"
PROFILE=$(mktemp -d "$WORK/workspace-pin-profile.XXXXXX")
printf 'Owned synthetic M0 browser test profile\n' > "$PROFILE/.myarc-m0-test-profile"
mkdir "$PROFILE/Default"
printf '{"vertical_tabs":{"enabled":true}}\n' > "$PROFILE/Default/Preferences"
python3 -m http.server 8766 --bind 127.0.0.1 --directory tests/fixtures/browser &
SERVER_PID=$!
"$SRC/out/MyarcM0/Chromium.app/Contents/MacOS/Chromium" \
  --user-data-dir="$PROFILE" --no-first-run --no-default-browser-check \
  --myarc-visual-parity --myarc-workspace-sidebar \
  --enable-features=GlassFrame --disable-features=InitialWebUI \
  --load-extension="$REPO/tests/fixtures/browser/workspace-pin-extension" \
  --remote-debugging-address=127.0.0.1 --remote-debugging-port=0 \
  http://127.0.0.1:8766/ &
BROWSER_PID=$!
```

Wait for the native workspace window, then run:

```sh
node tools/check_browser_foundation.mjs "$PROFILE" "$BROWSER_PID" workspace-pin
```

The client verifies candidate version/PID, reuses the single exact fixture target, briefly visits `chrome://version/` to check its actual Profile path and test flags, then returns to the synthetic form. It requires a persisted, selected Temporary item before any extension mutation. Missing renderer, stale saved state, wrong Profile or ambiguous tabs fail the probe.

A single CDP `ServiceWorker.startWorker` request wakes only the known fixture scope, including an idle worker. The client attaches to its exact script target and verifies context, runtime ID and full manifest. Worker attachment lasts for this check and is detached afterward; normal MV3 idle shutdown can resume. It adds no keepalive or background mutation. Worker loading/startup failure is a concrete blocker. Unbranded Chromium supports local `--load-extension`; branded builds, Enhanced Safe Browsing or managed policy may reject it. Keep those protections intact and report the failure rather than add bypass flags.

Through real `chrome.tabs.update`, the worker requests `pinned:true` for the single active, nonprivate fixture tab. The client awaits its actual native pin and the same item ID becoming a persisted Profile Favorite in `Default/myarc-workspace-v1.json` (placement `2`, owner equal to `profile_id`, canonical URL equal to the fixture URL). It then requests `pinned:false`, requiring native pin to remain true and saved identity/placement to remain unchanged. Five actual tab/disk read-backs span queued projection/write turns. Reads are capped at 64 KiB for this fresh single-tab probe; worker/disk readiness checks use a ten-second deadline and individual CDP requests time out after fifteen seconds.

The fixture has only the `tabs` permission, which grants tab metadata access across this disposable Profile. Code restricts its operations to the exact loopback URL and explicit tab ID. It has no host permissions, content scripts, web-accessible resources or message listeners. Its manifest key is public test identity, not a credential. Privileged test CDP invokes its globals directly; this is not a web-message control interface or product authorization system.

The synthetic Favorite is deliberately left saved for the parent's separate native UI Unsave check. A rerun requires another fresh profile. Quit only this owned browser normally and stop the owned server with `kill "$SERVER_PID"` after native follow-up. No extension is disabled or uninstalled by this mode. It proves neither explicit UI Unsave nor restart/crash durability, and does not execute C++ browser tests.

Local checks, without launching a browser:

```sh
node --check tools/check_browser_foundation.mjs
node --check tests/fixtures/browser/workspace-pin-extension/worker.js
node --test tools/check_browser_foundation.test.mjs
python3 tools/check_docs.py
```

The four existing MV3/CLI tests cover manifest identity/permissions, fixture argument/target guards and API forwarding/errors, plus CLI rejection. Their API doubles establish fixture behavior only. The parent ran the native scenario once successfully, then used the actual sidebar menu to remove the Favorite. The same live item became Temporary, its saved URL cleared and actual extension read-back reported native pin false. A further native close/reopen check retained saved identity while creating a new native tab. These observations establish the named journeys, not restart/crash durability or C++ browser-suite execution. A settled unstyled HTTP fixture also exposed an ordinary-page transparency bug; renderer remains off by default.

## Profile isolation check

`tools/check_profile_isolation.sh` checks that two Profiles share no browser data (BC-001). It takes the build lock, starts the fixture server if port 8766 is free and launches the build in the background with a marked user-data dir under `$TMPDIR`, `--use-mock-keychain`, a log file, `--myarc-capture-profile-swap=cdp` and `--myarc-test-extension` pointing at [isolation-extension](isolation-extension/manifest.json). The build needs the GN arg `myarc_test_hooks = true`, which [browser/args.gn](../../../browser/args.gn) sets and the nightly never does; the script stops with a message when the build's `args.gn` lacks it. Under the capture switch the build reads requests from the titles of tabs on `http://127.0.0.1:8766`, never off-the-record ones, and acts in the shown window of the requesting tab's group, so the client never sends input to the screen. The requests are `myarc-swap:<n>:create`, `swap`, `swap-twice`, `tab`, `palette:<text>`, `extension`, `close` (as the close button does), `close-profile` (as "Close all windows" does) and `no-restore` (the requesting tab's Profile opens a new window at the next launch). `extension` loads only the path given on the command line, never one from a page. Then it runs three phases of `tools/check_browser_foundation.mjs`:

- `profile-isolation`: Profile A visits a unique URL and sets a cookie, a localStorage key, an IndexedDB database and a service worker from [isolation-sw.js](isolation-sw.js). Creating a Space in new Profile B swaps the window in place. B must see an empty `document.cookie`, none of A's data and no service worker, and its history and command bar must return nothing for A's URL. B then sets its own data, the window swaps back and A must see none of B's. Each side's own URL is found first, so an empty search counts. Before the swap, A turns on developer mode through `chrome.developerPrivate` on `chrome://extensions` (Chromium disables unpacked extensions without it, and the pref is protected, so it can't be seeded) and loads the test extension. Its content script marks fixture pages with its ID. A must list it as enabled and show the mark; B must list nothing by that name and show no mark.
- `profile-isolation-restart`, after a relaunch with `--restore-last-session`: both sides keep their own data and lack the other's, the extension still runs in A only, and the same searches pass after a swap each way. The restored window that stays ordered out was never shown, and its page must report `hidden` and run no animation frames, before and after it loads another page. Last, the shown Profile is set to open a new window at the next launch.
- `profile-isolation-group`, after a relaunch without `--restore-last-session`: only the Profile ordered out at quit restores, so its group has no shown window, and its window must come on screen by itself. Its page gets a beforeunload handler with a user gesture. Two back-to-back swaps must leave one dropped stale swap in the log. Closing the shown window must bring the ordered-out one on screen with its beforeunload prompt, and it stays after the client answers Stay. After another swap, closing every window of the other Profile must bring it back on screen instead of closing it. A title request from a page on another origin must be ignored.

Each phase quits through CDP `Browser.close` and then reads `Network/Cookies` and `History` in both Profile directories with `sqlite3`: each holds only its own cookie and URL. `KEEP=1` keeps the user-data dir. Local tests for the log, file and extension checks run with `node --test tools/check_browser_foundation.test.mjs`.

## Scope and limits

- Renderer check deliberately crashes the selected renderer, reloads it and checks acknowledged localStorage, with the browser PID unchanged. It does not prove automatic workspace recovery.
- Off-the-record checks verify localStorage separation from the normal context and absence in a newly created private context after disposal. Cookie/history isolation, disk forensics and production workspace private-data handling remain untested.
- Native toolbar activation is a separate macOS accessibility/keyboard check. The Node client covers neither full UI accessibility nor product CLI/MCP grants.
- The candidate aborted once when default-context `Target.createTarget` entered synchronous Profile creation on the browser UI thread. The client reuses an existing ordinary tab and creates additional targets only inside explicit off-the-record contexts. The default-profile failure remains unresolved; upstream-versus-patch origin has not been isolated.
- Extension version-changing updates, removal and native messaging remain untested. These checks run manually with the external browser build; GitHub's standalone Rust workflow does not run them.
