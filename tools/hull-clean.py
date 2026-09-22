#!/usr/bin/env python3
"""hull-clean.py — throw away everything in a ship file that is not the ship.

The twelve pirate ships were sliced out of one sheet, and two of them came away
with a piece of the sheet's furniture attached: the plate number drawn beside the
hull and the scale bar above it. Both are opaque, both are part of the file, so
both are part of the ship:

  * the hull is drawn with a "(2)" floating next to it;
  * the module grid is built over the bounding box of everything opaque, so a
    label in the corner inflates the box, changes the cell size, and coarsens
    the grid until a 406-pixel dreadnought is described by 54 modules instead of
    the 135 to 150 a capital is supposed to have. Every gun and engine slot then
    lands in the wrong place, or nowhere.

The fix is the same in both cases: keep the largest connected group of opaque
pixels and drop the rest. A ship is one piece of artwork; anything that is not
attached to it is not part of it.

    tools/hull-clean.py assets/ships/pirate/*.png            # report only
    tools/hull-clean.py assets/ships/pirate/*.png --write    # rewrite in place
"""

import argparse
import glob
import importlib.util
import os
import struct
import sys
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location("cp", os.path.join(HERE, "..", "godot", "tools", "compare-png.py"))
cp = importlib.util.module_from_spec(spec)
spec.loader.exec_module(cp)


def write_png_rgba(path, w, h, px):
    def chunk(tag, data):
        c = tag + data
        return struct.pack(">I", len(data)) + c + struct.pack(">I", zlib.crc32(c) & 0xFFFFFFFF)

    raw = bytearray()
    for y in range(h):
        raw.append(0)
        raw += px[y * w * 4 : (y + 1) * w * 4]
    out = b"\x89PNG\r\n\x1a\n"
    out += chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0))
    out += chunk(b"IDAT", zlib.compress(bytes(raw), 6))
    out += chunk(b"IEND", b"")
    open(path, "wb").write(out)


def components(w, h, opaque):
    seen = bytearray(w * h)
    out = []
    for s in range(w * h):
        if not opaque[s] or seen[s]:
            continue
        stack = [s]
        seen[s] = 1
        group = []
        while stack:
            v = stack.pop()
            group.append(v)
            x, y = v % w, v // w
            for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1), (1, 1), (1, -1), (-1, 1), (-1, -1)):
                nx, ny = x + dx, y + dy
                if 0 <= nx < w and 0 <= ny < h and opaque[ny * w + nx] and not seen[ny * w + nx]:
                    seen[ny * w + nx] = 1
                    stack.append(ny * w + nx)
        out.append(group)
    out.sort(key=len, reverse=True)
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("ships", nargs="+")
    ap.add_argument("--write", action="store_true")
    ap.add_argument("--quiet", action="store_true")
    args = ap.parse_args()

    paths = []
    for s in args.ships:
        paths.extend(p for p in sorted(glob.glob(s))
                     if not p.endswith((".guns.png", ".slots.png", ".verify.png")))

    for path in paths:
        w, h, ch, px = cp.read_png(path)
        opaque = bytearray(w * h)
        for i in range(w * h):
            if (px[i * ch + 3] if ch == 4 else 255) >= 128:
                opaque[i] = 1
        groups = components(w, h, opaque)
        if len(groups) <= 1:
            if not args.quiet:
                print(f"{os.path.basename(path):34s} one piece, {len(groups[0]) if groups else 0} px")
            continue

        keep = set(groups[0])
        dropped = [len(g) for g in groups[1:]]
        if not args.quiet:
            print(f"{os.path.basename(path):34s} {len(groups)} pieces, dropping {dropped} px "
                  f"({sum(dropped)} of {sum(len(g) for g in groups)})")
        if args.write:
            out = bytearray(w * h * 4)
            for i in range(w * h):
                if i in keep:
                    if ch == 4:
                        out[i * 4 : i * 4 + 4] = px[i * 4 : i * 4 + 4]
                    else:
                        out[i * 4 : i * 4 + 3] = px[i * ch : i * ch + 3]
                        out[i * 4 + 3] = 255
            write_png_rgba(path, w, h, bytes(out))


if __name__ == "__main__":
    main()
