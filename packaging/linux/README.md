# Linux release packaging

Packages an existing Chromium `out/MyarcLinux` without modifying or building it. The draft in the sibling `linux-packaging` worktree supplied the desktop entry and initial runtime/dependency list. No script here pushes or publishes.

## Build

Needs Linux x86_64, Bash, Python 3.11+, GNU tar/xz/coreutils, binutils (`ar`, `file`), `flock`, ImageMagick (`magick`) and Arch's `makepkg` (for generated `.SRCINFO`). `dpkg-deb` is not needed: the Debian package uses the standard ar/control/data archive layout.

```sh
VERSION=2026.11.30.4 BUILD_DIR=/home/mwolff/myarc-linux/src/out/MyarcLinux CREDITS_FILE=/path/to/generated/credits.html packaging/linux/build.sh
```

Defaults: `TAG=v$VERSION-linux.1`, `FORMATS=tar,deb`, output at `~/.cache/myarc-linux-release/$TAG`. The tarball is always built because it is the canonical AUR source. `OUT`, `CHROMIUM_SRC` and `SOURCE_DATE_EPOCH` can override paths and archive timestamps. Output must be outside the repositories. Missing required runtime files and wrong browser architecture fail the build. Temporary staging is deleted; the input build is read-only. The output directory has a packaging lock.

For **local engineering artifacts only**, use `ALLOW_MISSING_CREDITS=1` instead of `CREDITS_FILE`. Do not distribute those artifacts. The checked-in `PKGBUILD` and generated `.SRCINFO` pin the engineering tarball made on 2026-12-01; regenerate them after any input changes.

