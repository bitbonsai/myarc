HTML: https://myarc.dev/download/

# myArc Beta

Arc's workflow on Chromium with ungoogled-chromium privacy patches and Chrome extensions intact.

- No account or sign-in
- Ad blocking on, AI off by default
- Imports your Arc Spaces
- GPL-3.0, data stays on your machine

v2026.12.03.1December 3, 2026

[Download for macOS](https://github.com/bitbonsai/myarc/releases/download/v2026.12.03.1/myArc-2026.12.03.1-arm64.dmg)[Download for Linux](https://myarc.dev/download/#linux)

182.8 MB · Apple silicon · macOS 15\+ · Notarized

Or install with Homebrew

```
brew install --cask bitbonsai/tap/myarc
```

Copy

WindowsSoon

Verify download (SHA-256)

SHA-256

`4ff541d51641bae1b0817a0c2bb34951115af1faa9045b90631461cc61e92a35`

```
shasum -a 256 ~/Downloads/myArc-2026.12.03.1-arm64.dmg
```

Copy

## First launch on macOS

[Install and update guide →](https://myarc.dev/docs/install/)

1. ### Download the DMG

   Apple silicon Mac on macOS 15 or later. Intel Macs will not run it.
2. ### Drag to Applications

   Open the disk image and drop myArc into Applications.
3. ### Open and allow once

   Apple has notarized each build, so macOS asks once. Click Open, then Always Allow if it asks for your login keychain.

## Linux Beta

Arch / Omarchy · Debian / Ubuntu · Fedora / openSUSE · Other distros

x86\_64 (Intel / AMD)ARM64 (aarch64)

Not sure? Run `uname -m` (`x86_64` \= Intel/AMD, `aarch64` \= ARM64).

Jump to:[Arch / Omarchy](https://myarc.dev/download/#linux-arch)[Debian / Ubuntu](https://myarc.dev/download/#linux-deb)[Fedora / openSUSE (.rpm)](https://myarc.dev/download/#linux-rpm)[Other distros (.tar.xz)](https://myarc.dev/download/#linux-tar)

x86\_64 and arm64 (aarch64). Linux beta builds do not auto-update yet, so install each new build by hand. They need system GTK3, NSS and Mesa libraries, and Chromium needs unprivileged user namespaces, so do not disable its sandbox. Linux compatibility and feature parity are still being tested.

### Arch Linux / Omarchy

[Download myarc-bin-2026.12.02-1-x86\_64.pkg.tar.zst](https://github.com/bitbonsai/myarc/releases/download/v2026.12.02-linux.1/myarc-bin-2026.12.02-1-x86_64.pkg.tar.zst), then install it with pacman:

```
sudo pacman -U https://github.com/bitbonsai/myarc/releases/download/v2026.12.02-linux.1/myarc-bin-2026.12.02-1-x86_64.pkg.tar.zst
```

Copy

SHA-256 `bb7076989533e4a02be11d50c081975b07d59076fd8787d26382a0b3b4ece95c`

myarc-bin is not in the AUR yet.

Arch packages are x86\_64 only for now. Use the [ARM64 tarball](https://myarc.dev/download/#linux-tar) below.

### Debian / Ubuntu

[Download myArc-2026.12.02-linux-amd64.deb](https://github.com/bitbonsai/myarc/releases/download/v2026.12.02-linux.1/myArc-2026.12.02-linux-amd64.deb) (x86\_64), then install it from the folder you saved it in:

```
sudo apt install ./myArc-2026.12.02-linux-amd64.deb
```

Copy

SHA-256 `4d8f119721a4708895f2b810c246c30f4fd48a341dd39c05624499ee48659bdb`

[Download myArc-2026.12.02-linux-arm64.deb](https://github.com/bitbonsai/myarc/releases/download/v2026.12.02-linux.1/myArc-2026.12.02-linux-arm64.deb) (ARM64 / aarch64), then install it:

```
sudo apt install ./myArc-2026.12.02-linux-arm64.deb
```

Copy

SHA-256 `bbb850f62f8a75c2fd1bc8c00e67c6f09a7df2f3d7f04aaad8c7f455c99a12d8`

Ubuntu 24.04 and later restrict unprivileged user namespaces, which the Chromium sandbox needs: run `sudo sysctl -w kernel.apparmor_restrict_unprivileged_userns=0` and keep the sandbox on.

### Fedora / openSUSE (.rpm)

[Download myArc-2026.12.02-linux-x86\_64.rpm](https://github.com/bitbonsai/myarc/releases/download/v2026.12.02-linux.1/myArc-2026.12.02-linux-x86_64.rpm) (x86\_64), then install it with dnf or zypper:

```
sudo dnf install ./myArc-2026.12.02-linux-x86_64.rpm
```

Copy

SHA-256 `3238ce0cc4a4a43cee4679728a3494bb01ca378007d338ce8c5228209b95ee96`

[Download myArc-2026.12.02-linux-aarch64.rpm](https://github.com/bitbonsai/myarc/releases/download/v2026.12.02-linux.1/myArc-2026.12.02-linux-aarch64.rpm) (ARM64 / aarch64), then install it:

```
sudo dnf install ./myArc-2026.12.02-linux-aarch64.rpm
```

Copy

SHA-256 `1ec8b9b167eaf8f5dd0e5a73d947d2b496c46eda047cfa30813fb145a2cb55ba`

### Other Linux distros

[Download myArc-2026.12.02-linux-x86\_64.tar.xz](https://github.com/bitbonsai/myarc/releases/download/v2026.12.02-linux.1/myArc-2026.12.02-linux-x86_64.tar.xz) (x86\_64), then extract and run it:

```
tar -xf myArc-2026.12.02-linux-x86_64.tar.xz && ./myArc-2026.12.02-linux-x86_64/myarc
```

Copy

SHA-256 `05936eec43ec75d81d638c680b5e533ec342e9cb273eb214bfabebbd774f34c7`

[Download myArc-2026.12.02-linux-arm64.tar.xz](https://github.com/bitbonsai/myarc/releases/download/v2026.12.02-linux.1/myArc-2026.12.02-linux-arm64.tar.xz) (ARM64 / aarch64), then extract and run it:

```
tar -xf myArc-2026.12.02-linux-arm64.tar.xz && ./myArc-2026.12.02-linux-arm64/myarc
```

Copy

SHA-256 `96ac85da1916c7fa3ee422fb4fae27a6222d8b784095fb1ff262ff5d8a97fa8f`

## Ready to try

[Browse docs →](https://myarc.dev/docs/)

- **Spaces and Profiles.** Glass sidebar, shared Favorites, pinned tabs and folders.
- **Command bar.** Press `⌘L` or `⌘T` to open sites, run actions or switch Spaces.
- **Peek and Split View.** Open a link in a card over the page, or put two tabs side by side.
- **Little Arc.** Links from other apps open in a small window, or press `⌥⌘N` anywhere.
- **Import from Arc.** Bring over Spaces, folders and pinned tabs in Arc's order.
- **Ad blocking and agents.** uBlock Origin Lite built in, plus opt-in CLI and MCP control.

## Keep in mind

[All limitations →](https://myarc.dev/docs/known-limitations/)

- **Chromium 158 dev.** Checks for new beta builds daily, with no separate security patches.
- **Media playback.** No Widevine, so Netflix, Spotify and Disney\+ will not play. H.264 and AAC are included, so most other web video plays.
- **Crashes.** Pins, folders and Spaces survive a force quit. Recent tabs can still be lost.
- **Early guarantees.** Saved-password and credential checks are not verified yet.

- [Feedback and chat](https://app.slirc.org/#myarc-general)

  Read #general on Slirc without an account, and sign in when you want to post.
- [Report a problem](https://github.com/bitbonsai/myarc/issues)

  Include your myArc and OS versions, and leave out private pages.
- [GitHub releases](https://github.com/bitbonsai/myarc/releases/tag/v2026.12.03.1)

  Every published build.
- [Build from source](https://github.com/bitbonsai/myarc/blob/main/browser/README.md)

  Clone [bitbonsai/myarc](https://github.com/bitbonsai/myarc) and compile it yourself.

GPL-3.0 ([LICENSE](https://github.com/bitbonsai/myarc/blob/main/LICENSE)). Bundled components keep their own licenses ([ATTRIBUTION.md](https://github.com/bitbonsai/myarc/blob/main/ATTRIBUTION.md), [dependency inventory](https://github.com/bitbonsai/myarc/blob/main/browser/evidence/dependency-licenses.json)). Independent project, separate from Arc and The Browser Company.
