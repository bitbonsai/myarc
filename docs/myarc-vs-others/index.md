HTML: https://myarc.dev/docs/myarc-vs-others/

# myArc vs other Arc alternatives

How myArc compares to Cra, Ardia, Phi, Zen Browser, Dia, Vivaldi, and Orion after Arc's sunset.

With Arc's desktop sunset in December 2026, several browsers are competing to carry its vertical sidebar and workspace workflow forward. Here is how **myArc** compares to the main alternatives in one view.

## Quick comparison

| Browser | Engine | License | Platforms | Account | Arc sidebar import | Built-in CLI \& MCP |
| --- | --- | --- | --- | --- | --- | --- |
| **myArc** | ungoogled-chromium (159) | GPL-3.0 | macOS (arm64), Linux (x64, arm64); iPadOS ([Public TestFlight](https://myarc.dev/ipad/)), Windows (in progress) | No | Direct `StorableSidebar.json` \+ Dia | Yes (opt-in, Agent Space \+ Share with Agent) |
| **Cra** | Chromium (Swift/AppKit) | Open source | macOS (arm64, Intel) | No | Direct Arc import | No |
| **Ardia** | Chromium | GPL-3.0 / Apache-2.0 | macOS primary; community Linux/Windows/mobile builds | No | Arc import | No |
| **Phi** | Chromium | Proprietary | macOS, Windows | Local-first | Arc import | No |
| **Zen Browser** | Firefox (Gecko) | MPL-2.0 | macOS, Linux, Windows | Optional (Mozilla Sync) | Bookmarks | No |
| **Dia** | Chromium | Proprietary | macOS, Windows | Required | Direct Arc import | No (built-in cloud AI) |
| **Vivaldi** | Chromium | Proprietary UI | macOS, Linux, Windows, iOS, Android | Optional (Vivaldi Sync) | Bookmarks / history | No |
| **Orion** | WebKit | Proprietary | macOS, iOS, iPadOS | Optional (iCloud) | Bookmarks | No |

## Short take on each

- **Cra:** Native Swift/AppKit macOS clone of Arc with direct Arc import and Intel Mac support. Pick Cra if you only use macOS (especially Intel) and don't need Linux or agent automation.
- **Ardia:** Open-source Chromium Arc alternative focused primarily on macOS with community builds for other platforms. Pick myArc if you want first-class Linux packaging (`x86_64` and `arm64`), a Rust workspace core, built-in RSS, and CLI/MCP control.
- **Phi:** Team-backed, proprietary Chromium browser with a design-forward UI and toggleable AI. Pick myArc if GPL-3.0 open source, Linux support, and local-only JSON workspaces matter to you.
- **Zen Browser:** The closest Firefox-based match to Arc, available on Windows today with Mozilla Sync and Firefox Add-ons. Pick myArc if you need Chromium rendering, Chrome Web Store extensions, direct `StorableSidebar.json` import, or CLI/MCP. See [myArc vs Zen Browser](https://myarc.dev/docs/myarc-vs-zen/).
- **Dia:** The Browser Company's own Chromium successor, built around a mandatory account and cloud AI chat rather than Arc's full sidebar model. myArc also imports directly from Dia. See [myArc vs Dia](https://myarc.dev/docs/myarc-vs-dia/).
- **Vivaldi:** Mature Chromium browser with vertical tabs, Workspaces, and a command palette across every OS, but a denser UI and no direct Arc sidebar importer.
- **Orion:** Fast, WebKit-native browser for Apple devices with experimental Chrome/Firefox extension support, but Apple-only and no Chromium Blink engine.

## Where myArc stands out

- **macOS and Linux as equals:** Signed, notarized Apple silicon DMGs (and Homebrew) ship on the same release tag as native Arch, Debian/Ubuntu, Fedora/openSUSE, and tarball packages for Linux `x86_64` and `arm64`.
- **Built-in agent control without forced AI:** Built-in AI is off by default. Instead, myArc ships a local `myarc` CLI, `myarc mcp` server, embedded `myarc skill`, isolated Agent Space, and single-tab **Share with Agent**. See [myArc and Agents](https://myarc.dev/docs/agents/).
- **Local-first ownership:** Workspaces live in plain JSON files with `.bak` recovery, one-click Arc and Dia import, a built-in SQLite RSS reader, and optional end-to-end encrypted Direct Sync via iroh with no myArc account.

See [Arc browser alternative](https://myarc.dev/docs/arc-browser-alternative/) for the full Arc-to-myArc breakdown, or grab myArc 1.2 on the [download page](https://myarc.dev/download/).

[Next: Spaces and Profiles →](https://myarc.dev/docs/spaces-and-profiles/)