Optional AppImage, using a separately obtained and verified upstream [appimagetool](https://github.com/AppImage/appimagetool) executable:

```sh
VERSION=2026.11.30.4 BUILD_DIR=/home/mwolff/myarc-linux/src/out/MyarcLinux CREDITS_FILE=/path/to/generated/credits.html FORMATS=tar,deb,appimage APPIMAGETOOL=/absolute/path/to/appimagetool packaging/linux/build.sh
```

The builder does not download tools. AppImage wraps the same runtime and launcher, not all system libraries. It needs host GTK3/NSS/ALSA/CUPS/Mesa and related libraries, plus FUSE or `--appimage-extract-and-run`. There is no AppImage signature or Linux auto-updater. Test on each target distro before advertising support; Debian t64 dependency transitions and AppArmor user-namespace policies need live verification.

The browser launcher is `/usr/bin/myarc`, with desktop identity and sidebar flags shared by all formats. It forwards arguments unchanged and never adds `--no-sandbox`. There is no setuid sandbox helper: unprivileged user namespaces must work. `MYARC_CLI=/path/to/release/myarc` optionally bundles the separately built CLI/MCP as `/opt/myarc/helpers/myarc`; the browser launcher is not the control CLI. Nothing builds the CLI implicitly.

Artifacts:

- `myArc-VERSION-linux-x86_64.tar.xz`: one relocatable directory; extract and run `./myarc`.
- `myArc-VERSION-linux-amd64.deb`: `/opt/myarc`, `/usr/bin/myarc`, desktop entry and icon. Install on a supported Debian/Ubuntu system with `sudo apt install ./myArc-VERSION-linux-amd64.deb`.
- `myArc-VERSION-linux-x86_64.AppImage`: only when requested.
- `SHA256SUMS`, `aur/PKGBUILD`, `aur/.SRCINFO`, and `linux-release.json` (a site metadata fragment, not publication authorization).

Check without launching a browser:

```sh
python3 packaging/linux/check.py "$HOME/.cache/myarc-linux-release/v2026.11.30.4-linux.1"
```

This checks tarball contents/modes, checksums, regenerated AUR metadata, launcher argument forwarding using a stub, and Debian archive layout. It does not prove browser startup, sandbox operation, AppImage execution or cross-distro dependency coverage.

## Publication gates

Before any public release:

- Confirm publication with the owner. GitHub credentials being available is not permission to publish.
- Supply Chromium's generated third-party credits and resolve the license inventory errors. The bundle includes myArc/Chromium licenses, attribution and the existing dependency inventory, but that inventory alone is not the complete third-party notices.
- Preserve the exact corresponding GPL source, Chromium revision, patches and build arguments for the binary. Choose a committed release revision; do not tag an unrelated `main` commit or claim a label proves binary provenance.
- Run browser/sandbox/extension/CLI smoke checks and install checks on the target distros. Linux ad-blocker bundling and parity are not verified here.
- Rebuild, regenerate checksums and AUR files; never publish the engineering artifacts currently on this machine as final builds.

`tools/package_release.sh` is macOS-only (DMG, signing, notarization and Sparkle); do not use it for Linux. Existing workflows check docs/Rust and update Homebrew on release publication. The Homebrew job now ignores tags containing `-linux.`; merge that guard before publishing a Linux-only release. No automatic AUR push or release upload workflow was added.

## Channels and authentication checked on 2026-12-01

- `gh auth status`: active `bitbonsai` login via keyring, repository admin/write permission, `repo` and `workflow` scopes. Latest public release was `v2026.11.30.5`, with macOS DMG assets only. `v2026.11.30.4-linux.1` does not exist.
- GitHub repository secret names: `HOMEBREW_TAP_DEPLOY_KEY` only. No secret values were read. Linux assets can use the existing GitHub login; no additional service is required.
- Site is GitHub Pages from `gh-pages:/`, at `https://myarc.dev/`; publication is `site/publish.py`. It was not run.
- AUR RPC returned no `myarc-bin` package. Strict SSH authentication stopped before key exchange because there is no trusted AUR host key. A local `~/.ssh/id_ed25519` exists, but no SSH agent was available; AUR account/key registration is unconfirmed. Verify the AUR host fingerprint against Arch's official documentation before trusting it. Register the public key in the intended AUR account; unlock the private key if needed. Then check `ssh -o IdentitiesOnly=yes -i ~/.ssh/id_ed25519 -T aur@aur.archlinux.org`. Never use `StrictHostKeyChecking=no`.
- `makepkg`, `ar` and ImageMagick are installed. `appimagetool`, `dpkg-deb` and `shellcheck` were absent. Tarball and `.deb` generation was exercised; AppImage was not.

## Publish commands (only after approval and gates)

Set these once, using the final build's version and exact committed source revision:

```sh
export VERSION=2026.11.30.4 TAG=v2026.11.30.4-linux.1 OUT="$HOME/.cache/myarc-linux-release/v2026.11.30.4-linux.1" RELEASE_COMMIT=REPLACE_WITH_EXACT_COMMITTED_SOURCE_REVISION
```

Create a private draft first. A repository admin can see it, but AUR cannot download assets from a draft. `--latest=false` keeps Linux from replacing the macOS latest-release channel.

```sh
gh release create "$TAG" "$OUT/myArc-$VERSION-linux-x86_64.tar.xz" "$OUT/myArc-$VERSION-linux-amd64.deb" "$OUT/SHA256SUMS" --repo bitbonsai/myarc --target "$RELEASE_COMMIT" --draft --prerelease --latest=false --title "myArc $VERSION Linux preview" --notes 'Linux x86_64 preview. Requires unprivileged user namespaces; no automatic updates. Verify SHA256SUMS. See packaging/linux/README.md for requirements and limits.'
```

If AppImage was built, add it to the draft:

```sh
gh release upload "$TAG" "$OUT/myArc-$VERSION-linux-x86_64.AppImage" --repo bitbonsai/myarc
```

After explicit approval, publish the prerelease, then verify the public tarball before AUR submission:

```sh
gh release edit "$TAG" --repo bitbonsai/myarc --draft=false --prerelease --latest=false
```

```sh
VERIFY=$(mktemp -d) && gh release download "$TAG" --repo bitbonsai/myarc --pattern "myArc-$VERSION-linux-x86_64.tar.xz" --dir "$VERIFY" && (cd "$VERIFY" && grep 'tar.xz$' "$OUT/SHA256SUMS" | sha256sum -c -)
```

Once AUR SSH works, clone the new package repository and copy **only** the generated submission files:

```sh
git clone ssh://aur@aur.archlinux.org/myarc-bin.git /tmp/myarc-bin-aur && cp "$OUT/aur/PKGBUILD" "$OUT/aur/.SRCINFO" /tmp/myarc-bin-aur/
```

After review, commit and push (this is the actual AUR publication step):

```sh
git -C /tmp/myarc-bin-aur config user.name bitbonsai && git -C /tmp/myarc-bin-aur config user.email 44185+bitbonsai@users.noreply.github.com && git -C /tmp/myarc-bin-aur add PKGBUILD .SRCINFO && git -C /tmp/myarc-bin-aur commit -m "Package myarc-bin $VERSION" && git -C /tmp/myarc-bin-aur push origin HEAD:master
```

Updates use the existing AUR clone after pulling/reviewing it. Never force-push. To regenerate submission files independently:

```sh
python3 packaging/linux/generate-aur.py "$OUT/myArc-$VERSION-linux-x86_64.tar.xz" "$VERSION" "$TAG" "$OUT/aur"
```

## Site

The homepage links `/download/#linux`. The Linux button is enabled, but before publication it points at the Linux release channel and says binaries are not published. It does not invent an asset URL or advertise the AUR command as already usable.

After public download verification, merge the generated `linux` object from `$OUT/linux-release.json` into `site/release.json`. Leave the macOS version, DMG and Sparkle metadata untouched. Set `linux.aur_published` to `true` only after the AUR push is confirmed. `download.py` validates the repository-scoped tarball URL and checksum, displays the Linux asset and hash, and leaves the macOS appcast unchanged. Rebuild and test the site before separately approving `site/publish.py`.
