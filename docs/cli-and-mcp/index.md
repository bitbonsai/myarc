HTML: https://myarc.dev/docs/cli-and-mcp/

# CLI and MCP

Drive myArc from a script or an AI agent with the bundled myarc command and its MCP server. Read whole pages, save output to private files, and keep page text out of your context.

myArc comes with a command-line tool, `myarc`, that drives tabs in the browser. The same tool runs an MCP server, so AI agents such as Claude Code can use the browser too. MCP, the Model Context Protocol, is the standard way AI tools discover and call outside tools.

Agents work in the Agent Space, a Space myArc keeps for them in a dedicated Agent Profile with its own cookies, logins, storage and cache. Unless you explicitly share a single tab with **Share with Agent**, they can't see or touch tabs in your other Spaces.

## Turn it on

Browser control is off by default. Press Cmd\+, to open Settings, go to **Advanced \> Agent Control** and turn on **Allow agents to control myArc**. The switch covers every Profile. Turning it off disconnects every tool at once.

## Install the command

If you installed myArc with Homebrew, `myarc` is already linked onto your `PATH`. Otherwise, link it from inside the app:

```
sudo mkdir -p /usr/local/bin
sudo ln -sf "/Applications/myArc.app/Contents/Helpers/myarc" /usr/local/bin/myarc
```

The link points into the app, so it keeps working after you replace the app with a newer build.

## Approve each tool

The first time a tool connects, a card at the top right of your myArc window names the tool and asks whether it may control your Agent Space. Choose Allow or Don't allow. The command waits up to 60 seconds for your answer. Allow lasts until you quit myArc.

While a tool is working, the bot icon at the bottom of the sidebar shows a small blue dot. To take back control, right-click the bot and stop the tool from its menu, or click Stop next to the Agent Space's name. Stop disconnects the tool, and its next command asks you again.

For automated workflows, you can turn on **Auto-approve CLI \& MCP clients (this session)** in Settings \> Advanced \> Agent Control (requires typing `I understand` to confirm) or pass `--myarc-auto-approve-control` when launching myArc. Session auto-approve always resets when myArc restarts.

## Share a tab with Agent

When you want an agent to read or interact with a page you are already signed into outside the Agent Space, right-click that single tab in the sidebar and choose **Share with Agent**.

- **Single-tab, session-only scope:** Only that tab is exposed, kept only in memory for the current Profile, and never saved to disk or grantable from the CLI or MCP. Other tabs in the same Space or Profile stay hidden and denied.
- **1-click revoke:** Shared tabs show a small bot icon in the sidebar. Click it (it turns red on hover), right-click and choose **Stop Sharing with Agent**, close or archive the tab, turn off browser control, or quit myArc to revoke access immediately.
- **Allowed vs. denied:** Agents can read and interact with the shared tab (`page.snapshot`, `page.text`, `page.screenshot`, `page.click`, `page.fill`, `page.press`, `page.scroll`, `page.batch`, and `page.eval` if enabled), and `myarc tabs` marks it with `shared`. Tab management commands (`tab.close`, `tab.navigate`, `tab.back`, `tab.forward`, `tab.reload`, `tab.pin`, `tab.archive`, `tab.move`, `tab.rename`, `tab.favorite`) are denied.

## Evaluate JavaScript (opt-in)

JavaScript evaluation is off by default. To allow scripts and agents to run JS inside Agent Space tabs (or a shared tab), turn on **Allow JavaScript evaluation in Agent Space** in Settings \> Advanced \> Agent Control (requires typing `I understand` to confirm) or launch myArc with `--myarc-allow-control-eval`.

```
myarc eval "document.title"
myarc eval --tab t12 "document.querySelectorAll('a').length"
```

Scripts run in an isolated world (64 KiB script limit, 256 KiB JSON result limit, 10 s timeout). Over MCP, call `page_eval`.

## Drive a page

An outline is a text version of the page, one element per line. Anything you can act on carries a reference such as `[ref=e4]`:

