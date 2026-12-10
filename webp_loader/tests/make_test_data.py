"""Writes the WebP test files in tests/data with Pillow (libwebp), and next to
each one a .rgba file: Pillow's own decode, RGBA, top row first. The test
program compares the loader's pixels with these byte for byte.

Usage: python make_test_data.py   (needs Pillow built with WebP support)
The files are deterministic for a given Pillow/libwebp version; the ones in
tests/data were made with Pillow 12.2.0.
"""
import os
import random

from PIL import Image, ImageDraw, ImageFilter

DATA = os.path.join(os.path.dirname(os.path.abspath(__file__)), "data")


def photo(w, h, alpha=False, seed=0):
    r = random.Random(seed)
    im = Image.new("RGB", (w, h))
    px = im.load()
    for y in range(h):
        for x in range(w):
            px[x, y] = ((x * 255) // max(1, w - 1), (y * 255) // max(1, h - 1), (x * y + r.randrange(64)) & 255)
    d = ImageDraw.Draw(im)
    for _ in range(max(3, w * h // 2000)):
        x0, y0 = r.randrange(w), r.randrange(h)
        d.ellipse([x0, y0, x0 + r.randrange(1, w + 1), y0 + r.randrange(1, h + 1)],
                  fill=(r.randrange(256), r.randrange(256), r.randrange(256)))
    im = im.filter(ImageFilter.GaussianBlur(0.7))
    if alpha:
        a = Image.new("L", (w, h))
        ap = a.load()
        for y in range(h):
            for x in range(w):
                ap[x, y] = 0 if (x // 7 + y // 5) % 4 == 0 else (x * 3 + y * 5) & 255
        im.putalpha(a)
    return im


def palette(w, h, colors, alpha=False, seed=0):
    r = random.Random(seed)
    pal = [(r.randrange(256), r.randrange(256), r.randrange(256), r.choice([0, 128, 255]) if alpha else 255)
           for _ in range(colors)]
    im = Image.new("RGBA", (w, h))
    px = im.load()
    for y in range(h):
        for x in range(w):
            px[x, y] = pal[(x // 3 + y // 2 + r.randrange(2)) % colors]
    return im if alpha else im.convert("RGB")


# name: (image, save options). Names say what each file exercises.
CASES = {
    "lossy_17x33_q75": (photo(17, 33, seed=1), dict(quality=75)),          # odd size, 4:2:0 edges
    "lossy_64x48_q10": (photo(64, 48, seed=2), dict(quality=10)),          # strong loop filter, many MBs
    "lossy_64x48_q100_m6": (photo(64, 48, seed=3), dict(quality=100, method=6)),
    "lossy_1x1": (photo(1, 1, seed=4), dict(quality=80)),
    "lossy_alpha_17x33": (photo(17, 33, True, seed=5), dict(quality=70)),  # VP8X + ALPH (lossless, filtered)
    "lossy_alpha_17x33_aq30": (photo(17, 33, True, seed=6), dict(quality=70, alpha_quality=30)),
    "lossless_17x33": (photo(17, 33, seed=7), dict(lossless=True, method=6)),
    "lossless_alpha_17x33": (photo(17, 33, True, seed=8), dict(lossless=True, exact=True)),
    "lossless_1x1": (photo(1, 1, seed=9), dict(lossless=True)),
    "lossless_pal2_17x33": (palette(17, 33, 2, seed=10), dict(lossless=True)),   # 8 pixels per byte
    "lossless_pal11_17x33": (palette(17, 33, 11, seed=11), dict(lossless=True)), # 2 pixels per byte
    "lossless_pal200_alpha_17x33": (palette(17, 33, 200, True, seed=12), dict(lossless=True, exact=True)),
    "nearlossless_64x48": (photo(64, 48, seed=13), dict(lossless=True, quality=50)),
}

if __name__ == "__main__":
    os.makedirs(DATA, exist_ok=True)
    for name, (im, opts) in CASES.items():
        path = os.path.join(DATA, name + ".webp")
        im.save(path, "WEBP", **opts)
        ref = Image.open(path)
        ref.load()
        with open(os.path.join(DATA, name + ".rgba"), "wb") as f:
            f.write(ref.convert("RGBA").tobytes())
        print(name, ref.size, os.path.getsize(path), "bytes")
