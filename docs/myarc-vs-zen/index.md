HTML: https://myarc.dev/docs/myarc-vs-zen/

# myArc vs Zen Browser

How myArc and Zen Browser compare on engine, extensions, platforms, Arc import, sync, and CLI/MCP control.

myArc and [Zen Browser](https://zen-browser.app/) both build on Arc's vertical sidebar, Spaces, and Split View. Almost every practical difference between them comes from the engine underneath: myArc compiles ungoogled-chromium (Chromium 159\) with a Rust workspace core, while Zen is built on Firefox (Gecko).

## Engine, extensions, and rendering

Running Chromium 159 means myArc uses Chrome Web Store extensions (Manifest V3), Chromium DevTools, and Chrome's native messaging protocol, including 1Password with Touch ID on macOS. Sites built and tested primarily against Blink behave the same way they do in Chrome.

Zen runs Gecko and uses Firefox Add-ons (AMO). If you already rely on Firefox-only extensions, Multi-Account Containers, or want a non-Chromium engine on the web, Zen gives you that without giving up a vertical sidebar.

## Workspace model and sync

Both browsers separate tabs into workspaces, but they wire identity differently. In myArc, Spaces and Profiles stay distinct: several Spaces can share one Profile's cookies, logins, and extensions, or a Space can have a Profile of its own. See [Spaces and Profiles](https://myarc.dev/docs/spaces-and-profiles/). Zen pairs Workspaces with Firefox Containers.

The bigger split is where your data lives. Zen offers optional Mozilla account sync across devices. myArc has no account or server: by default your workspace sits in local JSON files next to your Chromium profile (with a `.bak` backup written before each change), and on macOS you can optionally turn on private iCloud Drive Sync per Profile to sync Spaces, Favorites, and pinned tabs with the upcoming iPadOS app. See [Your data](https://myarc.dev/docs/your-data/).

## Moving from Arc and automating pages

myArc reads Arc's `StorableSidebar.json` directly on disk (or Arc's Markdown export) and previews every Profile, Space, Favorite, folder, and pinned tab before writing. Re-running an import adds only new links. See [Import from Arc](https://myarc.dev/docs/import-from-arc/).

myArc also ships a `myarc` CLI and a local MCP server (`myarc mcp`). Browser control stays off until you enable it in Settings, runs inside a separate Agent Space and Profile with its own cookies, and asks for Allow or Stop approval before a tool connects. See [CLI and MCP](https://myarc.dev/docs/cli-and-mcp/).

## Comparison

| Area | myArc | Zen Browser |
| --- | --- | --- |
| Engine | ungoogled-chromium (Chromium 159\) | Firefox (Gecko) |
| License | GPL-3.0 | MPL-2.0 |
| Platforms | macOS (Apple silicon), Linux (`x86_64`, `arm64`) | macOS, Linux, Windows |
| Extensions | Chrome Web Store (Manifest V3) | Firefox Add-ons (AMO) |
| Arc sidebar import | Direct `StorableSidebar.json` or Markdown export | Bookmarks import |
| Isolation | Separate Spaces and Profiles | Workspaces \+ Firefox Containers |
| Preview and split | Peek, Little Arc, 2-tab Split View | Glance, Split View |
| Site styling | Built-in CSS Boosts | Zen Mods and `userContent.css` |
| Ad blocking | Built in (uBlock Origin Lite) | Via extensions (such as uBlock Origin) |
| Sync | Local JSON files; optional macOS iCloud Drive Sync (no myArc account) | Optional Mozilla Sync |
| CLI and MCP | Built in, opt-in, isolated Agent Space | None |

## Trade-offs

myArc is the better fit when you need Chromium compatibility, Chrome Web Store extensions, direct `StorableSidebar.json` import, local-only workspace files, or built-in CLI and MCP control.

Zen Browser is the better fit when you prefer Gecko over Chromium, need Windows or Intel Mac support today, or want built-in account sync across machines.

To test myArc, get the current build on the [download page](https://myarc.dev/download/) and read [Known limitations](https://myarc.dev/docs/known-limitations/) for what is still in progress.

[Next: myArc vs Dia →](https://myarc.dev/docs/myarc-vs-dia/)
