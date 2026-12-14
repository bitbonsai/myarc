# Changelog

One entry per release, newest first, written for people using myArc. The homepage's Recent updates dialog shows them, and the build stops when the version in `release.json` has no entry here.

## v2026.12.14 (2026-12-14)

Fixed a Linux crash when closing a second tab while the Undo toast is still open (#18). RSS feeds no longer flash on unchanged refreshes and now show a refresh pill when new posts arrive. Video Picture-in-Picture windows get rounded corners with a subtle rim. In Settings > Shortcuts, you can move with the arrow keys, press Enter to record, and see a warning for macOS-reserved shortcuts. Library > Downloads shows file icons, relative timestamps, and host search; Archived Tabs searches by Space name; and the Split and Feed menus match the rest of the app (#16).

## v2026.12.13.1 (2026-12-13)

Settings > Shortcuts now shows each shortcut as individual sculpted mechanical keycaps above the action title, with proportional widths for wide keys like Shift, Command, Control, Tab, Caps Lock, Enter, and Space, and blank recessed keycaps when no shortcut is selected or bound.

## v2026.12.13 (2026-12-13)

Added the sidebar Mini Player for background audio and video, automatic Picture-in-Picture when switching tabs (configurable in Settings > General), and inline speaker indicators on playing tabs. Fixed Space themes and light mode not painting behind the Linux sidebar, limited the Tab closed Undo toast to closing the last tab in a Space, and added breathing room below Space title popovers.

## v2026.12.12 (2026-12-12)

Closing a tab or split pane now shows a 5-second Undo toast with Cmd+Z (Ctrl+Z on Linux) restore that puts panes back on the same side. Fixed multi-Profile windows stacking after a crash relaunch, kept Space colors active during Battery Saver and screen sharing, and updated the Space Theme Picker with double-click to add, Delete to remove, Reverse, and Reset to default. Linux release builds now store profiles in `~/.config/myarc` (move `~/.config/chromium` if keeping an existing profile).

## v2026.12.11.2 (2026-12-11)

Import from Dia on macOS now brings over your profiles and pinned tabs (with a Bookmarks Only option when Dia is closed). Opening a link from another app or the terminal now shows the tab right away instead of hiding it behind a blank canvas.

## v2026.12.11.1 (2026-12-11)

Faster Apple Silicon builds, smoother sidebar updates when switching tabs or loading pages, and RSS feeds that stay cached across restarts so they open right away. You can also drag the window from any of the tinted borders around the page.

## v2026.12.11 (2026-12-11)

Fixes the Chromium 159 modal dialog crashes and cuts page render, startup, and large-workspace latency by up to 54% with official Chromium optimizations. RSS subscriptions open right away from cache, and loading tabs show a spinner in the sidebar.

## v2026.12.10.3 (2026-12-10)

Little Arc no longer crashes on Chromium 159 when an external link arrives while several Profiles are open. After a crash, Restore pages no longer hangs on its shimmer: it shows a centered frosted dialog in myArc's own copy. The Space Theme Picker keeps its gradient angle when you reopen it, and its pad is now always spatial, with the rainbow-wheel Hue toggle inline and a borderless grain pill.

## v2026.12.10.2 (2026-12-10)

The Space Theme Picker now separates its gradient angle from the dot positions: drag either dot as before, then tilt the gradient with a new Angle control that turns 45 degrees on a click or 0 to 359 degrees when you drag. A circular Swap button sits beside the minus and plus buttons, and the pad no longer shows a mouse-click focus ring. The macOS glass popover now clips its backing layers, removing the square outline at its corners.

## v2026.12.10.1 (2026-12-10)

myArc now runs on Chromium 159.0.8154.58. A new Dia bookmarks importer brings your browsing across, from `myarc import --from dia` or one click on the welcome screen and in Settings. The welcome screen is reworked with Import from Arc [A], Import from Dia [D], and a ghost Let's go [↩]. It also fixes the welcome window reopening on top of itself and its sizing on Linux and with Reduce Motion (#12, #13).

## v2026.12.10 (2026-12-10)

`myarc import` now brings your browsing over on its own: Arc imports, HTML bookmark files and myArc backups, each with a dry run and an undo. Linux plays DRM video with opt-in Widevine, and macOS shows a native Open in Safari dialog when a site needs DRM. Site Controls gains Copy Screenshot with a confirmation toast, the extension install dialog is polished, and Archive Restore works again.

## v2026.12.09.3 (2026-12-09)

The Space Theme Picker now has a 2D dotted color pad with draggable 2-color gradients (tilting along the line between both dots), 9 presets, an Opacity slider, and a tactile Grain dial with a live noise preview pill. Unthemed Agent Spaces now use a distinct neutral gray, custom dialogs show translucent ESC and Return keycaps, Site Controls gains inline Boost toggles plus per-site Clear Cache and Clear Cookies, and the Tabs menu adds Reset all tabs in this Space and Reveal Tab in Sidebar.

## v2026.12.09.2 (2026-12-09)

Fixes macOS Secure Keyboard Entry staying active after switching away from a password field (which blocked AeroSpace and other global shortcuts) and makes the Agent Space Stop label crisp white. Hardens browser control, persistence, and imports: batch timeouts and Little Arc promotion no longer leave dangling references, approval prompts bind to prompt IDs, Feed Viewer runs in an opaque sandbox, feed stores stay under 4 MiB and keep path case, Cross-Profile moves keep custom Pin names and check saves, Arc imports keep Favorites folders, and CLI quiet waits/revisions/scroll flags align.

## v2026.12.09.1 (2026-12-09)

Background agent control is much faster: fills insert in one step when nobody is watching (keeping typed input when the window is frontmost and on rich editors), `-q` skips intermediate outlines, `myarc batch` runs up to 16 actions in one call, and the IPC server wakes immediately with 0% idle CPU. The approval dialog now centers with a robot icon and brings myArc forward, the Agent Space has a red Stop button, and open Little Arcs appear in a sidebar group at 960×600.

## v2026.12.09 (2026-12-09)

The sidebar's Move to menu now lists Spaces from other Profiles, opening the URL in the target Profile before removing the source tab. Browser control adds read-only `myarc text` for full pages without outline truncation, `-o` and MCP `output_path` with safe JSON key summaries, `MYARC_MAX_INLINE_BYTES` scratchpad auto-spooling, `myarc show` to bring the Agent Space forward, and `--state-file` / `MYARC_CLI_STATE_PATH` for read-only sandboxes.

## v2026.12.08 (2026-12-08)

Switching Profiles is instant and the outgoing Space's colour fades into the new one, with no grey blink, and the switch follows your swipe and your natural scrolling setting. Quitting asks in a myArc dialog with Don't ask again, and hidden windows close quietly instead of flashing over your work. Errors show as a toast in plainer words, the sidebar draws loading rows and a card with Retry when a Space won't load, and hovering a closed folder lists its links. A Profile's window group survives a relaunch, and closing a tab whose page sits in another window closes it there.

## v2026.12.07.10 (2026-12-07)

In the feed view, Show more now appears only under posts that are cut off. Short items, like Hacker News entries with a single Comments link, no longer show a button that does nothing.

## v2026.12.07.9 (2026-12-07)

The port chip on a local page can now be clicked. Hovering the address field used to swap the chip for the action icons, so the pointer never reached it. The chip stays put now, with the icons to its left, and a click hides or shows the line around the page.

## v2026.12.07.8 (2026-12-07)

Fixes a Command Bar that showed a caret but ignored typing. It happened after switching to a Space in another Profile, or to the Agent Space, when that Profile's window opened on an empty Space. The bar on screen belonged to the window that had just been swapped out. A swapped-out window now closes its bar, and the window you land in gets the keyboard.

## v2026.12.07.7 (2026-12-07)

When an agent opens its window through the CLI or MCP, that window no longer shows the welcome. A welcome you have not finished waits for one of your own windows.

## v2026.12.07.6 (2026-12-07)

A closed folder now shows only the link you are reading. Since v2026.12.07.4 it also listed links that were open in the background, which made folders look like they would not close. An open folder still lists everything in it. On a feed row, Mark as Read and Unsubscribe moved to the top of the menu. Clicking the logo or a button in the feed view no longer leaves a blue ring around it.

## v2026.12.07.5 (2026-12-07)

Local development pages are now marked in amber, so they no longer look like the blue split ring or the purple sidebar. The outline around the page is thinner, and clicking the port chip in the address field hides or shows it. The header of a feed fades smoothly, where it used to show bands. On Linux, the window takes the color of the Space theme and follows light and dark mode, and the Little Arc address field reaches the left edge.

## v2026.12.07.4 (2026-12-07)

Two folder fixes from user reports. Dragging several selected tabs onto a folder now moves all of them, where before only one landed. A collapsed folder keeps showing every link you have open inside it, and it used to show a single one. In Settings, the Shortcuts detail view draws each key of a shortcut as its own keycap.

## v2026.12.07.3 (2026-12-07)

A small polish pass on the Little Arc header for macOS 26. The `⌘O` keycap in the Open in button and the Space chip in the address field are now rounded to nest inside their controls, so every curve at the window corner lines up.

## v2026.12.07.2 (2026-12-07)

Little Arc now really floats in AeroSpace on macOS. The previous build still had a working fullscreen button, so AeroSpace kept tiling it. The button is disabled now, along with zoom. The Open in button, the address pill and the page card in a Little Arc also follow the curve of the window corner on macOS 26.

## v2026.12.07.1 (2026-12-07)

Little Arc now floats in tiling window managers. On macOS it no longer has a fullscreen button, so AeroSpace floats it with no setup, and video in the page can still go fullscreen. On Linux its windows have their own app ID, `myarc-little-arc`, so one Hyprland or Sway rule can float them. The Linux install docs list the rules.

## v2026.12.07 (2026-12-07)

Settings → Shortcuts now lets you choose Prefer Websites or Prefer myArc for each shortcut. When a site uses the same keys, it gets them first, and a quick double press runs the myArc command anyway. Quit myArc always stays with myArc. A two-finger horizontal swipe over the sidebar switches Spaces, including Spaces in your other Profiles.

## v2026.12.06.1 (2026-12-06)

Sites that still send retired Privacy Sandbox directives in their `Permissions-Policy` header, such as `attribution-reporting`, `private-aggregation`, `join-ad-interest-group` and `run-ad-auction`, no longer fill the console with Unrecognized feature warnings. myArc now ignores those directives silently.

## v2026.12.05.2 (2026-12-05)

Settings → Advanced adds an Import from Another Browser button right below Import from Arc to bring over bookmarks, history and passwords from Chrome, Safari or Firefox, and adds a bottom scroll fade so overflowing sections are easy to spot.

## v2026.12.05.1 (2026-12-05)

Adds bookmarklet support: drag `javascript:` links onto the sidebar to pin them, click a bookmarklet to run it on the active tab, and import bookmarklets from Arc without breaking workspace restore. Also fixes RSS feeds that stay open in the main window so they reload automatically when a background poll finds new posts instead of waiting for a tab switch.

## v2026.12.05 (2026-12-05)

Settings adds full Shortcuts customization, Profiles controls, Links with Air Traffic Control routing and Little Arc idle archiving, Site Search shortcuts in Search, an automatic-update toggle in General, and a Boosts toggle plus full backup Export Data in Advanced. Command Bar adds Site Search shortcuts, softer per-site glow, and cleaner borderless frosted glass with native Liquid Glass on macOS 26.

## v2026.12.04 (2026-12-04)

Buttons and switches share one style across myArc's native windows, with a blue primary button and gray secondary buttons, and their labels stay bright when the window is in the background. Settings shows a green check when myArc is your default browser. The Linux beta adds ARM64 packages next to x86_64, as `.tar.xz`, `.deb`, `.rpm` and Arch packages.

## v2026.12.03.1 (2026-12-03)

Fixes a crash when opening a split pane's menu a second time, for example to switch a split between side by side and stacked, and the same crash in Site Controls' More menu. The split pane menu now shows icons like Arc's and lists Add Right Split and Add Left Split, which stay unavailable until a split can hold more than two tabs.

## v2026.12.03 (2026-12-03)

Fixes a crash when a toast finishes fading out, such as Copy URL. Closing any tab, including a Favorite with Cmd+W, now returns to the tab you used before instead of jumping to the first Pin. Right-clicking a tab adds New Folder to Move to, multi-select adds Remove from Folder, filing into a closed folder opens it, and the `myarc` CLI and MCP server add folder commands.

## v2026.12.02 (2026-12-02)

Space icons hold steady: Spaces without one show the planet, emoji sit centered, and the icon picker opens on Icons. The footer keeps every Profile's Spaces in one fixed order and outlines the Profile you're in. Space menus follow Arc's, work on other Profiles' Spaces and can delete a Profile's last Space, and all menus use the native macOS look. Toasts share one style, myArc can offer to become your default browser, posts opened from a feed refuse cookie banners, and launches no longer open the Agent Profile.

## v2026.11.30.5 (2026-11-30)

myArc now runs on macOS 15 Sequoia, with a frosted sidebar and a rounded page card. Closing the right pane of a split with its X keeps you on the left pane, such as an RSS feed, instead of jumping to the last tab.

## v2026.11.30.4 (2026-11-30)

Favorites and Pins show their own icons again right after a restart or update, in place of a globe.

## v2026.11.30.3 (2026-11-30)

myArc opens on an empty Space canvas with the command bar ready, and the bar closes once a page shows. Select several sidebar rows to copy links, mute, split, duplicate, move, file in a new folder or archive them. A Today tab open in another window moves to the one you clicked, and Favorites keep their icons after a restart. In RSS, marking a post read clears its card, an open feed picks up new posts, and an empty unread list says you're all caught up. The DMG has a new look, and About shows a Beta badge.

## v2026.11.30.2 (2026-11-30)

Press Tab in the command bar to switch to Actions, now marked by a pill and a short glow, or open Actions directly with Cmd+Shift+P. The command bar adds 19 actions, and each action with a keyboard shortcut shows it as a pill. Closing a tab in Today or on an empty Space canvas now keeps your selection there. Double-clicking the sidebar's resize edge resets its width, and the reset now sticks.

## v2026.11.30.1 (2026-11-30)

First macOS Beta release. The Agent Space now runs in its own dedicated Agent Profile with separate cookies, logins, and storage. The command bar adds Add Top, Left, Right, and Bottom Split; Little Arc stays in front when a link from another app activates myArc; and RSS adds an unread-only filter that keeps your open post visible and closes blank panes cleanly. The `myarc` CLI adds `hover`, `dblclick`, `focus`, and `scrollintoview`, and this build ships our pre-beta security audit fixes.

## v2026.11.29.1 (2026-11-29)

A focused address pill on a localhost page now shows a purple focus ring to match its tint, in place of the blue one.

## v2026.11.29 (2026-11-29)

Ctrl+1 to Ctrl+9 and Option+Cmd+Left/Right switch Spaces across Profiles. Split View opens instantly, its menu can move, separate or stack panes, and you can drag a tab onto another tab or either half of the page to split. Read RSS posts are dimmed with a check to toggle them, and a feed shares one sidebar row with the post you open from it. Reading Mode backs small icons in dark themes, private windows get a glass glyph, and localhost pages use purple.

## v2026.11.28.1 (2026-11-28)

The RSS folder now shows an unread dot when new posts arrive, each open feed shows an unread counter, and right-clicking a feed or the RSS folder lets you mark items as read. The `myarc` CLI embeds the full agent guide under `myarc skill`, and folders now nest up to 9 levels deep.

## v2026.11.28 (2026-11-28)

The `myarc` CLI now adds `screenshot [<path>]`, `scroll`, and `wait` short commands, supports `-i` compact interactive outlines on every outline command, and waits for pages to finish loading on `open`, `back`, `forward`, and `reload` (`--no-wait` to opt out). The `myarc-browser` skill also adds general browser-automation triggers so you can opt in to using `myarc` as an `agent-browser` replacement.

## v2026.11.27.1 (2026-11-27)

Folders now nest in the sidebar, with subfolder creation, drag-to-nest, and full Arc import/export preservation. Built-in RSS adds feed discovery in the address bar, a native feed reader, Space RSS folder subscriptions with one-click unsubscribe, and a split-view toggle. Split View now animates open and closed, modal dialogs float as frosted-glass windows with a red close dot and aligned button colors, About myArc adds a copyable version pill, and macOS native messaging extensions (including 1Password) fall back to Chrome, Arc, and Chromium host manifests.

## v2026.11.27 (2026-11-27)

All dialogs, permission prompts, bubbles, and About myArc now share the dark frosted glass material, crisp rim border, 12 DIP corners, 24 DIP padding, and 7 DIP buttons. Clicking the site-controls icon in the URL pill opens the new Site Control Center popover with Copy URL, Boost, Screenshot, Reading Mode, live Boosts controls, and Extensions. You can also export any Space into a folder in another Space or to a local HTML/JSON file, and Library Media and the sidebar downloads stack show crisp framed thumbnails and video badges.

## v2026.11.26 (2026-11-26)

Drag the sidebar edge to resize it across Arc's 160 to 500 DIP range, or double-click the edge to reset it. The Boost Editor now uses smoked dark glass, Tree-sitter CSS syntax highlighting, inline autocomplete with Tab and arrow-key cycling, auto-indent, auto-save, a specific element picker, and improved CSS Smart Invert. Little Arc stops oscillating on load, and the footer Profile capsule hover sits flush inside the pill.

## v2026.11.25.2 (2026-11-25)

CSS-only Boosts are here, with a floating editor for colors, fonts, element zapping, and custom CSS, plus a Profile-wide kill switch in Library. The macOS menu bar now follows Arc's layout, Library adds Media with a lightbox preview, and Archived Tabs can be filtered by Space and date.

## v2026.11.25.1 (2026-11-25)

Space icons and the default Space planet now use filled Ionicons so every Space has the same visual weight in the sidebar. Dark favicons on dark sidebars also invert their lightness to stay readable.

## v2026.11.25 (2026-11-25)

Clicking New Space, New Folder, New Split or New Tab in the sidebar's "+" menu works again. Before, only Return chose a row.

## v2026.11.24.2 (2026-11-24)

Check for Updates shows both the myArc and the Chromium version when you're up to date.

## v2026.11.24.1 (2026-11-24)

The tab context menu follows Arc's, with Mute, Duplicate, Move to, Archive Tab and Archive Tabs Below.

## v2026.11.24 (2026-11-24)

Right-clicking empty sidebar space opens the Space menu, including New Folder. The app is now plain myArc, and it keeps the profile from myArc Nightly.
