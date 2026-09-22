#!/usr/bin/env python3
"""hull-guns.py — where a drawn hull's guns go, and a picture to check it by.

The twelve pirate ships arrived as drawings with no rig. The engines were found
from the art, because an engine glows warm and nothing else on a ship does. Guns
do not: a turret is the same rusty metal as the deck it stands on, and a detector
that looked for "grey circles" would find the portholes.

So the mounts are derived from the hull's own structure instead, which is a thing
that can be argued about rather than guessed at:

  * a mount sits on a cell that is hull, one cell in from the silhouette edge —
    a turret stands on the deck, and a barrel at the very edge is a barrel
    hanging over the side;
  * it sits near a shoulder, meaning a row where the hull is locally wide, which
    is where the drawing has a sponson or a wing root;
  * mounts are spread along the length rather than bunched, and kept out of the
    aft quarter, which is the engines;
  * one per row per side, never two abreast on the same row, because two turrets
    touching is one turret with a seam through it.

Then it draws them on the sprite, because the only test of a placement rule like
this is whether the result looks like a ship that was built that way. A wrong gun
slot is worse than no gun slot: the hull looks right and fires from somewhere it
has no barrel.

    tools/hull-guns.py assets/ships/pirate/C-01_LIGHT_CORVETTE.png --verify out.png
    tools/hull-guns.py assets/ships/pirate/*.png --write
"""

import argparse
import glob
import importlib.util
import os
import struct
import sys
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location("hg", os.path.join(HERE, "hull-grid.py"))
hg = importlib.util.module_from_spec(spec)
spec.loader.exec_module(hg)

# How many rows a hull of each class gets. These are the numbers in
# src/game/hull_art.c and they have to stay equal to them: a preview drawn
# against a different grid is a picture of a different ship, and the first
# version of this file used 15/21/25/29/33 while the game used 9/13/15/21/25,
# so every slot it wrote was measured against a grid the game never builds.
ROWS = {"fighter": 9, "frigate": 13, "destroyer": 15, "cruiser": 21, "capital": 25,
        "corvette": 13, "battleship": 21}
# Guns by class. A fighter gets a pair, a capital gets a broadside.
GUNS = {"fighter": 2, "frigate": 3, "destroyer": 4, "cruiser": 5, "capital": 6,
        "corvette": 3, "battleship": 5}


def sidecar(path, suffix):
    return os.path.splitext(path)[0] + suffix


def read_sidecar(path):
    out = {}
    if not os.path.exists(path):
        return out
    for line in open(path):
        if "=" in line and not line.strip().startswith("#"):
            k, v = line.split("=", 1)
            out[k.strip()] = v.strip()
    return out


