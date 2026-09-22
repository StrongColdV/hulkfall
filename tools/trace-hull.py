#!/usr/bin/env python3
"""trace-hull.py — turn a drawing of a ship into the ship.

A hull in this game is not a picture. It is a silhouette curve: one half-width
per row, nose to tail, from which the generator derives the armour rings, the
greebles, the panel lines, the engine nozzles and — the part that matters — the
module grid the destruction model cuts the ship into. That is why a drawing
cannot simply be dropped in: what the game needs from a drawing is its outline,
as numbers, and getting those numbers by hand is counting pixels in an image
editor, which is a bad use of anybody's evening.

So this reads a drawing and writes the numbers.

    tools/trace-hull.py assets/hulls/
    tools/trace-hull.py assets/hulls/ --check     # fail if the .inc is stale

What it wants:

  * **A top-down view with the nose pointing up.** The row order is the ship's
    length, and row zero is the bow.
  * **Left-right symmetry.** A half-width is one number for both sides, so the
    hull is mirrored about its centreline. A drawing that is not symmetric is
    measured on both sides and the wider one is kept, and the asymmetry is
    reported rather than silently averaged away.
  * **PNG**, any size. Transparent background, or a flat background colour that
    is the same in all four corners.
  * Optionally a second file, `NAME_wing.png`, showing the hull *with* its wing
    plates. Where the two agree there is no wing; where they differ, the plates
    are drawn — and detached — as their own surfaces. Without it the ship has
    no wings, which is a perfectly good ship.

And optionally `NAME.txt` beside it for the numbers that are decisions rather
than measurements:

    faction   = hegemony
    class     = cruiser
    archetype = tower
    mark      = battery
    guns      = 7
    engines   = 3
    plating   = 2
    hp_total  = 9000

Anything left out is defaulted from the class. `--templates` writes the .txt
files with the defaults filled in so there is something to edit.

It writes src/game/hull_art.inc, which ship.c includes inside its named-hull
table, so adding a ship never means editing C by hand — and re-tracing never
means splicing a file that has already been spliced. `make hulls` regenerates
it and `make check-hulls` fails when it is out of date, the same way the
snapshot layout is generated and checked.

Every hull it traces is checked by rebuilding the silhouette from the numbers
it just produced and measuring how much of the original drawing it covers. A
trace that misses is reported as a miss, with the number, rather than becoming
a ship that is subtly the wrong shape.
"""

import argparse
import os
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "godot", "tools"))
import importlib.util

_spec = importlib.util.spec_from_file_location(
    "compare_png",
    os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "godot", "tools", "compare-png.py"),
)
compare_png = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(compare_png)

ROOT = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
# Two files and not one, because C has no way to declare an array inside the
# initialiser of another one: the drawings' arrays have to be at file scope
# before the table, and their rows have to be inside it. A single include that
# tried to be both failed to compile with "expected expression before static",
# which is a clear enough error and still a minute of my life.
OUT_DATA = os.path.join(ROOT, "src", "game", "hull_art_data.inc")
OUT_ROWS = os.path.join(ROOT, "src", "game", "hull_art_rows.inc")

# What a hull of each class is, before anybody says otherwise. Rows is the
# resolution of the silhouette — how many numbers describe the shape — and the
# named hulls in ship.c run 15 to 25 of them. HP is the middle of the band the
# named table occupies for that class; the self-test re-measures a rolled hull
# of the class and fails if a named one is more than a step away from it, so a
# wrong number here is caught by the build rather than by a player.
CLASSES = {
    "fighter": dict(cols=9, rows=9, length=34.0, hp=900.0),
    "frigate": dict(cols=9, rows=13, length=58.0, hp=2200.0),
    "destroyer": dict(cols=9, rows=15, length=88.0, hp=5200.0),
    "cruiser": dict(cols=11, rows=21, length=126.0, hp=9000.0),
    "capital": dict(cols=13, rows=25, length=180.0, hp=30000.0),
}
# The header can only carry what the enum can name, so an unknown class is a
# typo to report rather than a size to guess.
ARCHETYPES = ["mono", "tower", "spine", "outrigger", "ram", "deck"]
MARKS = ["patchwork", "forge", "battery", "spinal", "ribs", "hangar", "hive", "gothic"]
FACTIONS = ["pirate", "hegemony", "tri", "ludd", "swarm", "remnant"]


