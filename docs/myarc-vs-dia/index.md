HTML: https://myarc.dev/docs/myarc-vs-dia/

# myArc vs Dia

How myArc and Dia compare on Arc's sidebar, accounts, open source, Linux support, and how AI connects to the browser.

[Dia](https://www.diabrowser.com/) is The Browser Company's successor to Arc. Both Dia and myArc run on Chromium, but they aim at different ways of browsing. Dia centers on a built-in cloud AI assistant and requires an account. myArc keeps Arc's vertical sidebar, Spaces, and Profiles, stays GPL-3.0 open source, and requires no account.

myArc is an independent project with no ties to Dia, Arc, or The Browser Company.

## Sidebar and workspace

myArc keeps the layout Arc users already know: Favorites pinned across the top for the active Profile, pinned tabs and nested folders per Space, and temporary Today tabs that archive on a schedule. Peek, Little Arc, two-tab Split View, the sidebar Mini Player, and CSS Boosts are built into that model. See [Spaces and Profiles](https://myarc.dev/docs/spaces-and-profiles/).

Dia moves away from Arc's sidebar hierarchy toward a simpler tab bar built around an AI chat experience. If you used Arc for its sidebar organization rather than its AI features, myArc keeps that workflow intact.

## Accounts, license, and platforms

Dia is closed source and requires an account tied to its hosted service. myArc is GPL-3.0, needs no account, and keeps your workspace in local JSON files on disk (with optional macOS iCloud Drive Sync per Profile for the iPadOS companion app, now on [Public TestFlight](https://myarc.dev/ipad/)). Nothing syncs to a myArc server. See [Your data](https://myarc.dev/docs/your-data/).

myArc also ships on Linux (`x86_64` and `arm64`, with `.deb`, `.rpm`, Arch `.pkg.tar.zst`, and `.tar.xz` packages) alongside signed, notarized Apple silicon macOS builds. Windows is in progress, and Dia is available on macOS.

## How AI fits in

In Dia, cloud AI is always part of the browser. In myArc, AI is off by default. Rather than bundling a mandatory assistant, myArc includes a `myarc` CLI, a local MCP server (`myarc mcp`), and an embedded `myarc skill` guide so you can connect your own coding agent, such as Claude Code, when you choose to. Connected tools only see a dedicated Agent Space with its own Profile and cookies, and every tool asks for Allow or Stop approval in the window. You can also expose a single tab with Share with Agent, and leave JavaScript evaluation off until you turn it on with a typed confirmation in `Settings > Advanced > Agent Control` for `myarc eval` or MCP `page_eval`. See [myArc and Agents](https://myarc.dev/docs/agents/).

## Comparison

| Area | myArc | Dia |
| --- | --- | --- |
| Engine | ungoogled-chromium (Chromium 159\) | Chromium |
| License | GPL-3.0 open source | Proprietary |
| Platforms | macOS (Apple silicon), Linux (`x86_64`, `arm64`); Windows in progress; iPadOS companion app on [Public TestFlight](https://myarc.dev/ipad/) | macOS |
| Account required | No | Yes |
| Arc sidebar, Spaces, Profiles | Yes | No (AI-centered tab layout) |
| Peek, Split View, Little Arc, Boosts | Yes (CSS Boosts) | No |
| Ad blocking | Built in (uBlock Origin Lite) | No |
| Import | Arc (`StorableSidebar.json` or Markdown), Dia (live profiles and pinned tabs on macOS, bookmarks on Linux), Chrome, Safari, and Firefox bookmarks | Arc migration |
| Sync | Local JSON; optional macOS iCloud Drive Sync per Profile (no myArc account) | Requires a Dia account |
| AI and agents | Off by default; Agent Space, Share with Agent, CLI, MCP, `myarc skill`, opt-in JS eval | Built-in cloud AI |

## Moving over

On macOS, myArc imports directly from Arc's `StorableSidebar.json` or Markdown export, from Dia's live profiles and pinned tabs (or its bookmarks when Dia is closed), and from Chrome, Safari, and Firefox. On Linux, it imports Arc exports, Dia bookmarks, and browser bookmark files. The importer previews what it will add before writing and avoids duplicates on later runs. See [Import from Arc](https://myarc.dev/docs/import-from-arc/).

Report bugs in [#myarc-issues](https://app.slirc.org/#myarc-issues) on Slirc or ask questions in [#myarc-general](https://app.slirc.org/#myarc-general).

To try myArc, grab the latest build on the [download page](https://myarc.dev/download/) or check [Known limitations](https://myarc.dev/docs/known-limitations/).

[Next: myArc vs other Arc alternatives →](https://myarc.dev/docs/myarc-vs-others/)
