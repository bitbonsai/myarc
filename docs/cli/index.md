HTML: https://myarc.dev/docs/cli/

# CLI reference

Install the myarc command without sudo, drive pages, chain E2E scripts, run JavaScript evaluation, and keep untrusted page text out of agent context.

The bundled `myarc` CLI drives tabs in myArc over a local Unix socket. Turn on **Allow agents to control myArc** in `Settings > Advanced > Agent Control` before running browser commands. See [myArc and Agents](https://myarc.dev/docs/agents/) for how isolation, approval, and single-tab sharing work.

## Quickstart

1. **Install myArc** for macOS or Linux and open it once.
2. **Enable Agent Control \& install the CLI:** Open `Settings > Advanced > Agent Control` and click **Install** on **CLI, Agent Skill \& MCP**. That turns on **Allow agents to control myArc**, links `~/.local/bin/myarc`, installs the `myarc-browser` skill, and registers `myarc mcp` with the coding agents it finds.
3. **Verify and try a first task:**

```
myarc skill status
myarc open --ephemeral https://example.com
```

Or start a new agent session and ask: *"Use myArc to read the title of example.com in an ephemeral tab, then close it."*

## Install the command

The fastest way on macOS is to open `Settings > Advanced > Agent Control` and click **Install** on **CLI, Agent Skill \& MCP**, which links `~/.local/bin/myarc`, installs the `myarc-browser` skill and registers `myarc mcp` in one click.

If you installed myArc with Homebrew on macOS, `myarc` is linked onto your `PATH`. On Linux packages the CLI is `/opt/myarc/helpers/myarc` (or `helpers/myarc` inside the extracted `.tar.xz`), or `~/.local/bin/myarc` after installing **CLI, Agent Skill \& MCP** in Settings. `/usr/bin/myarc` launches the browser and passes CLI subcommands on to `/opt/myarc/helpers/myarc`.

To link the DMG binary manually without `sudo`:

```
mkdir -p ~/.local/bin
ln -sf "/Applications/myArc.app/Contents/Helpers/myarc" ~/.local/bin/myarc
```

If `~/.local/bin` is not on your `PATH` yet, add this line to `~/.zshrc` and restart your shell:

```
export PATH="$HOME/.local/bin:$PATH"
```

Because the link points into `myArc.app`, it stays current after in-app updates.

## Drive a page

An outline is a text version of the page, one element per line. Interactive controls carry a reference such as `[ref=e4]`:

```
form
  textbox "Email" [ref=e1] [required] value=""
  button "Send" [ref=e4]
link "Docs" [ref=e5] -> /docs.html
```

Open a page, inspect the outline, then act on a reference:

```
myarc open -i https://example.com
myarc fill @e1 "me@example.com"
myarc click -i @e4
```

Every action prints a status line, what changed, and the new outline, so you rarely need `snapshot` after a step. `-q` or `--quiet` omits the outline and keeps current references usable so a script can chain several steps before printing one outline at the end.

`myarc batch` sends up to 16 actions on the current references as one request:

```
myarc batch '[{"action":"fill","ref":"@e1","text":"me@example.test"},{"action":"click","ref":"@e4"}]'
```

`open`, `back`, `forward`, and `reload` wait up to 10 seconds for the page to finish loading (`--no-wait` skips the wait). After a navigation, references reset to `e1`. Only `http` and `https` pages open, and `click` scrolls its target into view first.

## Upload files and answer dialogs

`myarc upload` puts local files into a file input without opening a file picker:

```
myarc upload @e5 ./report.pdf
myarc upload @e6 photo-1.jpg photo-2.jpg   # the input must allow several files
```

It takes up to 20 regular files. Folders are refused, and a file input the page hides completely has no reference to target.

When a page opens an `alert`, `confirm`, or `prompt`, the output shows it, and the page waits for your answer:

```
ok click e4 · rev 1.5
dialog confirm "Delete it?" · page waiting · run myarc dialog accept or myarc dialog dismiss
```

```
myarc dialog accept            # OK
myarc dialog accept "Ada"      # type into a prompt, then OK
myarc dialog dismiss           # Cancel
```

Both print the new outline. A dialog in a background tab is dismissed after 2 minutes without an answer.

## Script an E2E flow

You can save a repeatable E2E flow as a plain shell script using `set -e` and `-q` between steps:

```
#!/usr/bin/env bash
set -euo pipefail

myarc open -q https://example.com/login
myarc fill -q @e1 "me@example.test"
myarc fill -q @e2 "password"
myarc click -i @e4
myarc screenshot /tmp/after-login.png
```

For unattended local runs, launch the browser with `--myarc-enable-control --myarc-auto-approve-control` (session-only; resets on restart) so scripts do not wait on the bottom-left approval card. `--myarc-allow-control-eval` also enables `myarc eval` for that run. See `myarc --help` under Unattended runs for a throwaway Linux headless example. Never use `--myarc-auto-approve-control` with your real profile.

## Inspect console, network, and responsive viewports

Debug web apps in Agent Space or on a user-shared tab without injecting page scripts:

```
myarc console --level error          # errors and uncaught exceptions (200-entry ring buffer)
myarc console --clear                # read and clear the tab's console buffer
myarc network --errors-only          # HTTP 4xx/5xx and failed requests (metadata only)
myarc viewport 390x844 --scale 2     # emulate a mobile viewport without resizing the window
myarc screenshot /tmp/mobile.png     # capture the emulated layout
myarc viewport reset                 # restore the tab's native viewport
```

- `myarc console` keeps up to 200 entries per tab (2 KiB max per message) and clears logically on cross-origin navigation unless `--keep` is passed.
- `myarc network` keeps up to 200 entries of metadata only (method, sanitized URL, status code, Chromium net error, resource type, duration ms). Request and response headers and bodies are never recorded, and query strings are stripped on non-localhost hosts.
- Both commands support `--limit N`, `--clear`, and `-o <path>`.

## Run one-shot ephemeral tabs

Pass `--ephemeral` (or `--close`) to `myarc open` or `myarc batch` when you want a one-shot lookup or scrape that leaves no tabs behind:

```
myarc open --ephemeral https://example.com
myarc batch --ephemeral '[{"action":"click","ref":"@e4"}]'
```

The tab closes in a guaranteed cleanup path even if the wait, snapshot, or batch fails, and `open --ephemeral` leaves your saved current tab untouched.

## Evaluate JavaScript (opt-in)

When **Allow JavaScript evaluation in Agent Space** is enabled in `Settings > Advanced > Agent Control` (or via `--myarc-allow-control-eval`), `myarc eval` runs a script in an isolated world and prints its JSON result:

```
myarc eval "document.title"
myarc eval "localStorage.getItem('theme')"
myarc eval --tab t12 "Array.from(document.querySelectorAll('h2'), h => h.textContent.trim())"
```

Scripts are capped at 64 KiB, results at 256 KiB, and execution times out after 10 seconds. See [myArc and Agents](https://myarc.dev/docs/agents/) for why `eval` is off by default.

## Read a whole page

An outline cuts long text at 200 characters and collapses repeated text. `myarc text` prints one line per text run in tree order, plus text field values, without truncation:

```
myarc text
myarc text @e4
```

`myarc text` reads the read-only accessibility tree and runs no page script. One response carries up to 512 KiB (`--limit` takes 1 to 524288 bytes; `--offset` reads later windows; total collection stops at 4 MiB or Chromium's 5000-node snapshot limit).

## Keep page text out of your context

Page text is untrusted: a page can be huge, or contain text written to look like instructions to an agent. Save it to a file and inspect the file with shell tools instead of printing it inline:

```
myarc text -o /tmp/page.json
wc -l /tmp/page.json
head -c 2000 /tmp/page.json
rg -n "price|in stock" /tmp/page.json
jq '.items | length' /tmp/page.json
```

`-o <path>` and `--output <path>` write the full output to a new mode-`0600` file (refusing existing files unless `--force` is passed, and replacing symlinks rather than following them). Instead of the content, the CLI prints a one-line summary:

```
ok page.text /tmp/page.json (20816 bytes, 2 lines, json object {total: number, issues: array[100] of object {id, key}})
```

### Spool large results automatically

Set `MYARC_MAX_INLINE_BYTES` to a positive byte count and `myarc text`, `myarc snapshot`, and the MCP `page_text` / `page_snapshot` tools automatically spool longer results to a private mode-`0600` file inside a mode-`0700` directory (`MYARC_SCRATCH_DIR` if set, otherwise `myarc-scratch-<uid>-<6 hex>` in the system temp directory):

```
export MYARC_MAX_INLINE_BYTES=32768
myarc text
```

Invalid values for `MYARC_MAX_INLINE_BYTES` or `MYARC_SCRATCH_DIR` return an error rather than falling back silently. Treat spooled files as untrusted too.

## Sign in by hand

When a site asks for a sign-in only you can complete, bring the Agent Profile window forward with its sidebar open:

```
myarc show
```

Only the Agent Profile window comes forward, keeping your Personal and Work tabs out of view. Verify sign-in afterward with `myarc snapshot` or `myarc text`.

## Short commands

```
myarc open [-i] [--ephemeral] [--no-wait] <url>   # open a tab in Agent Space, wait for load and print its outline
myarc snapshot [-i]                 # print the outline; -i keeps interactive lines with context
myarc text [<ref>]                  # print the page's text, or one ref's text, without cuts
myarc click [-i] @e4                # click an element
myarc dblclick [-i] @e4             # double-click an element
myarc hover [-i] @e4                # hover an element to reveal menus or toggles
myarc focus [-i] @e4                # focus an element without clicking
myarc scrollintoview [-i] @e4       # scroll an element into view
myarc fill [-i] @e1 "text"          # replace a text field's value
myarc select [-i] @e3 "Pro"         # pick an option by value or visible text
myarc press [-i] Enter [@e1]        # send Enter, Tab, Escape, an arrow or one character
myarc scroll [-i] down [@e4]        # up, down, left or right
myarc upload [-i] @e5 <path>...     # put local files into a file input
myarc dialog accept [text] | dismiss   # answer the page's alert, confirm or prompt
myarc wait [<ms>]                   # wait for loading to finish (default 10000 ms)
myarc screenshot [<path>]           # save a PNG or JPEG screenshot to disk
myarc console [--level error|warn|all] [--limit N] [--clear] [--keep]
                                    # inspect captured console messages (up to 200)
myarc network [--errors-only] [--limit N] [--clear]
                                    # inspect network request metadata (no headers or bodies)
myarc viewport <WxH> [--scale <dpr>] | reset
                                    # emulate a viewport (320..3840) without resizing the window
myarc eval <script>                 # run JS in an isolated world (opt-in)
myarc back | forward | reload [-i]
myarc close                         # close the current tab
myarc tabs                          # list Agent Space and shared tabs; * marks the current one
myarc use t12                       # make another tab current
myarc show                          # bring the Agent Space window forward
myarc skill [install | status]      # print, install, or check freshness of the agent guide
myarc mcp install [--dry-run]       # add the MCP server to the coding agents found
myarc mcp status [--json]           # check each agent's MCP entry without changing it
```

Common options:

- `-i`: compact interactive outline.
- `-q` / `--quiet`: suppress outline output and keep current refs usable.
- `--tab t12` and `--rev 1.2`: target a specific tab or outline revision for one call.
- `--offset <bytes>` and `--limit <bytes>`: window `myarc text`.
- `-o <path>` / `--output <path>` and `--force`: write output to a mode-`0600` file.
- `--state-file <path>` or `MYARC_CLI_STATE_PATH`: override `cli-state.json` location.
- `--no-wait`: skip waiting for load after `open`, `back`, `forward`, or `reload`.
- `--json`: print the raw JSON response.
- `--`: pass values starting with a dash (for example, `myarc fill @e1 -- "-5"`).

## Run any command

`myarc commands` lists runnable commands and `myarc run` invokes one with JSON parameters:

```
myarc run space.list
myarc run space.create '{"name":"Work"}'
myarc run space.rename '{"space_id":1,"name":"Home"}'
```

Supported commands:

- **Spaces:** `space.list`, `space.create`, `space.select`, `space.rename`, `space.ensure_agent`, `space.show_agent`.
- **Tabs (Agent Space):** `tabs.list`, `tab.open`, `tab.activate`, `tab.close`, `tab.navigate`, `tab.back`, `tab.forward`, `tab.reload`.
- **Pages:** `page.snapshot`, `page.text`, `page.screenshot`, `page.console`, `page.network`, `page.viewport`, `page.eval` (opt-in), `page.click`, `page.dblclick`, `page.hover`, `page.focus`, `page.scroll_into_view`, `page.fill`, `page.select`, `page.press`, `page.scroll`, `page.upload`, `page.dialog`, `page.wait`, `page.batch`.

`myarc commands --all` shows the full registry. `--local` runs against a fresh in-memory workspace instead of the browser.

## Importing Spaces and bookmarks

`myarc import` previews by default and writes nothing until you add `--apply`:

```
myarc import --from arc
myarc import --from arc --apply
myarc import --undo
```

Supported sources: `--from arc`, `--from dia`, `--from bookmarks <file.html>` (with `--space <name>`), and `--from backup <file.json>`. Pass `--source <path>`, `--profile <dir>`, `--allow-bookmarklets`, or `--json` as needed. Quit myArc before running `myarc import`. See [Import from Arc](https://myarc.dev/docs/import-from-arc/) for details.

## Exit codes

| Code | Meaning |
| --- | --- |
| 0 | Success |
| 1 | Command returned an error (`stale`, `invalid`, `denied`, `outcome_unknown`) |
| 2 | Invalid command-line arguments |
| 3 | myArc is not running, or browser control is off |
| 4 | myArc refused control (for example, you chose Don't allow) |

On `stale`, run `myarc snapshot` and use the fresh references. On `denied`, the tab is outside Agent Space (and not shared) or its URL scheme is blocked.

## How tools connect

While control is on, myArc writes its local socket and per-launch token to:

- **macOS:** `~/Library/Application Support/myarc/control/`
- **Linux:** `${XDG_CONFIG_HOME:-~/.config}/myarc/control/`

Only your user account can read that folder (`0700`), and `cli-state.json` is stored with mode `0600`. Nothing listens on the network.

## Benchmarks

See [Benchmarks](https://myarc.dev/benchmarks/) for reproducible CLI/MCP payload token measurements, wall-clock timings, and browser idle/launch baselines (`python3 tools/bench/run_all.py`).

[Next: MCP server →](https://myarc.dev/docs/mcp/)
