#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Draws the atlas hello_gui uses: hello_atlas.png and hello_atlas.json.

    python make_atlas.py [--force]

Refuses to run while hello_atlas.json holds the art_* regions of make_art_atlas.py
(it would drop them); --force overrides that, and make_art_atlas.py is then run
to put the art back. Standard library only. Everything is drawn here from simple shapes (a rounded
rectangle in three states and a star); no outside art. The PNG is 8-bit RGBA
with straight alpha, authored in sRGB, which is how the texture loaders read
colour art. Shapes are anti-aliased by 4 x 4 supersampling.

Layout (4 pixel gaps so linear filtering never reaches a neighbour):

    button_normal   at   4,  4  64 x 32   nine-patch border 10
    button_hover    at  76,  4  64 x 32
    button_pressed  at   4, 40  64 x 32
    icon            at  76, 40  64 x 64   a star
"""
import json
import math
import struct
import sys
import zlib
from pathlib import Path

W, H = 144, 112
SS = 4  # samples per pixel along each axis


def hexcolor(value):
    return ((value >> 16) & 255, (value >> 8) & 255, value & 255)


def mix(a, b, t):
    return tuple(a[i] + (b[i] - a[i]) * t for i in range(3))


def rounded_rect_sd(px, py, w, h, r):
    """Signed distance (negative inside) of a rounded rectangle at 0,0..w,h."""
    cx, cy = px - w / 2.0, py - h / 2.0
    qx, qy = abs(cx) - (w / 2.0 - r), abs(cy) - (h / 2.0 - r)
    outside = math.hypot(max(qx, 0.0), max(qy, 0.0))
    inside = min(max(qx, qy), 0.0)
    return outside + inside - r


def star_sd(px, py, cx, cy, r_outer, r_inner):
    """Signed distance-like value for a five-point star (negative inside)."""
    # Inside test by polygon winding, distance by nearest edge.
    pts = []
    for i in range(10):
        ang = -math.pi / 2.0 + i * math.pi / 5.0
        rad = r_outer if i % 2 == 0 else r_inner
        pts.append((cx + rad * math.cos(ang), cy + rad * math.sin(ang)))
    inside = False
    best = 1e9
    for i in range(10):
        x1, y1 = pts[i]
        x2, y2 = pts[(i + 1) % 10]
        if (y1 > py) != (y2 > py) and px < (x2 - x1) * (py - y1) / (y2 - y1) + x1:
            inside = not inside
        dx, dy = x2 - x1, y2 - y1
        t = max(0.0, min(1.0, ((px - x1) * dx + (py - y1) * dy) / (dx * dx + dy * dy)))
        best = min(best, math.hypot(px - (x1 + t * dx), py - (y1 + t * dy)))
    return -best if inside else best


def button_pixel(x, y, w, h, top, bottom, edge):
    """Colour and coverage of one sample of a button; None outside."""
    d = rounded_rect_sd(x, y, w, h, 10.0)
    if d > 0.0:
        return None
    fill = mix(top, bottom, y / float(h))
    # A 2 pixel edge, and a 1 pixel light line just inside it.
    if d > -2.0:
        return edge
    if d > -3.0:
        return mix(fill, (255, 255, 255), 0.18)
    return fill


def star_pixel(x, y):
    d = star_sd(x, y, 32.0, 34.0, 28.0, 12.0)
    if d > 0.0:
        return None
    if d > -2.5:
        return hexcolor(0x7A4A00)
    return mix(hexcolor(0xFFE066), hexcolor(0xF2A900), y / 64.0)


def draw(canvas, ox, oy, w, h, shader):
    for y in range(h):
        for x in range(w):
            r = g = b = hit = 0.0
            for sy in range(SS):
                for sx in range(SS):
                    c = shader((x + (sx + 0.5) / SS), (y + (sy + 0.5) / SS))
                    if c is not None:
                        r += c[0]
                        g += c[1]
                        b += c[2]
                        hit += 1.0
            if hit > 0.0:
                n = SS * SS
                canvas[(oy + y) * W + ox + x] = (
                    int(round(r / hit)), int(round(g / hit)), int(round(b / hit)),
                    int(round(255.0 * hit / n)))


def png_bytes(canvas):
    raw = bytearray()
    for y in range(H):
        raw.append(0)  # filter: none
        for x in range(W):
            raw.extend(canvas[y * W + x])

    def chunk(kind, data):
        body = kind + data
        return struct.pack(">I", len(data)) + body + struct.pack(">I", zlib.crc32(body) & 0xFFFFFFFF)

    ihdr = struct.pack(">IIBBBBB", W, H, 8, 6, 0, 0, 0)
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", ihdr) +
            chunk(b"IDAT", zlib.compress(bytes(raw), 9)) + chunk(b"IEND", b""))


def main():
    out = Path(__file__).resolve().parent
    # hello_atlas.json may already hold the art_* regions that make_art_atlas.py added; writing
    # the 144 x 112 atlas again would drop them (sample-art would then load with warnings).
    # So this script refuses unless told to, and make_art_atlas.py is the one to run again.
    existing = out / "hello_atlas.json"
    if existing.exists() and "--force" not in sys.argv[1:]:
        try:
            known = json.loads(existing.read_text(encoding="utf-8"))
            has_art = any(f.get("filename", "").startswith("art_") for f in known.get("frames", []))
        except (ValueError, OSError):
            has_art = False
        if has_art:
            sys.exit("make_atlas.py: hello_atlas.json holds the art_* regions of make_art_atlas.py and "
                     "this script would drop them. Run make_art_atlas.py (it keeps the first part and "
                     "redraws the rest), or run this script with --force and then make_art_atlas.py.")
    canvas = [(0, 0, 0, 0)] * (W * H)
    states = [
        ("button_normal", 4, 4, hexcolor(0x4C86C6), hexcolor(0x2F5F9A), hexcolor(0x16345A)),
        ("button_hover", 76, 4, hexcolor(0x6AA3E4), hexcolor(0x3F7AB8), hexcolor(0x16345A)),
        ("button_pressed", 4, 40, hexcolor(0x244E80), hexcolor(0x356AA6), hexcolor(0x0B1B30)),
    ]
    frames = []
    for name, x, y, top, bottom, edge in states:
        draw(canvas, x, y, 64, 32, lambda px, py, t=top, b=bottom, e=edge: button_pixel(px, py, 64, 32, t, b, e))
        frames.append({"filename": name, "frame": {"x": x, "y": y, "w": 64, "h": 32}, "border": [10, 10, 10, 10]})
    draw(canvas, 76, 40, 64, 64, star_pixel)
    frames.append({"filename": "icon", "frame": {"x": 76, "y": 40, "w": 64, "h": 64}})

    (out / "hello_atlas.png").write_bytes(png_bytes(canvas))
    doc = {"frames": frames, "meta": {"app": "make_atlas.py", "size": {"w": W, "h": H}}}
    (out / "hello_atlas.json").write_text(json.dumps(doc, indent=2) + "\n", encoding="utf-8", newline="\n")
    print("wrote hello_atlas.png (%d x %d) and hello_atlas.json" % (W, H))
    return 0


if __name__ == "__main__":
    sys.exit(main())
