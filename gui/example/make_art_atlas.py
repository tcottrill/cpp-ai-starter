#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Adds the art of the sample skin "sample-art" to the example atlas.

    python make_art_atlas.py

Needs Pillow (pip install pillow). make_atlas.py, which draws the first part of
the atlas, needs nothing but the standard library; this script is separate so
that the example's basic build never depends on Pillow.

It reads hello_atlas.png and hello_atlas.json, keeps the 144 x 112 pixels and the
four regions that make_atlas.py wrote exactly as they are, and draws the new
regions to the right of them (the image grows to 328 x 112), then writes both
files again. Running it twice gives the same files: the area to the right is
redrawn from scratch each time, and the regions named "art_*" are replaced.

Everything is plain shapes drawn here (rounded frames, gradients, a check mark);
there is no outside art and no text. Shapes are drawn four times larger and
reduced, with the colours premultiplied first so the soft edges carry no dark
fringe. The PNG is 8-bit RGBA, straight alpha, authored in sRGB.

New regions (4 pixel gaps, so linear filtering never reaches a neighbour):

    art_button_normal   at 148,   4  64 x 32  nine-slice border 10
    art_button_hover    at 148,  40  64 x 32
    art_button_pressed  at 148,  76  64 x 32
    art_panel           at 220,   4  48 x 48  border 14
    art_check_frame     at 220,  60  32 x 32  border 9
    art_check_mark      at 256,  60  32 x 32  (one picture, not nine-sliced)
    art_track           at 272,   4  48 x 16  border 8, 7  (see TRACK below)
    art_thumb           at 272,  24  24 x 32  border 9
