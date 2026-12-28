HTML: https://myarc.dev/docs/mcp/

# MCP server

Connect myArc's built-in local MCP server (myarc mcp) to Claude Code, Cursor, or any Model Context Protocol client.

`myarc mcp` runs a local stdio Model Context Protocol (MCP) server inside the same `myarc` binary. Before connecting a client, turn on **Allow agents to control myArc** in `Settings > Advanced > Agent Control`.

## Add myArc to every agent you have

```
myarc mcp install --dry-run   # show what would change
myarc mcp install
myarc mcp status
```

`myarc mcp install` looks for these agents and adds a `myarc` server that starts the `myarc` binary you ran:

| Agent | Found by | Config file |
| --- | --- | --- |
| Claude Code | `~/.claude.json` | `~/.claude.json` |
| Codex | `~/.codex/` | `~/.codex/config.toml` |
| Cursor | `~/.cursor/` | `~/.cursor/mcp.json` |
| Antigravity | `~/.gemini/antigravity/` | `~/.gemini/antigravity/mcp_config.json` |

Your other servers and settings stay as they are, including an `env` you added to the `myarc` entry. A config file that doesn't parse, or a `myarc` entry that uses a URL instead of a command, is reported and left alone. Restart the agent afterwards to load the server.

Agents that keep their config elsewhere, for example with `CLAUDE_CONFIG_DIR` or `CODEX_HOME`, need the manual steps below.

## Add myArc to Claude Code by hand

On **macOS** (DMG or Homebrew install):

```
claude mcp add --scope user myarc -- "/Applications/myArc.app/Contents/Helpers/myarc" mcp
```

On **Linux**, use `/opt/myarc/helpers/myarc` for packages (`.deb`, `.rpm`, Arch), `<extracted>/helpers/myarc` for the `.tar.xz`, or `~/.local/bin/myarc` after installing **CLI, Agent Skill \& MCP** in Settings:

```
claude mcp add --scope user myarc -- /opt/myarc/helpers/myarc mcp
```

## Add myArc to other MCP clients

Point any MCP client (Cursor, Codex, Windsurf, or custom stdio harnesses) at `myarc` with one argument, `mcp`:

```
{
  "mcpServers": {
    "myarc": {
      "command": "/Applications/myArc.app/Contents/Helpers/myarc",
      "args": ["mcp"]
    }
  }
}
```

On Linux, set `"command"` to `/opt/myarc/helpers/myarc` (packages), `<extracted>/helpers/myarc` (tarball), or `~/.local/bin/myarc` (after installing **CLI, Agent Skill \& MCP** in Settings).

## Tool naming

Every control command is exposed as an MCP tool with underscores in place of dots:

- `space.list` → `space_list`
- `tab.open` → `tab_open` (accepts optional `ephemeral: true` to wait, snapshot, and close automatically)
- `page.snapshot` → `page_snapshot`
- `page.text` → `page_text`
- `page.console` → `page_console` (200-entry ring buffer; `level`, `limit`, `clear`, `keep`)
- `page.network` → `page_network` (200-entry metadata-only buffer; `errors_only`, `limit`, `clear`)
- `page.viewport` → `page_viewport` (`width`, `height`, `scale`, `mobile`, or `reset: true`)
- `page.click` → `page_click`
- `page.upload` → `page_upload` (`paths`: 1 to 20 absolute paths of local files for a file input)
- `page.dialog` → `page_dialog` (`action`: `accept` or `dismiss`, plus `text` for a prompt)
- `page.batch` → `page_batch` (accepts optional `ephemeral: true` to close the tab after running)
- `page.eval` → `page_eval` (requires **Allow JavaScript evaluation in Agent Space** in `Settings > Advanced > Agent Control`)

When a page opens an `alert`, `confirm`, or `prompt`, tool results include `dialog` with its `type` and `message`. With `blocking: true` the page waits until the agent calls `page_dialog`.

`myarc import` is intentionally CLI-only and is not exposed as an MCP tool.

## Approval and revocation

The first time an MCP client calls a tool, a card at the **bottom left** of your myArc window asks you to **Allow** or **Don't allow** that client. Approval lasts until you quit myArc.

While the client is connected, the bot icon at the bottom of the sidebar shows a blue dot. Right-click it or click **Stop** next to the Agent Space name to disconnect the client immediately.

## Keep large pages out of agent context

Set `MYARC_MAX_INLINE_BYTES` in the MCP server's environment so `page_text` and `page_snapshot` automatically spool large responses to a private mode-`0600` file instead of flooding the model's context window:

```
{
  "mcpServers": {
    "myarc": {
      "command": "/Applications/myArc.app/Contents/Helpers/myarc",
      "args": ["mcp"],
      "env": {
        "MYARC_MAX_INLINE_BYTES": "32768"
      }
    }
  }
}
```

See [CLI reference](https://myarc.dev/docs/cli/#keep-page-text-out-of-your-context) for how spooled files are structured and inspected.

[Next: Agent skill →](https://myarc.dev/docs/agent-skill/)
