# myarc CLI parity with agent-browser

Date: 2026-11-29
Status: Phase 1 implemented in `crates/control` and `crates/myarc-cli` on `2026-11-29`; the Chromium wiring of the four new actions is pending. Scope decided 2026-11-29: release builds stay Agent Space only, test builds also reach normal Spaces and Favorites.
Builds on [.plans/2026-11-29-cli-test-gaps.md](2026-11-29-cli-test-gaps.md), which names the four gaps agents hit today.

## Where things stand

The registry in `crates/control/src/lib.rs` implements `tabs.list`, `tab.open|activate|close|navigate|back|forward|reload`, `page.snapshot|screenshot|click|fill|select|press|scroll|wait` and the `space.*` commands. `session.*`, `node.move`, `tab.pin|archive|restore`, `import.*` and `workspace.export` are registered with `implemented: false`. Every tab and page command goes through `agent_tab()` (`crates/control/src/lib.rs:604`), which answers `denied` for any tab outside the Agent Space. Approval in `crates/control/src/ipc.rs` (`Approval::decide`) is a yes or no per client name, with no scope attached.

On the Chromium side, `browser/foundation/control_tabs.cc` runs page actions through the renderer actor tools. `chrome/common/actor.mojom` already offers `MouseMoveAction`, `DragAndReleaseAction`, `ScrollToAction`, `ClickCount` (single or double) and `TypeAction` modes, so hover, drag, double-click and scroll-into-view need no new renderer code.

Short CLI commands live in `crates/myarc-cli/src/short.rs`, and `crates/myarc-cli/src/mcp.rs` turns each registry command into an MCP tool (`space.create` becomes `space_create`). New commands show up in MCP with no extra code, so most of the work sits in the registry and the browser, and the CLI only parses arguments.

## 1. Capability gap matrix

Priority means P0 blocks agents from dropping agent-browser for myArc's own testing, and "test builds" marks commands that exist only with `myarc_test_hooks`. P1 covers common agent journeys and, like the done rows, ships to everyone in the Agent Space, P2 is useful but rare, and Non-goal stays out per CONTROL-PROTOCOL.md.

| agent-browser | myarc today | Priority | Notes |
| --- | --- | --- | --- |
| `open <url>` | `open` (`tab.open`) | done | Agent Space only |
| `tab list` | `tabs` (`tabs.list`) | P0, test builds | Release stays Agent Space only; test builds add other Spaces, a `space` field and an `active` flag |
| `tab <n>` | `use <tab>` | P0, test builds | Same split as `tab list` |
| `tab close` | `close` | P0, test builds | Same split as `tab list` |
| `tab new` | `open` | done | |
| Active tab of a window | missing | P0, test builds | New `tab.current`, plus `active` in `tabs.list` |
| `back`, `forward`, `reload` | same | done | |
| `snapshot` (`-i`) | `snapshot` (`-i`) | done | |
| `snapshot -c`, `-d`, `-s` | missing | P2 | `-i` covers most use; `-d` is cheap CLI-side |
| `click` | `click` | done | |
| `dblclick` | missing | P1 | `ClickCount::kDouble` |
| `hover` | missing | P0 | `MouseMoveAction` |
| `focus` | missing | P1 | Focus without click side effects |
| `fill` | `fill` | done | |
| `type` (append) | missing | P1 | `TypeAction` without `kDeleteExisting` |
| `keyboard type` / `inserttext` | missing | P2 | `fill` covers most cases |
| `press` with chords (`Control+a`) | single keys only | P1 | Add modifiers to `actions::parse_key` |
| `check` / `uncheck` | `click` | P1 | Click only when the state differs; report the new state |
| `select` | `select` | done | Single value; multi-select P2 |
| `drag <src> <dst>` | missing | P1 | `DragAndReleaseAction`; split view drag tests need it |
| `scroll` | `scroll` | done | |
| `scrollintoview` | missing | P1 | `ScrollToAction` |
| `wait <sel\|ms>` | `wait` (load only) | P1 | Add `text`, `url`, `ref` gone or present, fixed delay |
| `screenshot` | `screenshot` | done | Viewport only; element and full page P2 |
| `get text\|value\|attr\|title\|url\|count\|box\|styles` | snapshot gives text, value, title, url | P1 | `page.get {ref, what}` for `box` and `attr`; `styles` via `eval` |
| `is visible\|enabled\|checked` | snapshot states | done | States print in the outline |
| `find role\|text\|label ...` | missing | P1 | CLI-side match over the latest snapshot, then a ref action; no new browser code |
| `eval <js>` | missing | P0, test builds | Compiled out of release, see section 2 |
| `console`, `errors` | missing | P1 | Read-only buffer per tab, bounded; useful for myArc's own pages |
| Dialogs (alert, confirm, prompt) | missing | P1 | A modal dialog blocks every later action today; add `page.dialog accept\|dismiss` |
| Frames | same-origin only | P1 | Already explicit; cross-origin frames stay unreachable |
| `mouse move\|down\|up\|wheel` (coordinates) | missing | P2 | Protocol requires a fresh screenshot and viewport revision first |
| `upload` | missing | P2 | Needs a file grant |
| `download` | missing | P2 | Needs a destination grant |
| `pdf` | missing | P2 | |
| `set viewport\|media` | missing | P2 | `media dark` would help dark mode checks |
| `batch` | missing | P1 | CLI only, runs short commands in order over one connection |
| `diff snapshot` | `changes` after each action | done | |
| `highlight` | missing | P2 | |
| `set headers\|offline\|geo\|device`, `network route\|requests\|har` | missing | Non-goal | Network interception is unrestricted CDP territory |
| `cookies`, `storage`, `state save\|load`, `auth` vault | missing | Non-goal | Credential and cookie export are out by protocol |
| `connect <port>`, `--cdp`, `inspect` | missing | Non-goal | myArc never exposes a debug port as the product |
| `trace`, `profiler`, `record`, `vitals`, `react`, `stream`, `dashboard`, `chat` | missing | Non-goal | Developer tooling outside the control surface |
| `clipboard` | missing | Non-goal | System clipboard is outside page scope |
| `--session`, `--profile`, `--state` | Profile pinned at approval | Non-goal | myArc Profiles and Spaces replace them |

