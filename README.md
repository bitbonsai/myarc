<p align="center">
  <img src="design/brand/assets/myarc-matte.png" alt="myArc logo" width="160">
</p>

<h1 align="center">myArc, forever yours.</h1>

<p align="center">
  <a href="https://myarc.dev/download/"><b>Download 1.0</b></a> · <a href="https://myarc.dev/screenshots/">Screenshots</a> · <a href="https://myarc.dev/docs/">Docs</a> · <a href="https://myarc.dev">Website</a> · <a href="https://myarc.dev/blog/">Blog</a> · <a href="https://www.reddit.com/r/myArcBrowser/">Reddit</a>
</p>

<p align="center">
  <a href="https://github.com/bitbonsai/myarc/stargazers"><img src="https://img.shields.io/github/stars/bitbonsai/myarc?style=flat&color=034bf4" alt="GitHub stars"></a>
  <a href="https://github.com/bitbonsai/myarc/releases/latest"><img src="https://img.shields.io/github/v/release/bitbonsai/myarc?label=release&color=034bf4" alt="Latest release"></a>
  <a href="https://github.com/bitbonsai/myarc/releases"><img src="https://img.shields.io/github/downloads/bitbonsai/myarc/total?style=flat&color=034bf4" alt="Downloads"></a>
  <img src="https://img.shields.io/badge/Chromium-159-4285F4?logo=googlechrome&logoColor=white" alt="Chromium 159">
  <img src="https://img.shields.io/badge/Rust-core-DEA584?logo=rust&logoColor=black" alt="Rust core">
  <a href="LICENSE"><img src="https://img.shields.io/badge/Open%20Source-GPL--3.0-2ea44f" alt="Open Source GPL-3.0"></a>
</p>

<p align="center">
  <img src="https://img.shields.io/badge/macOS-15%2B%20(arm64)-000000?logo=apple&logoColor=white" alt="macOS 15+ (arm64)">
  <img src="https://img.shields.io/badge/Linux-x64%20%2F%20arm64-FCC624?logo=linux&logoColor=black" alt="Linux x64 and arm64">
  <a href="https://myarc.dev/ipad/"><img src="https://img.shields.io/badge/iPadOS-Public%20TestFlight-5E94FF?style=flat&logo=apple&logoColor=white" alt="iPadOS Public TestFlight"></a>
  <a href="https://github.com/bitbonsai/homebrew-tap"><img src="https://img.shields.io/badge/Homebrew-bitbonsai%2Ftap%2Fmyarc-FBB040?style=flat&logo=homebrew&logoColor=black" alt="Homebrew"></a>
  <a href="https://myarc.dev/docs/agents/"><img src="https://img.shields.io/badge/MCP-CLI%20%26%20Agent%20Control-6E56CF?style=flat" alt="CLI and MCP"></a>
</p>

<p align="center">
  <a href="https://myarc.dev"><img src="https://img.shields.io/badge/Website-myarc.dev-034bf4?style=flat" alt="Website myarc.dev"></a>
  <a href="https://myarc.dev/docs/"><img src="https://img.shields.io/badge/Docs-myarc.dev%2Fdocs-034bf4?style=flat" alt="User docs"></a>
  <a href="https://app.slirc.org/#myarc-general"><img src="design/brand/assets/slirc-badge.svg" alt="Slirc #myarc-general"></a>
  <a href="https://www.reddit.com/r/myArcBrowser/"><img src="https://img.shields.io/badge/Reddit-r%2FmyArcBrowser-FF4500?style=flat&logo=reddit&logoColor=white" alt="r/myArcBrowser on Reddit"></a>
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

**myArc 1.0** runs on [macOS and Linux](https://myarc.dev/download/), with zero account required and one-click Arc import. See [Known limitations](https://myarc.dev/docs/known-limitations/) for current platform limits and crash-recovery details.

**macOS.** Apple silicon Macs with macOS 15 or later. Liquid Glass needs macOS 26; on macOS 15 the sidebar uses the standard frosted material. Builds are signed and notarized, and they update in place from myArc > Check for Updates. Homebrew also links the `myarc` CLI onto your `PATH`:

```sh
brew install --cask bitbonsai/tap/myarc
```

> Official `brew install --cask myarc` requires 75 GitHub stars. If you'd like plain Homebrew install, a star helps get us there.

**Linux.** x86_64 and ARM64, packaged for Arch and Omarchy (`.pkg.tar.zst`), Debian and Ubuntu (`.deb`), Fedora and openSUSE (`.rpm`), plus a `.tar.xz` for other distros. The [download page](https://myarc.dev/download/#linux) has the install command for each, and myArc tells you in the app when a new release is out.

**iPadOS.** [Bonsai Browser for iPadOS](https://myarc.dev/ipad/) is available on Public TestFlight.

What works today:

- Chromium 159 with official PGO/ThinLTO builds, extensions, and built-in ad and tracker blocking (uBlock Origin Lite)
- A sidebar with Favorites, pinned tabs, nested folders, Archive Restore, and temporary tabs, next to a rounded page card you can drag from any tinted border
- Spaces with a 2D gradient Theme Picker (angle, opacity, grain, presets), spread across Profiles that keep logins apart
- Peek, Little Arc, two-tab Split View (side by side or stacked), and Site Controls (Reading Mode, Copy Screenshot, Boost toggles, per-site cache/cookie clear)
- Boosts that restyle any site with your own CSS
- RSS feeds cached locally in SQLite so subscribed feeds open right away, even after a restart
- One-click import from Arc (`StorableSidebar.json`), Dia (live profiles and pinned tabs on macOS, bookmarks on Linux), and Chrome/Safari/Firefox, plus `myarc import` CLI and Space export
- The command bar (Cmd+L / Cmd+T), [custom keyboard shortcuts](https://myarc.dev/docs/shortcuts/) with per-shortcut website priority, and two-finger sidebar swipe between Spaces
- Sidebar Mini Player and automatic Picture-in-Picture when switching tabs
- Opt-in Widevine DRM on Linux and a native Open in Safari handoff on macOS
- Opt-in CLI (`myarc`) and MCP (`myarc mcp`) browser control in a separate Agent Space, with single-tab Share with Agent and opt-in JS `eval`
- Opt-in macOS iCloud Drive Sync per Profile (`Settings > General > iCloud Drive Sync`, 3-way merge, no myArc account)
- A native Settings window (Cmd+,) and an animated welcome

## CLI and MCP control

Browser control is off by default (`Settings > Advanced > Agent Control`). Agents run in a separate Agent Space and Profile with their own cookies and logins, and every tool asks for Allow/Stop approval before connecting (or session-only `--myarc-auto-approve-control` for scripts). Right-click any tab outside Agent Space to expose just that one tab via **Share with Agent**, with a 1-click badge to revoke access.

```sh
# Drive a page from the terminal (or run JS in an isolated world when opted in)
myarc open -i https://myarc.dev
myarc click -i @e4
myarc eval "document.title"

# Add the built-in MCP server to Claude Code (on Linux, `myarc` is already on PATH)
claude mcp add --scope user myarc -- "/Applications/myArc.app/Contents/Helpers/myarc" mcp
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
