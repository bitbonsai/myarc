<p align="center">
  <img src="design/brand/assets/myarc-matte.png" alt="myArc logo" width="160">
</p>

<h1 align="center">myArc, forever yours.</h1>

<p align="center">
  <a href="https://myarc.dev/download/"><b>Download</b></a> · <a href="https://myarc.dev/screenshots/">Screenshots</a> · <a href="https://myarc.dev/docs/">Docs</a> · <a href="https://myarc.dev">Website</a> · <a href="https://myarc.dev/blog/">Blog</a> · <a href="https://app.slirc.org/#myarc-general">Slirc</a> · <a href="https://www.reddit.com/r/myArcBrowser/">Reddit</a>
</p>

<p align="center">
  <a href="https://github.com/bitbonsai/myarc/releases/latest"><img src="https://img.shields.io/github/v/release/bitbonsai/myarc?label=release&color=034bf4" alt="Latest release"></a>
  <a href="https://github.com/bitbonsai/myarc/releases"><img src="https://img.shields.io/github/downloads/bitbonsai/myarc/total?style=flat&color=034bf4" alt="Downloads"></a>
  <img src="https://img.shields.io/badge/macOS-15%2B%20(arm64)-000000?logo=apple&logoColor=white" alt="macOS 15+ (arm64)">
  <img src="https://img.shields.io/badge/Linux-x64%20%2F%20arm64-FCC624?logo=linux&logoColor=black" alt="Linux x64 and arm64">
  <a href="LICENSE"><img src="https://img.shields.io/badge/GPL--3.0-2ea44f" alt="GPL-3.0"></a>
</p>

<p align="center">
  <a href="https://myarc.dev/screenshots/">
    <picture>
      <source media="(prefers-color-scheme: dark)" srcset="https://myarc.dev/product-window-dark.webp">
      <source media="(prefers-color-scheme: light)" srcset="https://myarc.dev/product-window-light.webp">
      <img src="https://myarc.dev/product-window-light.webp" alt="myArc browser window with sidebar, Spaces, and rounded page card" width="900">
    </picture>
  </a>
</p>

