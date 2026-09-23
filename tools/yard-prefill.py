#!/usr/bin/env python3
"""yard-prefill.py — a reference picture in, a ship ready to mark up out.

A screenshot of a ship is not a hull. It has no alpha, so the shipyard sees a
rectangle; it is a few hundred pixels too wide to be a hull the game can afford;
it is lying on its side, while every hull in this game flies nose up; and it
usually has something else in the corner of the frame — a label, a legend, an
inset drawing of a gun.

So this does the four boring things and hands back a project the shipyard opens:

  * the background is flooded away from the border (colour distance, so a grid
    or a gradient in the backdrop goes with it) and the largest remaining
    connected region is kept, which is the ship and not the inset;
  * the ship is cropped to that region, rotated so its nose points up, and
    scaled to a hull-sized sprite;
  * armour is laid along the contour **and on every cell the silhouette only
    partly covers** — the fiddly bits are the whole reason outlining by hand is
    miserable, and a cell with 20 % of a wing in it must be armour, not nothing;
  * frame, engines and a reactor are guessed, and the bridge is deliberately not:
    that is the one decision the tool will not make for you.

Out comes NAME.hfyard (open it with «открыть проект») and, beside it, the three
files the game reads: NAME.png, NAME.sections.png, NAME.json.

    tools/yard-prefill.py PICTURE.png --name K-03_BROADSIDE [--out DIR]
"""

import argparse
import base64
import importlib.util
import json
import os
import struct
import sys
import zlib
from collections import deque

HERE = os.path.dirname(os.path.abspath(__file__))

# The shipyard's palette. The colours are the contract between the editor and the
# loader in the game, so they are written here exactly as they are written there.
KINDS = [
    ("armor", "#5b6472"),
    ("armor_heavy", "#39404c"),
    ("structure", "#7d6a52"),
    ("spar", "#a2844f"),
    ("weapon", "#c2503c"),
    ("engine", "#3f8f5a"),
    ("reactor", "#c9a227"),
    ("bridge", "#7a5cc0"),
    ("fuel", "#b06a2c"),
    ("magazine", "#8c2f2f"),
    ("hangar", "#3d7fa8"),
    ("sensor", "#59a6a0"),
    ("rcs", "#8a8f9e"),
]
RGB = {k: (int(c[1:3], 16), int(c[3:5], 16), int(c[5:7], 16)) for k, c in KINDS}
CELL = 16


def load_png(path):
    spec = importlib.util.spec_from_file_location(
        "compare_png", os.path.join(HERE, "..", "godot", "tools", "compare-png.py"))
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    w, h, ch, px = mod.read_png(path)
    return w, h, ch, px


def png_rgba(w, h, px):
    raw = b"".join(b"\x00" + bytes(px[y * w * 4:(y + 1) * w * 4]) for y in range(h))

    def chunk(tag, body):
        blob = tag + body
        return struct.pack(">I", len(body)) + blob + struct.pack(">I", zlib.crc32(blob) & 0xFFFFFFFF)

    return (b"\x89PNG\r\n\x1a\n"
            + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0))
            + chunk(b"IDAT", zlib.compress(raw, 6))
            + chunk(b"IEND", b""))