```
form
  textbox "Email" [ref=e1] [required] value=""
  button "Send" [ref=e4]
link "Docs" [ref=e5] -> /docs.html
```

Open a page, read the outline, then act on a reference from it:

```
myarc open -i https://example.com
myarc fill @e1 "me@example.com"
myarc click -i @e4
```

Every action prints a status line, what changed and the new outline, so you rarely need `snapshot` after a step. `-q` or `--quiet` leaves the outline out and keeps the current references usable, which is how a script chains several actions and prints one outline at the end. `myarc batch` sends up to 16 of them as one request:

```
myarc batch '[{"action":"fill","ref":"@e1","text":"me@example.test"},{"action":"click","ref":"@e4"}]'
```

`open`, `back`, `forward` and `reload` wait up to 10 seconds for the page to finish loading before printing the outline (`--no-wait` skips the wait). After a page navigates, references start again at `e1`, so always take them from the latest outline.

Only http and https pages open. `click` scrolls its target into view first.

## Read a whole page

An outline cuts long text at 200 characters and joins repeated text, which is enough to choose what to click and too little to read a long article or a JSON response. `myarc text` prints one line per text run in tree order, plus the value of each text field, with no cut.

```
myarc text
myarc text @e4
```

The command reads the same read-only accessibility tree as the outline. It runs no page script.

The answer starts with a header line such as `t12 · "Docs" · https://myarc.com/docs/ · 12480 bytes · offset 0`, then the text. With a reference, the header names it too, and the text is that element's subtree.

A page can be large, so one answer carries at most 512 KiB of text. Read the rest with `--offset`:

```
myarc text --offset 524288
myarc text --limit 65536
```

`--limit` takes a byte count from 1 to 524288 and defaults to 512 KiB. A window never splits a character, so it can hold up to 3 bytes more than `--limit`, and an offset inside a character moves back to its start; the header reports where the window really began. When more text follows, the answer ends with `truncated: --offset <n> reads the rest`. The browser stops collecting after 4 MiB and names that in a `cut` line, along with Chromium's 5000-node snapshot limit when that stopped it. An offset past the end is an error that reports the text's size.

## Keep page text out of your context

Page text is untrusted: a page can be enormous, and it can be written to look like instructions to an agent. Save it to a file and inspect the file with shell tools instead of printing all of it.

```
myarc text -o /tmp/page.json
wc -l /tmp/page.json
head -c 2000 /tmp/page.json
rg -n "price|in stock" /tmp/page.json
jq '.items | length' /tmp/page.json
xxd /tmp/page.json | head
```

`-o <path>` and `--output <path>` write the command's full output to a file instead of the terminal, including the output of `--json`. The file is created with mode 0600\. An existing file is refused unless you also pass `--force`, a symlink at the path is replaced rather than followed, and a failed write leaves any existing file as it was. Both options work with the short commands and `myarc run`.

In place of the content, the command prints one line that describes the file:

```
ok page.text /tmp/page.json (20816 bytes, 2 lines, json object {total: number, issues: array[100] of object {id, key}})
```

That line counts bytes and lines, and when the file holds JSON it lists the keys with their value types. Keys are cut to 24 plain ASCII characters and capped at 12 per object, two levels deep; string values are never printed. So the confirmation can't carry page content back into the conversation.

### Spool large results automatically

Set `MYARC_MAX_INLINE_BYTES` to a byte count and `myarc text`, `myarc snapshot` and the MCP `page_text` and `page_snapshot` tools spool a longer result to a private file on their own. The command then prints the path and the same description instead of the content.

```
export MYARC_MAX_INLINE_BYTES=32768
myarc text
```

Spooled files are new files with mode 0600 in a directory with mode 0700, so another local user can't read them. The directory is `MYARC_SCRATCH_DIR` when set, otherwise `myarc-scratch-<uid>-<6 hex>` in the system temporary directory. Its name is the same on every run; if another local user already took it, the CLI picks a random name there instead of failing. A value of `MYARC_MAX_INLINE_BYTES` that isn't a positive byte count is an error, and so is a `MYARC_SCRATCH_DIR` that isn't a private directory of yours. Neither falls back silently, so a typo can't leave page text inline.

