HTML: https://myarc.dev/docs/your-data/

# Your data

Where myArc keeps your workspace on disk on macOS and Linux, how to back it up, and what it sends over the network. There is no account.

myArc has no account and nothing to sign in to. By default, everything it saves stays on your device. On macOS, you can optionally mirror Spaces, Favorites and pinned tabs to your private iCloud Drive.

## Where it lives

myArc keeps its data in one of these folders:

- macOS: `~/Library/Application Support/myArc/`
- Linux: `${XDG_CONFIG_HOME:-~/.config}/myarc/`

Inside that folder, each Profile has its own directory. The first is called `Default`, later ones `Profile 1`, `Profile 2` and so on. A Profile directory holds Chromium's usual data, such as history, cookies and extensions, plus one myArc file, `myarc-workspace-v1.json`. That file is your workspace, meaning the Spaces of that Profile with their names, icons and colors, your pinned tabs and Favorites, your temporary tabs and Archived Tabs. It's plain JSON you can open in a text editor.

When myArc saves the workspace, it writes a new file and swaps it in, so a save that gets interrupted leaves the previous version in place.

Saved passwords and cookies stay in Chromium's own stores. On macOS, Chromium encrypts them with a key it keeps in your macOS Keychain, under the name myArc Safe Storage.

## Back it up

To back up everything, quit myArc and copy the whole data folder somewhere safe. Quitting first means nothing is halfway through a save while you copy.

To export from myArc, open `Settings > Advanced` and click Export… under Export Data, or type Export in the command bar. Save the file as `.json` to get a myArc Backup with Spaces, folders, pins, Favorites, Boosts, and feeds for every regular Profile, with no cookies, passwords, or history; `myarc import --from backup` can restore it. Save it as `.html` to get a bookmarks file any browser can import, with Favorites in a Favorites folder and one folder per Space that keeps your sidebar folders. With more than one Profile, each Profile gets its own folder, even when you export from a private window.

## iCloud Drive Sync (macOS, opt-in)

Off by default. On macOS, you can turn on **Sync with iCloud Drive** per Profile in `Settings > General > iCloud Drive Sync`. There is no myArc account or server: macOS mirrors `myarc-workspace-v1.json` into your private iCloud container (`~/Library/Mobile Documents/iCloud~dev~myarc~browser/Documents/`) and reconciles edits with a deterministic 3-way merge so you can sync Spaces, Favorites and pinned tabs with the iPadOS companion app, now on [Public TestFlight](https://myarc.dev/ipad/). Cookies, saved passwords, history and extensions never sync.

## What goes over the network

myArc adds no analytics and no usage tracking. Aside from macOS iCloud Drive when you opt into syncing, it makes two kinds of request of its own.

myArc asks myarc.dev once a day whether a newer build is out. When you install one, it downloads from GitHub.

When a pinned tab or Favorite has no icon yet, myArc asks that site for its icon. The request goes only to that site's domain, carries no cookies and never sends the path of the page you saved. No Google icon service or other third party is involved.

Every other request comes from Chromium itself. myArc turns off a few of the ones that go to Google:

- Chromium no longer asks Google's servers for the current time.
- Domain Reliability reports, which Chromium sends Google when a connection to one of its sites fails, are off.
- WebRTC text logs, which video calls can upload for debugging, are off by default.

Crash report uploads are off too. Crash reports stay on your Mac. After a crash, myArc can open a filled-in GitHub issue, which goes out only if you submit it. [Known limitations](https://myarc.dev/docs/known-limitations/) covers both.

## Agent control

Agents and scripts can't touch myArc until you turn on Allow agents to control myArc in `Settings > Advanced > Agent Control`. Until then myArc writes nothing to its control folder. Sharing a single tab with **Share with Agent** is session-only and is never written to disk. [myArc and Agents](https://myarc.dev/docs/agents/) covers how it works.

[Next: Ad blocking →](https://myarc.dev/docs/ad-blocking/)
