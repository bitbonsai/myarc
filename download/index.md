HTML: https://myarc.dev/download/

Open-source · Chromium 159

# myArc 1.0

Arc's workflow on Chromium with ungoogled-chromium privacy patches and Chrome extensions intact.

- No account or sign-in
- Ad blocking on, AI off by default
- Imports your Arc Spaces
- GPL-3.0, data stays on your machine

[See macOS \& Linux screenshots →](https://myarc.dev/screenshots/) [myArc for iPadOS →](https://myarc.dev/ipad/)

v2026.12.19.21.0

December 19, 2026

[Download for macOS](https://github.com/bitbonsai/myarc/releases/download/v2026.12.19.2/myArc-2026.12.19.2-arm64.dmg)[Download for Linux](https://myarc.dev/download/#linux)

185.3 MB · Apple silicon · macOS 15\+ · Notarized

Or install with Homebrew

```
brew install --cask bitbonsai/tap/myarc
```

Copy

Want plain `brew install --cask myarc`? Official Homebrew Cask requires 75 [GitHub stars](https://github.com/bitbonsai/myarc).

WindowsSoon[iPadOSBeta](https://myarc.dev/ipad/)

Verify download (SHA-256)

SHA-256

`d3ddfcefca23447dbfba1f129a70b8290f93dd0e2c43ddcc885ed47612548f39`

```
shasum -a 256 ~/Downloads/myArc-2026.12.19.2-arm64.dmg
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

## Linux

x86\_64 \& ARM64

Arch / Omarchy · Debian / Ubuntu · Fedora / openSUSE · Other distros

Choose packageHide packages

Jump to[Arch / Omarchy](https://myarc.dev/download/#linux-arch)[Debian / Ubuntu](https://myarc.dev/download/#linux-deb)[Fedora / openSUSE](https://myarc.dev/download/#linux-rpm)[Other distros](https://myarc.dev/download/#linux-tar)

x86\_64ARM64

Pick your distro package below (x86\_64 \& ARM64). myArc notifies you in-app when a new release is available.

### Arch Linux / Omarchy

.pkg.tar.zst

x86\_64[Download myarc-bin-2026.12.19.2-1-x86\_64.pkg.tar.zst](https://github.com/bitbonsai/myarc/releases/download/v2026.12.19.2/myarc-bin-2026.12.19.2-1-x86_64.pkg.tar.zst)

Install directly with pacman:

```
sudo pacman -U https://github.com/bitbonsai/myarc/releases/download/v2026.12.19.2/myarc-bin-2026.12.19.2-1-x86_64.pkg.tar.zst
```

Copy

SHA-256 checksum

SHA-256 `f298926f2aaf193293d307116d1e576f599c4072fe0dfc0af178f39bb8a1fc1b`

ARM64[Download myarc-bin-2026.12.19.2-1-aarch64.pkg.tar.zst](https://github.com/bitbonsai/myarc/releases/download/v2026.12.19.2/myarc-bin-2026.12.19.2-1-aarch64.pkg.tar.zst)

Install directly with pacman:

```
sudo pacman -U https://github.com/bitbonsai/myarc/releases/download/v2026.12.19.2/myarc-bin-2026.12.19.2-1-aarch64.pkg.tar.zst
```

Copy

SHA-256 checksum

SHA-256 `2c4ac283047ce676953b8d0906eff1f8555de16d10345d3929553c3fcb569d22`

### Debian / Ubuntu

.deb

x86\_64[Download myArc-2026.12.19.2-linux-amd64.deb](https://github.com/bitbonsai/myarc/releases/download/v2026.12.19.2/myArc-2026.12.19.2-linux-amd64.deb)

Install from the folder you saved it in:

```
sudo apt install ./myArc-2026.12.19.2-linux-amd64.deb
```

Copy

SHA-256 checksum

SHA-256 `fa8b5b732bb9dddae434d151ff10e6283635acb2f06de731feb65ed2bb2e5777`

ARM64[Download myArc-2026.12.19.2-linux-arm64.deb](https://github.com/bitbonsai/myarc/releases/download/v2026.12.19.2/myArc-2026.12.19.2-linux-arm64.deb)

Install from the folder you saved it in:

```
sudo apt install ./myArc-2026.12.19.2-linux-arm64.deb
```

Copy

SHA-256 checksum

SHA-256 `a71c7883b1cfa3e8ed7d6cf86183406d48340a3610e35216ee6da7302be601e2`

### Fedora / openSUSE

.rpm

x86\_64[Download myArc-2026.12.19.2-linux-x86\_64.rpm](https://github.com/bitbonsai/myarc/releases/download/v2026.12.19.2/myArc-2026.12.19.2-linux-x86_64.rpm)

Install with dnf or zypper:

```
sudo dnf install ./myArc-2026.12.19.2-linux-x86_64.rpm
```

Copy

SHA-256 checksum

SHA-256 `1c2a53b42e451fb3490be177df9729a61e6d59081a4bcd2282e5c2a884b702fd`

ARM64[Download myArc-2026.12.19.2-linux-aarch64.rpm](https://github.com/bitbonsai/myarc/releases/download/v2026.12.19.2/myArc-2026.12.19.2-linux-aarch64.rpm)

Install with dnf or zypper:

```
sudo dnf install ./myArc-2026.12.19.2-linux-aarch64.rpm
```

Copy

SHA-256 checksum

SHA-256 `3802e8633b7370dd0a750668d921c0f00e9c9e7dd2196e461eb1ab8c746d8d07`

### Other Linux distros

.tar.xz

x86\_64[Download myArc-2026.12.19.2-linux-x86\_64.tar.xz](https://github.com/bitbonsai/myarc/releases/download/v2026.12.19.2/myArc-2026.12.19.2-linux-x86_64.tar.xz)

Extract and run:

```
tar -xf myArc-2026.12.19.2-linux-x86_64.tar.xz && ./myArc-2026.12.19.2-linux-x86_64/myarc
```

Copy

SHA-256 checksum

SHA-256 `7684aedee9e853ff0cae3090574ddccb8ac5d8ed6ea9c1e230c24708a437eafd`

ARM64[Download myArc-2026.12.19.2-linux-arm64.tar.xz](https://github.com/bitbonsai/myarc/releases/download/v2026.12.19.2/myArc-2026.12.19.2-linux-arm64.tar.xz)

Extract and run:

```
tar -xf myArc-2026.12.19.2-linux-arm64.tar.xz && ./myArc-2026.12.19.2-linux-arm64/myarc
```

Copy

SHA-256 checksum

SHA-256 `4e3ca51b4b48eaf40f286ed76c1cf6219ff86dcef8ccd87b34ef6a04f077f9a5`

- [Feedback and chat](https://app.slirc.org/#myarc-general)

  Read #general on Slirc without an account, or join [r/myArcBrowser](https://www.reddit.com/r/myArcBrowser/) on Reddit.
- [Report a problem](https://github.com/bitbonsai/myarc/issues)

  Include your myArc and OS versions, and leave out private pages.
- [GitHub releases](https://github.com/bitbonsai/myarc/releases/tag/v2026.12.19.2)

  Every published build.
- [Build from source](https://github.com/bitbonsai/myarc/blob/main/browser/README.md)

  Clone [bitbonsai/myarc](https://github.com/bitbonsai/myarc) and compile it yourself.

GPL-3.0 ([LICENSE](https://github.com/bitbonsai/myarc/blob/main/LICENSE)). Bundled components keep their own licenses ([ATTRIBUTION.md](https://github.com/bitbonsai/myarc/blob/main/ATTRIBUTION.md), [dependency inventory](https://github.com/bitbonsai/myarc/blob/main/browser/evidence/dependency-licenses.json)). Independent project, separate from Arc and The Browser Company.