def load_mask(path):
    """Opaque pixels as a set of (x, y), plus the image size.

    Alpha decides it when there is an alpha channel, because that is what a
    drawing of a ship on a transparent background actually means. With no alpha
    the background is taken to be the colour of the four corners, and a pixel is
    part of the ship when it is far enough from it — which handles both a white
    sheet and a black one without being told which.
    """
    w, h, ch, px = compare_png.read_png(path)
    if ch == 4:
        bg = None
        opaque = lambda i: px[i * 4 + 3] >= 128  # noqa: E731
    else:
        def corner(x, y):
            j = (y * w + x) * ch
            return (px[j], px[j + 1], px[j + 2])

        bg = corner(0, 0)
        for cx, cy in ((w - 1, 0), (0, h - 1), (w - 1, h - 1)):
            if corner(cx, cy) != bg:
                bg = None
                break

        def opaque(i):
            j = i * ch
            if bg is None:
                # No agreement about the background, so fall back on "not black",
                # which is the other thing a ship is usually drawn on.
                return px[j] + px[j + 1] + px[j + 2] > 96
            d = abs(px[j] - bg[0]) + abs(px[j + 1] - bg[1]) + abs(px[j + 2] - bg[2])
            return d > 96

    mask = set()
    for i in range(w * h):
        if opaque(i):
            mask.add((i % w, i // w))
    return w, h, mask


def asymmetric_share(w, h, mask):
    """How much of the drawing does not match its own mirror image."""
    if not mask:
        return 0.0
    xs = [p[0] for p in mask]
    cx2 = min(xs) + max(xs)
    miss = 0
    for (x, y) in mask:
        if (cx2 - x, y) not in mask:
            miss += 1
    return miss / len(mask)


def trace(mask, rows):
    """The silhouette: one half-width per band, nose first, as cells 0..100.

    The nose is the top of the drawing. Each band's half-width is the farthest
    covered pixel from the centreline anywhere in that band, on either side and
    whichever is wider — so a drawing that is not quite symmetric is measured by
    its widest side rather than by an average that is wrong on both.
    """
    if not mask:
        return None
    xs = [p[0] for p in mask]
    ys = [p[1] for p in mask]
    x0, x1, y0, y1 = min(xs), max(xs), min(ys), max(ys)
    cx = (x0 + x1) / 2.0
    span = y1 - y0 + 1
    half_px = []
    for r in range(rows):
        a = y0 + span * r // rows
        b = y0 + span * (r + 1) // rows
        best = 0.0
        for (x, y) in mask:
            if a <= y < b:
                d = abs(x - cx)
                if d > best:
                    best = d
        half_px.append(best)
    peak = max(half_px) if half_px else 0.0
    if peak <= 0.0:
        return None
    cells = [int(round(100.0 * v / peak)) for v in half_px]
    if cells[0] <= 0:
        cells[0] = 1  # a bow of exactly zero cells is a hull with no nose
    return dict(x0=x0, x1=x1, y0=y0, y1=y1, half_px=half_px, peak=peak, cells=cells, rows=rows)


def coverage(mask, t):
    """What fraction of the drawing the traced silhouette actually covers.

    The check the whole file exists for. `cells` is a percentage of the peak
    half-width rounded to an integer, so it is lossy by construction, and this
    says by how much: a hull at 27 rows whose drawing is covered 0.94 is the
    shape somebody drew, and one at 0.55 is a different ship wearing its name.
    IoU rather than a plain ratio, because a trace that is too *fat* is as wrong
    as one that is too thin and a plain ratio would not notice.
    """
    inter = 0
    union = 0
    for (x, y) in mask:
        r = (y - t["y0"]) * t["rows"] // max(1, t["y1"] - t["y0"] + 1)
        r = min(t["rows"] - 1, max(0, r))
        half = t["cells"][r] / 100.0 * t["peak"]
        cx = (t["x0"] + t["x1"]) / 2.0
        if abs(x - cx) <= half:
            inter += 1
    # The union: every pixel in either. Counted as the drawing's pixels plus the
    # traced shape's pixels outside it, which is what a full reconstruction
    # would give without materialising the second mask.
    covered = set()
    cx = (t["x0"] + t["x1"]) / 2.0
    span = t["y1"] - t["y0"] + 1
    for r in range(t["rows"]):
        a = t["y0"] + span * r // t["rows"]
        b = t["y0"] + span * (r + 1) // t["rows"]
        half = t["cells"][r] / 100.0 * t["peak"]
        for y in range(a, b):
            for x in range(int(cx - half), int(cx + half) + 1):
                covered.add((x, y))
    union = len(covered | mask)
    return inter / union if union else 0.0


def write_png(path, w, h, rgb):
    """A greyscale PNG, no dependencies. Used only for the preview."""
    import struct
    import zlib

    raw = b"".join(b"\x00" + bytes(rgb[y * w:(y + 1) * w]) for y in range(h))

    def chunk(t, d):
        c = t + d
        return struct.pack(">I", len(d)) + c + struct.pack(">I", zlib.crc32(c) & 0xFFFFFFFF)

    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n"
                + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 0, 0, 0, 0))
                + chunk(b"IDAT", zlib.compress(raw, 6))
                + chunk(b"IEND", b""))


