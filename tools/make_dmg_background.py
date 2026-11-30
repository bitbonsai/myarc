#!/usr/bin/env python3
"""Render the DMG installer background, tools/dmg/background.png and @2x.

The look is the native welcome window's (browser/foundation/welcome_palette.h):
the dark-mode midnight base with the same blue, violet and pink fields, toned
down so the two icons stay the brightest things in the window. On top sit the
ivory wordmark, a thin arc from the app to Applications and a muted caption.

tools/make_dmg.sh copies these PNGs into every release DMG, so this runs only
when the design changes. It needs Pillow, numpy and rsvg-convert:

    python3 tools/make_dmg_background.py [--preview /tmp/myarc-dmg-preview.png]

--preview also writes a 2x mock of the mounted window with the real app and
Applications icons at the slots tools/make_dmg_layout.py gives Finder.
"""

import argparse
import io
import math
import subprocess
import sys
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageFont

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / 'tools' / 'dmg'
sys.path.insert(0, str(Path(__file__).resolve().parent))
from make_dmg_layout import APP_SLOT, APPS_SLOT, ICON_SIZE, WINDOW  # noqa: E402

W, H = WINDOW
SS = 4  # the master is drawn at 4x and reduced to 2x and 1x

MIDNIGHT = 0x0B1420  # welcome_view.cc kMidnightDark
IVORY = 0xF5F2EC
QUIET = 0xB1BCC9  # the ribbon page's dark --quiet
# welcome::kFields: rgb, alpha, x, y, radius (shares of the window), scaled by
# TONE so the fields glow behind the icons instead of competing with them.
FIELDS = [
    (0x034BF4, 0.75, 0.24, 0.22, 0.62),
    (0x532BFC, 0.6, 0.82, 0.8, 0.55),
    (0xF54BE4, 0.3, 0.86, 0.12, 0.38),
]
TONE = 0.5
FIELD_MID, FIELD_MID_STOP = 0.45, 0.45

CAPTION = 'Drag myArc to Applications'


def rgb(value):
    return np.array([(value >> 16) & 255, (value >> 8) & 255, value & 255], float) / 255


def ambient(w, h):
    """The midnight base with the welcome fields, as float RGB."""
    img = np.empty((h, w, 3))
    img[:] = rgb(MIDNIGHT)
    ys, xs = np.mgrid[0:h, 0:w] + 0.5
    for color, alpha, fx, fy, fr in FIELDS:
        r = fr * max(w, h)
        d = np.hypot(xs - fx * w, ys - fy * h) / r
        a = np.interp(d, [0, FIELD_MID_STOP, 1], [alpha, alpha * FIELD_MID, 0]) * TONE
        img = img * (1 - a[..., None]) + rgb(color) * a[..., None]
    # A soft darkening along the bottom keeps the caption calm.
    fade = np.clip((ys / h - 0.55) / 0.45, 0, 1) ** 2 * 0.35
    return img * (1 - fade[..., None]) + rgb(MIDNIGHT) * fade[..., None]


def wordmark(height):
    svg = ROOT / 'design' / 'brand' / 'assets' / 'wordmark-ivory.svg'
    png = subprocess.run(
        ['rsvg-convert', '--height', str(height), str(svg)],
        check=True, capture_output=True,
    ).stdout
    return Image.open(io.BytesIO(png)).convert('RGBA')


def font(size, weight):
    f = ImageFont.truetype(str(ROOT / 'design' / 'brand' / 'assets' / 'Outfit.ttf'), size)
    f.set_variation_by_axes([weight])
    return f


def arc_points(scale):
    """A circular arc between the slots, bowing upward, as (x, y) points."""
    (ax, ay), (bx, by) = APP_SLOT, APPS_SLOT
    gap = ICON_SIZE / 2 + 30
    x0, x1, y = ax + gap, bx - gap, (ay + by) / 2 - 4
    rise = 22
    half = (x1 - x0) / 2
    radius = (half * half + rise * rise) / (2 * rise)
    cx, cy = (x0 + x1) / 2, y - rise + radius
    sweep = math.asin(half / radius)
    pts = []
    for i in range(241):
        t = -sweep + 2 * sweep * i / 240
        pts.append(((cx + radius * math.sin(t)) * scale, (cy - radius * math.cos(t)) * scale))
    return pts


