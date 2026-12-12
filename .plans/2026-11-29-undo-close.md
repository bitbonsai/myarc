# Undo close with Cmd+Z

Date: 2026-11-29
Status: Implemented, native keyboard check pending

## Goal

Closing a tab or a split pane by mistake should be one keystroke to undo, without taking Cmd+Z away from pages and text fields.

## Why it's scoped this way

Chromium's Cmd+Shift+T already reopens the last closed tab, and `BrowserWorkspaceAdapter` keeps its Space and position through `UndoClose`. The problem is the shortcut. After a close, focus moves to the next page, and web apps like Docs or Figma use Cmd+Z themselves. Cmd+Z can only mean "reopen" for a short, visible window.

## Behavior

- Closing a tab or a split pane shows a small toast, "Tab closed" with an Undo button, for about 5 seconds.
- While the toast shows and focus isn't in an editable field (page input, omnibox, Boost editor), Cmd+Z reopens the tab. After the toast hides, Cmd+Z goes back to the page.
- A reopened pane goes back into its split on the same side, including a post in a feed split under RSS.
- Cmd+Shift+T keeps working as it does now, toast or not.
- VoiceOver announces the toast, and the Undo button is reachable from the keyboard.

## Where to look

- `browser/foundation/browser_workspace_adapter.{h,cc}`: `UndoClose` metadata, split pairs, dormant rows.
- `crates/workspace/src/split.rs`: re-pairing a reopened tab, with unit tests.
- `browser/patches/chromium/chrome/browser/global_keyboard_shortcuts_mac.mm.patch` and `browser/foundation/main_menu_mac.mm`: Cmd+Z routing while the toast shows.
- The toast's glass styling can follow the existing frosted popovers.

## Out of scope

Undoing Separate, archive, Space delete or sidebar moves. Each needs its own snapshot, so add them only if the tab undo proves useful.

## Checks

The usual gates in AGENTS.md, plus a native check that Cmd+Z in a page text field still undoes typing while the toast shows.