Arc is being [sunsetted](https://arc.net/). myArc is an open-source browser that brings back the way Arc works: the sidebar, Spaces, pinned tabs and the command bar. It runs on Chromium, needs no account and keeps your workspace on your machine.

## Try it

**myArc 1.2** runs on [macOS and Linux](https://myarc.dev/download/), with zero account required and one-click Arc import. See [Known limitations](https://myarc.dev/docs/known-limitations/) for current platform limits and crash-recovery details.

**macOS.** Apple silicon Macs with macOS 15 or later. Liquid Glass needs macOS 26; on macOS 15 the sidebar uses the standard frosted material. Builds are signed and notarized, and they update in place from myArc > Check for Updates. Homebrew also links the `myarc` CLI onto your `PATH`:

```sh
brew install --cask bitbonsai/tap/myarc
```

> Official `brew install --cask myarc` requires 75 GitHub stars. If you'd like plain Homebrew install, a star helps get us there.

**Linux.** x86_64 and ARM64, packaged for Arch and Omarchy (`.pkg.tar.zst`), Debian and Ubuntu (`.deb`), Fedora and openSUSE (`.rpm`), plus a `.tar.xz` for other distros. Linux builds use in-window frosted blur and specular rims across the Command Bar, sidebar popovers, Boost Editor, Feed popover and context menus, follow the desktop's button layout on Wayland, and check or set the default browser through `xdg-settings`. The [download page](https://myarc.dev/download/#linux) has the install command for each, and myArc tells you in the app when a new release is out.

**iPadOS.** [Bonsai Browser for iPadOS](https://myarc.dev/ipad/) is available on Public TestFlight.

What works today:

- Chromium 159 with official PGO/ThinLTO builds, extensions, and built-in ad and tracker blocking (uBlock Origin Lite)
- A sidebar with Favorites, pinned tabs, nested folders, Archive Restore, and temporary tabs, plus animated `View > Browser Layout` switching (left/right sidebar and sidebar/toolbar address bar)
- Spaces with a 2D gradient Theme Picker (angle, opacity, grain, presets, and Omarchy system theme colour on Linux), spread across Profiles that keep logins apart
- Peek, Little Arc, two-tab Split View (side by side or stacked), and Site Controls (Reading Mode, Copy Screenshot, Boost toggles, per-site cache/cookie clear)
- Boosts that restyle any site with your own CSS
- RSS feeds cached locally in SQLite, with Space subscriptions and Live Folders that expand inline to show recent posts and unread dots, even after a restart
- One-click import from Arc (`StorableSidebar.json`), Dia (live profiles and pinned tabs on macOS, bookmarks on Linux), and Chrome/Safari/Firefox, plus `myarc import` CLI and Space export
- The command bar (Cmd+L / Cmd+T) with Actions for Edit Boost, Toggle Boosts, Ad Blocking for This Site, Capture Screenshot, folder expand and collapse, and Clear Archive, plus [custom keyboard shortcuts](https://myarc.dev/docs/shortcuts/) with per-shortcut website priority and two-finger sidebar swipe between Spaces
- Sidebar Mini Player and automatic Picture-in-Picture when switching tabs
- Protected video playback: in-tab FairPlay DRM on macOS (Netflix, Spotify, Disney+), opt-in Widevine DRM on Linux, and native Open in Safari handoff on macOS
- Opt-in CLI (`myarc`) and MCP (`myarc mcp`) browser control in a separate Agent Space, with single-tab Share with Agent, `myarc upload` and `myarc dialog` (MCP `page_upload` and `page_dialog`), and opt-in JS `eval`
- Opt-in browser-wide Direct Sync across all Profiles on macOS and Linux (`Settings > General > Direct Sync`), end-to-end encrypted peer-to-peer sync via iroh (`iroh-docs` and `iroh-blobs`) with Bluetooth-style nearby pairing (6-digit code check, relay fallback past firewalls), 6-character rotating codes, source-of-truth initial sync, and no myArc account
- A native Settings window (Cmd+,) and an animated welcome

## CLI and MCP control

Browser control is off by default (`Settings > Advanced > Agent Control`). Agents run in a separate Agent Space and Profile with their own cookies and logins, and every tool asks for Allow/Stop approval before connecting (or session-only `--myarc-auto-approve-control` for scripts). Right-click any tab outside Agent Space to expose just that one tab via **Share with Agent**, with a 1-click badge to revoke access.

```sh
# Drive a page from the terminal (or run JS in an isolated world when opted in)
myarc open -i https://myarc.dev
myarc click -i @e4
myarc eval "document.title"

# Add the built-in MCP server to Claude Code, Codex, Cursor and Antigravity
myarc mcp install --dry-run
myarc mcp install
```

See [myArc and Agents](https://myarc.dev/docs/agents/) ([CLI reference](https://myarc.dev/docs/cli/), [MCP server](https://myarc.dev/docs/mcp/), [Agent skill](https://myarc.dev/docs/agent-skill/) via `myarc skill`), and the [Glama MCP directory listing](https://glama.ai/mcp/servers/bitbonsai/myarc).

## Where it's going

- Windows support.
- Optional built-in AI, off by default, with a local model, your own API key or a hosted service.

The [roadmap](ROADMAP.md) and [ranked gaps](docs/GAPS.md) track what comes next.

## Build and contribute

myArc is a small patch set over Chromium, with a Rust core for workspace state and commands. The [foundation recipe](browser/README.md) covers the Chromium checkout, the build and release packaging. Work happens in small loops, one Arc screenshot and one task at a time; [the workflow](docs/WORKFLOW.md) explains it. Read [AGENTS.md](AGENTS.md) and [CONTRIBUTING.md](CONTRIBUTING.md) before sending changes.

Checks:

```sh
python3 tools/check_docs.py
cargo fmt --all -- --check
cargo clippy --workspace --all-targets --locked -- -D warnings
cargo test --workspace --locked
python3 tools/export_patches.py --check   # needs the Chromium checkout
```

Day-to-day tasks (run `just` for help):

```sh
just dev                          # open local MyarcRelease build
just sandbox [version]            # open local build (or a past release) in an isolated profile
just last                         # install latest packaged release into /Applications/myArc.app
just prep [version]               # check release readiness and ETA (macOS + bb8 Linux)
just release [mac|linux|both]     # cut a release (env: DRY_RUN=1, SKIP_BUILD=1, NOTARIZE=0)
just site check                   # build myarc.dev and run site, SEO, gallery, and doc checks
just site preview [port]          # build and serve myarc.dev locally (default port 8765)
just site publish                 # verify and publish the site
```

More detail: [release checklist](docs/ALPHA.md), [architecture](docs/ARCHITECTURE.md), [Arc migration](docs/MIGRATION.md), [CLI and MCP control](docs/CONTROL-PROTOCOL.md), the [Claude Code skill](skills/myarc-browser/SKILL.md) for driving myArc through the `myarc` CLI, [AI](docs/AI.md) and the [development log](log/DEVLOG.md).

## License

myArc is licensed under [GPL-3.0](LICENSE). Releases and commits before 29 October 2026 remain available under MIT; the [blog post](https://myarc.dev/blog/gpl/) explains the switch. Chromium and other bundled components keep their own licenses, listed in [ATTRIBUTION.md](ATTRIBUTION.md).

myArc is independent of The Browser Company and Atlassian.