def overlay(scale):
    """Wordmark, arc and caption as one RGBA layer at the given scale."""
    layer = Image.new('RGBA', (W * scale, H * scale), (0, 0, 0, 0))

    mark = wordmark(round(19 * scale))
    mark.putalpha(mark.getchannel('A').point(lambda v: round(v * 0.94)))
    layer.alpha_composite(mark, ((W * scale - mark.width) // 2, round(40 * scale)))

    # The arc fades in from the app side and ends in an open arrowhead.
    draw = ImageDraw.Draw(layer)
    pts = arc_points(scale)
    stroke = round(1.5 * scale)
    ivory = tuple(int(c * 255) for c in rgb(IVORY))
    for i in range(len(pts) - 1):
        t = i / (len(pts) - 2)
        alpha = round(255 * (0.12 + 0.6 * t ** 1.4))
        draw.line([pts[i], pts[i + 1]], fill=ivory + (alpha,), width=stroke)
    (px, py), (ex, ey) = pts[-8], pts[-1]
    angle = math.atan2(ey - py, ex - px)
    head = 8 * scale
    for side in (-1, 1):
        a = angle + math.pi - side * math.radians(38)
        tip = (ex + head * math.cos(a), ey + head * math.sin(a))
        draw.line([tip, (ex, ey)], fill=ivory + (184,), width=stroke)
    r = stroke / 2
    draw.ellipse([ex - r, ey - r, ex + r, ey + r], fill=ivory + (184,))

    caption = font(round(13 * scale), 500)
    quiet = tuple(int(c * 255) for c in rgb(QUIET))
    box = draw.textbbox((0, 0), CAPTION, font=caption)
    tx = (W * scale - (box[2] - box[0])) / 2 - box[0]
    draw.text((tx, 344 * scale), CAPTION, font=caption, fill=quiet + (200,))
    return layer


def render(scale, master):
    """Reduce the master to the scale, then add fine grain against banding."""
    img = master.resize((W * scale, H * scale), Image.LANCZOS)
    rng = np.random.default_rng(20261130 + scale)
    arr = np.asarray(img, float) / 255
    arr += rng.normal(0, 0.006, arr.shape[:2])[..., None]
    return Image.fromarray(np.clip(arr * 255 + 0.5, 0, 255).astype(np.uint8))


def preview(bg2x, path):
    """The 2x background with the real icons and Finder-style labels."""
    img = bg2x.convert('RGBA')
    icons = {
        'myArc': ROOT / 'browser' / 'foundation' / 'release' / 'app.icns',
        'Applications': Path('/System/Library/CoreServices/CoreTypes.bundle/'
                             'Contents/Resources/ApplicationsFolderIcon.icns'),
    }
    label_font = ImageFont.truetype('/System/Library/Fonts/SFNS.ttf', 26)
    draw = ImageDraw.Draw(img)
    for (name, icns), (x, y) in zip(icons.items(), (APP_SLOT, APPS_SLOT)):
        icon = Image.open(icns)
        icon.size = max(icon.info['sizes'], key=lambda s: s[0] * s[2])
        icon = icon.convert('RGBA').resize((ICON_SIZE * 2, ICON_SIZE * 2), Image.LANCZOS)
        img.alpha_composite(icon, (x * 2 - ICON_SIZE, y * 2 - ICON_SIZE))
        box = draw.textbbox((0, 0), name, font=label_font)
        draw.text((x * 2 - (box[2] - box[0]) / 2, y * 2 + ICON_SIZE + 10), name,
                  font=label_font, fill=(255, 255, 255, 240))
    img.convert('RGB').save(path)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--preview', type=Path)
    args = parser.parse_args()

    base = ambient(W * SS, H * SS)
    master = Image.fromarray((base * 255 + 0.5).astype(np.uint8)).convert('RGBA')
    master.alpha_composite(overlay(SS))
    master = master.convert('RGB')

    OUT.mkdir(parents=True, exist_ok=True)
    bg1 = render(1, master)
    bg2 = render(2, master)
    bg1.save(OUT / 'background.png', dpi=(72, 72))
    bg2.save(OUT / 'background@2x.png', dpi=(144, 144))
    print(OUT / 'background.png')
    print(OUT / 'background@2x.png')
    if args.preview:
        preview(bg2, args.preview)
        print(args.preview)


if __name__ == '__main__':
    main()
