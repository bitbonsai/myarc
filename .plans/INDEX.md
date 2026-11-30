# Index

Tracker for active work. Release evidence lives in docs/SCORECARD.md; ranked blockers in docs/GAPS.md. Updated 2026-11-30 against `main` `c5de1bc` / release `v2026.11.30.5`.

## Active

- [Linux build on bb8](2026-11-30-linux-build.md): first Linux x86_64 feasibility build, running on bb8 under pi; errors go to `~/myarc-linux/errors.md` on bb8.
- [macOS 15 fallback](2026-11-30-sequoia-fallback.md): shipped in `v2026.11.30.5` with minimum macOS 15; a tester on Sequoia still has to check it.
- [Refuse cookie banners in RSS panes](2026-11-30-rss-cookie-refuse.md): clicks Reject on common consent managers in posts opened from a feed, with a More menu toggle.
- Trailer: 60 s, 16:9, beat-synced to `~/Downloads/myArc-Connected_Future.mp3`; v3 needs fresh full-bleed captures from the `out/MyarcHooks` build (see `.plans/next.md`).
- Core verification still open in [ALPHA.md](../docs/ALPHA.md): Restore from Archived Tabs to the original Space.
- [Next steps after alpha](2026-11-23-next-steps.md): beta-readiness verification gaps and housekeeping.

## Planned

- [CLI gaps that push agents to agent-browser](2026-11-29-cli-test-gaps.md): reach outside the Agent Space, `hover`, test-build `eval` and pre-approved test profiles.
- [CLI parity with agent-browser](2026-11-29-cli-parity.md): Phase 1 (`hover`, `dblclick`, `focus`, `scroll_into_view`) landed in `crates/control` and the CLI; test-build Space scoping, `eval` and the P1 journeys follow, with the Chromium actor wiring as the next PR.
- [Undo close with Cmd+Z](2026-11-29-undo-close.md): a 5 second toast after closing a tab or pane, Cmd+Z reopens it only while the toast shows, and panes go back into their splits.
- [Split View controls, icons, and drag-to-split](2026-11-29-split-view-controls-and-drag.md): Arc-parity header icons, active-only visibility, split menu (`Move Left`/`Move Right`/`Separate Tab from Split`/`Convert to Vertical Split View`), and drag-to-split in sidebar + viewport edges.
- Performance and accessibility budgets: VoiceOver review, onboarding reveal 60 Hz frame trace and upstream memory baseline ([ONBOARDING.md](../docs/ONBOARDING.md), [SCORECARD.md](../docs/SCORECARD.md)).
- Broader [CLI and MCP control (MA-011)](EXECUTION.md) third-party MCP client matrix and remaining workspace/session commands ([CONTROL-PROTOCOL.md](../docs/CONTROL-PROTOCOL.md)).
- Browser foundation acceptance ([MA-002](../browser/README.md)): default-context target-creation assertion still open.
- Extension compatibility matrix beyond the Bitwarden store path and bundled uBOL.
- License inventory: [unresolved metadata/license errors](../browser/evidence/dependency-licenses.json).

## Recently shipped

- Releases `v2026.11.30.3` and `v2026.11.30.4`: sidebar clicks stay in their window, the launch command bar closes when a page shows, multi-select menu, styled DMG, RSS read cards clear, feed tabs reload with new posts, glass caught-up check, saved favicons for unloaded tabs.
- Release `v2026.11.24.2`: retired Nightly naming (`myArc.app`, `dev.myarc.browser`, first-launch profile + Keychain migration), Arc-aligned tab context menu (`Mute`, `Duplicate`, unified `Move to`, `Archive Tabs Below`), empty-sidebar Space menu, URL-pill icon background suppression, neutral sidebar port chips, and myArc + Chromium versions in the Sparkle up-to-date sheet ([DEVLOG](../log/DEVLOG.md)).
- `page.screenshot`, `page.scroll`, and `page.wait` control commands across `crates/control`, `browser/foundation`, and `myarc mcp` (`2026.11.23.1`).
- Native core smoke (`tools/check_core_smoke.sh`: permissions, history, find in page, DevTools), offline / no-account NetLog audit (`tools/check_offline_audit.sh`), and 1,000-tab responsiveness benchmark (`tools/check_responsiveness.sh`).
- MA-011 CLI + MCP + Claude Code (`2.1.330`) page journey, adversarial checks, Allow card, and Stop revocation verified on packaged `2026.11.22.2` via `tools/check_control.sh` ([SCORECARD.md](../docs/SCORECARD.md)).
