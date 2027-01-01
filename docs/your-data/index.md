HTML: https://myarc.dev/docs/your-data/

# Your data

Where myArc keeps your workspace on disk on macOS and Linux, how to back it up, and what it sends over the network. There is no account.

myArc has no account and nothing to sign in to. By default, everything it saves stays on your device. If you want the same Spaces and settings on another computer, turn on [Direct Sync](https://myarc.dev/docs/your-data/#direct-sync).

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

## Direct Sync

Direct Sync keeps all your regular Profiles, Spaces, tabs, and portable settings in sync directly between your macOS and Linux computers using [iroh](https://iroh.computer/) (`iroh-docs`, `iroh-blobs`, and `iroh-gossip`). It is off by default. When it is off, myArc does not start the sync helper (`myarc-sync`) or open any sync sockets. The Agent Profile, Incognito, and Guest windows never sync.

The computer where you start pairing is the **Main** device. Its Spaces replace those on the joining computer, including Today tabs. The joining computer first backs up each Profile's Spaces to `myarc-workspace-v1.json.pre-sync.bak`.

To pair two computers on the same network:

1. Open `Settings > General > Direct Sync` on both computers and turn on **Direct Sync**.
2. On the computer you want as **Main**, find the other computer under **Nearby** and click **Pair**.
3. Both screens show the same 6-digit code (if Settings is closed on the other computer, a toast offers **Review**). Confirm the codes match, then click **Confirm** on the Main computer and **Replace \& Pair** on the joining computer.

To pair computers on different networks, click **With code** on both computers. Read the 6-character rotating code (for example `A7K 9P2`, valid for 2 minutes) from the **Main** computer, enter it on the joining computer, and click **Pair**.

Once paired, Direct Sync shrinks to one row. The badge beside **Sync** counts your other computers, and its color is the sync state:

- Green: synced
- Blue: syncing
- Gray: starting, paired or offline
- Red: needs attention

Click **Sync** above the row to open it. **My Devices** lists every synced computer and labels **Main** and **This device**.

Changes sync two-way over end-to-end encrypted QUIC connections whenever both computers are online (falling back to iroh relays when a firewall or NAT blocks direct UDP), and catch up automatically when an offline computer reconnects. In **My Devices**, click **Sync** to check now, or **Leave** to disconnect a computer from the shared document.

Local sync keys and `iroh-docs` state live in `<UserDataDir>/myarc-iroh-sync/` with mode `0700` and never leave the device. Treat a pairing code like a one-time password: anyone who enters it before it expires or rotates can join your sync document.

Profiles that already had Folder Sync enabled keep syncing until you turn Direct Sync on.

### What syncs

- All regular Profiles, Spaces, Favorites, pinned tabs, folders, drag-reorder positions, and Today tabs
- Custom shortcuts (kept separate per OS), Air Traffic Control rules, site searches, and portable UI switches (Little Arc, Peek, Picture in Picture, toolbar layout, localhost ring, quit warning, sidebar side, Media switch, and feed cookie banners)

These stay on each computer:

- cookies, saved passwords, history and extensions
- blank tabs, such as a New Tab
- window sizes and positions
- the permission for agents to control myArc
- Widevine, WebKit playback and content blocker settings
- device keys and local file paths

### When two computers disagree

Changes to different Spaces, tabs or settings are merged. If two computers change the same item before syncing, one value wins and both converge. Payloads larger than 8 MiB or written by an incompatible schema are rejected so local data stays safe.

## What goes over the network

myArc adds no analytics and no usage tracking. When Direct Sync is on, `myarc-sync` connects directly to your paired devices over end-to-end encrypted QUIC; when direct UDP hole-punching is blocked by strict NAT or firewalls, iroh falls back to relaying encrypted QUIC packets through its relay servers (relays never see decrypted workspace data). myArc also makes two small requests of its own:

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