def preview(mask, t, path):
    """The drawing, the traced silhouette, and the drawing over the silhouette.

    Three panels because the number `coverage` reports is not the same thing as
    seeing where a trace missed: a fill that is right everywhere except the wing
    roots scores well and is still the wrong ship. White is the drawing, mid grey
    is what the trace covers, and the overlap is drawn brighter than either, so a
    strip of plain white is a place the trace failed to reach and a strip of plain
    grey is a place it invented.
    """
    x0, x1, y0, y1 = t["x0"], t["x1"], t["y0"], t["y1"]
    w, h = x1 - x0 + 3, y1 - y0 + 3
    cx = (x0 + x1) / 2.0
    span = y1 - y0 + 1
    covered = set()
    for r in range(t["rows"]):
        a = y0 + span * r // t["rows"]
        b = y0 + span * (r + 1) // t["rows"]
        half = t["cells"][r] / 100.0 * t["peak"]
        for y in range(a, b):
            for x in range(int(cx - half), int(cx + half) + 1):
                covered.add((x, y))
    panel = []
    for (name, sel) in (("drawing", mask), ("traced", covered), ("both", None)):
        img = [0] * (w * h)
        for (x, y) in (mask if name == "drawing" else covered if name == "traced" else mask | covered):
            if x0 - 1 <= x <= x1 + 1 and y0 - 1 <= y <= y1 + 1:
                inside = (x, y) in mask and (x, y) in covered
                v = 235 if inside else (150 if (x, y) in covered else 90)
                img[(y - y0 + 1) * w + (x - x0 + 1)] = v
        panel.append(img)
    flat = []
    for y in range(h):
        row = []
        for p in panel:
            row.extend(p[y * w:(y + 1) * w])
            row.extend([0] * 4)
        flat.extend(row[:-4])
    write_png(path, w * 3 + 8, h, flat)


def read_sidecar(path, size_class):
    cfg = dict(CLASSES[size_class])
    cfg["faction"] = "pirate"
    cfg["class"] = size_class
    cfg["archetype"] = "mono"
    cfg["mark"] = "patchwork"
    cfg["guns"] = 4
    cfg["engines"] = 2
    cfg["plating"] = 2
    cfg["elite"] = "false"
    if not os.path.exists(path):
        return cfg
    for line in open(path, encoding="utf-8"):
        line = line.split("#")[0].strip()
        if not line or "=" not in line:
            continue
        k, v = (s.strip() for s in line.split("=", 1))
        if k in ("guns", "engines", "plating", "cols", "rows"):
            cfg[k] = int(v)
        elif k in ("length", "hp_total"):
            cfg["hp" if k == "hp_total" else k] = float(v)
        else:
            cfg[k] = v
    for k, allowed in (("archetype", ARCHETYPES), ("mark", MARKS), ("faction", FACTIONS)):
        if cfg[k] not in allowed:
            raise SystemExit(f"trace-hull: {k} '{cfg[k]}' is not one of {', '.join(allowed)}")
    if cfg["class"] not in CLASSES:
        raise SystemExit(f"trace-hull: class '{cfg['class']}' is not one of {', '.join(CLASSES)}")
    return cfg


