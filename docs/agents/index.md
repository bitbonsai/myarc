HTML: https://myarc.dev/docs/agents/

# myArc and Agents

How myArc lets scripts and AI agents drive the browser safely, what each Agent Control setting changes, and how single-tab sharing works.

myArc ships a bundled command-line tool (`myarc`) and a local MCP server (`myarc mcp`) so coding agents and scripts can drive real browser tabs without a mandatory cloud AI service.

Browser control is off by default. Until you turn it on in `Settings > Advanced > Agent Control`, myArc creates no control socket and refuses every external connection.

## Quickstart (30 seconds)

1. Open `Settings > Advanced > Agent Control`.
2. Click **Install** on **CLI, Agent Skill \& MCP**. This turns on **Allow agents to control myArc**, links `~/.local/bin/myarc`, installs the `myarc-browser` skill, and registers `myarc mcp` with Claude Code, Codex, Cursor, and Antigravity when they are present. **Set up CLI \& MCP** on the Welcome screen does the same when you press **Let’s go** (or run `myarc skill install` / `npx skills add bitbonsai/myarc`).
3. Ask your coding agent to open a page in myArc, then click **Allow** on the card at the bottom left of the window.

## The Agent Space and Agent Profile

Connected tools work inside a dedicated **Agent Space** backed by its own **Agent Profile**. That Profile keeps its own cookies, logins, history, storage, and extensions, separate from your Personal or Work Profiles.

Unless you explicitly share a tab with **Share with Agent**, an agent cannot read, click, or list tabs in your other Spaces.

## Approval and control

The first time a tool connects, a card at the **bottom left** of your myArc window names the tool and asks whether it may control your Agent Space. Choose **Allow** or **Don't allow**. The command waits up to 60 seconds for your answer, and approval lasts until you quit myArc.

While a tool is connected, the bot icon at the bottom of the sidebar shows a small blue dot. To disconnect it immediately, right-click the bot icon and stop the tool from its menu, or click **Stop** next to the Agent Space name. The next command from that tool will ask for approval again.

## Share a single tab with Agent

Sometimes you want an agent to read or act on a page where you are already signed in, without logging into that site again inside the Agent Profile. Right-click that tab in the sidebar and choose **Share with Agent**.

- **Single-tab, session-only scope:** Only that tab is exposed, kept only in memory for the current Profile. Sharing is never written to disk and can never be granted from the CLI or MCP. Other tabs in the same Space or Profile remain hidden and denied.
- **One-click revoke:** Shared tabs display a small bot icon in the sidebar. Click it (it turns red on hover), right-click and choose **Stop Sharing with Agent**, close or archive the tab, turn off browser control, or quit myArc to revoke access immediately.
- **Allowed vs. denied:** Agents can read and interact with a shared tab (`page.snapshot`, `page.text`, `page.screenshot`, `page.click`, `page.fill`, `page.press`, `page.scroll`, `page.upload`, `page.dialog`, `page.batch`, and `page.eval` when enabled), and `myarc tabs` marks it with `shared`. Tab management commands (`tab.close`, `tab.navigate`, `tab.back`, `tab.forward`, `tab.reload`, `tab.pin`, `tab.archive`, `tab.move`, `tab.rename`, `tab.favorite`) are denied.

## `Settings > Advanced > Agent Control`

Every automation capability lives in `Settings > Advanced > Agent Control`, with stricter controls gated by a typed `I understand` confirmation.

### Allow agents to control myArc

Off by default. Turning it on publishes a per-launch connection token in a user-only folder (`0700`) and opens a local Unix socket. Nothing listens on the network. Turning it off disconnects every tool at once.

### Allow JavaScript evaluation in Agent Space

Off by default (or pass `--myarc-allow-control-eval` at launch).

- **Why it is off by default:** Without `eval`, agents can only read the accessibility outline and visible text, and interact with controls on screen. They cannot read `localStorage`, inspect in-memory JavaScript state, or run arbitrary DOM scripts. Turning `eval` on widens what an agent can read and change inside Agent Space tabs and any tab you share.
- **When to turn it on:** Enable it for E2E verification and debugging where the accessibility tree is not enough, such as checking client state (`myarc eval "localStorage.getItem('theme')"`), pulling structured table rows or JSON from a rendered page (`myarc eval "Array.from(document.querySelectorAll('tr'), r => r.innerText)"`), or verifying computed layout styles.
- **Safety limits:** Scripts run in an isolated world with a 64 KiB script limit, a 256 KiB JSON result limit, and a 10-second timeout.

### Auto-approve CLI \& MCP clients (this session)

Off by default (or pass `--myarc-auto-approve-control` at launch).

- **Benefit:** Skips the bottom-left Allow card for automated E2E runs and multi-step scripts so they do not block waiting for a click.
- **Implication:** Any local process running under your user account can connect to the Agent Space until you quit myArc. This setting is session-only and always resets when myArc restarts.

## Choose your interface

- **[CLI reference](https://myarc.dev/docs/cli/):** Install `myarc` without `sudo`, drive pages from the terminal, chain E2E shell scripts, evaluate JavaScript, and keep untrusted page text out of agent context.
- **[MCP server](https://myarc.dev/docs/mcp/):** Connect `myarc mcp` to Claude Code, Cursor, or any MCP client.
- **[Agent skill](https://myarc.dev/docs/agent-skill/):** Use the built-in `myarc skill` guide so any coding agent teaches itself how to drive myArc cleanly.

[Next: CLI reference →](https://myarc.dev/docs/cli/)