Treat a spooled file as untrusted too. Inspect it the same way.

## Sign in by hand

The Agent Space is the window of its own Profile, not one of your Spaces. The bot icon at the bottom of the sidebar, after the other Spaces, opens it. When a site asks for a sign-in only you can do, bring that window forward with its sidebar showing:

```
myarc show
```

`myarc show` creates the Agent Profile and its Agent Space when they are missing, selects the Agent Space, shows the sidebar if it was hidden and puts the window in front of the other windows. Only the Agent Profile's window comes forward, so your own tabs and logins stay out of view. Sign in there.

The command says nothing about whether a site is signed in. Check the page with `myarc snapshot` or `myarc text`: a sign-in form or the account menu is evidence, a familiar looking page is not.

## Use it from an MCP client

`myarc mcp` starts the MCP server. It has one tool per command, named with an underscore in place of each dot, so `space.create` is called `space_create` there. To add it to Claude Code for every project, run:

```
claude mcp add --scope user myarc -- "/Applications/myArc.app/Contents/Helpers/myarc" mcp
```

For other MCP clients, use this server entry once `myarc` is on your `PATH`:

```
{"command": "myarc", "args": ["mcp"]}
```

The `page_text` and `page_snapshot` tools also take `output_path` and `force`, which work like `-o` and `--force`. The text goes to that file and the answer holds `path`, `bytes`, `lines`, `summary`, `tab`, `url`, `title`, `revision`, `total_bytes`, `offset`, `truncated` and `next_offset`, with no `text` field. A path that can't be written is refused before the page is read.

## Claude Code skill

