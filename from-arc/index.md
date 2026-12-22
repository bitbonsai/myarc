HTML: https://myarc.dev/from-arc/

# Bring your Arc sidebar.

Arc’s desktop app shuts down on December 22, 2026, and its source was never open. Keep Arc installed while you move: myArc reads Arc’s `StorableSidebar.json` directly on disk, previews every Profile, Space, Favorite, folder, and pinned tab before writing, and requires no account.

[Download myArc](https://myarc.dev/download/)[Read the import guide](https://myarc.dev/docs/import-from-arc/)

macOS 15\+ (Apple silicon) · Linux (x86\_64 \& ARM64) · Bonsai Browser for iPadOS on [Public TestFlight](https://myarc.dev/ipad/) · GPL-3.0 open source

## What myArc imports

Non-destructive by default. Run it from the animated welcome screen, from `Settings > Advanced`, or from the terminal: preview with `myarc import --from arc`, then write with `myarc import --from arc --apply` after quitting myArc.

### Profiles and Spaces

Spaces and Profiles stay distinct just like Arc. Multiple Spaces can share one Profile’s cookies and extensions, or isolate logins in their own Profile.

### Favorites, Pins, and nested folders

Brings over your top Favorite tiles, pinned tabs, and folders nested up to 9 levels deep, keeping order and custom titles.

### Safe preview and instant undo

See exact counts before anything writes. Re-running adds only new links without duplicates, and `myarc import --undo` restores your pre-import snapshot.

### Dia and standard browsers too

Also imports Dia live profiles and pinned tabs on macOS (bookmarks on Linux), plus Chrome, Safari, Firefox, and Netscape HTML bookmark exports.

## Compare browsers

Chromium 159 (ungoogled-chromium) with Chrome Web Store extensions, a local JSON workspace, and no account required. [See verified benchmarks →](https://myarc.dev/benchmarks/)

| Feature | myArc | Arc | Ardia | Dia | Zen |
| --- | --- | --- | --- | --- | --- |
| Vertical Arc sidebar \& Spaces | **Yes** | Sunsetting | Yes | No | Yes |
| One-click Arc sidebar import | **Yes (preview \+ undo)** | — | Arc import | Partial | Manual |
| Browser engine | **ungoogled-chromium 159** | Chromium | Chromium | Chromium | Gecko (Firefox) |
| Account required | **No** | Yes | No | Yes | No |
| Built-in ad \& tracker blocking | **Yes (uBlock Origin Lite)** | Extension | Extension | Extension | Extension |
| AI \& coding agents | **Off by default · isolated Agent Space CLI \& MCP** | Arc Max | No built-in CLI/MCP | Built-in cloud AI | No built-in CLI/MCP |
| Measured performance (macOS) | **412.2 ms cold launch · 187.6 MiB · 0.2% CPU** | — | — | — | — |
| Platforms | **macOS, Linux**; Bonsai Browser for iPadOS on [Public TestFlight](https://myarc.dev/ipad/); Windows next | macOS, Windows, iOS | macOS primary; community Linux, Windows and mobile builds | macOS | macOS, Windows, Linux |
| License | **Free · GPL-3.0 open source** | Closed source | GPL-3.0 / Apache-2.0 | Closed source | Open source |

## Four differences that matter

myArc keeps the sidebar workflow open source and adds four practical differences:

- **Spaces are not Profiles.** Several Spaces can share one Profile’s cookies, logins, and extensions, or use separate Profiles when you want isolation. You choose the boundary.
- **Zero telemetry.** myArc collects no analytics and records no session replays, and no telemetry is enabled by default.
- **Linux is a first-class stable platform.** Releases ship x86\_64 and ARM64 `.deb`, `.rpm`, and `.pkg.tar.zst` packages alongside macOS, with opt-in Widevine DRM on Linux x86\_64.
- **Isolated agents on your terms.** The optional `myarc` CLI and `myarc mcp` run in a dedicated Agent Space with its own Profile and cookies. Share with Agent exposes one tab at a time, and Stop revokes access immediately.

## Where to find familiar features

### The sidebar \& hover peek

Favorites at top with live Gmail, Calendar, and HEY hover previews, pinned folders below, and Today tabs underneath. Press `⌘S` to collapse and brush the left edge to peek it back.

### Split View, Peek, and Little Arc

Put two pages side by side in one sidebar row. Click a link in a Favorite or Pin to open Peek, or press `⌥⌘N` for a Little Arc quick window.

### Command Bar \& shortcuts

Press `⌘T` or `⌘L` to jump to tabs, search, or run actions. Customize every shortcut in `Settings > Shortcuts`.

### Themes, Boosts, and RSS

Per-Space gradients and grain, CSS Boosts with element zapping, sidebar Mini Player with automatic PiP, and an integrated RSS reader.

[Download myArc](https://myarc.dev/download/)[Import from Arc guide](https://myarc.dev/docs/import-from-arc/)[myArc vs Dia](https://myarc.dev/docs/myarc-vs-dia/)[myArc vs Zen](https://myarc.dev/docs/myarc-vs-zen/)[Benchmarks](https://myarc.dev/benchmarks/)
