# CLI gaps that push agents to agent-browser

Date: 2026-11-29
Status: Planned

## Why

Agents testing myArc attach agent-browser to the dev build's debug port because the `myarc` CLI can't do three things they need. Each fallback is a missing CLI feature, and using myArc to test myArc is the point.

## Gaps

- The CLI only drives tabs in the Agent Space. Features in normal Spaces (the RSS reader, split rows) are out of its reach.
- It has no `hover` command, so hover states like the RSS read toggle can't be checked.
- It can't run JavaScript in a page, so agents can't measure layout. Offer `eval` only in builds with `myarc_test_hooks`, never in release builds.
- Every throwaway profile shows the Allow card first. Captures need a way to pre-approve a profile that carries the `.myarc-m0-test-profile` marker, again only with test hooks.

## Where to look

- `crates/myarc-cli/src/main.rs` and `crates/control/src/ipc.rs` for commands and the approval flow.
- `docs/CONTROL-PROTOCOL.md` for the command registry and safety rules.

## Done when

The RSS read state and split row checks from today run with the CLI alone, with no agent-browser and no accessibility press on the Allow card.
