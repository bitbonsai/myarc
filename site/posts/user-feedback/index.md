---
title: "One niche request, a better browser"
summary: "A myArc user asked for Little Arc to float in AeroSpace. Looking into it fixed tiling on macOS and gave Linux a way to float it too."
date: 2026-12-07
draft: true
---

myArc has some early adopters (Thanks y'all 🙏) and one of them, [Catalin](https://www.linkedin.com/in/catalinciubotaru/), asked me on WhatsApp for something I would never have thought of. He runs [AeroSpace](https://github.com/nikitabobko/AeroSpace), a tiling window manager for macOS, and wanted Little Arc to float instead of getting tiled into his layout. Little Arc is the small standalone window for opening a single page.

I don't use a tiling window manager on my Macs. My first thought was that this had to be a very small group of people, scope creep, that kinda thing... but I looked into it anyway.

## How AeroSpace decides

AeroSpace floats windows that have no fullscreen button and tiles the rest. Little Arc in myArc had a fullscreen button, so it got tiled. Arc's Little Arc never had one, which is why it floated there without anyone setting anything up.

## The macOS fix

Little Arc no longer has a fullscreen button, same as in Arc. AeroSpace now floats it with no configuration. Fullscreen video inside the page still works.

## Linux has the same question

Once I knew how AeroSpace made its call, I wondered what a tiling window manager does on Linux. Tiling Wayland compositors like Hyprland, Sway and niri are far more common there than tiling is on macOS, so the group affected was bigger than the one request suggested.

The fix is different on Linux. Little Arc windows now have their own `app_id`, `myarc-little-arc`, so a single compositor rule can float them.

Sway:

```text
for_window [app_id="myarc-little-arc"] floating enable
```

Hyprland, which calls the `app_id` a class. This is the Lua config of recent releases:

```lua
hl.window_rule({ match = { class = "^myarc-little-arc$" }, float = true })
```

niri:

```text
window-rule {
    match app-id="myarc-little-arc"
    open-floating true
}
```

<!-- TODO for Mauricio: the Hyprland rule is tested on 0.57.2 (bb8), where it floated a window with class myarc-little-arc. The older hyprland.conf syntax changed between releases and I didn't test it, so the post shows only the Lua form. Add a conf line if you want one. -->

## What I took from it

The request came from one macOS setup. Following it led to a question I hadn't asked about Linux, and the answer helps people who never wrote to me. I would not have found that on my own.

That confirms what I said in the talk Boiling the Ocean: tests are silver, **user feedback is gold**.

Both changes ship in v2026.12.07.1, for macOS and Linux.

If something in myArc doesn't fit how you work, tell me. Open an issue at [github.com/bitbonsai/myarc/issues](https://github.com/bitbonsai/myarc/issues). Niche is fine.
