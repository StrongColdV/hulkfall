#!/usr/bin/env python3
"""hull-grid.py — cut a drawn hull into the modules it will be destroyed along.

A hull in this game is not one object. It is a grid of modules, and damage takes
them off one at a time: that is what "destructibility" means here, and it is why
a drawing cannot simply be dropped in as a picture. Something has to decide which
part of the ship is which piece.

For a generated hull the grid comes from the silhouette curve, because the hull
is symmetric by construction and a half-width per row describes it exactly. A
drawn hull is not, and measuring the tracer against the user's twelve pirates
said so plainly: 73% to 83% coverage against a 90% bar, with 2% to 23% of each
ship having no mirror pixel. Forcing a painting into a symmetric curve loses a
quarter of the ship.

So for a drawing the grid comes from the drawing. The alpha mask is cut into
square cells, a cell becomes a module when enough of it is covered, and
disconnected groups of modules become sections. Asymmetry stops being a defect
and becomes structure: a wing that only sticks out on one side is its own group,
so it can be shot off on its own, which is the thing the drawn ships were
supposed to buy in the first place.

    tools/hull-grid.py assets/ships/pirate/ --preview /tmp/grids
    tools/hull-grid.py assets/ships/pirate/K-02_DREADNOUGHT.png --rows 25 -v

Reports per hull: how many cells, how many became modules, how many sections
they fall into, what fraction of the drawing is inside a module, and how big the
smallest module is — a module of three pixels is not a piece of a ship, it is a
stray antialiased edge, and it is better to merge it than to ship it.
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

ROOT = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))

# Rows per class, matching what the generated hulls use, so a drawn cruiser and
# a rolled one are cut into a comparable number of pieces and the balance the
# hit-point table was measured against still means something.
ROWS = {"fighter": 9, "frigate": 13, "destroyer": 15, "cruiser": 21, "capital": 25}


def read_alpha_mask(path, threshold=128):
    w, h, ch, px = compare_png.read_png(path)
    if ch == 4:
        mask = bytearray(w * h)
        for i in range(w * h):
            if px[i * 4 + 3] >= threshold:
                mask[i] = 1
        return w, h, mask
    # No alpha: the background is whatever the four corners agree on.
    corners = []
    for cx, cy in ((0, 0), (w - 1, 0), (0, h - 1), (w - 1, h - 1)):
        j = (cy * w + cx) * ch
        corners.append(tuple(px[j:j + 3]))
    bg = corners[0] if all(c == corners[0] for c in corners) else (0, 0, 0)
    mask = bytearray(w * h)
    for i in range(w * h):
        j = i * ch
        if abs(px[j] - bg[0]) + abs(px[j + 1] - bg[1]) + abs(px[j + 2] - bg[2]) > 90:
            mask[i] = 1
    return w, h, mask


def grid_of(w, h, mask, rows, fill):
    """Square cells over the drawing's bounding box, and which of them are hull."""
    xs = [i % w for i in range(w * h) if mask[i]]
    ys = [i // w for i in range(w * h) if mask[i]]
    if not xs:
        return None
    x0, x1, y0, y1 = min(xs), max(xs), min(ys), max(ys)
    bw, bh = x1 - x0 + 1, y1 - y0 + 1
    cell = bh / rows
    cols = max(3, int(round(bw / cell)))
    if cols % 2 == 0:
        cols += 1  # a hull has a centreline; an even column count has no middle
    cell = bh / rows

    active = [[False] * cols for _ in range(rows)]
    counts = [[0] * cols for _ in range(rows)]
    for y in range(y0, y1 + 1):
        r = min(rows - 1, int((y - y0) / cell))
        for x in range(x0, x1 + 1):
            if not mask[y * w + x]:
                continue
            c = min(cols - 1, int((x - x0) / cell))
            counts[r][c] += 1
    area = cell * cell
    for r in range(rows):
        for c in range(cols):
            active[r][c] = counts[r][c] >= fill * area

    inside = 0
    total = 0
    for y in range(y0, y1 + 1):
        r = min(rows - 1, int((y - y0) / cell))
        for x in range(x0, x1 + 1):
            if not mask[y * w + x]:
                continue
            total += 1
            c = min(cols - 1, int((x - x0) / cell))
            if active[r][c]:
                inside += 1
    return dict(x0=x0, y0=y0, x1=x1, y1=y1, cols=cols, rows=rows, cell=cell,
                active=active, counts=counts, inside=inside, total=total)


def sections(g):
    """How many separate groups the modules fall into, and the size of each."""
    seen = [[False] * g["cols"] for _ in range(g["rows"])]
    out = []
    for r0 in range(g["rows"]):
        for c0 in range(g["cols"]):
            if not g["active"][r0][c0] or seen[r0][c0]:
                continue
            stack = [(r0, c0)]
            seen[r0][c0] = True
            n = 0
            while stack:
                r, c = stack.pop()
                n += 1
                for dr, dc in ((1, 0), (-1, 0), (0, 1), (0, -1)):
                    nr, nc = r + dr, c + dc
                    if 0 <= nr < g["rows"] and 0 <= nc < g["cols"] and \
                            g["active"][nr][nc] and not seen[nr][nc]:
                        seen[nr][nc] = True
                        stack.append((nr, nc))
            out.append(n)
    out.sort(reverse=True)
    return out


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


def preview(path, g, w, h, ch, px):
    """The drawing with the grid over it, dimmed so the lines read.

    Seeing where a cell landed is the whole point: a number cannot tell you that
    the cutter put a seam through the middle of a gun turret, and this can.
    """
    out = bytearray(w * h * 4)
    for i in range(w * h):
        j = i * ch
        a = px[j + 3] if ch == 4 else 255
        out[i * 4 + 0] = px[j] // 2
        out[i * 4 + 1] = px[j + 1] // 2
        out[i * 4 + 2] = px[j + 2] // 2
        out[i * 4 + 3] = a
    for r in range(g["rows"]):
        for c in range(g["cols"]):
            x0 = int(g["x0"] + c * g["cell"])
            y0 = int(g["y0"] + r * g["cell"])
            x1 = min(w - 1, int(g["x0"] + (c + 1) * g["cell"]))
            y1 = min(h - 1, int(g["y0"] + (r + 1) * g["cell"]))
            col = (80, 255, 120) if g["active"][r][c] else (255, 80, 80)
            for x in range(x0, x1 + 1):
                for y in (y0, y1):
                    k = (y * w + x) * 4
                    out[k:k + 3] = bytes(col)
                    out[k + 3] = 255
            for y in range(y0, y1 + 1):
                for x in (x0, x1):
                    k = (y * w + x) * 4
                    out[k:k + 3] = bytes(col)
                    out[k + 3] = 255
    write_png_rgba(path, w, h, out)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("path", help="a PNG or a directory of them")
    ap.add_argument("--rows", type=int, default=0, help="grid rows; overrides the class sidecar")
    ap.add_argument("--fill", type=float, default=0.35, help="a cell is hull at this coverage (default 0.35)")
    ap.add_argument("--preview", default="", help="write the grid drawn over each drawing")
    ap.add_argument("-v", "--verbose", action="store_true")
    args = ap.parse_args()

    files = []
    if os.path.isdir(args.path):
        files = [os.path.join(args.path, f) for f in sorted(os.listdir(args.path)) if f.endswith(".png")]
    else:
        files = [args.path]
    if not files:
        raise SystemExit(f"hull-grid: no PNGs in {args.path}")

    for f in files:
        base = os.path.basename(f)[:-4]
        rows = args.rows
        if not rows:
            side = f[:-4] + ".txt"
            cls = "frigate"
            if os.path.exists(side):
                for line in open(side, encoding="utf-8"):
                    if line.strip().startswith("class"):
                        cls = line.split("=")[1].strip()
            rows = ROWS.get(cls, 13)
        w, h, mask = read_alpha_mask(f)
        g = grid_of(w, h, mask, rows, args.fill)
        if not g:
            print(f"{base}: nothing opaque")
            continue
        secs = sections(g)
        mods = sum(sum(1 for v in row if v) for row in g["active"])
        cells = g["rows"] * g["cols"]
        print(f"{base:<24} {g['cols']:>2}x{g['rows']:<2} cells  modules {mods:>3}/{cells:<3} "
              f"sections {len(secs):>2} (largest {secs[0] if secs else 0:>3}, smallest {secs[-1] if secs else 0:>2})  "
              f"drawing inside a module {g['inside'] / max(1, g['total']):>5.1%}")
        if args.verbose:
            for r in range(g["rows"]):
                print("      " + "".join("#" if g["active"][r][c] else "." for c in range(g["cols"])))
        if args.preview:
            os.makedirs(args.preview, exist_ok=True)
            _, _, ch, px = compare_png.read_png(f)
            out = os.path.join(args.preview, base + "_grid.png")
            preview(out, g, w, h, ch, px)
            print(f"      wrote {out}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