Not in agent-browser but needed here, from the test-gaps plan: pre-approval for throwaway test Profiles that carry `.myarc-m0-test-profile` (P0, test builds).

## 2. Scoping and security model

### Release builds

Release builds keep today's model unchanged. Every tab and page command reaches only the Agent Space of the host's Profile, and `agent_tab()` keeps answering `denied` for anything else. There are no Space grants, no Profile scope, no Favorites access, no `eval`, no `tab.current` and no pre-approval. The Phase 1 and Phase 4 commands (hover, dblclick, focus, scrollintoview and the P1 journeys) ship here, inside the Agent Space only.

### Test-hook builds

A test-hook build is one with the GN arg `myarc_test_hooks`, which the existing BUILD.gn assert already forbids in release. Only these builds add:

- Tab and page commands on tabs in any normal Space and on Favorites of the host's Profile, with an optional `space` parameter on `tabs.list`. Favorites hold pinned links, so scoping them is the same live-tab re-check as a normal Space.
- `tab.current`, the active tab of the host's window.
- `page.eval`, described below.
- Auto-approval for a Profile that carries `.myarc-m0-test-profile`, so throwaway Profiles skip the Allow card.

Private windows and other Profiles stay out even here, and the Profile tag in tab handles keeps enforcing that. A normal client approval still applies; test builds need no new card. Test builds add no control dot or Stop button in a normal Space or Favorites: the Agent Space indicator is enough for test runs, and the client's own approval card still records consent.

### Compiling it out

A cargo feature `test-hooks` on `crates/control` gates the registry entries, parameters and handlers above. GN turns it on for the bridge and for the bundled `myarc` only when `myarc_test_hooks` is set, and the C++ handlers sit under `BUILDFLAG(MYARC_TEST_HOOKS)`. So a release build's `myarc commands --all` and MCP `tools/list` never show them, and a release browser answers `unsupported` even when a test-built CLI sends one.

### eval

`page.eval {tab, expression}` runs in an isolated world on the main frame, which sees the DOM without touching page globals. The expression is at most 16 KiB, the result is serialised JSON of at most 64 KiB, and evaluation stops after 5 seconds with `timeout`.

### Where it is enforced

Scope checks run in `crates/control` before a plan reaches the browser, and again in `control_tabs.cc` against the live tab, as the URL checks do today. CLI flags never widen anything themselves. MCP gets the same registry entries, so CLI and MCP stay identical in each build.

## 3. Architecture and file-by-file changes

### crates/control

- `Cargo.toml`: add the `test-hooks` feature, off by default.
- `src/lib.rs`: keep `agent_tab()` as the release path. Under `test-hooks`, a `scoped_tab()` also accepts tabs in normal Spaces of the host Profile, `tabs.list` takes `space` and returns `space` and `active` per tab, and the registry gains `tab.current` and `page.eval`. Add registry entries for everyone: `page.hover`, `page.dblclick`, `page.focus`, `page.scroll_into_view`, `page.drag`, `page.type`, `page.check`, `page.get`, `page.dialog` and `page.console`. `session.*` stays unimplemented.
- `src/actions.rs`: new `ActKind` variants (`Hover`, `DoubleClick`, `Focus`, `ScrollIntoView`, `Drag { to }`, `Type { text }`, `Check { on }`), modifier chords in `parse_key`, and eval bounds under `test-hooks`.
- `src/ipc.rs`: under `test-hooks`, auto-allow a hello when the host Profile carries the marker. The approval flow is otherwise unchanged.
- `src/snapshot.rs`: nothing for P0. `find` matching uses its outline parser if it is moved out of `short.rs`.
- Tests: `tests/tabs.rs` checks that a normal-Space tab is `denied` without the feature and reachable with it, `tests/actions.rs` covers new kinds and chords, `tests/control.rs` checks that the registry without the feature lacks `tab.current` and `page.eval`, and `tests/dogfood.rs` runs end to end against the stub. CI runs `cargo test` both with and without `--features test-hooks`.

