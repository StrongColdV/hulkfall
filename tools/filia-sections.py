#!/usr/bin/env python3
"""filia-sections.py — paint Filia's compartment map from her own technical sheet.

The game reads a hull's anatomy from two places: the shape of its drawing, which
is guessed at, and a section map painted over it, which is not. Every guess the
game makes about a drawn hull — the armour is the outer ring, the reactor is
near the middle, the magazines are inboard of the mounts — is a good guess about
a ship nobody has described. Filia *has* been described. Her sheet carries a
numbered compartment table, an armour scheme with a thickness for every zone,
and a list of what is where:

    panel 1/3, units from the nose           panel 2, armour thickness
      0–21   nose armour, one monolith         9–12  nose
     21–45   citadel / CIC                     7–9   upper and centre
    35–45    main turret, 35–45% of length     5–7   sides
     45–62   ammunition magazine               4–6   stern
     62–82   engineering, power and drive      3–4   decks
     82–100  two main engines, recessed

That is a description of a ship, so it is written here as one: zones in the
sheet's own units, armour thicknesses from the sheet's own table, and the three
guns, two nozzles and eight thrusters taken from the mounts in the hull's JSON —
the same file the game reads them from, so a moved mount cannot end up painted
in one place and fired from another.

    tools/filia-sections.py assets/ships/player/FILIA.png \
                            assets/ships/player/FILIA.json \
                            --out assets/ships/player/FILIA.sections.png \
                            --preview /tmp/filia-sections.png

The map is painted in the drawing's own pixels: a pixel's zone follows from how
far along the hull it is, in units, and never from the grid the game happens to
cut the drawing into. That matters, because it is the one thing here that is
allowed to change — the drawn-hull loader sizes its cells from the class's row
count and coarsens them again when a hull comes out over the module budget — and
a compartment table that had to be re-derived every time the grid moved would be
a compartment table that was wrong in between.
"""

import argparse
import importlib.util
import json
import os
import struct
import sys
import zlib
from collections import deque

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "godot", "tools"))

# The shipyard's palette, exactly as src/game/hull_art.c carries it: these
# colours are the contract between whoever paints a map and the loader that
# reads one back, and a map painted in a colour the loader does not know is a
# map that reads as nothing at all.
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

# The sheet's armour scheme, as a thickness in units for each stretch of the
# hull. It falls from bow to stern, which is what makes a ship worth attacking
# from behind, and it is the sheet's numbers rather than a curve fitted to them.
ARMOUR = [(0.0, 10.0), (21.0, 8.0), (45.0, 7.0), (62.0, 6.0), (82.0, 5.0)]

# The compartments, measured off the sheet's own component table: every one is
# given as a station along the hull and a width, in the units the sheet draws the
# ship in. A compartment is a strip down the middle that stops short of the
# armour — a citadel that reached the plating would not be a citadel — and the
# widths are the sheet's (13 units for the magazine, 30 for engineering) rather
# than the whole beam.
#
# The order matters: the first entry that contains a station wins, so the small
# rooms are listed where they overlap the big stretches around them.
COMPARTMENTS = [
    # name, from, to, kind, half-width in units
    (0.0, 21.0, "armor_heavy", 99.0),   # the nose: one monolith, armour all through
    (27.0, 32.5, "bridge", 3.0),        # CIC, X=0 Y=+20 L=16 W=30 on the sheet
    (48.0, 58.0, "magazine", 5.0),      # handling rooms, X=0 Y=-5 L=17 W=13
    (66.0, 73.0, "reactor", 3.6),       # power and drive, in the engineering section
    (74.0, 80.0, "fuel", 4.6),          # bunkerage between the plant and the nozzles
    (82.0, 100.0, "structure", 0.0),    # the engine rooms: filled by the mounts
]

# A keel: structural bulkheads run the length of the ship, and the damage model
# needs them — a hull with no spine cannot break in half, it can only be eaten.
# It is painted under the compartments rather than over them, so a handling room
# or a power plant interrupts the spine instead of being split by it.
KEEL_HALF = 2.6


