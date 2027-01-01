HTML: https://myarc.dev/changelog/

# Changelog

Release notes for myArc on macOS (Apple silicon) and Linux (x86\_64 \& ARM64). Latest release: v1.2.3.

## Up next Roadmap

[Full roadmap →](https://github.com/bitbonsai/myarc/blob/main/ROADMAP.md)

- **myArc for Windows:** native Chromium 159 desktop build sharing the same Rust workspace core and local JSON format.
- **One-click backup restore:** import `myArc Backup.json` directly from the unified Import Picker to move setups across OSes.
- **Optional built-in AI:** strictly off by default, supporting local models and your own API keys with no silent cloud fallback.

1. ## [v1.2.3](https://myarc.dev/changelog/#v1.2.3)

   January 1, 2027

   [GitHub release →](https://github.com/bitbonsai/myarc/releases/tag/v1.2.3)

   - Fixed Favorites doubling when myArc opened without restoring the last session. Remove copies you already have yourself.
   - Fixed Direct Sync sending changes back and forth while a New Tab was open. Update myArc on every computer you sync.
   - Direct Sync in `Settings > General` is one row after pairing. The badge beside **Sync** counts your other computers: green is synced, red needs attention. Click it for the rest.
   - Removed the Profile Settings shortcut from General. Use the **Profiles** tab.
   - Linux windows are titled myArc, not Chromium, and keep their sidebar while quitting.
2. ## [v1.2.2](https://myarc.dev/changelog/#v1.2.2)

   December 29, 2026

   [GitHub release →](https://github.com/bitbonsai/myarc/releases/tag/v1.2.2)

   - Upgraded Direct Sync to browser-wide multi-Profile sync with Bluetooth-style Nearby pairing (with relay fallback past firewalls), 6-character codes (`A7K 9P2`), source-of-truth initial sync with `.pre-sync.bak` backups, and **Main** / **This device** labels.
   - Synced Favorite, pinned tab, folder, and Space drag-reorders cleanly, and fixed stuck `iroh-docs` retries so live edits arrive in seconds behind firewalls.
   - Added **Check for Updates** in `Settings > General` and fixed Linux onboarding's default-browser prompt on Omarchy/Hyprland.
3. ## [v1.2.0](https://myarc.dev/changelog/#v1.2.0)

   December 28, 2026

   [GitHub release →](https://github.com/bitbonsai/myarc/releases/tag/v1.2.0)

   - Added Direct Sync on macOS and Linux using iroh (`iroh-docs` and `iroh-blobs`): end-to-end encrypted peer-to-peer sync for Spaces, tabs, and settings with a pairing ticket and no account, plus Live Folders for RSS/Atom feeds.
   - Added frosted in-window blur on Linux for the Command Bar, sidebar popovers, Boost Editor, Feed Popover, and context menus, plus smooth sidebar toggle, hover-to-peek, compact floating Settings, and Omarchy support.
   - Restored 20\+ Command Bar Actions, added `myarc dialog` and `myarc upload`, and fixed Linux quit tabs, Boost code crashes, and external links.
4. ## [v1.1.7](https://myarc.dev/changelog/#v1.1.7)

   December 27, 2026

   [GitHub release →](https://github.com/bitbonsai/myarc/releases/tag/v1.1.7)

   - Unified CLI, agent skill, and MCP setup in Welcome (checked by default on **Set up CLI \& MCP**) and `Settings > Advanced > Agent Control`, turning on Agent Control on install.
   - Added `myarc mcp install` / `status` for Claude Code, Codex, Cursor, and Antigravity, plus Codex and Gemini skill linking and a tighter `myarc-browser` skill.
   - Added an in-app toast when an agent tries to connect while Agent Control is off, and locked bundled CLI and skill versions to each release.
5. ## [v1.1.6](https://myarc.dev/changelog/#v1.1.6)

   December 27, 2026

   [GitHub release →](https://github.com/bitbonsai/myarc/releases/tag/v1.1.6)

   - Rebuilt macOS iCloud Drive Sync with one mirror file per Profile and a two-phase merge so edits during sync never drop tabs or mix Profiles.
   - Updated sidebar rows and Media Library thumbnails in place and cached dark-sidebar favicon contrast for snappier everyday use.
   - Linux web app title bars now show the app's theme colour, and unfocused light-app icons stay legible in dark mode on macOS and Linux.
   - Fixed Linux `2026.x` to `1.x` update alerts, AUR `epoch=1`, RPM app icon, \>4 MB XML loads, and crash-safe saves and CLI `import --undo`.
6. ## [v1.1.5](https://myarc.dev/changelog/#v1.1.5)

   December 25, 2026

   [GitHub release →](https://github.com/bitbonsai/myarc/releases/tag/v1.1.5)

   - Followed the Omarchy system theme colour on Linux, and fixed the light-mode sidebar divider and header icon overlap.
   - Dispatched Linux `/usr/bin/myarc` CLI subcommands to `/opt/myarc/helpers/myarc`, and linked `~/.local/bin/myarc` from **Install CLI \& Agent Skill** on Linux.
   - Documented unattended agent launch switches (`--myarc-enable-control`, `--myarc-auto-approve-control`, `--myarc-allow-control-eval`) and Linux CLI paths in `myarc --help`, the `myarc-browser` skill, and docs.
7. ## [v1.1.4](https://myarc.dev/changelog/#v1.1.4)

   December 25, 2026

   [GitHub release →](https://github.com/bitbonsai/myarc/releases/tag/v1.1.4)

   - Animated `View > Browser Layout` switches (`Sidebar on Left` / `Right` and `Address Bar in Sidebar` / `Toolbar`) on macOS and Linux, resizing the page at most once per switch and respecting Reduce Motion.
   - Kept Linux window controls steady during layout switches, cleared them in maximized right-sidebar windows, and preserved all four rounded page-card corners mid-animation.
8. ## [v1.1.3](https://myarc.dev/changelog/#v1.1.3)

   December 24, 2026

   [GitHub release →](https://github.com/bitbonsai/myarc/releases/tag/v1.1.3)

   - Fixed vertical icon alignment inside the top-toolbar address pill so status chips (`File`, `Not Secure`) and nav buttons sit on one shared baseline.
   - Tightened the gap between the macOS traffic lights and the top-toolbar pill when the sidebar is on the right or hidden.
9. ## [v1.1.2](https://myarc.dev/changelog/#v1.1.2)

   December 24, 2026

   [GitHub release →](https://github.com/bitbonsai/myarc/releases/tag/v1.1.2)

   - Restored `Address Bar in Toolbar` (`Cmd+Shift+D` / `Ctrl+Shift+D`) with a card-wide top pill holding navigation, address, Reading Mode, and pinned extensions on one shared midline.
   - Aligned the top toolbar cleanly across Sidebar on Left, Sidebar on Right, hidden sidebar, and narrow windows.
10. ## [v1.1.1](https://myarc.dev/changelog/#v1.1.1)

    December 23, 2026

    [GitHub release →](https://github.com/bitbonsai/myarc/releases/tag/v1.1.1)

    - Centered macOS traffic lights above the page card in Sidebar on Right mode (`17 DIP` top and bottom).
    - Removed the `BETA` badge from the macOS About dialog.
    - Removed the top-toolbar address bar option from `Browser Layout` while its layout and icon alignment are being reworked.
11. ## [v1.1.0](https://myarc.dev/changelog/#v1.1.0)

    December 23, 2026

    [GitHub release →](https://github.com/bitbonsai/myarc/releases/tag/v1.1.0)

    - Added a unified Import from another browser picker in Welcome and `Settings > Advanced` for Arc, Chrome, Safari, Firefox, Brave, Zen, Dia, and HTML bookmarks.
    - Refreshed Welcome onboarding with glass cards for browser import and opt-in 1-click CLI \& MCP install (`I`, `C`, `Enter`).
    - Added `Browser Layout` with `Sidebar on Left` / `Sidebar on Right`, `Close Duplicate Tabs`, and `Close All Today Tabs`.
    - Fixed Share with Agent renderer crashes, stale crash status, Profile refusals, pinned tab sharing, and stuck Favorite notification dots.
12. ## [v1.0.8](https://myarc.dev/changelog/#v1.0.8)

    December 22, 2026

    [GitHub release →](https://github.com/bitbonsai/myarc/releases/tag/v1.0.8)

    - Protected video (Netflix, Spotify Web Player, Disney\+) now plays in-tab on macOS using Apple FairPlay via macOS WebKit, with a per-Profile WebKit store, scoped cookie handoff, and a toggle under `Settings > General`.
    - Background startup and restored tabs stay dormant until clicked, Memory Saver defaults to 30 minutes (keeping agent-shared tabs live), and PartitionAlloc/V8 tuning cuts idle memory and CPU.
    - Added `myarc console`, `myarc network`, `myarc viewport`, `--ephemeral`/`--close` one-shot tabs, and `myarc skill status` to the CLI and MCP server.
13. ## [v1.0.7](https://myarc.dev/changelog/#v1.0.7)

    December 21, 2026

    [GitHub release →](https://github.com/bitbonsai/myarc/releases/tag/v1.0.7)

    - Refined the top-edge page load progress bar with a translucent cyan-blue glow anchored to the left edge and clipped to match the page card's rounded corners.
14. ## [v1.0.6](https://myarc.dev/changelog/#v1.0.6)

    December 21, 2026

    [GitHub release →](https://github.com/bitbonsai/myarc/releases/tag/v1.0.6)

    - Added a 3px animated loading progress bar along the top edge of the active page card so `Cmd+R` and slow-loading pages give immediate visual feedback even when the sidebar is collapsed.
15. ## [v1.0.5](https://myarc.dev/changelog/#v1.0.5)

    December 21, 2026

    [GitHub release →](https://github.com/bitbonsai/myarc/releases/tag/v1.0.5)

    - Added a global search bar (`Cmd+F` / `Ctrl+F`) below the tabs in Settings to jump straight to any setting.
    - `myarc` CLI now launches myArc automatically when closed if Agent Control is enabled.
    - Added a remembered Switch to Agent Space checkbox on the Agent Control prompt, and stopped agent-opened tabs from stealing focus.
    - Windows no longer reopen in Full Screen after a restart; fixed macOS 26 glass sheet corner outlines, a Profiles Settings crash dump, and unreadable iCloud Drive permission errors.
16. ## [v1.0.4](https://myarc.dev/changelog/#v1.0.4)

    December 20, 2026

    [GitHub release →](https://github.com/bitbonsai/myarc/releases/tag/v1.0.4)

    - Preserved Space theme colors, grain, and rounded page card corners around content and in the sidebar during macOS Full Screen (while keeping video fullscreen opaque and edge-to-edge).
17. ## [v1.0.3](https://myarc.dev/changelog/#v1.0.3)

    December 20, 2026

    [GitHub release →](https://github.com/bitbonsai/myarc/releases/tag/v1.0.3)

    - Capture now opens an interactive Region Selection overlay with a floating Visible Page, Full Page, and Cancel toolbar.
    - Switching Profiles while in macOS Full Screen now transitions directly to the target Profile's full-screen window (#20).
    - Drag Profile icons horizontally in the sidebar footer to reorder them across windows and restarts (#21).
    - Added `node.move`, `tab.pin`, `tab.archive`, `tab.restore`, and `workspace.export` to the CLI and MCP control protocol.
    - Switched releases to SemVer (`v1.0.3`) with monotonic Sparkle build numbers and Linux package epochs.
18. ## [v2026.12.19.2](https://myarc.dev/changelog/#v2026.12.19.2)

    December 19, 2026

    [GitHub release →](https://github.com/bitbonsai/myarc/releases/tag/v2026.12.19.2)

    - Added a 1-click CLI \& Agent Skill Install button under `Settings > Advanced > Agent Control` that links `~/.local/bin/myarc` and installs the `myarc-browser` skill for Claude Code, Codex, Antigravity, and Pi.
    - Installed agent skills now refresh automatically in the background after myArc updates when Agent Control is enabled.
19. ## [v2026.12.19.1](https://myarc.dev/changelog/#v2026.12.19.1)

    December 19, 2026

    [GitHub release →](https://github.com/bitbonsai/myarc/releases/tag/v2026.12.19.1)

    - Added `myarc skill install` (and `--dir <path>`) to write the embedded `myarc-browser` skill to `~/.agents/skills/myarc-browser/SKILL.md` and link `~/.claude/skills/myarc-browser` automatically.
    - Updated the embedded `myarc-browser` skill to cover single-tab Share with Agent (`myarc tabs` and `myarc use <id>`), opt-in `myarc eval`, and no-`sudo` `~/.local/bin/myarc` setup.
20. ## [v2026.12.19](https://myarc.dev/changelog/#v2026.12.19)

    December 19, 2026

    [GitHub release →](https://github.com/bitbonsai/myarc/releases/tag/v2026.12.19)

    - Super Copy strips tracking query parameters (`utm_*`, `fbclid`, `gclid`, `si`, and similar click IDs) whenever you copy a link via `Cmd+Shift+C`, the URL pill, multi-select Copy Links, or Little Arc.
    - Click Tidy beside Clear on the Today divider to group matching Today tabs into top-level folders locally without AI.
    - Library \> Media is enabled by default so macOS screenshots and Desktop media appear immediately.
    - `Cmd+Z` (`Ctrl+Z` on Linux) reopens a recently closed Peek card.
21. ## [v2026.12.18](https://myarc.dev/changelog/#v2026.12.18)

    December 18, 2026

    [GitHub release →](https://github.com/bitbonsai/myarc/releases/tag/v2026.12.18)

    - myArc 1.0 on macOS (Apple silicon) and Linux (x86\_64 and ARM64).
    - Share a single tab with an agent from the sidebar menu (Share with Agent), with a 1-click bot icon badge to revoke access immediately.
    - Opt-in JavaScript evaluation (`myarc eval` and MCP `page_eval`) and session-only auto-approve (`--myarc-auto-approve-control`) under Settings \> Advanced \> Agent Control, gated by a typed `I understand` confirmation.
    - Opt-in macOS iCloud Drive Sync per Profile (Settings \> General \> iCloud Drive Sync) with 3-way merge for the upcoming iPadOS companion app, with no myArc account or server.
22. ## [v2026.12.16](https://myarc.dev/changelog/#v2026.12.16)

    December 16, 2026

    [GitHub release →](https://github.com/bitbonsai/myarc/releases/tag/v2026.12.16)

    - Collapsed sidebar peeks open on left-edge hover and stays open through menus and drags.
    - Favorites own the top tile grid; Space pins sit as rows below folders (legacy pins migrate once).
    - Favorite tiles show live unread counts or dots (per-tile toggle), keep badges in threads, wake one by one, and dot on Web Notifications.
    - Local hover previews (no OAuth) for Gmail (scrollable, Reply, Delete), Google Calendar, and HEY.
    - Added Mark all as read to the RSS viewer menu, red trash icons on destructive items, and fixed Little Arc activation on macOS.
23. ## [v2026.12.15](https://myarc.dev/changelog/#v2026.12.15)

    December 15, 2026

    [GitHub release →](https://github.com/bitbonsai/myarc/releases/tag/v2026.12.15)

    - Visual Ctrl\+Tab switcher showing up to five recent tabs while Ctrl is held.
    - Optional top toolbar toggled via Cmd\+Shift\+D (Ctrl\+Shift\+D on Linux), View \> Show Toolbar, or Command Bar Actions.
    - Option-clicking (Alt-clicking) a link opens Split View; Cmd\+Option-clicking a link or sidebar row opens Little Arc.
    - Drag multi-selected sidebar tabs together across Favorites, Pinned, folders, and Today.
    - Concentric macOS corner radii (#17), fixed loading globe inset, and animated RSS refresh pill.
24. ## [v2026.12.14](https://myarc.dev/changelog/#v2026.12.14)

    December 14, 2026

    [GitHub release →](https://github.com/bitbonsai/myarc/releases/tag/v2026.12.14)

    - Fixed a Linux crash when closing a second tab while the Undo toast is open (#18).
    - RSS feeds stop flashing on unchanged refreshes and show an in-page refresh pill when new posts arrive.
    - Video Picture-in-Picture windows get rounded corners with a subtle rim.
    - Settings \> Shortcuts adds arrow-key navigation, Enter to record, and a warning for macOS-reserved shortcuts.
    - Library \> Downloads shows file icons, relative timestamps, and host search; Archived Tabs searches by Space name.
    - Split and Feed menus match the rest of the app (#16).
25. ## [v2026.12.13.1](https://myarc.dev/changelog/#v2026.12.13.1)

    December 13, 2026

    [GitHub release →](https://github.com/bitbonsai/myarc/releases/tag/v2026.12.13.1)

    - Settings \> Shortcuts renders each binding as sculpted mechanical keycaps with proportional widths for wide keys (Shift, Command, Control, Tab, Caps Lock, Enter, Space).
    - Unbound or unselected actions show blank recessed keycaps.
26. ## [v2026.12.13](https://myarc.dev/changelog/#v2026.12.13)

    December 13, 2026

    [GitHub release →](https://github.com/bitbonsai/myarc/releases/tag/v2026.12.13)

    - Added the sidebar Mini Player for background audio and video, automatic Picture-in-Picture on tab switch (toggle in Settings \> General), and speaker indicators on playing tabs.
    - Fixed Space themes and light mode behind the Linux sidebar.
    - Limited the Tab closed Undo toast to closing the last live tab in a Space, and added breathing room below Space title popovers.
27. ## [v2026.12.12](https://myarc.dev/changelog/#v2026.12.12)

    December 12, 2026

    [GitHub release →](https://github.com/bitbonsai/myarc/releases/tag/v2026.12.12)

    - Closing a tab or split pane shows a 5-second Undo toast with Cmd\+Z (Ctrl\+Z on Linux) restore back to the same side.
    - Fixed multi-Profile windows stacking after a crash relaunch and kept Space colors active during Battery Saver and screen sharing.
    - Space Theme Picker adds double-click to add, Delete to remove, Reverse, and Reset to default.
    - Linux release builds now store profiles in `~/.config/myarc` (move `~/.config/chromium` to keep an existing profile).
28. ## [v2026.12.11.2](https://myarc.dev/changelog/#v2026.12.11.2)

    December 11, 2026

    [GitHub release →](https://github.com/bitbonsai/myarc/releases/tag/v2026.12.11.2)

    - Import from Dia on macOS now brings over your profiles and pinned tabs (with a Bookmarks Only option when Dia is closed).
    - Opening a link from another app or the terminal shows the tab right away instead of hiding it behind a blank canvas.
29. ## [v2026.12.11.1](https://myarc.dev/changelog/#v2026.12.11.1)

    December 11, 2026

    [GitHub release →](https://github.com/bitbonsai/myarc/releases/tag/v2026.12.11.1)

    - Faster Apple Silicon builds and smoother sidebar updates when switching tabs or loading pages.
    - RSS feeds stay cached across restarts so they open right away.
    - Drag the window from any of the tinted borders around the page.
30. ## [v2026.12.11](https://myarc.dev/changelog/#v2026.12.11)

    December 11, 2026

    [GitHub release →](https://github.com/bitbonsai/myarc/releases/tag/v2026.12.11)

    - Fixed Chromium 159 modal dialog crashes.
    - Official Chromium optimizations cut page render, startup, and large-workspace latency by up to 54%.
    - RSS subscriptions open right away from cache, and loading tabs show a spinner in the sidebar.
31. ## [v2026.12.10.3](https://myarc.dev/changelog/#v2026.12.10.3)

    December 10, 2026

    [GitHub release →](https://github.com/bitbonsai/myarc/releases/tag/v2026.12.10.3)

    - Fixed a Little Arc crash on Chromium 159 when an external link arrives while several Profiles are open.
    - Restore pages after a crash no longer hangs on its shimmer and shows a centered frosted dialog.
    - Space Theme Picker keeps its gradient angle when reopened, keeps its pad spatial, and adds an inline rainbow-wheel Hue toggle and borderless grain pill.
32. ## [v2026.12.10.2](https://myarc.dev/changelog/#v2026.12.10.2)

    December 10, 2026

    [GitHub release →](https://github.com/bitbonsai/myarc/releases/tag/v2026.12.10.2)

    - Space Theme Picker separates gradient angle from dot positions with a new Angle control (45-degree clicks or 0–359-degree drag) and a circular Swap button.
    - The color pad no longer shows a mouse-click focus ring.
    - macOS glass popovers clip their backing layers, removing the square corner outline.
33. ## [v2026.12.10.1](https://myarc.dev/changelog/#v2026.12.10.1)

    December 10, 2026

    [GitHub release →](https://github.com/bitbonsai/myarc/releases/tag/v2026.12.10.1)

    - Upgraded to Chromium 159.0.8154.58.
    - Added a Dia bookmarks importer via `myarc import --from dia`, the welcome screen, or Settings.
    - Reworked the welcome screen with Import from Arc \[A\], Import from Dia \[D\], and a ghost Let's go \[↩\], fixing reopen overlap and Linux / Reduce Motion sizing (#12, #13).
34. ## [v2026.12.10](https://myarc.dev/changelog/#v2026.12.10)

    December 10, 2026

    [GitHub release →](https://github.com/bitbonsai/myarc/releases/tag/v2026.12.10)

    - Added `myarc import` for Arc exports, HTML bookmarks, and myArc backups, each with dry run and undo.
    - Linux plays DRM video with opt-in Widevine; macOS offers a native Open in Safari dialog when a site needs DRM.
    - Site Controls adds Copy Screenshot with a confirmation toast, the extension install dialog is polished, and Archive Restore works again.
35. ## [v2026.12.09.3](https://myarc.dev/changelog/#v2026.12.09.3)

    December 9, 2026

    [GitHub release →](https://github.com/bitbonsai/myarc/releases/tag/v2026.12.09.3)

    - Space Theme Picker adds a 2D dotted color pad with draggable 2-color gradients, 9 presets, an Opacity slider, and a tactile Grain dial with a live noise pill.
    - Unthemed Agent Spaces use a distinct neutral gray, and custom dialogs show translucent ESC and Return keycaps.
    - Site Controls adds inline Boost toggles plus per-site Clear Cache and Clear Cookies; the Tabs menu adds Reset all tabs in this Space and Reveal Tab in Sidebar.
36. ## [v2026.12.09.2](https://myarc.dev/changelog/#v2026.12.09.2)

    December 9, 2026

    [GitHub release →](https://github.com/bitbonsai/myarc/releases/tag/v2026.12.09.2)

    - Fixed macOS Secure Keyboard Entry staying active after leaving a password field (which blocked AeroSpace and other global shortcuts) and made the Agent Space Stop label crisp white.
    - Hardened browser control, persistence, and imports: fixed batch timeout and Little Arc promotion lifetimes, bound approval prompts to prompt IDs, sandboxed Feed Viewer, kept feed stores under 4 MiB with path case, preserved custom Pin names across Profile moves, kept Arc Favorites folders, and aligned CLI flags.
37. ## [v2026.12.09.1](https://myarc.dev/changelog/#v2026.12.09.1)

    December 9, 2026

    [GitHub release →](https://github.com/bitbonsai/myarc/releases/tag/v2026.12.09.1)

    - Faster background agent control: instant background fills (keeping typed input when frontmost or on rich editors), `-q` skips intermediate outlines, `myarc batch` runs up to 16 actions in one call, and IPC wakes immediately with 0% idle CPU.
    - Approval dialog centers with a robot icon and brings myArc forward, Agent Space has a red Stop button, and open Little Arcs appear in a sidebar group at 960×600.
38. ## [v2026.12.09](https://myarc.dev/changelog/#v2026.12.09)

    December 9, 2026

    [GitHub release →](https://github.com/bitbonsai/myarc/releases/tag/v2026.12.09)

    - Sidebar Move to menu lists Spaces from other Profiles, opening the URL in the target Profile before removing the source tab.
    - Browser control adds `myarc text` for full pages without truncation, `-o` and MCP `output_path` with safe JSON key summaries, `MYARC_MAX_INLINE_BYTES` scratchpad spooling, `myarc show` for the Agent Space, and `--state-file` / `MYARC_CLI_STATE_PATH` for read-only sandboxes.
39. ## [v2026.12.08](https://myarc.dev/changelog/#v2026.12.08)

    December 8, 2026

    [GitHub release →](https://github.com/bitbonsai/myarc/releases/tag/v2026.12.08)

    - Profile switches are instant with a smooth Space-color fade (no grey blink) and follow swipe and natural scrolling.
    - Quitting asks in a myArc dialog with Don't ask again, and hidden windows close quietly.
    - Errors show as plain-worded toasts, the sidebar draws loading rows and Retry cards, and hovering a closed folder lists its links.
    - Profile window groups survive relaunch, and closing a tab open in another window closes it there.
40. ## [v2026.12.07.10](https://myarc.dev/changelog/#v2026.12.07.10)

    December 7, 2026

    [GitHub release →](https://github.com/bitbonsai/myarc/releases/tag/v2026.12.07.10)

    - Feed view Show more appears only under posts that are actually cut off, hiding the button on short items.
41. ## [v2026.12.07.9](https://myarc.dev/changelog/#v2026.12.07.9)

    December 7, 2026

    [GitHub release →](https://github.com/bitbonsai/myarc/releases/tag/v2026.12.07.9)

    - The port chip on a local page stays put on hover (with action icons to its left) so you can click it to toggle the outline around the page.
42. ## [v2026.12.07.8](https://myarc.dev/changelog/#v2026.12.07.8)

    December 7, 2026

    [GitHub release →](https://github.com/bitbonsai/myarc/releases/tag/v2026.12.07.8)

    - Fixed a Command Bar that showed a caret but ignored typing after switching to a Space in another Profile; swapped-out windows now close their bar so the active window gets the keyboard.
43. ## [v2026.12.07.7](https://myarc.dev/changelog/#v2026.12.07.7)

    December 7, 2026

    [GitHub release →](https://github.com/bitbonsai/myarc/releases/tag/v2026.12.07.7)

    - Agent windows opened through the CLI or MCP no longer show the welcome; an unfinished welcome waits for your own window.
44. ## [v2026.12.07.6](https://myarc.dev/changelog/#v2026.12.07.6)

    December 7, 2026

    [GitHub release →](https://github.com/bitbonsai/myarc/releases/tag/v2026.12.07.6)

    - Closed folders now show only the link you are reading, instead of background open links.
    - Moved Mark as Read and Unsubscribe to the top of the feed row menu, and removed the click focus ring in the feed view.
45. ## [v2026.12.07.5](https://myarc.dev/changelog/#v2026.12.07.5)

    December 7, 2026

    [GitHub release →](https://github.com/bitbonsai/myarc/releases/tag/v2026.12.07.5)

    - Local development pages use an amber marker with a thinner outline toggled by the port chip.
    - Feed headers fade smoothly without color banding.
    - Linux windows follow Space themes and light/dark mode, and the Little Arc address field reaches the left edge.
46. ## [v2026.12.07.4](https://myarc.dev/changelog/#v2026.12.07.4)

    December 7, 2026

    [GitHub release →](https://github.com/bitbonsai/myarc/releases/tag/v2026.12.07.4)

    - Dragging several selected tabs onto a folder now moves all of them.
    - Collapsed folders keep showing every open link inside them.
    - Settings \> Shortcuts draws each key of a shortcut as its own keycap.
47. ## [v2026.12.07.3](https://myarc.dev/changelog/#v2026.12.07.3)

    December 7, 2026

    [GitHub release →](https://github.com/bitbonsai/myarc/releases/tag/v2026.12.07.3)

    - Polished the Little Arc header on macOS 26 so the `⌘O` keycap and Space chip nest concentrically with the window corner.
48. ## [v2026.12.07.2](https://myarc.dev/changelog/#v2026.12.07.2)

    December 7, 2026

    [GitHub release →](https://github.com/bitbonsai/myarc/releases/tag/v2026.12.07.2)

    - Disabled fullscreen and zoom buttons on Little Arc so AeroSpace reliably floats it on macOS.
    - Aligned the Little Arc Open in button, address pill, and page card with the macOS 26 window corner curve.
49. ## [v2026.12.07.1](https://myarc.dev/changelog/#v2026.12.07.1)

    December 7, 2026

    [GitHub release →](https://github.com/bitbonsai/myarc/releases/tag/v2026.12.07.1)

    - Little Arc floats in tiling window managers: fullscreen is removed on macOS (video still goes fullscreen), and Linux sets the `myarc-little-arc` app ID for Hyprland and Sway rules.
50. ## [v2026.12.07](https://myarc.dev/changelog/#v2026.12.07)

    December 7, 2026

    [GitHub release →](https://github.com/bitbonsai/myarc/releases/tag/v2026.12.07)

    - Settings → Shortcuts adds per-shortcut Prefer Websites or Prefer myArc priority (double-press still runs myArc; Quit always stays with myArc).
    - Two-finger horizontal swipe over the sidebar switches Spaces, including across Profiles.
51. ## [v2026.12.06.1](https://myarc.dev/changelog/#v2026.12.06.1)

    December 6, 2026

    [GitHub release →](https://github.com/bitbonsai/myarc/releases/tag/v2026.12.06.1)

    - Silently ignores retired Privacy Sandbox directives in `Permissions-Policy` headers (`attribution-reporting`, `private-aggregation`, `join-ad-interest-group`, `run-ad-auction`) so the console stays clean.
52. ## [v2026.12.05.2](https://myarc.dev/changelog/#v2026.12.05.2)

    December 5, 2026

    [GitHub release →](https://github.com/bitbonsai/myarc/releases/tag/v2026.12.05.2)

    - Settings → Advanced adds Import from Another Browser (Chrome, Safari, Firefox) below Import from Arc, plus a bottom scroll fade for overflowing sections.
53. ## [v2026.12.05.1](https://myarc.dev/changelog/#v2026.12.05.1)

    December 5, 2026

    [GitHub release →](https://github.com/bitbonsai/myarc/releases/tag/v2026.12.05.1)

    - Added bookmarklet support: pin `javascript:` links in the sidebar, click to run on the active tab, and import them from Arc.
    - Open RSS feeds reload automatically when a background poll finds new posts.
54. ## [v2026.12.05](https://myarc.dev/changelog/#v2026.12.05)

    December 5, 2026

    [GitHub release →](https://github.com/bitbonsai/myarc/releases/tag/v2026.12.05)

    - Settings adds Shortcuts customization, Profiles controls, Links with Air Traffic Control and Little Arc idle archiving, Site Search shortcuts, automatic-update toggle in General, and Boosts toggle plus full backup Export Data in Advanced.
    - Command Bar adds Site Search shortcuts, softer per-site glow, and borderless frosted glass with native Liquid Glass on macOS 26\.
55. ## [v2026.12.04](https://myarc.dev/changelog/#v2026.12.04)

    December 4, 2026

    [GitHub release →](https://github.com/bitbonsai/myarc/releases/tag/v2026.12.04)

    - Unified button and switch styling across myArc windows with bright labels when unfocused, plus a green check in Settings when myArc is your default browser.
    - Added Linux ARM64 packages (`.tar.xz`, `.deb`, `.rpm`, Arch) alongside x86\_64.
56. ## [v2026.12.03.1](https://myarc.dev/changelog/#v2026.12.03.1)

    December 3, 2026

    [GitHub release →](https://github.com/bitbonsai/myarc/releases/tag/v2026.12.03.1)

    - Fixed a crash when opening a split pane menu or Site Controls More menu a second time.
    - Split pane menu shows Arc-style icons and lists Add Right Split and Add Left Split (disabled until multi-pane splits land).
57. ## [v2026.12.03](https://myarc.dev/changelog/#v2026.12.03)

    December 3, 2026

    [GitHub release →](https://github.com/bitbonsai/myarc/releases/tag/v2026.12.03)

    - Fixed a crash when a toast finishes fading out.
    - Closing any tab (including Favorites with Cmd\+W) returns to your previous tab instead of jumping to the first Pin.
    - Added New Folder to Move to, Remove from Folder on multi-select, auto-open when filing into a closed folder, and CLI/MCP folder commands.
58. ## [v2026.12.02](https://myarc.dev/changelog/#v2026.12.02)

    December 2, 2026

    [GitHub release →](https://github.com/bitbonsai/myarc/releases/tag/v2026.12.02)

    - Steady Space icons (planet default, centered emoji, picker opens on Icons), fixed footer Space order across Profiles, and native macOS menus that work across Profiles and can delete a Profile's last Space.
    - Unified toast styling, default-browser prompt, cookie-banner refusal on posts opened from feeds, and launches no longer open the Agent Profile.
59. ## [v2026.11.30.5](https://myarc.dev/changelog/#v2026.11.30.5)

    November 30, 2026

    [GitHub release →](https://github.com/bitbonsai/myarc/releases/tag/v2026.11.30.5)

    - Added macOS 15 Sequoia support with a frosted sidebar and rounded page card.
    - Closing the right pane of a split keeps you on the left pane instead of jumping to the last tab.
60. ## [v2026.11.30.4](https://myarc.dev/changelog/#v2026.11.30.4)

    November 30, 2026

    [GitHub release →](https://github.com/bitbonsai/myarc/releases/tag/v2026.11.30.4)

    - Favorites and Pins show their saved icons right after a restart or update instead of a globe.
61. ## [v2026.11.30.3](https://myarc.dev/changelog/#v2026.11.30.3)

    November 30, 2026

    [GitHub release →](https://github.com/bitbonsai/myarc/releases/tag/v2026.11.30.3)

    - Empty Space canvas opens with the command bar ready and closes it once a page shows; multi-select sidebar rows to copy, mute, split, duplicate, move, file, or archive.
    - Today tabs open in another window move to the clicked window, and Favorites keep their icons after restart.
    - RSS clears read cards, picks up new posts, and shows an all-caught-up state; styled DMG and Beta badge in About.
62. ## [v2026.11.30.2](https://myarc.dev/changelog/#v2026.11.30.2)

    November 30, 2026

    [GitHub release →](https://github.com/bitbonsai/myarc/releases/tag/v2026.11.30.2)

    - Press Tab in the command bar (or Cmd\+Shift\+P) for Actions mode, with 19 new actions and shortcut pills.
    - Closing a tab in Today or on an empty Space keeps your selection there, and double-clicking the sidebar resize edge resets and saves its width.
63. ## [v2026.11.30.1](https://myarc.dev/changelog/#v2026.11.30.1)

    November 30, 2026

    [GitHub release →](https://github.com/bitbonsai/myarc/releases/tag/v2026.11.30.1)

    - First macOS Beta release with a dedicated Agent Profile (separate cookies, logins, and storage) and pre-beta security audit fixes.
    - Command bar adds Add Top, Left, Right, and Bottom Split; Little Arc stays in front on external links; RSS adds an unread-only filter.
    - `myarc` CLI adds `hover`, `dblclick`, `focus`, and `scrollintoview`.
64. ## [v2026.11.29.1](https://myarc.dev/changelog/#v2026.11.29.1)

    November 29, 2026

    [GitHub release →](https://github.com/bitbonsai/myarc/releases/tag/v2026.11.29.1)

    - Focused address pill on a localhost page shows a purple focus ring to match its tint.
65. ## [v2026.11.29](https://myarc.dev/changelog/#v2026.11.29)

    November 29, 2026

    [GitHub release →](https://github.com/bitbonsai/myarc/releases/tag/v2026.11.29)

    - Ctrl\+1–Ctrl\+9 and Option\+Cmd\+Left/Right switch Spaces across Profiles.
    - Instant Split View with pane move, separate, stack, and drag-to-split.
    - Dimmed read RSS posts with check toggle and shared sidebar row for feed \+ article; dark Reading Mode icons, private-window glass glyph, and purple localhost pages.
66. ## [v2026.11.28.1](https://myarc.dev/changelog/#v2026.11.28.1)

    November 28, 2026

    [GitHub release →](https://github.com/bitbonsai/myarc/releases/tag/v2026.11.28.1)

    - RSS folder unread dot, per-feed unread counters, and right-click mark-as-read.
    - `myarc skill` embeds the full agent guide, and folders nest up to 9 levels deep.
67. ## [v2026.11.28](https://myarc.dev/changelog/#v2026.11.28)

    November 28, 2026

    [GitHub release →](https://github.com/bitbonsai/myarc/releases/tag/v2026.11.28)

    - `myarc` CLI adds `screenshot [<path>]`, `scroll`, `wait`, `-i` compact interactive outlines, and load waiting on `open`/`back`/`forward`/`reload` (`--no-wait` to opt out).
    - `myarc-browser` skill adds general browser-automation triggers.
68. ## [v2026.11.27.1](https://myarc.dev/changelog/#v2026.11.27.1)

    November 27, 2026

    [GitHub release →](https://github.com/bitbonsai/myarc/releases/tag/v2026.11.27.1)

    - Nested sidebar folders with drag-to-nest and Arc import/export support.
    - Built-in RSS feed discovery, native feed reader, Space RSS subscriptions, and split-view toggle.
    - Animated Split View, frosted-glass modal dialogs, copyable About version pill, and macOS native messaging fallback (including 1Password) to Chrome, Arc, and Chromium manifests.
69. ## [v2026.11.27](https://myarc.dev/changelog/#v2026.11.27)

    November 27, 2026

    [GitHub release →](https://github.com/bitbonsai/myarc/releases/tag/v2026.11.27)

    - Unified dark frosted glass across dialogs, prompts, bubbles, and About myArc.
    - New Site Control Center popover with Copy URL, Boost, Screenshot, Reading Mode, live Boosts controls, and Extensions.
    - Space export to another Space or HTML/JSON, plus framed thumbnails and video badges in Library Media and the sidebar downloads stack.
70. ## [v2026.11.26](https://myarc.dev/changelog/#v2026.11.26)

    November 26, 2026

    [GitHub release →](https://github.com/bitbonsai/myarc/releases/tag/v2026.11.26)

    - Resizable sidebar (160–500 DIP) with double-click to reset.
    - Boost Editor moves to smoked dark glass with Tree-sitter CSS highlighting, autocomplete, auto-indent, auto-save, element picker, and improved Smart Invert.
    - Fixed Little Arc load oscillation and flush footer Profile capsule hover.
71. ## [v2026.11.25.2](https://myarc.dev/changelog/#v2026.11.25.2)

    November 25, 2026

    [GitHub release →](https://github.com/bitbonsai/myarc/releases/tag/v2026.11.25.2)

    - Added CSS-only Boosts with a floating editor (colors, fonts, zapping, custom CSS) and a Profile-wide kill switch in Library.
    - Arc-style macOS menu bar, Library Media with lightbox preview, and Archived Tabs Space/date filters.
72. ## [v2026.11.25.1](https://myarc.dev/changelog/#v2026.11.25.1)

    November 25, 2026

    [GitHub release →](https://github.com/bitbonsai/myarc/releases/tag/v2026.11.25.1)

    - Filled Ionicons for Space icons and default planet, and automatic lightness inversion for dark favicons on dark sidebars.
73. ## [v2026.11.25](https://myarc.dev/changelog/#v2026.11.25)

    November 25, 2026

    [GitHub release →](https://github.com/bitbonsai/myarc/releases/tag/v2026.11.25)

    - Fixed clicking New Space, New Folder, New Split, and New Tab in the sidebar "\+" menu.
74. ## [v2026.11.24.2](https://myarc.dev/changelog/#v2026.11.24.2)

    November 24, 2026

    [GitHub release →](https://github.com/bitbonsai/myarc/releases/tag/v2026.11.24.2)

    - Check for Updates shows both the myArc and Chromium versions when up to date.
75. ## [v2026.11.24.1](https://myarc.dev/changelog/#v2026.11.24.1)

    November 24, 2026

    [GitHub release →](https://github.com/bitbonsai/myarc/releases/tag/v2026.11.24.1)

    - Arc-style tab context menu with Mute, Duplicate, Move to, Archive Tab, and Archive Tabs Below.
76. ## [v2026.11.24](https://myarc.dev/changelog/#v2026.11.24)

    November 24, 2026

    [GitHub release →](https://github.com/bitbonsai/myarc/releases/tag/v2026.11.24)

    - Right-clicking empty sidebar space opens the Space menu, including New Folder.
    - Renamed from myArc Nightly to plain myArc while keeping your existing profile.

[Download myArc](https://myarc.dev/download/)[All GitHub releases](https://github.com/bitbonsai/myarc/releases)[Benchmarks](https://myarc.dev/benchmarks/)[CLI \& MCP](https://myarc.dev/docs/cli/)
