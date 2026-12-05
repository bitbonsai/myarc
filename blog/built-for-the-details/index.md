HTML: https://myarc.dev/blog/built-for-the-details/

[All posts](https://myarc.dev/blog/)

# Built for the details

December 05, 2026

[Mauricio Wolff](https://github.com/bitbonsai)5 min read

I use myArc as my main browser every day, which is the fastest way to get annoyed by my own work. Most of the past week went into going back over features that already shipped and fixing the small things that kept tripping me up. Get ready for some nerdy design details...

## A good split takes a few tries

Each split pane gets a small header for its own back button and address.

I moved it three times before it stuck. First it sat inside the page card. Then I floated it over the top as frosted glass, which looked nice until it covered sticky navbars. Moving it back above the page as a solid bar fixed the overlap, but it pulled its color from the toolbar and never matched the site underneath.

Now the bar pulls its color from the page. If a site declares a `theme-color`, myArc uses that. Otherwise it samples a `4px` strip along the top and picks the median, so a hero photo or gradient carries up into the header. Text and icons flip between dark and light to stay readable.

[![Split View with mcpvault.org on the left under a black header and mauriciowolff.com on the right under a sky-blue header, the left pane outlined in blue with two header icons](https://myarc.dev/blog/built-for-the-details/split-view.2ea45e450b24.webp)](https://myarc.dev/blog/built-for-the-details/split-view.2ea45e450b24.webp)

Two sites in Split View. Each header picks up the color at the top of its page.

Site Controls and the split menu show up only on the active pane while the inactive side dims. I also dropped the open and close animation for splits because it fought with the header appearing above the page. Splits just snap into place.

## Drag to split

You can start a split from the command bar (`Add Left/Right/Top/Bottom Split`), with `Ctrl+Shift+=`, or by dragging a tab straight onto the page. A blue card shows which half it will take.

[![A tab being dragged over the right half of the mcpvault.org page, with a blue drop card covering that half and the dragged tab dimmed in the sidebar](https://myarc.dev/blog/built-for-the-details/drag-to-split.5adf0950e597.webp)](https://myarc.dev/blog/built-for-the-details/drag-to-split.5adf0950e597.webp)

Dragging a tab over the right half of the page.

Dragging onto another tab in the sidebar works too, depending on where you let go. The middle of the row splits the two tabs. The top and bottom quarters still reorder them.

From the split menu you can Move Left, Move Right, Separate Tab from Split, or flip between side-by-side and stacked panes.

## RSS that knows what you've read

Until now, the built-in RSS reader showed every post the same way. Read posts dim and brighten back up on hover. Each card has a check button to flip its state, and an unread-only filter hides what you've finished while keeping the sidebar count in sync. Posts opened from a feed also refuse cookie banners.

[![RSS reader showing a feed called Harbor Light Journal with two bright unread posts above two dimmed read posts, and a count of 2 beside the feed in the sidebar's RSS folder](https://myarc.dev/blog/built-for-the-details/rss-reader.60bff15319f7.webp)](https://myarc.dev/blog/built-for-the-details/rss-reader.60bff15319f7.webp)

An invented feed with two unread posts and four read ones.

A feed and the post you open from it share one row in the RSS folder. Open another post and it reuses that pane. Both come back after a restart.

There's an easter egg too. The glass RSS logo in the feed header is drawn live in the page. Click it and it spins. I know, it doesn't matter. But at the same time, it does...

[![](rss-logo-poster.aaa83146da5c.webp)](rss-logo.11a45ecffa54.mp4)

Click on the logo. Fidget away.

## Spaces from the keyboard

`Ctrl+1` through `Ctrl+8` jump to a Space by position, and `Ctrl+9` jumps to the last one. `Option+Cmd+Left` and `Option+Cmd+Right` step through them across Profiles. The sidebar footer keeps every Profile's Spaces in one fixed order and outlines the active Profile.

Each Profile can hold several Spaces, and a Space belongs to one Profile. One Gmail login works for a calendar Space and a mail Space, while work lives in a separate Profile.

The Agent Space runs in its own Profile with separate cookies, logins, and storage, so it never touches your real ones. Log in to Gmail, let an agent clean it up, log out, and move on.

[![Footer of the myArc sidebar with a tooltip reading Everyday, Control, 1 above a row of Space icons and a pill holding another Profile's Space and a robot icon](https://myarc.dev/blog/built-for-the-details/spaces-footer.8a85c7143c58.webp)](https://myarc.dev/blog/built-for-the-details/spaces-footer.8a85c7143c58.webp)

Hover a Space for its shortcut. The pill holds another Profile's Spaces.

An Agent Space in another Profile used to show up in that pill as a plain dot. It keeps its robot icon now.

## A few more

Dark Reading Mode themes put a light backing behind small dark icons so they stop disappearing into the background. The Command Bar, pickers, toasts, and dialogs dropped their 1px outer border and switched to native Liquid Glass on macOS 26\. And empty Private windows have Mr. Incognito made of glass tubes, balloon-like 🤣

[![](private-glyph-poster.30933b04a5c4.webp)](private-glyph.b824e12ef1c0.mp4)

Mr. Incognito in an empty private window.

## Having fun and keep working

There are lots more details, nits, things I invest too much time and tokens to get right. And I'm getting there, myArc is really the best Arc replacement I've seen so far. And I really tried all of them at this point.

I was showing the Linux port to some friends, and since they don't use Macs, they didn't understand Arc's appeal, so I had to summarize it: hit `⌘+S` for no-chrome, Profiles/Spaces, the smart command bar. And on myArc, the Agents Profile/Space, CLI and MCP that allow your agents to control the browser in the best way (headed or headless) with complete control.

That and the fact that we have major distros for Linux, latest stable Chromium... and it's open source. It is indeed a good browser.

And as Pi.dev would say...

> There are many Arc-like browsers, but this one is **yours**.

That's why I called it **myArc**, because it's yours. 😁

There are lots and lots more details. The best way to check them is to [download it](https://myarc.dev/download/) and try for yourself. Already have it? **myArc → Check for Updates…**
