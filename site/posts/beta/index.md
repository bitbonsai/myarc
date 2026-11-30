---
title: "myArc is in Beta 🎉"
summary: "myArc for Apple silicon Macs moves from alpha to beta. Every required box on the alpha checklist is closed, agents get a Profile of their own, and a security audit ran before the label changed."
date: 2026-11-30
draft: true
---

myArc is now in β (beta) on Apple silicon Macs running macOS 26 or later. It's an open-source browser built on Chromium that works the way Arc does, needs no account and keeps your workspace on your Mac. Check the [download page](https://myarc.dev/download/) and/or on Homebrew, and it arrives as a signed update if you already run the α (alpha).

## Why now

A month ago I wrote an [alpha checklist](https://github.com/bitbonsai/myarc/blob/main/docs/ALPHA.md) instead of picking a date. Each item says what done looks like, and every required one is now closed, with the check script, capture or live run that closed it recorded next to it.

Speed held up too. In the last recorded run, switching Spaces with 1,000 tabs open took 83.1 ms at the 95th percentile.

So beta means two things here. That list is done, and the security audit described below came back with fixes I could ship. It doesn't mean finished, and there's a section on that further down.

## What's in the beta

- Spaces and Profiles stay separate ideas. Several Spaces can share one Profile, and each Profile has its own cookies, history and extensions.
- Split View puts two tabs side by side in one sidebar row. The command bar now has Add Top, Left, Right and Bottom Split, so the new pane opens where you ask. After a restart a directional split still comes back side by side.
- Little Arc opens links from other apps in a small window, and Cmd+O moves the page into a Space. It now stays in front when a link brings myArc forward, where the main window used to cover it.
- Import from Arc is one click. myArc reads Arc's `StorableSidebar.json`, shows a preview of the Profiles, Spaces, folders and pinned tabs it found, and writes nothing until you confirm. Importing twice adds nothing.
- An animated welcome has you try the basics on the real browser.
- uBlock Origin Lite is bundled and on by default. Other extensions install from the Chrome Web Store.
- Private windows keep their workspace in memory, so no title or address from one reaches the workspace file.
- Boosts restyle a site with CSS.
- The RSS reader is built in, with an eye button that lists only unread posts.
- Builds are notarized by Apple. Updates come through Sparkle with an EdDSA signature, and a tampered or older build is refused.

## Agents get their own Profile

The `myarc` CLI and `myarc mcp` let a coding agent drive tabs in an Agent Space. Until now that Space lived inside one of your Profiles. It now lives in a dedicated Chromium Profile, the Agent Profile, with separate cookies, logins, storage and cache.

I checked it with a cookie. With `who=user` set in a user Profile, the same page opened by the agent read "Cookies seen: none". If you want an agent behind a login, you sign in inside the Agent Profile, and that session stays there.

## A security audit before the label

Before calling this a beta I ran a security audit of myArc's own code. It found no Critical issues, 6 High, 8 Medium and 5 Low. The weak spots were where myArc parses things it shouldn't trust, such as feeds, Boost CSS and Arc's sidebar file, and where a check ran only when an operation started.

Build `2026.11.30.1` fixes 18 of the 19:

- Malformed feed dates, JSON escapes and Boost CSS could abort the whole browser instead of failing to parse. A feed you subscribed to could have crashed myArc on every background poll.
- Feed HTML built to make the sanitizer rescan the same bytes over and over now costs linear time, and deeply nested markup can no longer spill out of a post and wrap the reader's own controls.
- A carriage return in Boost CSS got a rule past the sanitizer, which let a Boost load a remote URL the policy forbids.
- Agent control checked that a page was HTTP or HTTPS only when opening or navigating. It now rechecks the live page before every read and action, and again before it answers.
- Stop could miss an agent approved a moment earlier. Admission now rechecks for a revocation, so Stop reaches every client.
- The feed viewer's Content Security Policy was being cleared instead of installed, and another page could forge its subscribe and mark-as-read commands through a URL fragment. The policy is now enforced, and a command needs a per-load token and a real click.
- Little Arc showed a lock and "Connection is secure" on some pages that weren't. The lock now appears only when Chromium reports the connection as secure.
- Keychain migration no longer creates a new encryption key when the old one can't be read, which would have left earlier cookies and passwords locked under a key myArc had stopped looking for.
- Test and capture switches are stripped from release builds. One of them deleted a Space without asking.
- The Arc importer bounds its recursion and memory, so a crafted sidebar file can't overflow the stack or eat gigabytes.
- Crash reports replace your home path with `~`, and the prompt now says that Report sends the summary to GitHub.
- Imported Boosts drop their revision history, and the agent's default screenshots are readable only by your user.

The one still open is a Medium about power loss, and it's in the list below.

## What beta doesn't cover yet

- There are no Intel, Windows or Linux builds.
- VoiceOver hasn't had a proper review.
- The onboarding reveal hasn't been traced frame by frame at 60 Hz.
- Extension testing so far covers Bitwarden from the store and the bundled blocker. A wider compatibility matrix is still to do, and the same goes for MCP clients, where Claude Code is the only outside one that has run the full page journey.
- Two saves in quick succession can leave the backup pointing at data that never reached the disk. A crash or a force quit is covered by tests. A power cut at the wrong moment isn't.

The full ranked list is in [GAPS.md](https://github.com/bitbonsai/myarc/blob/main/docs/GAPS.md).

## Get it and report bugs

The beta is build [`2026.11.30.1`](https://github.com/bitbonsai/myarc/releases/tag/v2026.11.30.1). Download the DMG from the [download page](https://myarc.dev/download/), or install with Homebrew, which also links the `myarc` CLI onto your `PATH`:

```sh
brew install --cask bitbonsai/tap/myarc
```

If you already run myArc, it checks for updates once a day, or pick **myArc → Check for Updates…**.

Bugs go to [GitHub issues](https://github.com/bitbonsai/myarc/issues). After a crash, the next launch offers to open a prefilled issue for you. "Split View feels off" is a fine report.