"""
import json
import sys
from pathlib import Path

try:
    from PIL import Image, ImageDraw
except ImportError:
    sys.exit("make_art_atlas.py needs Pillow: pip install pillow")

BASE_W, BASE_H = 144, 112    # what make_atlas.py wrote; never touched
W, H = 328, 112              # the finished image
SS = 4                       # drawing scale: samples per pixel along each axis

# The colours of the sample skin: a warm, dark leather-and-brass set.
GOLD = (0xD9, 0xA4, 0x41)
GOLD_DARK = (0x6B, 0x4A, 0x14)
BROWN_TOP, BROWN_BOTTOM = (0xB5, 0x74, 0x2E), (0x7A, 0x4A, 0x1C)
BROWN_EDGE = (0x3B, 0x21, 0x08)
PANEL_FILL, PANEL_DARK = (0x2B, 0x21, 0x18), (0x1B, 0x14, 0x0E)
CREAM = (0xFF, 0xF1, 0xC8)


def mix(a, b, t):
    return tuple(int(round(a[i] + (b[i] - a[i]) * t)) for i in range(3))


def brighten(c, f):
    return tuple(max(0, min(255, int(round(v * f)))) for v in c)


def rr_mask(w, h, inset, radius):
    """A rounded rectangle, inset from the edge, as an 8-bit mask at drawing scale."""
    m = Image.new("L", (w * SS, h * SS), 0)
    d = ImageDraw.Draw(m)
    a = inset * SS
    d.rounded_rectangle([a, a, w * SS - 1 - a, h * SS - 1 - a], radius=max(0, radius * SS), fill=255)
    return m


def gradient(w, h, top, bottom):
    g = Image.new("RGBA", (w * SS, h * SS))
    d = ImageDraw.Draw(g)
    for y in range(h * SS):
        c = mix(top, bottom, y / float(h * SS - 1))
        d.line([(0, y), (w * SS, y)], fill=c + (255,))
    return g


def solid(w, h, colour):
    return Image.new("RGBA", (w * SS, h * SS), colour + (255,))


def layered(w, h, layers):
    """layers: (picture, inset, radius) from the outside in."""
    out = Image.new("RGBA", (w * SS, h * SS), (0, 0, 0, 0))
    for picture, inset, radius in layers:
        out.paste(picture, (0, 0), rr_mask(w, h, inset, radius))
    return out


def reduce_to_pixels(img):
    """Averages SS x SS samples with the colours premultiplied (no dark fringe)."""
    return img.convert("RGBa").reduce(SS).convert("RGBA")


def button(top, bottom, edge, light):
    w, h = 64, 32
    return reduce_to_pixels(layered(w, h, [
        (solid(w, h, edge), 0, 10),
        (solid(w, h, light), 2, 8),
        (gradient(w, h, top, bottom), 3, 7),
    ]))


def panel():
    w, h = 48, 48
    return reduce_to_pixels(layered(w, h, [
        (solid(w, h, GOLD_DARK), 0, 12),
        (solid(w, h, GOLD), 1, 11),
        (solid(w, h, PANEL_DARK), 3, 9),
        (gradient(w, h, brighten(PANEL_FILL, 1.25), PANEL_FILL), 4, 8),
    ]))


def check_frame():
    w, h = 32, 32
    return reduce_to_pixels(layered(w, h, [
        (solid(w, h, GOLD_DARK), 0, 8),
        (solid(w, h, GOLD), 1, 7),
        (gradient(w, h, PANEL_DARK, brighten(PANEL_FILL, 1.2)), 3, 5),
    ]))


def check_mark():
    w, h = 32, 32
    img = Image.new("RGBA", (w * SS, h * SS), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    pts = [(6, 17), (13, 24), (26, 8)]
    width = 5 * SS
    scaled = [(x * SS, y * SS) for x, y in pts]
    d.line(scaled, fill=CREAM + (255,), width=width, joint="curve")
    r = width / 2.0
    for x, y in (scaled[0], scaled[-1]):   # round the two ends
        d.ellipse([x - r, y - r, x + r, y + r], fill=CREAM + (255,))
    return reduce_to_pixels(img)


# TRACK: 48 x 16, a groove. Border 8 left and right, 7 top and bottom leaves a
# 2 pixel stretching band in the middle.
def track():
    w, h = 48, 16
    return reduce_to_pixels(layered(w, h, [
        (solid(w, h, GOLD_DARK), 0, 8),
        (gradient(w, h, PANEL_DARK, brighten(PANEL_FILL, 1.1)), 1, 7),
    ]))


def thumb():
    w, h = 24, 32
    return reduce_to_pixels(layered(w, h, [
        (solid(w, h, BROWN_EDGE), 0, 10),
        (solid(w, h, GOLD), 1, 9),
        (gradient(w, h, brighten(GOLD, 1.12), mix(GOLD, BROWN_TOP, 0.7)), 2, 8),
    ]))


def main():
    here = Path(__file__).resolve().parent
    png_path, json_path = here / "hello_atlas.png", here / "hello_atlas.json"

    original = Image.open(png_path).convert("RGBA")
    base = original.crop((0, 0, BASE_W, BASE_H))
    canvas = Image.new("RGBA", (W, H), (0, 0, 0, 0))
    canvas.paste(base, (0, 0))

    pieces = [
        # name, x, y, picture, border (left, top, right, bottom) or None
        ("art_button_normal", 148, 4, button(BROWN_TOP, BROWN_BOTTOM, BROWN_EDGE, mix(GOLD, BROWN_TOP, 0.4)), (10, 10, 10, 10)),
        ("art_button_hover", 148, 40, button(brighten(BROWN_TOP, 1.18), brighten(BROWN_BOTTOM, 1.18), BROWN_EDGE, GOLD), (10, 10, 10, 10)),
        ("art_button_pressed", 148, 76, button(brighten(BROWN_BOTTOM, 0.85), brighten(BROWN_TOP, 0.9), BROWN_EDGE, GOLD_DARK), (10, 10, 10, 10)),
        ("art_panel", 220, 4, panel(), (14, 14, 14, 14)),
        ("art_check_frame", 220, 60, check_frame(), (9, 9, 9, 9)),
        ("art_check_mark", 256, 60, check_mark(), None),
        ("art_track", 272, 4, track(), (8, 7, 8, 7)),
        ("art_thumb", 272, 24, thumb(), (9, 9, 9, 9)),
    ]
    frames_new = []
    for name, x, y, picture, border in pieces:
        canvas.paste(picture, (x, y))
        entry = {"filename": name, "frame": {"x": x, "y": y, "w": picture.width, "h": picture.height}}
        if border:
            entry["border"] = list(border)
        frames_new.append(entry)
        assert x + picture.width <= W and y + picture.height <= H, name

    canvas.save(png_path, optimize=True)

    # The first four regions are kept as they are; ours replace earlier art_* entries.
    doc = json.loads(json_path.read_text(encoding="utf-8"))
    kept = [f for f in doc["frames"] if not f["filename"].startswith("art_")]
    doc["frames"] = kept + frames_new
    doc["meta"]["size"] = {"w": W, "h": H}
    json_path.write_text(json.dumps(doc, indent=2) + "\n", encoding="utf-8", newline="\n")

    # The old part of the picture must read back exactly as it was.
    again = Image.open(png_path).convert("RGBA").crop((0, 0, BASE_W, BASE_H))
    if again.tobytes() != base.tobytes():
        sys.exit("the original part of the atlas changed: this is a bug in make_art_atlas.py")
    print("wrote hello_atlas.png (%d x %d) and hello_atlas.json (%d regions)" % (W, H, len(doc["frames"])))
    return 0


if __name__ == "__main__":
    sys.exit(main())
