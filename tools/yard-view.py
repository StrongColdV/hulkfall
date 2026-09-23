#!/usr/bin/env python3
"""yard-view.py — the hull, magnified, with the cell grid and its coordinates on.

Placing six turrets on a 119-pixel-wide sprite by eye is guesswork. Placing them
on a magnified view with a numbered grid is reading a drawing — and the numbers
are the ones that go into the mounts, so what is written down is what was seen.

    tools/yard-view.py yard/K-03_BROADSIDE.png --zoom 4 --half top
    tools/yard-view.py yard/K-03_BROADSIDE.png --zoom 4 --mark "gun:2,7 gun:5,3" --out .tmp/marked.png

The grid is the game's own: 16 pixels is one module, and a mount that does not
land inside a module is a mount the ship cannot use.
"""

import argparse
import importlib.util
import os
import struct
import sys
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
CELL = 16


def _mod(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


cpng = _mod("compare_png", os.path.join(HERE, "..", "godot", "tools", "compare-png.py"))
prefill = _mod("yard_prefill", os.path.join(HERE, "yard-prefill.py"))


def save(path, w, h, px):
    os.makedirs(os.path.dirname(os.path.abspath(path)), exist_ok=True)
    with open(path, "wb") as f:
        f.write(prefill.png_rgba(w, h, px))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("hull")
    ap.add_argument("--zoom", type=int, default=4)
    ap.add_argument("--half", default="all", choices=["all", "top", "bottom"])
    ap.add_argument("--out", default=None)
    ap.add_argument("--mark", default="", help='slots to draw, e.g. "gun:2,7 pd:1,3"')
    args = ap.parse_args()

    w, h, ch, px = cpng.read_png(args.hull)
    z = args.zoom
    y0, y1 = 0, h
    if args.half == "top":
        y1 = h // 2
    elif args.half == "bottom":
        y0 = h // 2
    sh = y1 - y0
    ow, oh = w * z, sh * z
    out = bytearray(ow * oh * 4)
    for y in range(sh):
        for x in range(w):
            si = ((y0 + y) * w + x) * ch
            for dy in range(z):
                row = ((y * z + dy) * ow) * 4
                for dx in range(z):
                    oi = row + (x * z + dx) * 4
                    if ch == 4 and px[si + 3] <= 24:
                        out[oi] = 12
                        out[oi + 1] = 14
                        out[oi + 2] = 20
                        out[oi + 3] = 255
                        continue
                    out[oi] = px[si]
                    out[oi + 1] = px[si + 1]
                    out[oi + 2] = px[si + 2]
                    out[oi + 3] = 255

    # The module grid, and the cell indices written along the top and the left so
    # a position read off the picture is a position that can be written down.
    def dot(x, y, r, g, b):
        for dy in range(-1, 2):
            for dx in range(-1, 2):
                xx, yy = x + dx, y + dy
                if 0 <= xx < ow and 0 <= yy < oh:
                    i = (yy * ow + xx) * 4
                    out[i], out[i + 1], out[i + 2] = r, g, b

    for cx in range(1, (w + CELL - 1) // CELL):
        for y in range(oh):
            dot(cx * CELL * z, y, 255, 180, 84)
    for cy in range(1, (h + CELL - 1) // CELL):
        py = cy * CELL * z - y0 * z
        if py < 0 or py >= oh:
            continue
        for x in range(ow):
            dot(x, py, 90, 140, 200)
    for cx in range(0, (w + CELL - 1) // CELL):
        for cy in range((y0 + CELL - 1) // CELL, (y1 + CELL - 1) // CELL + 1):
            py = cy * CELL * z - y0 * z
            for dx, (r, g, b) in ((6, (255, 220, 120)), (7, (255, 220, 120)), (8, (255, 220, 120))):
                dot(cx * CELL * z + dx, py + 3, r, g, b)
                dot(cx * CELL * z + 3, py + dx - 5, r, g, b)

    for item in args.mark.split():
        kind, _, where = item.partition(":")
        cx, _, cy = where.partition(",")
        cx, cy = int(cx), int(cy)
        col = {"gun": (255, 90, 60), "auto": (255, 170, 60), "pd": (120, 210, 255), "engine": (90, 230, 130)}.get(kind, (255, 255, 255))
        px0, py0 = cx * CELL * z, cy * CELL * z - y0 * z
        for t in range(CELL * z):
            dot(px0 + t, py0, *col)
            dot(px0 + t, py0 + CELL * z - 1, *col)
            dot(px0, py0 + t, *col)
            dot(px0 + CELL * z - 1, py0 + t, *col)

    out_path = args.out or os.path.join(HERE, "..", ".tmp", "yard-view-%s.png" % args.half)
    save(out_path, ow, oh, out)
    print("%s: %dx%d px -> %dx%d (zoom %d, %s), %d cells across"
          % (out_path, w, h, ow, oh, z, args.half, (w + CELL - 1) // CELL))


if __name__ == "__main__":
    main()
