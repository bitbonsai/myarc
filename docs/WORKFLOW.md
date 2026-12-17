# Workflow

myArc is built in small loops, one task at a time:

1. The lead picks the next Arc screenshot from `research-private/arc/`, or a logic task such as Space deletion.
2. One agent gets that one task and its acceptance check. For visual work the check is a side-by-side with the Arc screenshot.
3. The lead reviews the side-by-side and the test output, commits to `main` and picks the next task.

Chromium work runs one task at a time in the shared checkout. Rust, CLI/MCP, site and docs work runs in its own worktree alongside it. [AGENTS.md](../AGENTS.md#workflow) has the commands and rules.

Four rules keep the loop honest:

- Every claim needs fresh evidence: a screenshot from this run, and tests that actually ran. A run that selects no tests is not a success. See [VERIFY.md](VERIFY.md).
- Once a behavior passes, its check stays. Don't weaken a baseline to clear a failing change.
- [Behavior contracts](../.plans/BEHAVIOR-CONTRACTS.md) are only for logic rules such as archiving, Peek and Space deletion. For visual work the screenshot is the spec.
- Significant outcomes and failed attempts go in [the development log](../log/DEVLOG.md).

The project first tried an adaptation of the [PhotoCraft repository's](https://github.com/storytold/photocraft/blob/main/AGENTS.md) practices. Its planning ceremony didn't pay off for a browser, so this loop replaced it.

## Rex orchestration

When delegating tasks to Rex worker tabs, use one-shot runs instead of interactive chats and wait on Rex events instead of polling:

1. **Spawn one tab per task** with `--focus=false --keep-open --json` wrapped in [`tools/rex_task.sh`](../tools/rex_task.sh):
   - Emits OSC 7501 Program Status (`working` / `done` / `failed`), redirects `< /dev/null` so `agy -p` does not block on PTY stdin EOF, tees output to a log, extracts resumable session IDs, and appends to `$REX_TOC` (`SESSIONS.md`) when set.
   - Keep tab labels short (`t004 theme`, `t004 rev`, `t004 fix`) and run parallel off-Chromium tasks in isolated `wt` worktrees.
2. **Wait without polling:** run `rex wait <block_id> --json`. Keeping `--keep-open` eliminates the launch-to-wait race on fast commands. Omit `--for` on long Rust/Chromium/Xcode builds; add `--for` only for bounded steps like review tabs.
3. **Skip scrollback scraping:** when `exit_code` is `0`, verify via `git status --short` and quiet checks (`cargo test -q`, `gn check`, `xcodebuild ... | tail -n 25`) rather than dumping `rex capture` into context. Read the tail of the log only on failure.
4. **Cross-model review before committing:** open a short, read-only `--no-session` review tab on a different model family (`pi --model openai/gpt-6.3-astra` by default; `agy --model claude-opus-5-5-low` or `medium` for C++/FFI/WebKit/sync) returning `APPROVE` or `REQUEST_CHANGES` with `file:line` fixes. Resume the author session (`agy -r <id>` or `pi --session <id>`) when fixes are needed.
5. **Clean up:** check `rex window list --json` before closing finished tabs. Close idle tabs with `rex window close <window_id>` and remove merged worktrees with `wt remove` as soon as commits land. If the user is currently focused on or interacting with a tab (`active: true`), **never auto-close it** — warn the user that the tab is finished and about to be closed, and wait for their go-ahead.
