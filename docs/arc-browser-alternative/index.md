HTML: https://myarc.dev/docs/arc-browser-alternative/

# Arc browser alternative for macOS and Linux

How myArc compares to Arc: Chromium 159 with Spaces, Profiles, Peek, Split View, Little Arc, CSS Boosts, direct Arc import, no account, and native macOS and Linux builds.

myArc is a GPL-3.0 browser built on ungoogled-chromium (Chromium 159\) for people who want Arc's sidebar workflow without an account or a cloud service. It runs natively on Apple silicon Macs and Linux (`x86_64` and `arm64`), and reads your Arc sidebar directly from disk.

myArc is an independent project with no ties to Arc or The Browser Company.

## What carries over from Arc

Spaces and Profiles stay separate, as in Arc. Several Spaces can share one Profile with the same cookies, extensions, and logins, or a Space can use a Profile of its own. [Spaces and Profiles](https://myarc.dev/docs/spaces-and-profiles/) explains how they fit together.

The sidebar uses the same hierarchy: Favorites sit across the top for the active Profile, pinned tabs and folders (nested up to 9 levels deep) stay inside each Space, and temporary tabs live under Today until they archive. Each Space keeps its own gradient theme, grain, and icon.

You can change [keyboard shortcuts](https://myarc.dev/docs/shortcuts/) in Settings and choose whether a site or the browser gets priority. Clicking a link inside a pinned tab or Favorite opens a [Peek](https://myarc.dev/docs/peek/) overlay instead of replacing the page. Split View puts two tabs side by side or stacked vertically. Little Arc (`Option+Cmd+N` or links opened from other apps) gives you a quick window you can move into a Space or close. `Cmd+T` and `Cmd+L` open the floating Command Bar.

The sidebar Mini Player controls background audio and video. Automatic Picture-in-Picture keeps a video visible when you switch tabs.

Boosts let you restyle a site with colors, fonts, element zapping, and custom CSS. Subscribed RSS feeds live in the sidebar and open articles beside the feed list. Downloads, Media, Archived Tabs, and Boosts sit together in the Library drawer.

Because myArc compiles Chromium directly, Chrome Web Store extensions (Manifest V3) and native messaging work, including 1Password with Touch ID on macOS.

## What myArc changes

Arc required an account before you could open a tab, kept its source closed, and never shipped on Linux. myArc takes a different path:

- There is no myArc account or server. By default, your workspace lives in a local JSON file next to your Chromium profile, written atomically with a `.bak` backup before each change. On macOS, you can optionally turn on **Sync with iCloud Drive** in Settings \> General to sync Spaces, Favorites, and pinned tabs with the upcoming iPadOS app via your private iCloud Drive. [Your data](https://myarc.dev/docs/your-data/) lists the paths on disk.
- Ad and tracker blocking is built in and enabled by default, with a per-site switch in the URL pill. See [Ad blocking](https://myarc.dev/docs/ad-blocking/).
- Every release ships a signed, notarized Apple silicon DMG (and a Homebrew cask) alongside Linux `.tar.xz`, `.deb`, `.rpm`, and Arch `.pkg.tar.zst` packages for `x86_64` and `arm64`.
- A bundled `myarc` CLI and local MCP server let scripts or AI agents drive the browser inside an isolated Agent Space, or interact with a single tab you explicitly share via **Share with Agent**. Browser control is off by default and needs explicit approval in Settings. See [CLI and MCP](https://myarc.dev/docs/cli-and-mcp/).

## Arc and myArc compared

| Feature | Arc | myArc |
| --- | --- | --- |
| Engine | Chromium | ungoogled-chromium (Chromium 159\) |
| License | Proprietary | GPL-3.0 open source |
| Platforms | macOS, Windows | macOS (Apple silicon), Linux (`x86_64`, `arm64`) |
| Account required | Yes | No |
| Arc sidebar import | — | Direct `StorableSidebar.json` or Markdown export |
| Spaces and Profiles | Yes | Yes (kept distinct) |
| Peek, Split View, Little Arc | Yes | Yes (Split View holds up to 2 tabs) |
| Boosts | CSS and JavaScript | CSS only |
| Easels | Yes | No (out of scope) |
| Sync | Arc cloud account | Optional macOS iCloud Drive Sync (no myArc account) |
| AI features | Built-in cloud AI | Off by default; local CLI and MCP opt-in |
| Built-in ad blocking | No | Yes, with per-site toggle |

## Moving your Arc setup

On macOS, myArc reads Arc's `StorableSidebar.json` directly without modifying Arc. Before writing anything, it previews the exact count of Profiles, Favorites, Spaces, folders, and pinned tabs it will add. Running the import again later adds only new links without creating duplicates.

If you are moving from a Mac to Linux, copy `StorableSidebar.json` or Arc's Markdown export to the Linux machine and import it from Settings or the `myarc import` command. [Import from Arc](https://myarc.dev/docs/import-from-arc/) walks through the steps and CLI options.

## What is missing or different

Several Arc features are absent or intentionally limited in myArc 1.0:

- Windows and iPadOS are in progress (not released yet), and Intel Macs are not supported.
- Widevine DRM is not available on macOS yet because it requires commercial VMP signing. When Netflix, Spotify Web Player, or Disney\+ requests Widevine on macOS, myArc offers a one-click Open in Safari prompt. On Linux `x86_64`, Widevine is available as an opt-in in Settings \> General.
- Boosts support CSS only. Easels are out of scope.
- Split View holds two tabs at most and cannot be pinned or placed in a folder, except for an RSS feed paired with an open post.

See [Known limitations](https://myarc.dev/docs/known-limitations/) for the complete list and crash-recovery rules.

To try it, grab the latest build on the [download page](https://myarc.dev/download/) or read [Install myArc](https://myarc.dev/docs/install/).

[Next: Arc browser alternative for Linux →](https://myarc.dev/docs/arc-alternative-linux/)
