# Index

Tracker for active work. Release evidence lives in docs/SCORECARD.md; ranked blockers in docs/GAPS.md. Updated 2026-12-07 against `main` `a29d3f6` / release `v2026.12.07.10` (macOS), `v2026.12.07.10-linux.1` (Linux).

## Active

- [1.0 release plan](1.0-RELEASE.md): scope, blockers, verification gates, and deferred items to exit beta into `1.0` on macOS and Linux.
- [Linux build on bb8](2026-11-30-linux-build.md): first Linux x86_64 feasibility build, running on bb8 under pi; errors go to `~/myarc-linux/errors.md` on bb8.
- [macOS 15 fallback](2026-11-30-sequoia-fallback.md): shipped in `v2026.11.30.5` with minimum macOS 15; a tester on Sequoia still has to check it.
- Core verification still open in [ALPHA.md](../docs/ALPHA.md): Restore from Archived Tabs to the original Space.
- Profile window group after relaunch: a test profile showed both Profile windows on screen, stacked, each with its own command bar. `cd9a8d4a24` keeps typing in the visible bar; why both windows show is not found ([DEVLOG](../log/DEVLOG.md), 2026-12-07).
- [Folder hover panel](2026-12-08-folder-hover.md): built and on `main`; the hover, keyboard, Linux and VoiceOver checks are still open.
- [Next steps after alpha](2026-11-23-next-steps.md): beta-readiness verification gaps and housekeeping.

## Planned

- [Arc parity: Downloads, Archive, Screenshot, Media](ARC-PARITY-NEXT.md): relative download timestamps and file-type thumbnails, week-aware date grouping and Space/host search in Archived Tabs, a working Site Controls screenshot button, and the Library Media grid.
- [Advanced settings parity and better Export Data](2026-12-05-advanced-settings.md): full portable backup export plus Boosts kill switch, session restore toggle, tab reorder haptics, top-of-page window drag, top toolbar + full URL toggle, and auto Picture-in-Picture.
- [CLI gaps that push agents to agent-browser](2026-11-29-cli-test-gaps.md): reach outside the Agent Space, test-build `eval` and pre-approved test profiles.
- [CLI parity with agent-browser](2026-11-29-cli-parity.md): Phase 1 (`hover`, `dblclick`, `focus`, `scroll_into_view`) shipped in `v2026.11.30.1`; test-build Space scoping, `eval` and the P1 journeys follow.
- [Undo close with Cmd+Z](2026-11-29-undo-close.md): a 5 second toast after closing a tab or pane, Cmd+Z reopens it only while the toast shows, and panes go back into their splits.
- Performance and accessibility budgets: VoiceOver review, onboarding reveal 60 Hz frame trace and upstream memory baseline ([ONBOARDING.md](../docs/ONBOARDING.md), [SCORECARD.md](../docs/SCORECARD.md)).
- Broader [CLI and MCP control (MA-011)](EXECUTION.md) third-party MCP client matrix and remaining workspace/session commands ([CONTROL-PROTOCOL.md](../docs/CONTROL-PROTOCOL.md)).
- Browser foundation acceptance ([MA-002](../browser/README.md)): default-context target-creation assertion still open.
- Extension compatibility matrix beyond the Bitwarden store path and bundled uBOL.
- License inventory: [318 entries at Chromium `dddaafb376`](../browser/evidence/dependency-licenses.json), every collector gap classified; Chromium credits generation still unverified.

## Recently shipped

- `v2026.12.07.4` to `v2026.12.07.10` (2026-12-07): amber local page marker with a hairline ring that the port chip hides or shows, and the chip stays clickable on hover; a closed folder shows only the link being read, multi-select drag onto a folder; a swapped-out Profile window closes its command bar and the incoming one takes the keyboard; the agent's window never shows the welcome; feed view polish (Oklab header glow, no click focus ring, Show more only on cut-off posts, feed actions first in the row menu); Linux window backdrop follows the Space theme and light or dark mode. `/screenshots/` regrouped by category and feature at 2880x1800 on both platforms; post [From purple to amber](../site/posts/from-purple-to-amber/index.md).
- `v2026.12.07` to `v2026.12.07.3` (2026-12-07): per-shortcut Prefer Websites or Prefer myArc ([plan](../.archive/2026-12-07-shortcut-priority.md)), two-finger sidebar swipe between Spaces, Little Arc floats in tiling window managers (disabled fullscreen button on macOS, `myarc-little-arc` app ID on Linux), concentric Little Arc header corners on macOS 26.
- On `main` since `v2026.11.30.5` (2026-11-30 to 2026-12-02): [RSS cookie-banner refusal](2026-11-30-rss-cookie-refuse.md) (`bbda34f`), onboarding coach marks removed (`6d2737d`), default-browser toast after welcome (`7ad9779`), single-frame Profile swap handover (`07996ac`), sidebar focus rings kept inside rows (`084d84d`), steady planet Space icons and global footer order across Profiles (`d51265f`, `4c4039b`), welcome page card rework and non-Mac site shortcut rewriting (`2346224`).
- Beta release `v2026.11.30.5`: macOS 15 Sequoia sidebar material and rounded page card fallback, and closing a split pane with X keeps the sibling pane active.
- Beta releases `v2026.11.30.1` to `v2026.11.30.4`: dedicated Agent Profile, pre-beta security audit fixes, directional splits, Actions mode (`Cmd+Shift+P`), multi-select context menu, styled DMG, sidebar clicks stay in window, launch command bar closes on page show, RSS read-card clearing and live reload, glass caught-up check, saved favicons for unloaded tabs.

Archived plans: .archive/