The repository has a [Claude Code skill](https://github.com/bitbonsai/myarc/tree/main/skills/myarc-browser) that teaches Claude Code to drive myArc through the short commands and to keep page text out of its context. Copy the `skills/myarc-browser` folder into `~/.claude/skills/`.

## Short commands

The short commands act on the current tab and use element references from the last outline they printed.

```
myarc open [-i] [--no-wait] <url>   # open a tab in the Agent Space, wait for load and print its outline
myarc snapshot [-i]                 # print the outline; -i keeps only lines you can act on, with context
myarc text [<ref>]                  # print the page's text, or one ref's text, without the outline's cut
myarc click [-i] @e4                # click an element
myarc dblclick [-i] @e4             # double-click an element
myarc hover [-i] @e4                # hover an element to reveal menus or toggles
myarc focus [-i] @e4                # focus an element without clicking
myarc scrollintoview [-i] @e4       # scroll an element into view
myarc fill [-i] @e1 "text"          # replace a text field's value
myarc select [-i] @e3 "Pro"         # pick an option by value or visible text
myarc press [-i] Enter [@e1]        # send Enter, Tab, Escape, an arrow or one character
myarc scroll [-i] down [@e4]        # up, down, left or right
myarc wait [<ms>]                   # wait for loading to finish (default 10000 ms)
myarc screenshot [<path>]           # save a PNG or JPEG screenshot to disk
myarc eval <script>                 # run JS in an isolated world (opt-in)
myarc back | forward | reload [-i]
myarc close                         # close the current tab
myarc tabs                          # list Agent Space tabs; * marks the current one
myarc use t12                       # make another tab current
myarc show                          # bring the Agent Space's window forward
myarc skill                         # print the bundled agent guide
```

Options that work with the short commands:

- `-i` prints a compact interactive outline on any outline command.
- `--tab t12` and `--rev 1.2` act on another tab or outline revision for one call.
- `--offset <bytes>` and `--limit <bytes>` read a later window of `myarc text`.
- `-o <path>` or `--output <path>` writes the output to a file; `--force` lets it replace an existing one.
- `--state-file <path>` or `MYARC_CLI_STATE_PATH` puts `cli-state.json` somewhere else.
- `--no-wait` skips the wait for load after `open`, `back`, `forward` or `reload`.
- `--json` prints the raw response.
- Put `--` before text that starts with a dash, as in `myarc fill @e1 -- "-5"`.

## Run any command

`myarc commands` lists every command that runs. `myarc run` sends one of them with JSON parameters:

```
myarc run space.list
myarc run space.create '{"name":"Work"}'
myarc run space.rename '{"space_id":1,"name":"Home"}'
```

These commands work today:

- Spaces: `space.list`, `space.create`, `space.select`, `space.rename`, `space.ensure_agent`, which creates the Agent Space if it's missing, and `space.show_agent`, which brings its window forward for a manual sign-in.
- Tabs in the Agent Space: `tabs.list`, `tab.open`, `tab.activate`, `tab.close`, `tab.navigate`, `tab.back`, `tab.forward` and `tab.reload`.
- Pages: `page.snapshot`, `page.text`, `page.screenshot`, `page.eval` (opt-in), `page.click`, `page.dblclick`, `page.hover`, `page.focus`, `page.scroll_into_view`, `page.fill`, `page.select`, `page.press`, `page.scroll` and `page.wait`.

The Space commands reach all your Spaces in that Profile, so `space.rename` can rename one of yours. The first command runs in the window you used last. Later commands stay in that window's Profile until you turn control off or quit myArc.

`myarc commands --all` adds the rest of the registry and a column saying which commands run. `myarc run <command> --json` prints the full response, and `--local` runs against a fresh in-memory workspace instead of the browser.

## Importing Spaces and bookmarks

`myarc import` moves Spaces, folders, pinned tabs and Favorites from Arc, Dia, a bookmarks file or a myArc backup. It previews by default and writes nothing until you add `--apply`:

```
myarc import --from arc
myarc import --from arc --apply
```

`--from bookmarks <file.html>` reads a browser's exported bookmarks, and `--space <name>` puts them in one Space. `--from dia` reads Dia's bookmarks, importing the profile Dia used last unless `--source` names another. `--from backup <file.json>` reads a myArc backup. `--source <path>` reads another file than the default, and `--profile <dir>` imports into another Profile's workspace. `--allow-bookmarklets` keeps `javascript:` bookmarklets, which are left out otherwise.

`myarc import --undo` restores the workspace copy myArc saved as `.pre-import.bak` before the last import.

Add `--json` to read the preview or the report in a script. The command quits with an error while myArc is running, so quit the app first, and it is not an MCP tool: an agent can't import on its own. Re-running an import adds nothing, and passwords, cookies and history never come over. [Import from Arc](https://myarc.dev/docs/import-from-arc/) covers what an import carries.

## Exit codes

| Code | Meaning |
| --- | --- |
| 0 | Success |
| 1 | The command returned an error, such as `stale` for an outdated reference |
| 2 | The command line was wrong |
| 3 | myArc isn't running, or browser control is off |
| 4 | myArc refused control, for example because you chose Don't allow |

Errors go to stderr. On `stale`, run `myarc snapshot` and use the new references; it also covers a tab that has gone. If a result says the page crashed, run `myarc reload` instead, because a crashed page answers `snapshot` with `invalid`. On `outcome_unknown`, the action may or may not have happened, so read the page before you try again. `denied` means the tab is outside the Agent Space or its URL scheme is blocked, so don't look for a way around it. `invalid` also means a reference the document never handed out, or a key or value that's wrong for that element.

## How tools connect

While control is on, myArc publishes its connection details in `~/Library/Application Support/myarc/control/` on macOS (or `${XDG_CONFIG_HOME:-~/.config}/myarc/control/` on Linux). Only your user account can read that folder. Tools connect over a local socket with a token that changes each time myArc starts. Nothing listens on the network.

The short commands keep the current tab and the revision they last printed in `cli-state.json` (mode 600\) inside that folder. `--state-file <path>` or a non-empty `MYARC_CLI_STATE_PATH` puts the file elsewhere, for example when a sandbox mounts the control directory read-only. The override must name a file in a private directory of yours, with the same symlink checks as the default; an unusable path is an error and never falls back to the control directory.

[Next: Known limitations →](https://myarc.dev/docs/known-limitations/)
