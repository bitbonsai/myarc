HTML: https://myarc.dev/blog/from-purple-to-amber/

[All posts](https://myarc.dev/blog/)

# From purple to amber

December 07, 2026

[Mauricio Wolff](https://github.com/bitbonsai)3 min read

When you open a page on `localhost`, myArc marks it, so you never mix up the site you are building with the one that is live. Until today that mark was violet. There was a thin violet outline around the page, a violet tint in the address field and a violet chip with the port number.

I liked it. It sat well next to the purple of the default sidebar... which turned out to be the problem.

## The report

A myArc user who is color blind wrote to say that the violet of a local page and the blue ring around the active pane in Split View looked the same to them. Those are two signals that mean different things, drawn in two colors that roughly 1 in 12 men can have trouble telling apart.

[![Two close views of the top of a myArc window side by side. On the left, the myArc docs open on localhost, with a violet outline around the page and a violet port chip in the address field. On the right, the active pane of a Split View with a blue outline of the same thickness](https://myarc.dev/blog/from-purple-to-amber/violet-and-blue.dbec69d90f69.webp)](https://myarc.dev/blog/from-purple-to-amber/violet-and-blue.dbec69d90f69.webp)

Left, the old violet mark on a local page. Right, the blue ring around the active pane in Split View.

I had looked at that outline every day for weeks and never saw it. I see both colors fine, so I had no way to notice.

## Amber

Local pages are amber now, `#FF9F0A`. Amber sits on the other side of the color wheel from the blue ring and the purple sidebar, so the difference no longer depends on telling two cool colors apart. It also reads the way a local page should, as work in progress.

[![A myArc window on macOS with three local tabs in the sidebar, each with a gray chip for its port, 4321, 5173 and 8787. The selected tab shows the myArc homepage, the address field is tinted amber with an amber 4321 chip, and a thin amber line runs around the page](https://myarc.dev/blog/from-purple-to-amber/local-tabs.e5917a40895b.webp)](https://myarc.dev/blog/from-purple-to-amber/local-tabs.e5917a40895b.webp)

On macOS, three local tabs, each with its port. The page you are on gets the amber address field and a hairline around the page.

[![A myArc window on Linux with the same three local tabs on ports 4321, 5173 and 8787, an amber address field with an amber 4321 chip, and a thin amber line around the myArc homepage](https://myarc.dev/blog/from-purple-to-amber/local-tabs-linux.de19298c7e68.webp)](https://myarc.dev/blog/from-purple-to-amber/local-tabs-linux.de19298c7e68.webp)

The same on Linux.

## A smaller thing while I was there

Once the color was louder, a full outline around the page felt like too much. So it went from 2 px to a hairline.

And the port chip in the address field now does something. Click it and the outline goes away, click again and it comes back. myArc remembers the choice for every window, so if you'd rather have a clean page while you work, it stays clean.

[![Close view of the myArc sidebar: an address field tinted amber that reads localhost with an amber chip showing port 4321, above three tabs with gray port chips](https://myarc.dev/blog/from-purple-to-amber/port-chip.005ed9d10cd9.webp)](https://myarc.dev/blog/from-purple-to-amber/port-chip.005ed9d10cd9.webp)

The port chip in the address field. Click it to hide the outline around the page, click again to bring it back.

## Why I'm writing this down

This is the second post in a row that starts with a message from someone using myArc. Tests tell me the code does what I wrote. They have no way to tell me that what I wrote is hard to read for someone who sees color differently than I do. One short message did that.

So please keep them coming. If something in myArc is hard to see, hard to reach or just feels off, [tell me](https://github.com/bitbonsai/myarc/issues). Every time one person says what they notice, the browser gets better for everyone who never wrote in.

User feedback is gold. This time it came in amber.

Amber local pages are in myArc `v2026.12.07.5` and later, on macOS and Linux.
