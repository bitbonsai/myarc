# Ranked work and blockers

Updated: 2026-12-28 (feature status). Since `v1.2.0`, myArc ships Folder Sync on macOS and Linux, Live Folders, Linux in-window frosted glass, the complete Command Bar Actions list, and `myarc dialog`/`myarc upload`. Earlier verification results follow [ALPHA.md](ALPHA.md), [SCORECARD.md](SCORECARD.md), and [DEVLOG.md](../log/DEVLOG.md) through beta release `v2026.11.30.5`. All **Required for alpha** boxes in [ALPHA.md](ALPHA.md) are closed, the MA-011 CLI + MCP + Claude Code page journey passed on packaged `2026.11.22.2`, and the pre-beta security audit fixes and dedicated Agent Profile shipped in `v2026.11.30.1`.

Next product work: Windows support and optional built-in AI. Open verification work covers accessibility, the onboarding reveal frame trace, the upstream memory baseline and power-loss durability. Archive Restore passed live on macOS on 2026-12-10: background native Accessibility reopened a seeded local HTTP page from Library > Archived Tabs into its original named Space, Archive Lab (Space 2). The page rendered and its selected temporary item persisted in `Default/myarc-workspace-v1.json` after clean Quit; the archive entry was removed. See [ALPHA.md](ALPHA.md). Archive Restore on Linux still needs a live check.

| Rank | Gap | Why it leads | Completion evidence |
| --- | --- | --- | --- |
| 1 | Accessibility review and onboarding reveal frame trace open | 1,000-tab Space-switch (p95 83.1 ms), CrBrowserMain trace (p95 45.8 ms) and startup (798 ms) passed in `tools/check_responsiveness.sh` on `2026.11.22.2`; VoiceOver review, onboarding reveal 60 Hz frame trace and upstream memory baseline remain open | VoiceOver notes, reveal frame trace and baseline delta in SCORECARD / ONBOARDING |
| 2 | Broader MA-011 client matrix | Core CLI + MCP + Claude Code journey, Allow/Stop, and isolation passed on `2026.11.22.2`; dedicated Agent Profile and `screenshot`/`scroll`/`wait`/`hover`/`dblclick`/`focus`/`scroll_into_view` shipped in `v2026.11.28`–`v2026.11.30.1`; broader third-party MCP client matrix remains open | Multi-client matrix in [CONTROL-PROTOCOL.md](CONTROL-PROTOCOL.md) |
| 3 | Foundation acceptance residue (MA-002) | Build/native interoperation passed; default-context target-creation assertion and broader extension update/removal coverage remain | MA-002 extension/recovery evidence and accepted upkeep plan |
| 4 | Extension/platform compatibility matrix incomplete | Bitwarden store path, bundled uBOL and 1Password native messaging fallback have evidence; the full extension suite still needs verification on macOS and Linux | Versioned matrix; failures and limits visible |
| 5 | Security/update edge cases still thin | Signed updates, notarization and 18 of 19 pre-beta security audit fixes ship; disk-full, power-loss (remaining audit Medium) and schema-upgrade durability are unmeasured | SCORECARD rows with dated evidence |
| 6 | Remaining Arc fidelity and Boost polish | Two-tab Split View, custom shortcuts and the Mini Player ship in beta. Arc Boost import remains open. Easels stay out of scope. | MA-010 tests and recordings where claimed |
| 7 | Built-in AI/service economics untested | Revenue must support maintenance without delaying the browser or control interfaces | Optional provider pilot only after P0 control and beta gates |

Choose the highest-ranked task whose dependencies and resources are available. Keep MA-001 design progress moving while build/data investigations proceed; this is a sequencing instruction, not authorization to spawn autonomous agents or contact users.

Security, data loss, cross-Profile leakage, an invalid updater, or import corruption outrank feature work. A blocked task produces a concrete blocker record, not pretend completion.
