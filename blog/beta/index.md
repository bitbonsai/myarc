HTML: https://myarc.dev/blog/beta/

[All posts](https://myarc.dev/blog/)

# myArc is in Beta 🎉

November 30, 2026

[Mauricio Wolff](https://github.com/bitbonsai)6 min read

[![myArc with a violet Everyday Space in the sidebar and a top and bottom Split View, myarc.dev above sparkle-project.org, shown as one row in the sidebar](https://myarc.dev/blog/beta/split-view-top-bottom.d254328a4d0b.webp)](https://myarc.dev/blog/beta/split-view-top-bottom.d254328a4d0b.webp)

The beta with a top and bottom split. Both panes share one sidebar row.

**myArc** is now in β (beta) on Apple silicon Macs running macOS 26 or later. It's an open-source browser that works the way Arc does, needs no account and keeps your workspace on your Mac. It's built on Chromium's main branch, with a few patches borrowed from [ungoogled-chromium](https://myarc.dev/blog/ungoogled-chromium/). Get it from the [download page](https://myarc.dev/download/) or Homebrew. If you already run the α (alpha), it arrives as a signed update.

## Why now

A month ago I wrote an [alpha checklist](https://github.com/bitbonsai/myarc/blob/main/docs/ALPHA.md) instead of picking a date. Each item says what done looks like, and every required one is now closed. Its entry records the script, capture or live run that proved it.

Speed held up too. In the last recorded run, switching Spaces with 1,000 tabs open took `83.1 ms` at the 95th percentile.

Beta here means the list is done and the security audit's fixes are in the build. The browser isn't finished, and I list what's missing further down.

## What's in the beta

- Spaces and Profiles stay separate ideas. Several Spaces can share one Profile, and each Profile has its own cookies, history and extensions.
- Split View puts two tabs side by side in one sidebar row. The command bar now has Add Top, Left, Right and Bottom Split, so the new pane opens where you ask. After a restart a directional split still comes back side by side.
- Little Arc opens links from other apps in a small window, and Cmd\+O moves the page into a Space.
- Import from Arc is one click. myArc reads Arc's `StorableSidebar.json`, shows a preview of the Profiles, Spaces, folders and pinned tabs it found, and writes nothing until you confirm. Importing twice adds nothing.
- An animated welcome has you try the basics on the real browser, custom sound and all.
- [uBlock Origin Lite](https://github.com/uBlockOrigin/uBOL-home) is bundled and on by default. Other extensions install from the Chrome Web Store.
- Private windows keep their workspace in memory, so no title or address from one reaches the workspace file.
- Boosts restyle a site with CSS. They don't run JavaScript.
- The RSS reader is built in. It can list only unread posts, and a post opens in a split by default. When a site has a feed, an RSS icon shows in the address bar.
- Builds are notarized by Apple. Updates come through [Sparkle](https://sparkle-project.org/) with an EdDSA signature, and a tampered or older build is refused.

[![The myArc command bar in Actions mode, with a blue Actions pill and "split" typed, listing Add Split View, Add Top Split, Add Left Split, Add Right Split and Add Bottom Split](https://myarc.dev/blog/beta/command-bar-split-actions.613d13c7de29.webp)](https://myarc.dev/blog/beta/command-bar-split-actions.613d13c7de29.webp)

Press Tab in the command bar for Actions mode, type "split" and pick where the new pane goes.

## Agents get their own Profile

The `myarc` CLI and `myarc mcp` let a coding agent drive tabs in a dedicated *Agent Space*. That Space now has a dedicated Agent Profile too, with its own cookies, logins, storage and cache. A Stop button beside its title cuts the agent's access.

[![The Agent Space in myArc with three tabs opened by the myarc CLI. Two enlarged callouts show the Stop button beside the Agent title and the bot icon with a blue dot in the sidebar footer](https://myarc.dev/blog/beta/agent-space-callouts.a894e869a8a7.webp)](https://myarc.dev/blog/beta/agent-space-callouts.a894e869a8a7.webp)

The Agent Space in its own Profile, with three tabs opened by the `myarc` CLI. Stop cuts access, and the footer bot shows an agent is connected.

If the agent needs a site you're signed in to, log in inside the Agent Space and let it work. Watch it there or leave it in the background, and log out when you're done. The `myarc` CLI is modeled after [Vercel's](https://www.skills.sh/vercel-labs/agent-browser/agent-browser) `agent-browser` and follows its day-to-day commands. Claude Code and `pi` have both run the full page journey over MCP against the packaged app, from `tab_open` through `page_wait`, `page_snapshot`, `page_click` and `page_screenshot` to `tab_close`.

## A security audit before the label

Before calling this a beta I ran security audits of myArc's own code, using GPT Sol 6.1 and Kimi 3.1. They found no Critical issues, 6 High, 8 Medium and 5 Low. The weak spots were in two places. One is parsing input myArc shouldn't trust, such as feeds, Boost CSS and Arc's sidebar file. The other is checks that ran only once, when an operation started.

Build `2026.11.30.1` fixes 18 of the 19

- Malformed feed dates, JSON escapes and Boost CSS could abort the whole browser instead of failing to parse. A feed you subscribed to could have crashed myArc on every background poll.
- A feed could make the sanitizer rescan the same bytes over and over. That work is now linear, and deeply nested markup can't spill out of a post and wrap the reader's own controls.
- A carriage return in Boost CSS got a rule past the sanitizer, which let a Boost load a remote URL the policy forbids.
- Agent control checked that a page was HTTP or HTTPS only when opening or navigating. It now rechecks the live page before every read and action, and again before it answers.
- Stop could miss an agent approved a moment earlier. Admission now rechecks for a revocation, so Stop reaches every client.
- The feed viewer's Content Security Policy was being cleared instead of installed, and another page could forge its subscribe and mark-as-read commands through a URL fragment. The policy is now enforced, and a command needs a per-load token and a real click.
- Little Arc showed a lock and "Connection is secure" on some pages that weren't. The lock now appears only when Chromium reports the connection as secure.
- Keychain migration made a new encryption key whenever it couldn't read the old one, even if you had only dismissed the prompt. Earlier cookies and passwords then stayed locked under the old key. It now makes one only when the old key is missing.
- Test and capture switches are stripped from release builds. One of them deleted a Space without asking.
- The Arc importer bounds its recursion and memory, so a crafted sidebar file can't overflow the stack or eat gigabytes.
- Crash reports replace your home path with `~`, and the prompt now says that Report sends the summary to GitHub.
- Imported Boosts drop their revision history, and the agent's default screenshots are readable only by your user.

The one still open is a Medium about power loss. It's the last item in the next list.

## What beta doesn't cover yet

- There are no Intel, Windows or Linux builds yet. Linux is next on the list.
- VoiceOver hasn't had a proper review.
- Two saves in quick succession can leave the backup pointing at data that never reached the disk. A crash or a force quit is covered by tests. A power cut at the wrong moment isn't.

The full ranked list is in [GAPS.md](https://github.com/bitbonsai/myarc/blob/main/docs/GAPS.md).

## Get it and report bugs

The beta is build [`2026.11.30.2`](https://github.com/bitbonsai/myarc/releases/tag/v2026.11.30.2). Download the DMG from the [download page](https://myarc.dev/download/), or install with Homebrew, which also links the `myarc` CLI onto your `PATH`:

```
brew install --cask bitbonsai/tap/myarc
```

If you already run myArc, it checks for updates once a day. To get the beta now, pick **myArc → Check for Updates…**.

Bugs go to [GitHub issues](https://github.com/bitbonsai/myarc/issues). After a crash, the next launch offers to open a prefilled issue for you. "Split View feels off" is a fine report.
