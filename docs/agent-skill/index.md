HTML: https://myarc.dev/docs/agent-skill/

# Agent skill

Use the embedded myarc skill command so any coding agent learns how to drive myArc without cloning the repository.

The `myarc` CLI embeds its own agent guide directly inside the binary. You do not need to clone the repository or point an agent at a GitHub URL.

Run this command to inspect the guide:

```
myarc skill
```

## Tell an agent to load it on demand

Add one short instruction to your project's `AGENTS.md` or `CLAUDE.md`:

```
Before driving the browser with `myarc`, run `myarc skill` once and follow its workflow.
```

Any coding agent with shell access will read the exact guide matching the version of `myarc` installed on your machine.

## Install it as a local skill file

If your agent harness loads skills from `~/.agents/skills/` (or `~/.claude/skills/`), write the embedded guide directly from the CLI:

```
mkdir -p ~/.agents/skills/myarc-browser
myarc skill > ~/.agents/skills/myarc-browser/SKILL.md
```

Re-run that command after updating myArc to keep the local copy in sync.

## What the skill covers

- Checking `myarc tabs` first and using `myarc open -i` \+ compact outlines (`-i`, `-q`, `myarc batch`) instead of verbose dumps.
- Keeping untrusted page text out of model context with `-o` and `MYARC_MAX_INLINE_BYTES`.
- Bringing the Agent Space forward with `myarc show` when a site needs a manual sign-in, and respecting `denied` responses instead of trying to work around isolation.
- Working with single-tab **Share with Agent** tabs and opt-in `myarc eval`.

[Next: Known limitations →](https://myarc.dev/docs/known-limitations/)
