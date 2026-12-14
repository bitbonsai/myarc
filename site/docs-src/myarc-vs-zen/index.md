---
title: myArc vs Zen Browser
summary: "How myArc compares to Zen Browser: Chromium 159 with Chrome Web Store extensions and native CLI/MCP agent control vs Zen's Firefox/Gecko engine, Windows support, and Mozilla Sync."
area: Getting started
order: 5
---

myArc and [Zen Browser](https://zen-browser.app/) both carry forward Arc's vertical sidebar, Spaces, Split View, and keyboard-first workflow. The main split is underneath: myArc compiles ungoogled-chromium (Chromium 159) with a Rust workspace core, while Zen is built on Firefox (Gecko).

## Where they differ

- **Browser engine and extensions.** myArc runs Chromium 159, so Chrome Web Store extensions (Manifest V3), Chromium DevTools, and native messaging hosts such as 1Password with Touch ID work out of the box. Zen runs Gecko, uses Firefox add-ons, and inherits Firefox's rendering engine and DevTools.
- **Platforms.** Zen ships on macOS, Linux, and Windows today. myArc runs natively on Apple silicon Macs (macOS 15+) and Linux (`x86_64` and `arm64`). Windows support is next, and Intel Macs are not supported.
- **Account and sync.** Zen supports optional Firefox/Mozilla account sync across devices. myArc has no account and no cloud sync; your workspace lives in local JSON files on disk that you can back up or export at any time. See [Your data](../your-data/).
- **Direct Arc import.** myArc reads Arc's `StorableSidebar.json` directly on disk (or Arc's Markdown export) and previews every Profile, Space, Favorite, folder, and pinned tab before writing. See [Import from Arc](../import-from-arc/).
- **Spaces and Profiles.** In myArc, Spaces and Profiles stay separate: several Spaces can share one Profile's logins and extensions, or a Space can have its own Profile. Zen pairs Workspaces with Firefox Containers.
- **CLI and MCP agent control.** myArc ships a bundled `myarc` CLI and local MCP server (`myarc mcp`), off by default, that lets scripts or AI agents drive pages inside an isolated Agent Space with per-tool approval. See [CLI and MCP](../cli-and-mcp/).
- **License.** myArc is GPL-3.0; Zen is MPL-2.0.

## Side-by-side comparison

| Feature | myArc | Zen Browser |
|---|---|---|
| Engine | ungoogled-chromium (Chromium 159) | Firefox (Gecko) |
| License | GPL-3.0 | MPL-2.0 |
| Platforms | macOS (Apple silicon), Linux (`x86_64`, `arm64`) | macOS, Linux, Windows |
| Extension store | Chrome Web Store (Manifest V3) | Firefox Add-ons (AMO) |
| Direct Arc sidebar import | Yes (`StorableSidebar.json`) | Bookmarks import |
| Spaces and Profiles | Separate Spaces and Profiles | Workspaces + Firefox Containers |
| Peek, Split View, Little Arc | Yes (2-tab Split View) | Glance, Split View |
| Site styling | Built-in CSS Boosts | Zen Mods + userContent.css |
| Built-in ad blocking | Yes (uBlock Origin Lite) | Via extensions (uBlock Origin) |
| Cloud sync | No (local JSON files) | Optional Mozilla Sync |
| Native CLI / MCP control | Built in (opt-in, isolated Agent Space) | No |

## Which one fits better

Pick **myArc** if you want a Chromium browser with Chrome Web Store extensions, direct `StorableSidebar.json` import from Arc, strictly local workspace files, or built-in CLI and MCP automation.

Pick **Zen Browser** if you prefer Firefox/Gecko, need Windows or Intel Mac support today, or want Mozilla Sync across machines.

To try myArc, grab the latest build on the [download page](https://myarc.dev/download/) or check [Known limitations](../known-limitations/).
