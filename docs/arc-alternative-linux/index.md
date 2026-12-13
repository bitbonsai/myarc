HTML: https://myarc.dev/docs/arc-alternative-linux/

# Arc browser alternative for Linux

Native Chromium 159 browser for Linux (x86\_64 and ARM64) with Arc's vertical sidebar, Spaces, Profiles, Peek, Split View, Little Arc, CSS Boosts, and .deb, .rpm, Arch, and tarball packages.

Arc never shipped on Linux. myArc brings Arc's vertical sidebar, Spaces, and Profiles to Linux as a native Chromium 159 build, packaged for `x86_64` and `arm64` with no Electron wrapper and no account requirement.

## Built for Linux desktops

myArc uses the same Rust workspace core and Chromium 159 browser UI on Linux as on macOS. It renders natively on Wayland and X11 through Chromium Ozone, runs Manifest V3 extensions from the Chrome Web Store, and includes built-in ad blocking and the bundled `myarc` CLI and MCP server.

The sidebar Mini Player controls background playback. You can change [keyboard shortcuts](https://myarc.dev/docs/shortcuts/) in Settings. By default, Alt\+1 selects the first Space and Alt\+Shift\+\= opens Split View.

Linux desktop integration:

- Little Arc windows set their own Wayland `app_id` and X11 `WM_CLASS` (`myarc-little-arc`), so tiling compositors like Hyprland and Sway can float them while main browser windows stay tiled. See [Tiling window managers on Linux](https://myarc.dev/docs/install/#tiling-window-managers-on-linux) for the window rules.
- Release builds store your profile and workspace JSON under `${XDG_CONFIG_HOME:-~/.config}/myarc`. Nothing syncs to a cloud account.
- Widevine DRM is off by default. On Linux `x86_64`, enabling it in Settings \> General downloads Google's Widevine component and activates DRM playback after a restart.

## Linux packages

Every release publishes eight Linux packages across `x86_64` and `arm64`, with SHA-256 checksums on the [download page](https://myarc.dev/download/):

| Format | Distributions | Architectures |
| --- | --- | --- |
| `.deb` | Debian, Ubuntu, Pop!\_OS, Mint | `amd64`, `arm64` |
| `.rpm` | Fedora, openSUSE, RHEL derivatives | `x86_64`, `aarch64` |
| `.pkg.tar.zst` | Arch Linux, EndeavourOS, CachyOS | `x86_64`, `aarch64` |
| `.tar.xz` | Any Linux distribution | `x86_64`, `arm64` |

## Moving from Arc on macOS to Linux

You do not have to rebuild your sidebar by hand when switching from a Mac to Linux. Copy `~/Library/Application Support/Arc/StorableSidebar.json` from your Mac (which keeps your Profiles, Favorites, nested folders, and custom tab titles) or export your Spaces as Markdown from Arc, then import that file in myArc's Settings or through `myarc import`.

[Import from Arc](https://myarc.dev/docs/import-from-arc/) covers the import steps, preview screen, duplicate protection, and `--undo`.

## Linux caveats

- Widevine opt-in is `x86_64` only because Google does not publish a Linux `arm64` Widevine binary.
- Chromium security fixes ship with the next myArc release rather than as separate out-of-band updates.
- As on macOS, Split View holds two tabs and Boosts support CSS only. Easels are out of scope. [Known limitations](https://myarc.dev/docs/known-limitations/) has the full list.

Download the latest Linux build from the [download page](https://myarc.dev/download/), or read [Arc browser alternative for macOS and Linux](https://myarc.dev/docs/arc-browser-alternative/) for the full feature comparison with Arc.

[Next: Spaces and Profiles →](https://myarc.dev/docs/spaces-and-profiles/)