def c_array(name, values):
    body = []
    for i in range(0, len(values), 12):
        body.append("    " + ", ".join("%3d" % v for v in values[i:i + 12]) + ",")
    return "static const uint8_t %s[] = {\n%s\n};\n" % (name, "\n".join(body))


def macro(name):
    return "".join(c if c.isalnum() else "_" for c in name).upper()


def build(dirpath, templates_only=False):
    # A leading underscore means "not a hull": reference sheets, notes, anything
    # kept beside the drawings. Without this the sheet of twelve pirates was
    # traced as one impossible ship the moment it was dropped in the directory.
    names = sorted(f[:-4] for f in os.listdir(dirpath)
                   if f.endswith(".png") and not f.endswith("_wing.png") and not f.startswith("_"))
    if not names:
        raise SystemExit(f"trace-hull: no .png in {dirpath}")

    data = [
        "// hull_art_data.inc — GENERATED by tools/trace-hull.py. Do not edit.",
        "//",
        "// The silhouettes traced from the drawings in assets/hulls/, one pair of",
        "// arrays per ship. Included at file scope in ship.c, above the named-hull",
        "// table; hull_art_rows.inc carries the table rows that refer to them.",
        "// `make hulls` regenerates both and `make check-hulls` fails when stale.",
        "",
    ]
    rows = [
        "// hull_art_rows.inc — GENERATED by tools/trace-hull.py. Do not edit.",
        "//",
        "// One hf_named_hull entry per drawing, included inside HF_NAMED_HULLS in",
        "// ship.c. The arrays these rows name are in hull_art_data.inc.",
        "",
    ]
    chunks = data
    report = []
    bad = 0
    for base in names:
        png = os.path.join(dirpath, base + ".png")
        side = os.path.join(dirpath, base + ".txt")
        w, h, mask = load_mask(png)
        if not mask:
            print(f"  {base}: nothing opaque in the drawing", file=sys.stderr)
            bad += 1
            continue
        # The class has to be known before defaults can be filled in, and the
        # class is in the sidecar, so a first pass reads it and a second reads
        # everything else. Cheap, and it means a missing sidecar is a default
        # rather than an error.
        pre = read_sidecar(side, "cruiser") if os.path.exists(side) else {"class": "cruiser"}
        size_class = pre.get("class", "cruiser")
        cfg = read_sidecar(side, size_class)

        if templates_only:
            if not os.path.exists(side):
                with open(side, "w", encoding="utf-8") as f:
                    f.write("\n".join(f"{k} = {cfg[k]}" for k in
                                      ("faction", "class", "archetype", "mark", "guns",
                                       "engines", "plating", "hp", "elite")) + "\n")
                print(f"  wrote {os.path.relpath(side, ROOT)}")
            continue

        t = trace(mask, cfg["rows"])
        if t is None:
            print(f"  {base}: could not trace", file=sys.stderr)
            bad += 1
            continue
        wing = t
        wing_png = os.path.join(dirpath, base + "_wing.png")
        if os.path.exists(wing_png):
            _, _, wm = load_mask(wing_png)
            wing = trace(wm, cfg["rows"]) if wm else t

        cov = coverage(mask, t)
        asym = asymmetric_share(w, h, mask)
        report.append((base, cfg, t, cov, asym))

        m = macro(base)
        data.append(f"// {base}: {w}x{h}, {cfg['class']}-class drawing, covered {cov:.0%}")
        data.append(c_array(f"{m}_HULL", t["cells"]))
        if wing is not t and wing["cells"] != t["cells"]:
            data.append(c_array(f"{m}_WING", wing["cells"]))
            wingref = f"{m}_WING"
        else:
            wingref = f"{m}_HULL"
        data.append("")
        rows.append(
            '    {"%s", "%s", HF_FACTION_%s, HF_SIZE_%s, HF_HULL_%s, HF_MARK_%s, %d, %d, %.1ff,\n'
            "     %s_HULL, %s, %d, %d, %d, %.1ff, %s},\n"
            % (base.replace("_", " "), cfg.get("class_line", base.replace("_", " ").upper()),
               macro(cfg["faction"]), macro(cfg["class"]), macro(cfg["archetype"]), macro(cfg["mark"]),
               cfg["cols"] if cfg["cols"] % 2 else cfg["cols"] + 1, cfg["rows"], cfg["length"],
               m, wingref, cfg["guns"], cfg["engines"], cfg["plating"], cfg["hp"],
               "true" if str(cfg.get("elite", "false")).lower() == "true" else "false")
        )
        rows.append("")

    if templates_only:
        return 0, ("", "")

    text = "\n".join(data) + "\n"
    text_rows = "\n".join(rows) + "\n"
    print(f"{'hull':<22} {'rows':>4} {'covered':>8} {'asymmetric':>11}  width curve")
    for base, cfg, t, cov, asym in report:
        flag = "" if cov >= 0.90 else "   <-- MISSED, add rows or redraw"
        print(f"{base:<22} {cfg['rows']:>4} {cov:>7.1%} {asym:>10.1%}{flag}")
        print("      " + " ".join(str(c) for c in t["cells"]))
        if asym > 0.06:
            print(f"      note: {asym:.0%} of this drawing has no mirror pixel. The tracer "
                  f"keeps the wider side; a symmetric redraw would be exact.")
    if len(report) + 9 > 12:
        print(f"  note: {len(report)} drawn hulls plus the nine written by hand is more than\n"
              f"        HF_NAMED_MAX (12) in ship.h, which caps the elite candidate list in\n"
              f"        battle.c. Hulls past that index are in the table and are never picked.")
    return (1 if bad else 0), (text, text_rows)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("dir", nargs="?", default=os.path.join(ROOT, "assets", "hulls"))
    ap.add_argument("--out-data", default=OUT_DATA)
    ap.add_argument("--out-rows", default=OUT_ROWS)
    ap.add_argument("--check", action="store_true", help="fail if the .inc is out of date")
    ap.add_argument("--templates", action="store_true", help="write the .txt sidecars and stop")
    ap.add_argument("--preview", default="", help="write a PNG per drawing: the drawing, the trace, and both")
    args = ap.parse_args()

    if not os.path.isdir(args.dir):
        if args.check:
            print("hull-art: no drawings; nothing to check")
            return 0
        raise SystemExit(f"trace-hull: no such directory: {args.dir}")

    if args.templates:
        rc, _ = build(args.dir, templates_only=True)
        return rc

    if args.preview:
        os.makedirs(args.preview, exist_ok=True)
        for base in sorted(f[:-4] for f in os.listdir(args.dir)
                           if f.endswith(".png") and not f.endswith("_wing.png")
                           and not f.startswith("_")):
            sf = os.path.join(args.dir, base + ".txt")
            cfg = read_sidecar(sf, "cruiser")
            _, _, mask = load_mask(os.path.join(args.dir, base + ".png"))
            t = trace(mask, cfg["rows"])
            if t:
                out = os.path.join(args.preview, base + "_trace.png")
                preview(mask, t, out)
                print(f"wrote {out}")
        return 0

    rc, (text, text_rows) = build(args.dir)
    pairs = ((args.out_data, text), (args.out_rows, text_rows))
    if args.check:
        for path, want in pairs:
            have = open(path, encoding="utf-8").read() if os.path.exists(path) else None
            if have != want:
                print(f"hull-art: {os.path.relpath(path, ROOT)} is out of date -- run 'make hulls'")
                return 1
        print("hull-art: the generated hulls match the drawings")
        return rc
    for path, body in pairs:
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "w", encoding="utf-8") as f:
            f.write(body)
        print(f"wrote {os.path.relpath(path, ROOT)}")
    return rc


if __name__ == "__main__":
    sys.exit(main())
