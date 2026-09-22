#!/usr/bin/env python3
"""slice-sheet.py — cut a sheet of ships into one file per ship.

A reference sheet arrives as one image with a dozen ships on it and labels under
each, which is the right way to send them and the wrong way to use them: the
game needs one file per hull, cropped to the hull, with nothing else in it.

    tools/slice-sheet.py SHEET.png assets/hulls/ --names F-01_SCOUT,C-01_LIGHT_CORVETTE,...

Ships are found rather than given coordinates, because a hand-typed bounding box
is wrong the moment anybody re-exports the sheet. The background is taken to be
the colour of the four corners; everything else is grouped into connected
regions; regions too small to be a ship are dropped, and what is left is sorted
into rows and columns by position so the names can be handed over in reading
order. Anything that does not look like a ship — the label under it, a rule, a
heading — is either too small or too flat to survive that.

The order matters: names are assigned left to right, top to bottom, which is the
order the labels on the sheet are in.
"""

import argparse
import os
import struct
import sys
import zlib

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "godot", "tools"))
import importlib.util

_spec = importlib.util.spec_from_file_location(
    "compare_png",
    os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "godot", "tools", "compare-png.py"),
)
compare_png = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(compare_png)


def write_png_rgba(path, w, h, px):
    raw = b"".join(b"\x00" + bytes(px[y * w * 4:(y + 1) * w * 4]) for y in range(h))

    def chunk(t, d):
        c = t + d
        return struct.pack(">I", len(d)) + c + struct.pack(">I", zlib.crc32(c) & 0xFFFFFFFF)

    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n"
                + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0))
                + chunk(b"IDAT", zlib.compress(raw, 6))
                + chunk(b"IEND", b""))


def mask_of(path, tolerance=40):
    w, h, ch, px = compare_png.read_png(path)
    corners = []
    for cx, cy in ((0, 0), (w - 1, 0), (0, h - 1), (w - 1, h - 1)):
        j = (cy * w + cx) * ch
        corners.append(tuple(px[j:j + 3]))
    bg = corners[0] if all(c == corners[0] for c in corners) else (255, 255, 255)

    mask = bytearray(w * h)
    for y in range(h):
        row = y * w
        for x in range(w):
            j = (row + x) * ch
            if ch == 4 and px[j + 3] < 128:
                continue
            if abs(px[j] - bg[0]) + abs(px[j + 1] - bg[1]) + abs(px[j + 2] - bg[2]) > tolerance:
                mask[row + x] = 1
    return w, h, ch, px, mask


def regions(w, h, mask, min_area):
    """Connected groups of covered pixels, by scanline flood fill."""
    seen = bytearray(w * h)
    out = []
    for start in range(w * h):
        if not mask[start] or seen[start]:
            continue
        stack = [start]
        seen[start] = 1
        x0 = x1 = start % w
        y0 = y1 = start // w
        n = 0
        while stack:
            i = stack.pop()
            n += 1
            x, y = i % w, i // w
            if x < x0: x0 = x
            if x > x1: x1 = x
            if y < y0: y0 = y
            if y > y1: y1 = y
            for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1)):
                nx, ny = x + dx, y + dy
                if 0 <= nx < w and 0 <= ny < h:
                    k = ny * w + nx
                    if mask[k] and not seen[k]:
                        seen[k] = 1
                        stack.append(k)
        if n >= min_area:
            out.append((n, x0, y0, x1, y1))
    return out


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("sheet")
    ap.add_argument("outdir")
    ap.add_argument("--names", default="", help="comma separated, in reading order")
    ap.add_argument("--min-area", type=int, default=4000, help="smaller regions are labels, not ships")
    ap.add_argument("--min-height", type=int, default=60, help="flatter regions are labels, not ships")
    ap.add_argument("--pad", type=int, default=2)
    args = ap.parse_args()

    w, h, ch, px, mask = mask_of(args.sheet)
    found = regions(w, h, mask, args.min_area)
    # A ship is taller than it is flat. The labels under each one, the headings
    # and the rules are all wide and short, and at 4000 px of area a label has
    # plenty — the first run of this found eighteen regions for twelve ships and
    # named four labels as hulls. Nothing that is a top-down ship is under
    # --min-height, so that is the filter.
    before = len(found)
    found = [r for r in found if r[4] - r[2] >= args.min_height]
    if len(found) != before:
        print(f"  dropped {before - len(found)} flat regions (labels and rules)")
    print(f"{os.path.basename(args.sheet)}: {w}x{h}, {len(found)} regions over {args.min_area} px")

    # Reading order: group into rows by vertical overlap, then left to right.
    found.sort(key=lambda r: r[2])
    rows, row = [], []
    for r in sorted(found, key=lambda r: (r[2] + r[4]) / 2):
        if row and (r[2] + r[4]) / 2 - (row[0][2] + row[0][4]) / 2 > (row[0][4] - row[0][2]) * 0.9:
            rows.append(row)
            row = []
        row.append(r)
    if row:
        rows.append(row)
    ordered = [r for band in rows for r in sorted(band, key=lambda r: r[1])]

    names = [n.strip() for n in args.names.split(",") if n.strip()]
    if names and len(names) != len(ordered):
        print(f"  note: {len(names)} names for {len(ordered)} ships; unnamed ones get a number",
              file=sys.stderr)

    os.makedirs(args.outdir, exist_ok=True)
    for i, (area, x0, y0, x1, y1) in enumerate(ordered):
        pad = args.pad
        cx0, cy0 = max(0, x0 - pad), max(0, y0 - pad)
        cx1, cy1 = min(w - 1, x1 + pad), min(h - 1, y1 + pad)
        cw, chh = cx1 - cx0 + 1, cy1 - cy0 + 1
        out = bytearray(cw * chh * 4)
        covered = 0
        for y in range(cy0, cy1 + 1):
            for x in range(cx0, cx1 + 1):
                src = y * w + x
                if not mask[src]:
                    continue  # the sheet's background is dropped, so the crop has alpha
                covered += 1
                j = (y - cy0) * cw + (x - cx0)
                sj = src * ch
                out[j * 4:j * 4 + 4] = bytes((px[sj], px[sj + 1], px[sj + 2],
                                               px[sj + 3] if ch == 4 else 255))
        name = names[i] if i < len(names) else f"ship_{i:02d}"
        path = os.path.join(args.outdir, name + ".png")
        write_png_rgba(path, cw, chh, out)
        # Symmetry is the thing that decides whether the tracer can use this
        # drawing as it stands, so it is measured here rather than discovered
        # later: the hull curve is one half-width for both sides.
        miss = 0
        for y in range(cy0, cy1 + 1):
            for x in range(cx0, cx1 + 1):
                if mask[y * w + x] and not mask[y * w + (cx0 + cx1 - x)]:
                    miss += 1
        print(f"  {name:<22} {cw:>4}x{chh:<4} covered {covered:>7} px   asymmetric {miss / max(1, covered):>5.1%}")
    return 0


# The invocation that produced assets/ships/pirate/, kept here because a sheet
# gets re-exported and the thresholds are the part that is not obvious:
#
#   tools/slice-sheet.py SHEET.png /tmp/out --min-area 700 --min-height 36
#
# Twelve regions for twelve ships, in the order the labels are printed. The
# first attempt used --min-area 4000 --min-height 60 and found eighteen regions
# for twelve ships, because a label has plenty of area and is only flat.

if __name__ == "__main__":
    sys.exit(main())