def silhouette(w, h, ch, px, tolerance):
    """1 where the picture is the ship: the backdrop is flooded from the border.

    Flooded rather than thresholded, because a ship has dark pixels of its own —
    vents, shadowed plating, the inside of a barrel — and a threshold puts holes
    in them. Only backdrop that is *connected to the edge* of the frame and close
    to the colour of its corners counts as background.
    """
    corners = []
    for cy in (0, h - 1):
        for cx in (0, w - 1):
            i = (cy * w + cx) * ch
            corners.append(px[i:i + 3])
    bg = [sum(c[k] for c in corners) // 4 for k in range(3)]

    def is_bg(i):
        dr = px[i] - bg[0]
        dg = px[i + 1] - bg[1]
        db = px[i + 2] - bg[2]
        return dr * dr + dg * dg + db * db <= tolerance * tolerance

    solid = bytearray(w * h)
    for p in range(w * h):
        solid[p] = 0 if is_bg(p * ch) else 1

    # The largest connected region, so a legend in the corner of the frame is not
    # part of the ship. Eight-way, because a diagonal panel join is a join.
    seen = bytearray(w * h)
    best = []
    for start in range(w * h):
        if not solid[start] or seen[start]:
            continue
        seen[start] = 1
        region = []
        queue = deque([start])
        while queue:
            p = queue.popleft()
            region.append(p)
            x, y = p % w, p // w
            for dy in (-1, 0, 1):
                ny = y + dy
                if ny < 0 or ny >= h:
                    continue
                for dx in (-1, 0, 1):
                    nx = x + dx
                    if nx < 0 or nx >= w:
                        continue
                    q = ny * w + nx
                    if solid[q] and not seen[q]:
                        seen[q] = 1
                        queue.append(q)
        if len(region) > len(best):
            best = region
    keep = bytearray(w * h)
    for p in best:
        keep[p] = 1
    return keep, best


def crop_rotate_scale(w, h, ch, px, mask, target_h):
    xs = [p % w for p in range(w * h) if mask[p]]
    ys = [p // w for p in range(w * h) if mask[p]]
    x0, x1, y0, y1 = min(xs), max(xs), min(ys), max(ys)
    cw, chh = x1 - x0 + 1, y1 - y0 + 1

    # Nose left in the picture, nose up in the game: rotate a quarter turn
    # clockwise, which is what turns a west-facing ship to a north-facing one.
    rw, rh = chh, cw
    alpha = bytearray(rw * rh)
    for y in range(chh):
        for x in range(cw):
            if not mask[(y0 + y) * w + (x0 + x)]:
                continue
            alpha[x * rw + (chh - 1 - y)] = 255

    k = target_h / float(rh)
    ow, oh = max(1, int(round(rw * k))), target_h
    out = bytearray(ow * oh * 4)
    for y in range(oh):
        sy = min(rh - 1, int(y / k))
        for x in range(ow):
            sx = min(rw - 1, int(x / k))
            if not alpha[sy * rw + sx]:
                continue
            # The picture's own colour, so the hull looks like the ship it came
            # from; nearest neighbour, because blurring pixel art is worse than
            # keeping it.
            oi = (y * ow + x) * 4
            si = (sy * rw + sx)
            out[oi] = 200
            out[oi + 1] = 200
            out[oi + 2] = 205
            out[oi + 3] = 255
    # The colour, sampled from the source at the same place, so the sprite is the
    # author's artwork and not a grey stamp of it.
    for y in range(oh):
        sy = min(rh - 1, int(y / k))
        for x in range(ow):
            sx = min(rw - 1, int(x / k))
            if not alpha[sy * rw + sx]:
                continue
            # Back through the rotation into the original coordinates.
            ox, oy = x0 + sy, y0 + (chh - 1 - sx)
            si = (oy * w + ox) * ch
            oi = (y * ow + x) * 4
            out[oi] = px[si]
            out[oi + 1] = px[si + 1]
            out[oi + 2] = px[si + 2]
            out[oi + 3] = 255
    return ow, oh, out


def cells_of(w, h, rgba):
    cols, rows = (w + CELL - 1) // CELL, (h + CELL - 1) // CELL
    cover = [[0.0] * cols for _ in range(rows)]
    for cy in range(rows):
        for cx in range(cols):
            n = 0
            for y in range(cy * CELL, min(h, (cy + 1) * CELL)):
                row = y * w * 4
                for x in range(cx * CELL, min(w, (cx + 1) * CELL)):
                    if rgba[row + x * 4 + 3] > 24:
                        n += 1
            cover[cy][cx] = n / float(CELL * CELL)
    return cover, cols, rows


def paint_map(cover, cols, rows):
    """The mark-up: armour on the contour, frame inside, engines aft.

    Every cell with silhouette in it gets *something*. A cell the wing passes
    through at 15 % coverage is armour: leaving it blank is how a hull ends up
    with unmarked pixels along exactly the fiddly edges that are hard to draw.
    """
    kinds = [["structure" if cover[r][c] > 0 else None for c in range(cols)] for r in range(rows)]
    for r in range(rows):
        for c in range(cols):
            if cover[r][c] <= 0:
                continue
            edge = cover[r][c] < 0.985
            for dr, dc in ((-1, 0), (1, 0), (0, -1), (0, 1)):
                nr, nc = r + dr, c + dc
                if nr < 0 or nc < 0 or nr >= rows or nc >= cols or cover[nr][nc] <= 0:
                    edge = True
            if edge:
                kinds[r][c] = "armor"
    # Engines: the aft rows, which the rotation put at the bottom of the sprite.
    for r in range(rows - 1, max(-1, rows - 4), -1):
        for c in range(cols):
            if kinds[r][c]:
                kinds[r][c] = "engine"

    # A keel down the centre line, and the things that live on it.
    #
    # Not decoration: the damage model counts spars to decide that a hull's frame
    # has failed and the break-up fuse should light, so a ship that is all
    # plating can never come apart — the editor says as much under «проверить
    # корабль», and a person outlining a contour by hand has no reason to know
    # it. A carrier of a hull is only four or five cells wide here anyway, so
    # without this the whole ship is armour.
    keel = []
    for r in range(rows):
        marked = [c for c in range(cols) if kinds[r][c] and kinds[r][c] != "engine"]
        if not marked:
            continue
        mid = marked[len(marked) // 2]
        if kinds[r][mid] == "armor":
            kinds[r][mid] = "spar"
        keel.append((r, mid))
    if keel:
        mid_row, mid_col = keel[len(keel) // 2]
        kinds[mid_row][mid_col] = "reactor"
        # A magazine fore and aft of the reactor, and bunkerage by the nozzles:
        # the generator's own arrangement, and the reason a hull can come apart
        # in one hit or burn while it is already dying.
        for step in (-3, 3):
            i = len(keel) // 2 + step
            if 0 <= i < len(keel):
                r, c = keel[i]
                if kinds[r][c] == "spar":
                    kinds[r][c] = "magazine"
        for i in range(len(keel) - 1, max(-1, len(keel) - 4), -1):
            r, c = keel[i]
            if kinds[r][c] == "spar":
                kinds[r][c] = "fuel"
                break
    return kinds


def map_png(w, h, kinds, cols, rows):
    px = bytearray(w * h * 4)
    for r in range(rows):
        for c in range(cols):
            kind = kinds[r][c]
            if not kind:
                continue
            col = RGB[kind]
            for y in range(r * CELL, min(h, (r + 1) * CELL)):
                row = y * w * 4
                for x in range(c * CELL, min(w, (c + 1) * CELL)):
                    i = row + x * 4
                    px[i], px[i + 1], px[i + 2], px[i + 3] = col[0], col[1], col[2], 255
    return bytes(px)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("picture")
    ap.add_argument("--name", default=None, help="hull name; default is the file's stem")
    ap.add_argument("--out", default=".", help="where the files go")
    ap.add_argument("--height", type=int, default=384, help="hull height in pixels, nose to tail")
    ap.add_argument("--class", dest="size_class", default="cruiser",
                    choices=["fighter", "frigate", "destroyer", "cruiser", "capital"])
    ap.add_argument("--length", type=float, default=120.0, help="hull length in world units")
    ap.add_argument("--tolerance", type=float, default=30.0, help="how far from the corner colour is backdrop")
    args = ap.parse_args()

    name = (args.name or os.path.splitext(os.path.basename(args.picture))[0]).upper()
    w, h, ch, px = load_png(args.picture)
    mask, region = silhouette(w, h, ch, px, args.tolerance)
    if not region:
        raise SystemExit("yard-prefill: the picture is all backdrop")

    ow, oh, rgba = crop_rotate_scale(w, h, ch, px, mask, args.height)
    cover, cols, rows = cells_of(ow, oh, rgba)
    kinds = paint_map(cover, cols, rows)

    solid = sum(1 for r in range(rows) for c in range(cols) if cover[r][c] > 0)
    marked = sum(1 for r in range(rows) for c in range(cols) if kinds[r][c])
    armour = sum(1 for r in range(rows) for c in range(cols) if kinds[r][c] == "armor")
    filled = sum(cover[r][c] for r in range(rows) for c in range(cols))

    hull_png = png_rgba(ow, oh, rgba)
    map_px = map_png(ow, oh, kinds, cols, rows)
    sec_png = png_rgba(ow, oh, map_px)
    mounts = []
    for c in range(cols):
        if kinds[rows - 1][c] == "engine" or kinds[rows - 2][c] == "engine":
            mounts.append({"type": "engine", "x": c * CELL + CELL // 2, "y": (rows - 1) * CELL + CELL // 2, "r": 7})

    os.makedirs(args.out, exist_ok=True)
    stem = os.path.join(args.out, name)
    with open(stem + ".png", "wb") as f:
        f.write(hull_png)
    with open(stem + ".sections.png", "wb") as f:
        f.write(sec_png)

    def url(blob):
        return "data:image/png;base64," + base64.b64encode(blob).decode("ascii")

    ship = {
        "format": "hulkfall-ship/1",
        "name": name,
        "class": args.size_class,
        "faction": "pirate",
        "length": args.length,
        "hp_mul": 1.0,
        "speed_mul": 1.0,
        "turn_mul": 1.0,
        "description": "контур, каркас и сопла расставлены yard-prefill: мостик и орудия — за тобой",
        "sections_from": "prefill",
        "size": {"w": ow, "h": oh},
        "sections": [{"kind": k, "rgb": c} for k, c in KINDS],
        "mounts": mounts,
    }
    with open(stem + ".json", "w", encoding="utf-8") as f:
        json.dump(ship, f, ensure_ascii=False, indent=2)
        f.write("\n")
    project = dict(ship)
    project["format"] = "hulkfall-shipyard/1"
    project["hull"] = url(hull_png)
    project["sections"] = url(sec_png)
    with open(stem + ".hfyard", "w", encoding="utf-8") as f:
        json.dump(project, f, ensure_ascii=False)
        f.write("\n")

    print("  %s: %dx%d px, %dx%d cells" % (name, ow, oh, cols, rows))
    print("  силуэт: %d клеток, из них размечено %d (%.1f%%), брони %d" %
          (solid, marked, 100.0 * marked / max(1, solid), armour))
    print("  закрытие силуэта разметкой: %.1f%%" % (100.0 * filled / max(1, solid)))
    print("  записано: %s.hfyard, %s.png, %s.sections.png, %s.json" % (name, name, name, name))


if __name__ == "__main__":
    main()
