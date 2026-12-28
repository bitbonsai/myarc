HTML: https://myarc.dev/docs/your-data/

# Your data

Where myArc keeps your workspace on disk on macOS and Linux, how to back it up, and what it sends over the network. There is no account.

myArc has no account and nothing to sign in to. By default, everything it saves stays on your device. If you want the same Spaces and settings on another computer, turn on [Folder Sync](https://myarc.dev/docs/your-data/#folder-sync).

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

## Folder Sync

Folder Sync keeps Spaces, tabs and settings the same on several computers by reading and writing files in a folder you choose. It works on macOS and Linux and is off by default. myArc only touches the folder. Moving the files between computers is up to iCloud Drive, Syncthing, Dropbox, Nextcloud or whatever else syncs it.

To turn it on:

1. Open `Settings > General > Folder Sync`.
2. On macOS, skip this step to use `iCloud Drive/myArc`, or click Choose Folder… to pick another. On Linux, click Choose Folder… and pick a folder your sync tool already shares.
3. Turn on **Sync with a folder**. The switch applies to the current Profile, so repeat this in each Profile you want to sync.
4. Do the same on your other computers, with the same folder and the same Profile names.

Profiles are matched by name. A Profile called Work joins the Work Profile already in the folder and merges with it. If there is none, it starts its own. The folder itself is one choice for all Profiles.

myArc syncs when it starts, a few seconds after you change something and when a file in the folder changes. Sync Now does it right away.

### Sync with an iPad

Bonsai Browser on [iPadOS](https://myarc.dev/docs/ipad/) can only read its own iCloud folder, `~/Library/Mobile Documents/iCloud~dev~myarc~browser/`. If that folder already holds synced Profiles, myArc on macOS uses it by default. Otherwise click Choose Folder…, press `Cmd+Shift+G` and paste the path. Settings sync between computers only, not with the iPad.

### What syncs

| File in the folder | Contents |
| --- | --- |
| `settings.json` | Custom shortcuts, Air Traffic Control rules, site searches, and the switches for Little Arc, Peek, Picture in Picture, the toolbar, the localhost ring and the quit warning |
| `profiles/<uuid>/workspace.json` | One Profile's Spaces, Favorites, pinned tabs and Today tabs |
| `profiles/<uuid>/settings.json` | That Profile's sidebar side, Media switch and cookie banner choice for feeds |

These stay on each computer:

- cookies, saved passwords, history and extensions
- window sizes and positions
- the permission for agents to control myArc
- Widevine, WebKit playback and content blocker settings
- the location of the sync folder

macOS and Linux keep separate shortcuts, since their keys differ. An Air Traffic Control rule names its Profile and Space. On a computer without that Space, the rule opens links in your most recent Space.

### When two computers disagree

Changes to different things are merged. If two computers change the same setting before they sync, one value wins and both end up with it. The order of Spaces and tabs in the sidebar doesn't carry over.

If a file in the folder is damaged, too large, a symbolic link or written by a newer version of myArc, syncing stops, the file stays as it is and Settings shows the reason. Your local data keeps working. A missing folder also stops syncing, so an unmounted drive never looks like an empty one.

The files aren't encrypted. Anyone who can read the folder can read your tab addresses and settings.

## What goes over the network

myArc adds no analytics and no usage tracking. Folder Sync sends nothing itself, though the tool that syncs your folder does. myArc makes two kinds of request of its own.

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