def write_png_rgba(path, w, h, px):
    raw = b"".join(b"\x00" + bytes(px[y * w * 4:(y + 1) * w * 4]) for y in range(h))

    def chunk(tag, body):
        return (struct.pack(">I", len(body)) + tag + body
                + struct.pack(">I", zlib.crc32(tag + body) & 0xFFFFFFFF))

    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n"
                + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0))
                + chunk(b"IDAT", zlib.compress(raw, 9))
                + chunk(b"IEND", b""))


def read_png(path):
    spec = importlib.util.spec_from_file_location(
        "compare_png", os.path.join(HERE, "..", "godot", "tools", "compare-png.py"))
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod.read_png(path)


def pack_hfyard(ship_json, sprite_png, sections_png, out):
    """The shipyard's own project file, so the hull can be opened and edited.

    The editor's format is the ship's description with both pictures carried
    inside it as data URLs — a project that referenced two files beside it would
    be a project that breaks the moment it is mailed to anyone. Everything the
    JSON says is kept as it is, including the fields the editor does not draw
    (the mounts' own arcs): a project that was opened and exported again must not
    come back with less in it than it went in with.
    """
    import base64
    ship = json.load(open(ship_json, encoding="utf-8"))
    project = dict(ship)
    project["format"] = "hulkfall-shipyard/1"

    def url(path):
        with open(path, "rb") as f:
            return "data:image/png;base64," + base64.b64encode(f.read()).decode("ascii")

    project["hull"] = url(sprite_png)
    project["sections"] = url(sections_png)
    with open(out, "w", encoding="utf-8") as f:
        json.dump(project, f, ensure_ascii=False)
        f.write("\n")
    print("  project: %s (%d mounts)" % (out, len(ship.get("mounts", []))))


def depth_inside(w, h, alpha, floor=127):
    """How deep inside the drawing each opaque pixel is, in pixels.

    A breadth-first fill from every transparent pixel at once, which gives the
    exact distance to the nearest edge — an erosion by hand would give the same
    thing one ring at a time and cost the same, and this way the armour can be
    asked for in the sheet's units rather than in whole pixels of erosion.

    Only opaque pixels are entered, so the number that comes back is the
    distance to the silhouette and not to the canvas: the margin of an export is
    not an edge of the ship.
    """
    INF = 1 << 30
    dist = [INF] * (w * h)
    q = deque()
    for y in range(h):
        row = y * w
        for x in range(w):
            if alpha[row + x] <= floor:
                continue
            edge = (x == 0 or y == 0 or x == w - 1 or y == h - 1
                    or alpha[row + x - 1] <= floor or alpha[row + x + 1] <= floor
                    or alpha[row + x - w] <= floor or alpha[row + x + w] <= floor)
            if edge:
                dist[row + x] = 1
                q.append(row + x)
    while q:
        p = q.popleft()
        d = dist[p] + 1
        x, y = p % w, p // w
        for np in ((p - 1, x > 0), (p + 1, x + 1 < w), (p - w, y > 0), (p + w, y + 1 < h)):
            i, ok = np
            if not ok or alpha[i] <= floor or dist[i] <= d:
                continue
            dist[i] = d
            q.append(i)
    return dist


def armour_at(units_from_nose):
    """The sheet's thickness for a station along the hull."""
    t = ARMOUR[0][1]
    for start, thick in ARMOUR:
        if units_from_nose >= start:
            t = thick
    return t


def compartment_at(units_from_nose):
    for a, b, kind, half in COMPARTMENTS:
        if a <= units_from_nose < b:
            return kind, half
    return COMPARTMENTS[-1][2], COMPARTMENTS[-1][3]