def find_guns(g, n_want, rows):
    """Candidate mounts, as (row, col) on the grid, best first."""
    cols = g["cols"]
    mid = (cols - 1) // 2

    # Local width per row, so a shoulder can be told from a waist.
    width = []
    edges = []
    for r in range(rows):
        on = [c for c in range(cols) if g["active"][r][c]]
        if not on:
            width.append(0)
            edges.append(None)
            continue
        width.append(on[-1] - on[0] + 1)
        edges.append((on[0], on[-1]))

    def shoulder(r):
        if edges[r] is None:
            return False
        w = width[r]
        around = [width[k] for k in (r - 1, r + 1) if 0 <= k < rows and edges[k]]
        return bool(around) and w >= max(around)

    # Forward three quarters, nose first (row 0 is the bow).
    lo, hi = max(1, rows // 12), max(2, int(rows * 0.78))
    rows_scored = []
    for r in range(lo, hi):
        if edges[r] is None:
            continue
        left, right = edges[r]
        if right - left < 2:
            continue
        w = right - left + 1
        # A shoulder is where the drawing has a sponson or a wing root, and a
        # gun wants to stand on one. Forward counts for less than that, but it
        # counts: guns that bear are guns worth having.
        score = (2.0 if shoulder(r) else 0.0) + 0.4 * (1.0 - (r - lo) / max(1.0, hi - lo)) \
                + 0.02 * min(w, 20)
        rows_scored.append((score, r, left, right, w))
    rows_scored.sort(key=lambda t: (-t[0], t[1]))

    # A battery is a row with a gun on each side of it, not a queue down one
    # flank. The first version scored cells rather than rows and broke ties by
    # column, so the left cell of every row beat the right one and then locked
    # the row out — five of a dreadnought's six mounts ended up down its port
    # side and its starboard broadside was empty. Rows are what a ship has two
    # of.
    picked = []
    for _, r, left, right, w in rows_scored:
        if len(picked) >= n_want:
            break
        if any(abs(r - pr) <= 1 for pr, _ in picked):
            continue
        room = n_want - len(picked)
        pair = w >= 5 and room >= 2
        if pair:
            picked.append((r, left + 1))
            picked.append((r, right - 1))
        else:
            # One mount on a narrow row: the side with more hull under it.
            lc, rc = left + 1, right - 1
            if not g["active"][r][rc] or (g["active"][r][lc] and (lc < cols - 1 - rc)):
                picked.append((r, lc))
            else:
                picked.append((r, rc))
    picked.sort()
    return picked, edges, width


def find_rcs(g, rows, want=4):
    """Manoeuvring thrusters: the outboard-most cells at the two ends.

    A reaction control cluster goes as far from the centre of mass as it can,
    because a thruster's authority is its lever arm. So the bow quarter and the
    stern quarter, one per side per end, and nothing amidships — a thruster in
    the middle of a hull pushes on nothing.
    """
    cols = g["cols"]
    out = []
    bands = ((max(1, rows // 12), max(2, rows // 3)),
             (max(1, int(rows * 0.66)), max(2, rows - 1)))
    for lo, hi in bands:
        for r in range(lo, hi):
            on = [c for c in range(cols) if g["active"][r][c]]
            if len(on) < 2:
                continue
            out.append((r, on[0] + 1 if on[0] + 1 in on else on[0]))
            out.append((r, on[-1] - 1 if on[-1] - 1 in on else on[-1]))
    # One per side per end: keep the extremes and drop anything within two rows
    # of something already taken, the same rule the guns use.
    # The spacing rule scales with the hull: two rows apart is a sensible gap on
    # a twenty-one-row cruiser and most of the ship on a nine-row fighter, which
    # is why fighters came out with a single thruster and losing it would have
    # halved their manoeuvring.
    gap = max(1, rows // 10)
    picked = []
    for r, c in sorted(out, key=lambda t: (t[0], -abs(t[1] - cols // 2))):
        if any(abs(r - pr) <= gap for pr, _ in picked):
            continue
        picked.append((r, c))
        if len(picked) >= want:
            break
    picked.sort()
    return picked


def to_sprite_px(g, r, c):
    """The centre of a grid cell, in sprite pixels."""
    x = g["x0"] + (c + 0.5) * g["cell"]
    y = g["y0"] + (r + 0.5) * g["cell"]
    return x, y


def radius_for(g, length_px):
    # A mount's radius in sprite pixels, scaled to the hull: a gun on a fighter
    # is a smaller object than the same gun on a dreadnought.
    r = max(2.0, g["cell"] * 0.8)
    return r


COLOURS = [(255, 90, 90), (90, 255, 120), (120, 170, 255), (255, 210, 90),
           (230, 120, 255), (120, 255, 240)]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("ships", nargs="+")
    ap.add_argument("--write", action="store_true", help="append gun lines to the .slots file")
    ap.add_argument("--verify", action="store_true", help="write a PNG with the mounts ringed")
    ap.add_argument("--quiet", action="store_true")
    args = ap.parse_args()

    paths = []
    for s in args.ships:
        # Never a picture this tool wrote: a verification image matches the same
        # glob as the artwork it was drawn from, and one run then produced
        # K-02_DREADNOUGHT.guns.guns.png.
        paths.extend(p for p in sorted(glob.glob(s)) if not p.endswith(".guns.png"))

    for path in paths:
        side = read_sidecar(sidecar(path, ".txt"))
        cls = side.get("class", "frigate")
        rows = ROWS.get(cls, 21)
        w, h, mask = hg.read_alpha_mask(path)
        g = hg.grid_of(w, h, mask, rows, 0.35)
        # The same coarsening the game applies when a hull comes out over the
        # module budget, for the same reason: the preview has to be of the grid
        # that exists.
        r = rows
        while r > 6:
            c = max(3, int(round((g["x1"] - g["x0"] + 1) / ((g["y1"] - g["y0"] + 1) / r))))
            if c % 2 == 0:
                c += 1
            if r * c <= 240:
                break
            r -= 1
        if r != rows:
            rows = r
            g = hg.grid_of(w, h, mask, rows, 0.35)
        if g is None:
            print(f"{os.path.basename(path)}: nothing opaque", file=sys.stderr)
            continue

        want = GUNS.get(cls, 3)
        picked, edges, width = find_guns(g, want, rows)
        guns = [to_sprite_px(g, r, c) for r, c in picked]
        rcs = [to_sprite_px(g, r, c) for r, c in find_rcs(g, rows)]

        if not args.quiet:
            print(f"{os.path.basename(path):34s} {cls:10s} rows {rows:2d} "
                  f"grid {g['cols']}x{g['rows']}  coverage {100.0*g['inside']/g['total']:5.1f}%  "
                  f"{len(guns)} gun(s), {len(rcs)} rcs")

        if args.verify:
            out = draw_verify(path, w, h, guns, picked, g)
            print(f"  wrote {out}")

        if args.write:
            sp = sidecar(path, ".slots")
            lines = []
            if os.path.exists(sp):
                lines = [l for l in open(sp).read().splitlines() if l.strip()]
            # Both kinds this tool owns are dropped before they are rewritten.
            # Only `gun` was, and `rcs` accumulated: two runs produced the same
            # thruster twice in one file, which is the same self-conflict that had
            # already cost the guns once when the other tool rewrote the whole
            # file without them.
            lines = [l for l in lines if not l.strip().startswith(("gun ", "rcs "))]
            lines = [l for l in lines if not l.strip().startswith("#")]
            lines.insert(0, "# written by tools/hull-slots.py (engines) and tools/hull-guns.py (guns)")
            lines.insert(1, "# x y radius, in sprite pixels, origin top-left, nose up")
            for (x, y) in guns:
                lines.append("gun %.0f %.0f %.0f" % (x, y, radius_for(g, h)))
            for (x, y) in rcs:
                lines.append("rcs %.0f %.0f %.0f" % (x, y, radius_for(g, h) * 0.7))
            open(sp, "w").write("\n".join(lines) + "\n")
            if not args.quiet:
                print(f"  wrote {sp}")


def draw_verify(path, w, h, guns, picked, g):
    """The sprite with each mount ringed, and the grid drawn over it faintly."""
    import importlib.util as ilu
    spec2 = ilu.spec_from_file_location("cp", os.path.join(HERE, "..", "godot", "tools", "compare-png.py"))
    cp = ilu.module_from_spec(spec2)
    spec2.loader.exec_module(cp)
    sw, sh, ch, spx = cp.read_png(path)
    SCALE = 3
    W, H = sw * SCALE, sh * SCALE
    canvas = bytearray(W * H * 4)
    for y in range(sh):
        for x in range(sw):
            si = (y * sw + x) * ch
            r, gg, b = spx[si], spx[si + 1], spx[si + 2]
            a = spx[si + 3] if ch == 4 else 255
            # Dim the artwork so the overlay reads.
            r, gg, b = r // 3 + 20, gg // 3 + 20, b // 3 + 24
            for dy in range(SCALE):
                base = ((y * SCALE + dy) * W + x * SCALE) * 4
                for dx in range(SCALE):
                    o = base + dx * 4
                    canvas[o] = r
                    canvas[o + 1] = gg
                    canvas[o + 2] = b
                    canvas[o + 3] = 255 if a > 0 else 0

    # The grid, so a mount can be seen to be on a cell rather than near one.
    for r in range(g["rows"]):
        for c in range(g["cols"]):
            if not g["active"][r][c]:
                continue
            x0 = int((g["x0"] + c * g["cell"]) * SCALE)
            y0 = int((g["y0"] + r * g["cell"]) * SCALE)
            x1 = int((g["x0"] + (c + 1) * g["cell"]) * SCALE)
            y1 = int((g["y0"] + (r + 1) * g["cell"]) * SCALE)
            for x in range(max(0, x0), min(W, x1)):
                for yy in (y0, y1 - 1):
                    if 0 <= yy < H:
                        o = (yy * W + x) * 4
                        canvas[o] = min(255, canvas[o] + 40)
                        canvas[o + 1] = min(255, canvas[o + 1] + 40)
                        canvas[o + 2] = min(255, canvas[o + 2] + 40)
            for y in range(max(0, y0), min(H, y1)):
                for xx in (x0, x1 - 1):
                    if 0 <= xx < W:
                        o = (y * W + xx) * 4
                        canvas[o] = min(255, canvas[o] + 40)
                        canvas[o + 1] = min(255, canvas[o + 1] + 40)
                        canvas[o + 2] = min(255, canvas[o + 2] + 40)

    def put(x, y, col):
        if 0 <= x < W and 0 <= y < H:
            o = (y * W + x) * 4
            canvas[o], canvas[o + 1], canvas[o + 2], canvas[o + 3] = col[0], col[1], col[2], 255

    for i, (x, y) in enumerate(guns):
        cx, cy = int(x * SCALE), int(y * SCALE)
        rad = int(g["cell"] * SCALE * 0.8)
        col = COLOURS[i % len(COLOURS)]
        for a in range(0, 360, 3):
            import math
            px_ = cx + int(rad * math.cos(math.radians(a)))
            py_ = cy + int(rad * math.sin(math.radians(a)))
            for t in range(2):
                put(px_, py_ + t, col)
        put(cx, cy, (255, 255, 255))

    # Never beside the artwork. `hf_hull_art_load` loads every PNG in the asset
    # directory that has a sidecar, and these previews were written next to the
    # ships — so the game spent a while flying 393x819 dreadnoughts that were
    # really three-times-scale previews of a frigate, with the labels and the
    # grid burned into the artwork. A drawing and a picture *of* the drawing must
    # not share a directory that something scans.
    out_dir = os.path.join(os.path.dirname(HERE), ".tmp", "hull-guns")
    os.makedirs(out_dir, exist_ok=True)
    out = os.path.join(out_dir, os.path.basename(path)[:-4] + ".guns.png")
    hg.write_png_rgba(out, W, H, bytes(canvas))
    return out


if __name__ == "__main__":
    main()
