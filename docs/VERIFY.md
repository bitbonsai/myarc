# Verification

## Evidence rules

- Build success alone proves nothing. Do not close a task on it, or on code volume, a screenshot or a simulated backend.
- Screenshots and recordings must be fresh from the run being reported.
- A filtered test run that executes zero tests is a failure, not a pass.
- Once a behavior passes, keep a regression check. Change a baseline only with a dated product or measurement decision.
- Every visible control needs an observable effect. Disable it with an explanation or omit it.
- Never report invented percentages, benchmarks or test runs. Record what remains unmeasured.
- Documentation-only edits need link review (`python3 tools/check_docs.py`), not made-up application tests.

## Native runtime checks

- Use a marked disposable profile and confirm the expected browser PID.
- Follow [tests/fixtures/browser/README.md](../tests/fixtures/browser/README.md). The checks crash a renderer on purpose and temporarily disable the test extension.
- Do not create default-context CDP targets until the recorded profile-initialization assertion is isolated. Reuse the existing test tab.
- The external Chromium build has its own [run record](../browser/README.md).
- To time a launch, pass `--myarc-startup-timing` with `--enable-logging --log-file=<file>`. The log gets `myarc-startup-timing window_shown_ms=` and `first_paint_ms=`, counted from process start, and `blocker_hold_ms=` when the blocker held the first page load. Each line shows once per launch.

## Native evidence gotcha

A clean session seed goes stale after later URL or selection exercises. Re-prove the final session before a persisted-state crash control, and keep immediate-acknowledgement failures separate. See [native navigation loss](../browser/experiments/native-session-navigation-crash.md). A clean-seeded pass does not close acknowledgement durability.

## Onboarding browser check

`python3 tools/check_onboarding.py` checks prototype interactions, focus and recordings. It needs agent-browser, Chrome and ffprobe, and closes agent-browser and Chrome for Testing helpers when done. Read the [study instructions](../design/onboarding/README.md) first.

## Linux GUI smoke check

Run `tools/smoke_linux.sh` on `bb8` against an installed or unpacked Linux build. It works in the live Hyprland session, so unlock the screen and leave the keyboard and mouse alone for the two minutes or so it runs. It uses a throwaway profile and control directory, its own workspace and no network beyond a local test page.

```sh
tools/smoke_linux.sh                                  # /opt/myarc
APP=/path/to/unpacked/myArc tools/smoke_linux.sh -o /tmp/smoke
```

- It stops at once when the bundled CLI and the app carry different versions.
- Through Hyprland it checks Ctrl+S, Ctrl+Shift+B, Ctrl+Shift+C, Ctrl+Shift+K, Ctrl+Shift+L, Ctrl+, and a right-click on the sidebar.
- It opens two Today tabs, quits with Ctrl+Q, launches again without URLs and expects both tabs back. A SIGTERM restart keeps tabs that Ctrl+Q loses, so it does not stand in for this check.
- It types one character in Boost > Code and expects the browser to stay up and save it. To open the editor it gives Edit Boost a Ctrl+Alt+B shortcut in the throwaway profile. After a crash it relaunches, so the CLI checks still run.
- Through the CLI it checks `open`, `snapshot`, `click`, `eval`, `dialog`, `upload` and `screenshot`.

It prints the output directory, which holds `summary.txt`, screenshots, `cli.log` and `app.log`, and exits non-zero when a check fails. Look at the screenshots too: the Library and sidebar menu checks only prove that the area changed.

## DRM playback on macOS

The in-tab macOS WebKit view plays FairPlay streams that Chromium can't. No script covers it, because it needs a paid account, so record each manual check here.

| Date | Service | Where | Result | Checked by |
|---|---|---|---|---|
| 2026-12-27 | Netflix | macOS, in-tab WebKit view | Live playback, video and audio both clean | Mauricio |
| 2026-12-28 | Spotify Web Player | macOS, in-tab WebKit view | Plays | Mauricio |
| 2026-12-28 | Disney+ | macOS, in-tab WebKit view | Plays | Mauricio |

Other services have no recorded check yet. To repeat one, open a title, choose **Play in myArc** in the DRM dialog, and confirm that picture and sound play.

## Release evidence

Standalone and study checks do not validate production browsing, import or security. Native and browser CI is not available yet. See [docs/SCORECARD.md](SCORECARD.md) for the evidence still required for release.
