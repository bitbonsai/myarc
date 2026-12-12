<p align="center">
  <img src="design/brand/assets/myarc-matte.png" alt="myArc logo" width="160">
</p>

<h1 align="center">myArc, forever yours.</h1>

<p align="center">
  <a href="https://myarc.dev/download/"><b>Download beta</b></a> · <a href="https://myarc.dev">Website</a> · <a href="https://myarc.dev/blog/">Blog</a>
</p>

<p align="center">
  <a href="https://app.slirc.org/#myarc-general"><img src="design/brand/assets/slirc-chat-badge.svg" alt="Chat on Slirc"></a>
</p>

Arc is being [sunsetted](https://arc.net/). myArc is an open-source browser that brings back the way Arc works: the sidebar, Spaces, pinned tabs and the command bar. It runs on Chromium, needs no account and keeps your workspace on your machine.

## Try it

The [beta](https://myarc.dev/download/) runs on macOS and Linux. Recent tabs can still be lost after a crash, and Chromium security fixes wait for the next release. The download page lists every known limitation.

**macOS.** Apple silicon Macs with macOS 15 or later. Liquid Glass needs macOS 26; on macOS 15 the sidebar uses the standard frosted material. Builds are signed and notarized, and they update in place from myArc > Check for Updates. Homebrew also links the `myarc` CLI onto your `PATH`:

```sh
brew install --cask bitbonsai/tap/myarc
```

**Linux.** x86_64 and ARM64, packaged for Arch and Omarchy (`.pkg.tar.zst`), Debian and Ubuntu (`.deb`), Fedora and openSUSE (`.rpm`), plus a `.tar.xz` for other distros. The [download page](https://myarc.dev/download/#linux) has the install command for each, and myArc tells you in the app when a new beta is out.

What works today:

- Chromium extensions, with ad and tracker blocking built in (uBlock Origin Lite)
- A sidebar with Favorites, pinned tabs, nested folders and temporary tabs, next to a rounded page card
- Spaces with their own themes, spread across Profiles that keep logins apart
- Peek, Little Arc and Split View with panes on any side
- Boosts that restyle any site with your own CSS
- RSS feeds that you read in the browser and subscribe to from a Space folder
- One-click import from Arc (`StorableSidebar.json`), and export of any Space to a file
- The command bar (Cmd+L / Cmd+T) and Arc's shortcuts, such as Cmd+S to hide the sidebar and Cmd+Shift+C to copy the address
- Opt-in CLI (`myarc`) and MCP (`myarc mcp`) browser control in a separate Agent Space
- A native Settings window (Cmd+,) and an animated welcome

## Where it's going

- The rest of Arc parity, tracked in [PARITY.md](docs/PARITY.md).
- Linux beta polish, and Windows builds.
- Accessibility and durability checks, and testing against more extensions.
- Optional AI, off by default, with a model on your Mac or your own API key.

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
just sandbox                      # open local build in an isolated "myArc Dev" profile
just last                         # install latest packaged release into /Applications/myArc.app
just prep [version]               # check release readiness and ETA (macOS + bb8 Linux)
just release [mac|linux|both]     # cut a release (env: DRY_RUN=1, SKIP_BUILD=1, NOTARIZE=0)
just site check                   # build myarc.dev and run site, SEO, gallery, and doc checks
just site preview [port]          # build and serve myarc.dev locally (default port 8765)
just site publish                 # publish myarc.dev (and sync mauriciowolff.com if blog changed)
```

More detail: [release checklist](docs/ALPHA.md), [architecture](docs/ARCHITECTURE.md), [Arc migration](docs/MIGRATION.md), [CLI and MCP control](docs/CONTROL-PROTOCOL.md), the [Claude Code skill](skills/myarc-browser/SKILL.md) for driving myArc through the `myarc` CLI, [AI](docs/AI.md) and the [development log](log/DEVLOG.md).

## License

myArc is licensed under [GPL-3.0](LICENSE). Releases and commits before 29 October 2026 remain available under MIT; the [blog post](https://myarc.dev/blog/gpl/) explains the switch. Chromium and other bundled components keep their own licenses, listed in [ATTRIBUTION.md](ATTRIBUTION.md).

myArc is independent of The Browser Company and Atlassian.