### crates/myarc-cli

- `Cargo.toml`: forward `test-hooks` to `myarc-control`.
- `src/short.rs`: for everyone, parse `hover`, `dblclick`, `focus`, `scrollintoview`, `drag @a @b`, `type @e1 <text>`, `check`/`uncheck`, `get <what> [@ref]`, `find <locator> <value> <action>`, `wait --text|--url|--gone @ref`, `dialog accept|dismiss`, `console` and `batch`. Under `test-hooks`, also `tabs --space <name>`, `tabs --all`, `current` and `eval <js>`.
- `src/main.rs`: help text lists only commands the compiled registry has.
- `src/mcp.rs`: no structural change.
- Tests: `tests/short.rs` for parsing, `tests/cli.rs` for exit codes on `denied`, `tests/mcp.rs` for tool list parity, including that a default build's `tools/list` lacks `page_eval` and `tab_current`.

### browser/foundation

- `BUILD.gn`: enable the cargo `test-hooks` feature for the bridge and the bundled `myarc` only when `myarc_test_hooks` is set.
- `control_host.cc`: marker-Profile auto-allow under `MYARC_TEST_HOOKS`.
- `control_tabs.cc`: implement the new `ActKind`s with `MouseMoveAction`, `ClickCount::kDouble`, `ScrollToAction` and `DragAndReleaseAction`. Dialogs go through `javascript_dialogs::TabModalDialogManager`, console through a bounded per-tab ring fed by `WebContentsObserver::OnDidAddMessageToConsole`. Under `MYARC_TEST_HOOKS`, resolve tabs in normal Spaces with a live-tab re-check, add `tab.current`, and run `page.eval` via `RenderFrameHost::ExecuteJavaScriptInIsolatedWorld`.
- `bridge.rs`: extend `TabActionKind` and `PageActKind`. Run `rustfmt --check --edition 2024`.
- `tools/check_control.sh`: add the new actions on a synthetic page, and on a test build the normal-Space journey.

### docs and skill

`docs/CONTROL-PROTOCOL.md` gets the new commands and a test-build section that lists what release leaves out. `skills/myarc-browser/SKILL.md` lists the new short commands. `AGENTS.md` swaps the agent-browser fallback line for "use a test-hook build" once phase 3 lands.

## 4. Phased execution

Each phase is a core PR in a `wt` worktree (off-Chromium lane), then a Chromium PR in the shared checkout. Core PRs land first and answer `unsupported` from `serve-local` until the browser side ships.

### Phase 1. Hover and friends (P0 hover, P1 rest; ships to everyone, Agent Space only)

- Off-Chromium: `page.hover`, `page.dblclick`, `page.focus`, `page.scroll_into_view` in the registry, `actions.rs`, CLI and MCP.
- Chromium: map them to actor tools in `control_tabs.cc`.
- Done when the RSS read toggle hover state shows in a snapshot after `myarc hover @eN` in an Agent Space tab, and `cargo test --workspace --locked` passes.

### Phase 2. Test builds reach normal Spaces and Favorites (P0, test builds)

- Off-Chromium: the `test-hooks` feature, `scoped_tab()`, `tabs.list` `space` and `active`, `tab.current`, marker-Profile auto-allow, CLI `tabs --space`, `tabs --all` and `current`. No control dot or Stop button in normal Spaces: the Agent Space indicator is the only one.
- Chromium: GN wiring, normal-Space and Favorites resolution with the live-tab re-check, `tab.current`, auto-allow.
- Done when the split row and RSS reader checks from today run on a test build with the CLI alone and no Allow card, a release build answers `denied` for the same normal-Space tab, and neither the release `myarc commands --all` nor MCP `tools/list` shows `tab.current`.

### Phase 3. Test-build eval (P0, test builds)

- Off-Chromium: `page.eval` under `test-hooks`, bounds, CLI `eval`.
- Chromium: isolated-world execution under `MYARC_TEST_HOOKS`.
- Done when a layout measurement runs with `myarc eval` on a test build and the release build's registry and `tools/list` don't list it. Then update the agent-browser line in `AGENTS.md`.

### Phase 4. Common journeys (P1)

Ships to everyone, Agent Space only. Small PRs in any order: chords in `press`, `type`, `check`/`uncheck`, `drag`, richer `wait`, `page.get`, `dialog`, `console`, CLI-only `find` and `batch`. Each is done when its `tests/actions.rs` or `tests/short.rs` cases pass and a synthetic page in `check_control.sh` exercises it.

### Phase 5. P2 as needed

Coordinate mouse, element and full-page screenshots, `set media`, `upload` and `download` with file grants, `pdf`, `highlight`, snapshot depth.
