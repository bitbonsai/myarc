HTML: https://myarc.dev/blog/user-feedback/

[All posts](https://myarc.dev/blog/)

# One niche request, a better browser

December 07, 2026

[Mauricio Wolff](https://github.com/bitbonsai)3 min read

myArc has some early adopters (Thanks y'all 🙏) and one of them, [Catalin](https://www.linkedin.com/in/catalinciubotaru/), asked me on WhatsApp for something I would never have thought of. He runs [AeroSpace](https://github.com/nikitabobko/AeroSpace), a tiling window manager for macOS, and wanted Little Arc to float instead of getting tiled into his layout. Little Arc is the small standalone window for opening a single page.

I don't use a tiling window manager on my Macs. My first thought was that this had to be a very small group of people, scope creep, that kinda thing... but I looked into it anyway.

## How AeroSpace decides

AeroSpace floats windows that have no fullscreen button and tiles the rest. Little Arc in myArc had a fullscreen button, so it got tiled. Arc's Little Arc never had one, which is why it floated there without anyone setting anything up.

## The macOS fix

Little Arc no longer has a fullscreen button, same as in Arc. AeroSpace now floats it with no configuration. Fullscreen video inside the page still works.

[![A Little Arc window on macOS showing the myArc docs, with a Work chip and the myarc.dev address in its header and an Open in Work button at the right](https://myarc.dev/blog/user-feedback/little-arc.8d4bac0a3513.webp)](https://myarc.dev/blog/user-feedback/little-arc.8d4bac0a3513.webp)

Little Arc, the small window for a single page.

## Linux has the same question

Once I knew how AeroSpace made its call, I wondered what a tiling window manager does on Linux. Tiling Wayland compositors like [Hyprland](https://hypr.land), [Sway](https://swaywm.org) and [Niri](https://github.com/niri-wm/niri) are far more common there than tiling is on macOS, so the group affected was bigger than the one request suggested.

The fix is different on Linux. Little Arc windows now have their own `app_id`, `myarc-little-arc`, so a single compositor rule can float them.

#### Sway

```
for_window [app_id="myarc-little-arc"] floating enable
```

#### Hyprland

Hyprland calls the `app_id` a class. This is the Lua config of recent releases:

```
hl.window_rule({ match = { class = "^myarc-little-arc$" }, float = true })
```

#### Niri

```
window-rule {
    match app-id="myarc-little-arc"
    open-floating true
}
```

## What I took from it

The request came from one macOS setup. Following it led to a question I hadn't asked about Linux, and the answer helps people who never wrote to me. I would not have found that on my own.

That confirms what I said in the [Boiling the Ocean talk](https://boiling.mauriciowolff.com/#/39): tests \= silver, **user feedback is gold**.

The Linux change shipped in `v2026.12.07.1`, and the macOS one works from `v2026.12.07.2`.

If something in myArc doesn't fit how you work, tell me. Just post a message at the [Issues Slirc channel](https://app.slirc.org/#myarc-issues), and it's converted to a GitHub issue, easy. **Niche is fine**.
