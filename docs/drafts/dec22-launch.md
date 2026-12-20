# Dec 22 launch drafts

Context: Arc desktop sunset. Facts only: myArc 1.0 is free, GPL-3.0, built on Chromium 159 with ungoogled-chromium patches, runs on macOS arm64 and Linux x86_64/arm64, imports Arc's StorableSidebar.json directly, needs no account, AI is off by default, includes an RSS reader, CLI/MCP control with Share with Agent, iPadOS TestFlight beta in review. Site: https://myarc.dev

## 1. r/ArcBrowser

**Title:** Leaving Arc desktop? Here is what direct Arc import covers in myArc

I have been building myArc, a free and open source browser (GPL-3.0) built on Chromium 159 with the ungoogled-chromium patches. Arc desktop is being sunset, and the part I cared about keeping was the workspace itself: Spaces, folders, pinned tabs and Favorites.

myArc reads Arc's `StorableSidebar.json` directly from `~/Library/Application Support/Arc/`. You do not need to export or rebuild your sidebar by hand. The import previews what it will add before writing anything, and running it again on the same file adds nothing.

What comes over from the sidebar file:
- Spaces in their Arc order, including folders nested up to 9 levels.
- Pinned tabs inside folders, with their custom names and saved page titles.
- Arc's main profile into the profile you are using, and other Arc profiles mapped to new myArc profiles by name.
- Favorites from Arc's main profile become Favorites in myArc.

What does not come over: passwords, cookies, history, extensions, temporary tabs, archived tabs, themes and Boosts. Links must be http or https. The import writes nothing until you confirm, and `myarc import --undo` restores the pre-import copy if needed.

myArc runs on Apple silicon Macs and on Linux (x86_64 and arm64). It requires no account and sends nothing to a myArc server. AI features are off by default. There is a built-in RSS reader, and optional CLI and MCP browser control that runs in a separate Agent Space, with Share with Agent for granting access to a single tab.

Download and docs are at https://myarc.dev. If you try it and something in your Arc setup does not map cleanly, tell me what the preview showed and I will look at it.

## 2. r/myArcBrowser

**Title:** myArc 1.0 is out on macOS and Linux

myArc 1.0 shipped on December 18. Thanks to everyone who tested builds, filed crash reports and checked imports against real Arc sidebars.

The 1.0 release is available as a free download under GPL-3.0:
- Chromium 159 with the ungoogled-chromium patch set.
- macOS on Apple silicon and Linux on x86_64 and arm64.
- Direct import from Arc's `StorableSidebar.json`, plus Dia and Chrome/Safari/Firefox bookmarks.
- No account and no required hosted service. AI is off by default.
- Built-in RSS reader with feeds cached locally.
- Optional CLI (`myarc`) and MCP server for agent control in a separate Agent Space. Share with Agent exposes one tab and can be revoked from its badge.
- iPadOS companion app is in TestFlight beta review. Windows is still on the roadmap.

Download: https://myarc.dev/download/
Docs: https://myarc.dev/docs/
Source: https://github.com/bitbonsai/myarc

Report bugs or import gaps in this subreddit or on GitHub. Include your OS and the exact step where it broke.

## 3. Show HN

**Title:** Show HN: myArc, an open source Arc-style browser on Chromium 159

**First comment:**

Hi HN. I built myArc, a browser that keeps Arc's sidebar workflow and workspace model on top of Chromium 159 with the ungoogled-chromium patches. It is free, GPL-3.0, and does not require an account.

The short version:
- Spaces, profiles, Favorites, pinned tabs, folders, command bar, Split View, Peek and Little Arc.
- Direct import from Arc's `StorableSidebar.json`, with a preview before anything is written. Re-importing the same file adds nothing.
- Runs on macOS arm64 and Linux x86_64/arm64.
- AI is off by default. There is no myArc cloud service in the default setup.
- Built-in RSS reader stores feeds locally.
- Optional CLI and MCP server control the browser in a separate Agent Space. Share with Agent grants access to a single tab and shows a badge to revoke it.

Some limits up front: no Windows build yet, imports skip Arc passwords, cookies, history, extensions, themes and Boosts, and the iPadOS app is in TestFlight beta review rather than shipped.

Code is at https://github.com/bitbonsai/myarc and downloads are at https://myarc.dev. I am especially interested in reports from people importing a large Arc workspace, and from Linux users across different desktop environments.

## 4. X / Bluesky thread (4 posts)

1/4 Arc desktop is shutting down. I built myArc, a free GPL-3.0 browser on Chromium 159 with the ungoogled-chromium patches. It keeps Spaces, folders, pinned tabs and Favorites, and imports Arc's StorableSidebar.json directly. https://myarc.dev

2/4 myArc 1.0 runs on macOS arm64 and Linux x86_64/arm64. No account required. AI is off by default. The built-in RSS reader keeps feeds cached locally.

3/4 Optional CLI and MCP control drive the browser in a separate Agent Space. Share with Agent grants access to one tab, with a badge to revoke it. iPadOS companion app is in TestFlight beta review.

4/4 Import previews changes before writing and adds nothing on a second run. Arc passwords, cookies, history, extensions, themes and Boosts do not come over. Download and docs: https://myarc.dev