def paint(sprite_png, ship_json, out, preview):
    w, h, ch, px = read_png(sprite_png)
    if ch != 4:
        raise SystemExit("filia-sections: %s has no alpha channel" % sprite_png)
    alpha = px[3::4]
    ship = json.load(open(ship_json, encoding="utf-8"))
    length = float(ship.get("length", 0.0))
    if length <= 0.0:
        raise SystemExit("filia-sections: %s has no length" % ship_json)
    mounts = ship.get("mounts", [])

    # Units to pixels. The drawing is the hull's whole length nose to tail with
    # no margin — the cut that produced it fitted it to the grid — so the
    # vertical axis of the file *is* the ship's length.
    per_unit = h / length
    mid_x = w * 0.5

    dist = depth_inside(w, h, alpha)
    body = bytearray(w * h * 4)
    counts = {}

    def put(x, y, kind):
        if x < 0 or y < 0 or x >= w or y >= h:
            return
        i = y * w + x
        if alpha[i] <= 127:
            return
        r, g, b = RGB[kind]
        d = i * 4
        body[d], body[d + 1], body[d + 2], body[d + 3] = r, g, b, 255
        counts[kind] = counts.get(kind, 0) + 1

    for y in range(h):
        units = (y + 0.5) / per_unit
        shell = armour_at(units) * per_unit
        kind, half = compartment_at(units)
        half_px = half * per_unit
        keel = KEEL_HALF * per_unit
        for x in range(w):
            i = y * w + x
            if alpha[i] <= 127:
                continue
            dx = abs((x + 0.5) - mid_x)
            if dist[i] <= shell:
                put(x, y, "armor")
            elif kind == "armor_heavy":
                put(x, y, "armor_heavy")
            elif dx <= half_px:
                put(x, y, kind)
            elif dx <= keel:
                # The ship is built on this, and the damage model breaks her in
                # half along it.
                put(x, y, "spar")
            else:
                put(x, y, "structure")

    # The mounts, last and over everything: a nozzle is not armour, and the
    # loader is told where a gun is by the same file this reads.
    for m in mounts:
        t = m.get("type")
        r = max(2.0, float(m.get("r", 6.0)))
        cx, cy = float(m.get("x", 0.0)), float(m.get("y", 0.0))
        kind = {"engine": "engine", "gun": "weapon", "rcs": "rcs"}.get(t)
        if not kind:
            continue
        for y in range(int(cy - r), int(cy + r) + 1):
            for x in range(int(cx - r), int(cx + r) + 1):
                if (x - cx) ** 2 + (y - cy) ** 2 > r * r:
                    continue
                put(x, y, kind)

    write_png_rgba(out, w, h, body)
    total = sum(counts.values())
    print("  %s: %dx%d, %d opaque px mapped" % (out, w, h, total))
    for kind, _ in KINDS:
        if counts.get(kind):
            print("    %-12s %6d px  %5.1f%%" % (kind, counts[kind], 100.0 * counts[kind] / total))
    if preview:
        # The map over the artwork, at half size, so a wrong compartment is a
        # thing that can be looked at rather than argued about.
        pw, ph = w // 2, h // 2
        mix = bytearray(pw * ph * 4)
        for y in range(ph):
            for x in range(pw):
                s = ((y * 2) * w + x * 2) * 4
                d = (y * pw + x) * 4
                if body[s + 3] == 0:
                    continue
                mix[d] = (body[s] + px[s]) // 2
                mix[d + 1] = (body[s + 1] + px[s + 1]) // 2
                mix[d + 2] = (body[s + 2] + px[s + 2]) // 2
                mix[d + 3] = 255
        write_png_rgba(preview, pw, ph, mix)
        print("  preview: %s" % preview)
    return total


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("sprite", help="the hull's own PNG, nose up")
    ap.add_argument("ship", help="its JSON, for the length and the mounts")
    ap.add_argument("--out", required=True, help="where to write the section map")
    ap.add_argument("--preview", default=None, help="the map over the art, half size")
    ap.add_argument("--hfyard", default=None, help="write the shipyard's own project file here")
    args = ap.parse_args()
    paint(args.sprite, args.ship, args.out, args.preview)
    if args.hfyard:
        pack_hfyard(args.ship, args.sprite, args.out, args.hfyard)


if __name__ == "__main__":
    main()
