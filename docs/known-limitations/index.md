HTML: https://myarc.dev/docs/known-limitations/

# Known limitations

What myArc 1.0 doesn't do yet, how crash recovery works, and where to report a problem.

myArc 1.0 runs on macOS (Apple silicon) and Linux (`x86_64` and `arm64`), built on Chromium 159 (`159.0.8154.58`). Here is what is not supported yet and how recovery works.

## What doesn't work yet

- **Platforms in progress:** Windows and Intel Macs are not supported yet. The iPadOS companion app is in TestFlight review.
- **Split View:** Holds two tabs at most, and a split cannot be pinned or placed in a folder. The one exception is a subscribed RSS feed paired with an open article, which shows as one row in the RSS folder.
- **Peek:** Clicking Split View inside a Peek splits a copy of the pinned page. `Cmd+Z` does not reopen a closed Peek; use `Cmd+Shift+T`.
- **Little Arc:** Little Arc windows do not reopen after a relaunch. Global `Option+Cmd+N` works from other apps while **Links from other apps open in Little Arc** is on in `Settings > Links`, unless another app such as Raycast already claims that shortcut.
- **Arc Markdown export:** Importing from Arc's Markdown export turns Favorites into Space pinned tabs because that file does not distinguish them. Use direct `StorableSidebar.json` import instead. See [Import from Arc](https://myarc.dev/docs/import-from-arc/).
- **Boosts:** Custom CSS only (no JavaScript Boosts). Easels are out of scope.
- **Hardware coverage:** macOS 15 Sequoia fallback material, Reduce Transparency, and some full-screen edge layouts have not been verified on hardware yet.

## Video and media

- **Widevine DRM (Netflix, Spotify Web Player, Disney\+):** Not available on macOS yet because it requires commercial VMP signing. When a page requests Widevine on macOS, myArc offers an **Open in Safari** prompt once per origin per session. On Linux (`x86_64`), Widevine is available as an opt-in in `Settings > General` (off by default; downloads Google's Widevine component and activates after a restart).
- **Standard web video:** H.264 and AAC are included, so most other web video plays normally.
- **Background playback:** The sidebar Mini Player controls audio and video in background tabs. To keep video inside its tab when you switch away, turn off automatic Picture-in-Picture in `Settings > General`.

## After a crash

After a crash, myArc reopens your last session automatically. If the next launch crashes too, it asks before restoring so a broken session cannot trap you in a loop.

Pinned tabs, Favorites, folders, and Spaces are written atomically to `myarc-workspace-v1.json` before the sidebar shows the change, so a force quit right after keeps them. If the workspace file is ever damaged, myArc falls back to its `.bak` copy and leaves the damaged file beside it as `.corrupt`. Disk-full (`ENOSPC`) and schema-upgrade durability are tested; sudden power loss has not been tested yet. Recent temporary tabs and navigation history still follow Chromium's delayed session saves.

If a single tab crashes, reload it with `Cmd+R` (`Ctrl+R` on Linux). The rest of the browser keeps running.

On macOS, the next launch after a crash shows a card asking **"myArc quit unexpectedly. Report it?"**. **Report…** opens a prefilled GitHub issue with your myArc and macOS versions plus the top of the crash log (with machine identifiers stripped). Nothing is sent until you review and submit it.

Crash report uploads are off. Local crash dumps stay on your machine (`~/Library/Application Support/myArc/Crashpad/` on macOS, `${XDG_CONFIG_HOME:-~/.config}/myarc/Crash Reports/` on Linux). They can contain fragments of open pages, so do not attach raw dumps to public issues.

## Troubleshooting

### macOS won't open myArc

Every macOS DMG is signed with an Apple Developer ID and notarized. Follow the first-launch steps in [Install myArc](https://myarc.dev/docs/install/).

### macOS asks for your login password

myArc reads the Chromium encryption key (`myArc Safe Storage`) from your macOS Keychain. Choose **Always Allow** so later updates stop prompting.

### An agent says myArc can't be reached

The `myarc` CLI exits with code `3` when myArc is not running or browser control is off. Start myArc and turn on **Allow agents to control myArc** in `Settings > Advanced > Agent Control`. See [myArc and Agents](https://myarc.dev/docs/agents/).

## Updates and licensing notes

- **Chromium updates:** Upstream Chromium security fixes ship with each new myArc release. On macOS, myArc checks for signed updates daily via Sparkle (`myArc > Check for Updates…`); on Linux, myArc notifies you in-app when a new release is out.
- **RAR downloads:** Safe Browsing skips `.rar` archive scanning because UnRAR's license is incompatible with GPL-3.0.
- **Affiliation:** myArc is an independent open-source project with no ties to Arc, Dia, or The Browser Company.

## Report a problem

Report bugs on **Slirc** in [#myarc-issues](https://app.slirc.org/#myarc-issues) (you can read without an account and sign in to post), or ask questions in [#myarc-general](https://app.slirc.org/#myarc-general). You can also open a bug report on [GitHub](https://github.com/bitbonsai/myarc/issues) or join discussions on [r/myArcBrowser](https://www.reddit.com/r/myArcBrowser/).

Include your myArc version (`myArc > About myArc`), your OS version, and the steps to reproduce the issue. Leave out private URLs and personal data.

[Next: Design system →](https://myarc.dev/docs/design-system/)
