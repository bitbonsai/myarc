---
title: myArc vs Dia
summary: "How myArc compares to Dia: open-source Chromium with Arc's sidebar, Spaces, Profiles, no account, and Linux support vs Dia's closed-source, account-based AI browser."
area: Getting started
order: 6
---

[Dia](https://www.diabrowser.com/) is The Browser Company's successor to Arc, built around an AI assistant, a horizontal tab bar by default, and a required account. myArc takes the opposite path: it keeps Arc's vertical sidebar, Spaces, Profiles, and pinned tabs, stays open source under GPL-3.0, and requires no account.

myArc is an independent project with no ties to Dia, Arc, or The Browser Company.

## Where they differ

- **Sidebar and workspace model.** myArc keeps Arc's layout: Favorites across the top of the sidebar, pinned tabs and nested folders per Space, temporary Today tabs that archive automatically, Peek, Split View, Little Arc, and CSS Boosts. Dia moved away from Arc's sidebar model toward a simpler chat-centric tab layout.
- **Account and local data.** Dia requires an account and ties features to its hosted service. myArc needs no account and sends no browsing data to a cloud backend; your workspace lives in local JSON files on your machine. See [Your data](../your-data/).
- **AI approach.** Dia puts cloud AI at the center of the browser. In myArc, AI is off by default. When you want an AI coding agent such as Claude Code to drive the browser, you turn on the bundled `myarc` CLI and local MCP server (`myarc mcp`), which runs inside a separate Agent Space with its own Profile and per-tool Allow/Stop approval. See [CLI and MCP](../cli-and-mcp/).
- **Open source and platforms.** Dia is closed source and macOS-focused. myArc is GPL-3.0 and ships signed, notarized builds for Apple silicon Macs alongside native Linux packages (`.deb`, `.rpm`, Arch `.pkg.tar.zst`, and `.tar.xz`) for `x86_64` and `arm64`.
- **Moving from Dia or Arc.** myArc imports directly from Arc's `StorableSidebar.json` and also imports Dia's live profiles and pinned tabs on macOS (and Dia bookmarks on Linux). See [Import from Arc](../import-from-arc/).

## Side-by-side comparison

| Feature | myArc | Dia |
|---|---|---|
| Engine | ungoogled-chromium (Chromium 159) | Chromium |
| License | GPL-3.0 open source | Proprietary |
| Platforms | macOS (Apple silicon), Linux (`x86_64`, `arm64`) | macOS |
| Account required | No | Yes |
| Arc-style sidebar, Spaces, Profiles | Yes | Limited / chat-first UI |
| Peek, Split View, Little Arc, Boosts | Yes (CSS Boosts) | No |
| AI features | Off by default; opt-in local CLI & MCP | Built-in cloud AI |
| Built-in ad blocking | Yes (uBlock Origin Lite) | No |
| Direct import from Arc and Dia | Yes | Arc migration |

## Which one fits better

Pick **myArc** if you want Arc's sidebar, Spaces, and Profiles in an open-source Chromium browser with no account, local files, Linux support, and opt-in MCP control for your own agents.

Pick **Dia** if you want a managed, built-in cloud AI assistant directly in the address bar and prefer a conventional tab layout over Arc's sidebar.

To try myArc, grab the latest build on the [download page](https://myarc.dev/download/) or check [Known limitations](../known-limitations/).
