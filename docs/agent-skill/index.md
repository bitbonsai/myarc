HTML: https://myarc.dev/docs/agent-skill/

# Agent skill

Use the embedded myarc skill command so any coding agent learns how to drive myArc without cloning the repository.

The `myarc` CLI embeds its own agent guide directly inside the binary. You do not need to clone the repository or point an agent at a GitHub URL.

Run this command to inspect the guide:

```
myarc skill
```

## Install it in one click or one command

Open `Settings > Advanced > Agent Control` in myArc and click **Install** on **CLI, Agent Skill \& MCP** to link `~/.local/bin/myarc`, install the `myarc-browser` skill and register `myarc mcp` automatically. This also turns on **Allow agents to control myArc**. Once installed, myArc keeps the skill file up to date in the background after updates whenever Agent Control is enabled.

Or run `myarc skill install` from a terminal to write the embedded `myarc-browser` skill directly to `~/.agents/skills/myarc-browser/SKILL.md` and link it into the agents you have:

- `~/.claude/skills/myarc-browser` if `~/.claude/skills/` exists
- `~/.codex/skills/myarc-browser` if `~/.codex/` exists
- `~/.gemini/config/skills/myarc-browser` if `~/.gemini/` exists

```
myarc skill install
myarc skill status
```

A skill folder of your own at one of those paths is left alone.

Pass `--dir <path>` to install into a different skills directory without the links. Re-run `myarc skill install` after updating myArc to keep your local copy in sync.

You can also install the same skill via [skills.sh](https://skills.sh/) without linking the CLI first:

```
npx skills add bitbonsai/myarc
```

## Tell an agent to load it on demand

If you prefer not to install a local skill file, add one short instruction to your project's `AGENTS.md` or `CLAUDE.md`:

```
Before driving the browser with `myarc`, run `myarc skill` once and follow its workflow.
```

Any coding agent with shell access will read the exact guide matching the version of `myarc` installed on your machine.

## What the skill covers

- Checking `myarc tabs` first and using `myarc open -i` \+ compact outlines (`-i`, `-q`, `myarc batch`) instead of verbose dumps.
- Keeping untrusted page text out of model context with `-o` and `MYARC_MAX_INLINE_BYTES`.
- Bringing the Agent Space forward with `myarc show` when a site needs a manual sign-in, and respecting `denied` responses instead of trying to work around isolation.
- Working with single-tab **Share with Agent** tabs and opt-in `myarc eval`.

[Next: Known limitations →](https://myarc.dev/docs/known-limitations/)
