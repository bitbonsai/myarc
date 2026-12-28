HTML: https://myarc.dev/docs/arc-browser-alternative/

# Arc browser alternative for macOS and Linux

How myArc compares to Arc: Chromium 159 with Spaces, Profiles, Peek, Split View, Little Arc, CSS Boosts, direct Arc import, no account, and native macOS and Linux builds.

myArc is a GPL-3.0 browser built on ungoogled-chromium (Chromium 159\) for people who want Arc's sidebar workflow without an account or a cloud service. It runs natively on Apple silicon Macs and Linux (`x86_64` and `arm64`), and reads your Arc sidebar directly from disk.

myArc is an independent project with no ties to Arc or The Browser Company.

## What carries over from Arc

Spaces and Profiles stay separate, as in Arc. Several Spaces can share one Profile with the same cookies, extensions, and logins, or a Space can use a Profile of its own. [Spaces and Profiles](https://myarc.dev/docs/spaces-and-profiles/) explains how they fit together.

The sidebar uses the same hierarchy: Favorites own the top tile grid for the active Profile, pinned tabs and folders (nested up to 9 levels deep) stay inside each Space as rows below folders, and temporary tabs live under Today until they archive. Favorite tiles show live unread counts or dots, and hovering a live Gmail, Google Calendar, or HEY Favorite opens a local hover preview without OAuth. Each Space keeps its own gradient theme, grain, and icon. Hide the sidebar with Cmd\+S; hovering the left edge of the window peeks it open, and it stays open through menus and drags. Drag several selected sidebar tabs together across Favorites, pinned rows, folders, and Today.

You can change [keyboard shortcuts](https://myarc.dev/docs/shortcuts/) in `Settings > Shortcuts` and choose whether a site or the browser gets priority. Clicking a link inside a pinned tab or Favorite opens a [Peek](https://myarc.dev/docs/peek/) overlay instead of replacing the page. Split View puts two tabs side by side or stacked vertically. Option-click a link to open it in Split View, and Cmd\+Option-click a link or sidebar row to open Little Arc. Little Arc (`Option+Cmd+N` or links opened from other apps) gives you a quick window you can move into a Space or close. `Cmd+T` and `Cmd+L` open the floating Command Bar. Hold Ctrl and press Tab to step through up to five recent tabs in a visual switcher, and toggle the optional top toolbar with Cmd\+Shift\+D.

The sidebar Mini Player controls background audio and video. Automatic Picture-in-Picture keeps a video visible when you switch tabs; turn it off in `Settings > General`.

Boosts let you restyle a site with colors, fonts, element zapping, and custom CSS. Subscribed RSS feeds live in the sidebar as [Live Folders](https://myarc.dev/docs/spaces-and-profiles/#live-folders) that list their latest posts, and the reader opens articles beside the feed list. The RSS viewer menu has Mark all as read, and new posts show an in-page refresh pill. Downloads, Media, Archived Tabs, and Boosts sit together in the Library drawer.

Because myArc compiles Chromium directly, Chrome Web Store extensions (Manifest V3) and native messaging work, including 1Password with Touch ID on macOS.

## What myArc changes

Arc required an account before you could open a tab, kept its source closed, and never shipped on Linux. myArc takes a different path:

- There is no myArc account or server. By default, your workspace lives in a local JSON file next to your Chromium profile, written atomically with a `.bak` backup before each change. You can turn on **Sync with a folder** in `Settings > General > Folder Sync` to share Spaces, tabs and settings between computers through iCloud Drive, Syncthing or any synced folder. On macOS it also syncs Spaces and tabs with the iPadOS companion app (Bonsai Browser, on [Public TestFlight](https://myarc.dev/ipad/)). [Your data](https://myarc.dev/docs/your-data/) lists the paths on disk.
- Ad and tracker blocking is built in and enabled by default, with a per-site switch in the URL pill. See [Ad blocking](https://myarc.dev/docs/ad-blocking/).
- Every release ships a signed, notarized Apple silicon DMG (and a Homebrew cask) alongside Linux `.tar.xz`, `.deb`, `.rpm`, and Arch `.pkg.tar.zst` packages for `x86_64` and `arm64`.
- A bundled `myarc` CLI, local MCP server (`myarc mcp`), and embedded `myarc skill` guide let scripts or AI agents drive the browser inside an isolated Agent Space, or interact with a single tab you explicitly share via **Share with Agent**. Browser control is off by default in `Settings > Advanced > Agent Control`; JavaScript evaluation stays off until you confirm it, and every tool needs explicit approval. See [myArc and Agents](https://myarc.dev/docs/agents/).
- Linux builds use in-window frosted blur and a specular rim on the Command Bar, sidebar popovers, Boost Editor, Feed popover and context menus, follow the desktop's button layout on Wayland, and check or set the default browser through `xdg-settings`.

## Arc and myArc compared

| Feature | Arc | myArc |
| --- | --- | --- |
| Engine | Chromium | ungoogled-chromium (Chromium 159\) |
| License | Proprietary | GPL-3.0 open source |
| Platforms | macOS, Windows | macOS (Apple silicon), Linux (`x86_64`, `arm64`); iPadOS companion app on [Public TestFlight](https://myarc.dev/ipad/); Windows in progress |
| Account required | Yes | No |
| Import | Built in | Arc (`StorableSidebar.json` or Markdown), Dia (live profiles and pinned tabs on macOS, bookmarks on Linux), Chrome, Safari, and Firefox bookmarks |
| Spaces and Profiles | Yes | Yes (kept distinct) |
| Peek, Split View, Little Arc | Yes | Yes (Split View holds up to 2 tabs) |
| Boosts | CSS and JavaScript | CSS only |
| Easels | Yes | No (out of scope) |
| Sync | Arc cloud account | Optional Folder Sync per Profile on macOS and Linux (no myArc account) |
| AI and agents | Built-in cloud AI | Off by default; CLI, MCP, `myarc skill`, Share with Agent, opt-in JS eval |
| Built-in ad blocking | No | Yes, with per-site toggle |

## Moving your Arc setup

On macOS, myArc reads Arc's `StorableSidebar.json` directly without modifying Arc. Before writing anything, it previews the exact count of Profiles, Favorites, Spaces, folders, and pinned tabs it will add. Running the import again later adds only new links without creating duplicates.

myArc also imports from Dia: live profiles and pinned tabs on macOS when Dia is running, or Dia's bookmarks when Dia is closed, and bookmarks on Linux. Chrome, Safari, and Firefox bookmarks, history, and passwords import through Import from Another Browser in `Settings > Advanced`; `myarc import --from bookmarks` imports an HTML bookmarks file.

If you are moving from a Mac to Linux, copy `StorableSidebar.json` or Arc's Markdown export to the Linux machine and import it from Settings or the `myarc import` command. [Import from Arc](https://myarc.dev/docs/import-from-arc/) walks through the steps and CLI options.

## What is missing or different

Several Arc features are absent or intentionally limited in myArc 1.2:

- Windows is in progress and Intel Macs are not supported. The iPadOS companion app (Bonsai Browser) is available now on [Public TestFlight](https://myarc.dev/ipad/).
- On macOS, protected video (Netflix, Spotify Web Player, Disney\+) plays in-tab using macOS WebKit (Apple FairPlay) with an isolated per-Profile WebKit store and a switch in `Settings > General`, with **Open in Safari** as a fallback. On Linux `x86_64`, Widevine is available as an opt-in in `Settings > General`: off by default, it downloads Google's Widevine component and activates after a restart.
- Boosts support CSS only. Easels are out of scope.
- Split View holds two tabs at most and cannot be pinned or placed in a folder, except for an RSS feed paired with an open post.

See [Known limitations](https://myarc.dev/docs/known-limitations/) for the complete list and crash-recovery rules. Report bugs in [#myarc-issues](https://app.slirc.org/#myarc-issues) on Slirc or ask questions in [#myarc-general](https://app.slirc.org/#myarc-general).

To try it, grab the latest build on the [download page](https://myarc.dev/download/) or read [Install myArc](https://myarc.dev/docs/install/).

[Next: iPadOS companion (Bonsai Browser) →](https://myarc.dev/docs/ipad/)
