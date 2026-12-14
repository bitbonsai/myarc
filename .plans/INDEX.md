# Index

Tracker for active work. Release evidence lives in docs/SCORECARD.md; ranked blockers in docs/GAPS.md. Updated 2026-12-14 for `v2026.12.14` (macOS and Linux).

## Active

- [1.0 release plan](1.0-RELEASE.md): scope, blockers, verification gates, and deferred items to exit beta into `1.0` on macOS and Linux.
- [macOS 15 fallback](2026-11-30-sequoia-fallback.md): shipped in `v2026.11.30.5` with minimum macOS 15; a tester on Sequoia still has to check it.
- [Folder hover panel](2026-12-08-folder-hover.md): built and on `main`; the hover, keyboard, Linux and VoiceOver checks are still open.
- [Next steps after alpha](2026-11-23-next-steps.md): beta-readiness verification gaps and housekeeping.

## Planned

- Next: Windows support and [optional built-in AI](../docs/AI.md).
- [Arc parity: Downloads, Archive, Screenshot, Media](ARC-PARITY-NEXT.md): relative download timestamps and file-type thumbnails, week-aware date grouping and Space/host search in Archived Tabs, a working Site Controls screenshot button, and the Library Media grid.
- [Advanced settings parity and better Export Data](2026-12-05-advanced-settings.md): full portable backup export plus Boosts kill switch, session restore toggle, tab reorder haptics, top-of-page window drag, and top toolbar + full URL toggle.
- [CLI gaps that push agents to agent-browser](2026-11-29-cli-test-gaps.md): reach outside the Agent Space, test-build `eval` and pre-approved test profiles.
- [CLI parity with agent-browser](2026-11-29-cli-parity.md): Phase 1 (`hover`, `dblclick`, `focus`, `scroll_into_view`) shipped in `v2026.11.30.1`; test-build Space scoping, `eval` and the P1 journeys follow.
- Performance and accessibility budgets: VoiceOver review, onboarding reveal 60 Hz frame trace and upstream memory baseline ([ONBOARDING.md](../docs/ONBOARDING.md), [SCORECARD.md](../docs/SCORECARD.md)).
- Broader [CLI and MCP control (MA-011)](EXECUTION.md) third-party MCP client matrix and remaining workspace/session commands ([CONTROL-PROTOCOL.md](../docs/CONTROL-PROTOCOL.md)).
- Browser foundation acceptance ([MA-002](../browser/README.md)): default-context target-creation assertion still open.
- Extension compatibility matrix beyond the Bitwarden store path and bundled uBOL.
- License inventory: [318 entries at Chromium `dddaafb376`](../browser/evidence/dependency-licenses.json), every collector gap classified; Chromium credits generation still unverified.

## Recently shipped

- `v2026.12.14` (2026-12-14): fixed Linux toast-reuse SIGSEGV (#18), stopped RSS reload blink (unchanged-body skip, cache-before-notify, in-page refresh pill), rounded Video PiP corners with hairline rim, Settings > Shortcuts keyboard nav and macOS-reserved warnings, Library Downloads icons/timestamps/host search and Archive Space search, and Split/Feed menu polish (#16). Unified macOS corner radii tokens (#17) landed on `main` (`a8388c28`) for the next release.
- `v2026.12.13`–`v2026.12.13.1`: sidebar Mini Player, automatic Picture-in-Picture, sculpted mechanical Shortcuts keycaps, and Linux sidebar Space theme fix.
- `v2026.12.12`: [Undo close](2026-11-29-undo-close.md) and the Profile window relaunch fix. The [release plan](1.0-RELEASE.md) records verification for Profile windows and Archive Restore.
- `v2026.12.07.4` to `v2026.12.07.10` (2026-12-07): amber local page marker with clickable port chip, closed folder shows only active link, multi-select drag onto folder, swapped-out Profile command bar fix, feed view polish, Linux Space theme backdrop, and 2880x1800 `/screenshots/` gallery.
- `v2026.12.05`–`v2026.12.07.3`: custom keyboard shortcuts with Prefer Websites / Prefer myArc, two-finger sidebar swipe between Spaces, and Little Arc tiling WM float + macOS 26 concentric header corners.

Archived plans: .archive/
