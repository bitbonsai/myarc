HTML: https://myarc.dev/docs/install/

# Install myArc

What your Mac needs, what macOS asks on first launch, the welcome, and how myArc updates.

myArc 1.0 ships for macOS (Apple silicon DMG or Homebrew) and Linux (`x86_64` and `arm64`) on the [download page](https://myarc.dev/download/).

## What you need

- A Mac with Apple silicon. Intel Macs aren't supported.
- macOS 15 or later. Liquid Glass and continuous window corners need macOS 26; macOS 15 uses the standard sidebar material.

## Install the app

### With Homebrew

```
brew install --cask bitbonsai/tap/myarc
```

Homebrew puts `myArc.app` in Applications and links the `myarc` CLI onto your `PATH`. Updates continue through myArc's built-in updater.

### From the DMG

1. Download the DMG from the download page.
2. Check the file against the SHA-256 checksum listed next to the download button. Run this in Terminal and compare the two values. They must match. If you kept older builds in Downloads, it prints one line per file.

   ```
   shasum -a 256 ~/Downloads/myArc-*.dmg
   ```
3. Open the DMG and drag myArc to Applications.

## Install on Linux

Linux builds ship for `x86_64` and `arm64` on the [download page](https://myarc.dev/download/#linux) in four formats:

- **Arch / Omarchy:** `.pkg.tar.zst` (`sudo pacman -U <url>`)
- **Debian / Ubuntu:** `.deb` (`sudo apt install ./myArc-*.deb`)
- **Fedora / openSUSE:** `.rpm` (`sudo dnf install ./myArc-*.rpm`)
- **Other distros:** `.tar.xz` tarball (extract and run `./myArc-*/myarc`)

Each package puts both `myarc` (the browser) and the `myarc` CLI on your `PATH`, and myArc notifies you in-app when a new release is available.

## First launch

Open myArc from Applications. Each build is signed with an Apple Developer ID and notarized, which means Apple has scanned the build. Gatekeeper, the part of macOS that checks downloaded apps, asks once whether to open an app from the internet. Choose Open.

macOS may then ask for your login password so myArc can read the key that protects its saved data. Choose Always Allow. Builds are signed with the same Developer ID, so later updates stop asking.

## Moving from myArc Nightly

Earlier builds shipped as `myArc Nightly.app` with a separate bundle ID, so they won't auto-update to `myArc.app`. Install `myArc.app` from the DMG once, then remove `myArc Nightly.app` from Applications. On first launch, myArc moves your profile from `~/Library/Application Support/myArc Nightly/` to `~/Library/Application Support/myArc/` and migrates your Keychain encryption key automatically.

## The welcome

The first time myArc opens, a welcome window plays with sound. Choose Import from Arc… to bring your Spaces over, as [Import from Arc](https://myarc.dev/docs/import-from-arc/) describes, or Let's go to begin without an import. Esc closes it too.

Without an import, myArc then seeds a `myArc Basics` folder and opens the quick start page, [myarc.dev/welcome](https://myarc.dev/welcome/), which walks through the basics, with a toast that offers to make myArc your default browser. It does this once, and skips it after an Arc import. To see the welcome again, open Settings, go to More and click Replay next to Welcome.

## 1Password with Touch ID

myArc automatically reads Chrome, Arc and Chromium native messaging manifests on macOS, so the 1Password extension can talk to the 1Password desktop app with no terminal setup. To unlock with Touch ID instead of typing your account password, tell 1Password to trust `myArc.app` once:

1. Open and unlock 1Password on your Mac.
2. Go to Settings \> Browser and click Add Browser.
3. Select `myArc.app` in Applications, then restart myArc.

## Tiling window managers on Linux

Little Arc windows set their own Wayland `app_id` and X11 `WM_CLASS` name (`myarc-little-arc`) so tiling compositors can float them automatically while main myArc windows stay tiled.

For Hyprland:

```
windowrule = float on, match:class ^(myarc-little-arc)$
```

For Sway:

```
for_window [app_id="myarc-little-arc"] floating enable
```

## Update to a newer build

myArc checks myarc.dev once a day for a newer build and asks before it installs one. To check right away, choose myArc \> Check for Updates…. Each build is signed, and myArc refuses an update whose signature doesn't match.

myArc gets no separate security updates between builds, so a Chromium fix reaches you with the next build.

To update by hand:

1. Quit myArc with Cmd\+Q.
2. Download the new DMG and drag myArc to Applications, replacing the old copy.
3. Open it. The new download goes through the first-launch step again.

Your Spaces, tabs and settings live in your user folder, outside the app, so replacing the app keeps them. [Your data](https://myarc.dev/docs/your-data/) shows where.

The [GitHub releases page](https://github.com/bitbonsai/myarc/releases) lists every build.

[Next: Import from Arc →](https://myarc.dev/docs/import-from-arc/)
