# Index

Tracker for active work. Release evidence lives in docs/SCORECARD.md; ranked blockers in docs/GAPS.md. Updated 2026-12-31 for `v1.2.2` (macOS, Linux, and iPadOS TestFlight).

## Active

- Browser Layout switch animations: committed on `main` (`e6e07829`), verified on macOS, Linux Wayland, and X11 including rounded bottom corners mid-switch ([log/DEVLOG.md](../log/DEVLOG.md)).
- [1.0 release plan](1.0-RELEASE.md): scope, blockers, verification gates, and deferred items to exit beta into `1.0` on macOS and Linux.
- [macOS 15 fallback](2026-11-30-sequoia-fallback.md): shipped in `v2026.11.30.5` with minimum macOS 15; a tester on Sequoia still has to check it.
- [Folder hover panel](2026-12-08-folder-hover.md): built and on `main`; the hover, keyboard, Linux and VoiceOver checks are still open.
- [Next steps after alpha](2026-11-23-next-steps.md): beta-readiness verification gaps and housekeeping.

## Planned

- Next: Windows support and [optional built-in AI](../docs/AI.md).
- [Agent CLI/MCP upgrades & benchmarks](2026-12-21-agent-cli-and-benchmarks.md): `myarc console`, `myarc network`, `myarc viewport`, `--ephemeral` tabs, `myarc skill status`, reproducible token/perf benchmarks, and an interactive homepage sidebar demo.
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

- `v1.2.2` (2026-12-31): Direct Sync v3 multi-profile fixes (exact Space ID adoption, Main/This device badges, 3-way order sync for Favorites/Pins/folders/Spaces, firewall relay fallback + prompt sync retry) and Linux Omarchy default-browser onboarding fix, shipped across macOS, all 8 Linux packages, Homebrew tap, and `myarc.dev`.
- `v1.0.7` (2026-12-21): refined the top-edge page load progress bar with a left-anchored translucent cyan-blue Tron glow clipped to the page card's rounded corners, published Bonsai Browser for iPadOS public TestFlight (`https://testflight.apple.com/join/Fv5JPBt7`), and refreshed `/download/` and primary CTA hover polish on `myarc.dev`.
- `v1.0.6` (2026-12-21): added animated top-edge page load progress bar (`myarc::PageLoadProgressBar`) on `ContentsContainerView`.
- `v1.0.5` (2026-12-21): global Settings search (`Cmd+F` / `Ctrl+F`), CLI auto-launch when closed, remembered Switch to Agent Space checkbox, no Full Screen on restart/quit flash, macOS 26 glass sheet corner fix, Profiles Settings crash fix, and friendly iCloud Drive permission error.
- `v1.0.4` (2026-12-20): preserved Space theme colors, grain, and rounded page card corners during macOS browser Full Screen (while keeping video fullscreen edge-to-edge).

Archived plans: .archive/
