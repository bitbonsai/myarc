HTML: https://myarc.dev/docs/spaces-and-profiles/

# Spaces and Profiles

How Spaces, Profiles, pinned tabs, Favorites and temporary tabs fit together in the myArc sidebar.

myArc keeps Arc's model. A Space sorts your tabs by topic, and a Profile keeps your logins apart. They are separate things, and several Spaces can share one Profile.

## Spaces

A Space is a set of tabs for one part of your life, such as Work, Reading or Travel. Each Space has its own pinned tabs and temporary tabs, and a name, an icon and a color.

- To create a Space, click \+ at the bottom of the sidebar. Give it a name, pick an emoji or icon, choose its Profile and pick a theme color.
- To switch Spaces, click the Space's icon at the bottom of the sidebar.
- To rename the current Space, click its name at the top of the sidebar.
- To change a Space's color or icon, right-click its name and choose Edit Theme… or Change Icon….
- To delete a Space, right-click its name and choose Delete Space…. Its tabs move to Archived Tabs in the Library for 30 days. You can't delete your last Space.

Press Cmd\+S to hide or show the sidebar. When it is hidden, hovering the left edge of the window peeks it open, and it stays open while you use menus or drag tabs.

## Profiles

A Profile holds your cookies, logins, history and extensions. Spaces that share a Profile share all of that, plus the Profile's Favorites. A Work Profile and a Personal Profile let you stay signed in to two accounts on the same site.

Each myArc Profile is a full Chromium Profile, so the separation is the same one Chrome gives you. To make a new Profile, open the Profile menu while you create a Space and choose New Profile, or use `Settings > Profiles`.

`Settings > Profiles` lists your Profiles and the Spaces that use each one. To create a Profile, click \+ below the list. Select a Profile to change it:

- To rename it, type in Name and press Return.
- To change its icon, click Change… next to Icon.
- To set how long its temporary tabs wait before they're archived, pick a time under Archive tabs after. This needs a window of that Profile open.
- To delete it, click − below the list, then Delete Profile. This removes its history, logins, cookies and extensions from this computer.

myArc won't delete your last Profile, a Profile that Spaces still use, or a Profile with a window open. Delete the Spaces that use it and close its windows first, then open Settings from another Profile's window.

Switching to a Space in another Profile brings in that Profile's window at the same position and size, so it still feels like one window.

Turn on **Direct Sync** in `Settings > General > Direct Sync` to sync all your regular Profiles, Spaces, Favorites, tabs, and portable settings directly across your macOS and Linux computers over end-to-end encrypted iroh connections. [Your data](https://myarc.dev/docs/your-data/#direct-sync) covers the setup. Cookies, logins, history, extensions, and the Agent Profile stay local.

## Pinned tabs and Favorites

Favorites appear as square favicon tiles at the top of the sidebar; Space pinned tabs appear as rows below your folders, above the Clear divider.

- A Favorite belongs to the Profile and shows in every Space of that Profile.
- A pinned tab belongs to one Space and shows only there (`Cmd+D` pins the active tab to the current Space).
- Live Favorite tiles show unread counts or dots from page titles, Web Notifications, or HEY Imbox; right-click a tile to choose Show Unread Count, Show Unread Dot, or off.
- Hovering a live Gmail, Google Calendar, or HEY Favorite shows a local frosted-glass preview without OAuth.

Right-click a tab in the sidebar to copy its link, mute or unmute audio, open it in Split View, duplicate it, archive it (or archive tabs below it), or open Move to to pin it, add it to Profile Favorites, file it into a folder or move it to another Space. On a Favorite, Move to Space Pins turns it into a Space pin, and Unpin from Space or Remove Favorite takes it away.

You can also drag a temporary tab up onto the Favorite tiles to make it a Favorite, or onto the Space name, a folder, or the pinned rows to pin it. Drag a pinned tab down into the temporary tabs to unpin it. Select several sidebar tabs and drag them together across Favorites, pinned rows, folders, and Today.

Closing a pinned tab or a Favorite keeps its tile. The page closes, and clicking the tile opens it again. When one has moved away from its saved page, its row shows both names. Click the back arrow on its icon to return to the saved page, or right-click it and choose Edit Pinned Page \> Replace Pinned URL with Current to save the new one. Drag Favorite tiles to reorder them.

## Folders

A folder groups pinned tabs inside a Space, and folders nest up to 9 levels deep. To make one, choose New Folder from the \+ menu at the bottom of the sidebar, right-click the Space name or empty space in the sidebar, or type "new folder" in the command bar. Right-click a folder to add a subfolder, rename or delete it, and click it to open or close it. To file a tab or folder, drag it onto a folder or right-click it and choose Move to. Remove from Folder takes a tab out again.

## Live Folders

Every feed you subscribe to sits in the Space's RSS folder. Click the arrow at the right end of a feed's row to open it as a Live Folder, which lists its 20 latest posts with a blue dot on the unread ones.

- To read a post, click it. It opens in a tab and is marked as read.
- To copy a post's link or mark it as read or unread, right-click it.
- To see the whole feed in the reader, click the feed's name, or right-click it and choose Open Reader.

Feeds refresh shortly after myArc starts and then every 15 minutes. An open Live Folder stays open after a restart.

## Temporary tabs

Every other tab is a temporary tab. Temporary tabs sit in a list below the Space name and the New Tab row. They come back after you quit and reopen myArc. When two or more Today tabs are open, click Tidy beside Clear on the divider to group matching tabs into folders locally without AI.

When you close a temporary tab, it moves to Archived Tabs in the Library. So does a temporary tab you haven't looked at for 12 hours. Only time with myArc open counts. To wait 24 hours, 7 days or 30 days instead, change Archive tabs after in `Settings > Profiles`. Open the Library with the archive icon at the bottom left of the sidebar. It also lists your Media, recent downloads, Spaces and Boosts.

[Next: Peek →](https://myarc.dev/docs/peek/)
