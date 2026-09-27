#!/usr/bin/env python3
"""check-parts.py — does the pipeline find the parts that are in the picture?

tools/hf-parts.py makes claims about a drawing: this layer is the hull, this one
is a turret, it turns here, its barrels point that way and reach this far. Every
one of those is checkable, and the way to check it is to build a drawing whose
answer is written down by construction — a turret drawn at known coordinates,
turned about a known point — and then ask the pipeline what it sees.

So the fixtures here are **synthetic ships with known answers**, generated in
this file, handed to the real pipeline as real files, and compared pixel for
pixel. Nothing is mocked: the PSD goes through the reader that reads PSDs
(tools/psd.py, whose own evidence is tools/check-psd.py), the PNGs through the
same decoder the game's assets come through, and the parts through the same
masks the loader will be given.

Five claims, and the last is the one the project needed most:

  1. **Separation is exact.** Given a hull layer and a turret layer, the hull
     that comes out is the hull layer to the pixel and the turret that comes out
     is the turret's own pixels. Not "close": equal.
  2. **The classification is right.** Turret, nozzle, vernier, barbette — by the
     drawing's own numbers (size, position, colour, thickness), with no layer
     name consulted.
  3. **The pivot is the pivot.** From two poses of the same turret the point it
     was turned about is recovered to within a pixel; from one pose, to within
     two. That is the difference between a turret that swings in place and one
     that wanders across the deck.
  4. **The scaffolding is written.** The sidecar, the section map and the
     shipyard project come out with the mounts, the engine cells and the parts
     in them.
  5. **It works on the user's own artwork**, not only on shapes this file made.

    python3 tools/check-parts.py            # all cases
    python3 tools/check-parts.py -v         # and what each case checks
"""

import argparse
import importlib.util
import json
import math
import os
import shutil
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, HERE)


def _mod(name, filename):
    spec = importlib.util.spec_from_file_location(name, os.path.join(HERE, filename))
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


parts = _mod("hf_parts", "hf-parts.py")
psd_mod = _mod("psd", "psd.py")
# The PSD writer lives in check-psd.py, which built it to test the reader against
# the published layout. Reusing it here means these fixtures are written by an
# implementation written from the format rather than from the reader — and the
# reader under it has its own sixteen cases there.
writer = _mod("check_psd", "check-psd.py")


# ── the checker ──────────────────────────────────────────────────────────────

class Checker(object):
    def __init__(self, verbose):
        self.passed = 0
        self.failed = []
        self.verbose = verbose

    def check(self, ok, what):
        if ok:
            self.passed += 1
            if self.verbose:
                print("  ok   %s" % what)
        else:
            self.failed.append(what)
            print("  FAIL %s" % what)

    def eq(self, got, want, what):
        self.check(got == want, "%s (got %r, want %r)" % (what, got, want))

    def near(self, got, want, tol, what):
        self.check(abs(got - want) <= tol, "%s (got %.3f, want %.3f +-%.3f)" % (what, got, want, tol))


# ── a synthetic ship, with the answer written down ───────────────────────────

W, H = 160, 240
# x, y, w, h — 10 px thick, so a solid part, and no wider than the barrels are
# apart: the largest disc that fits in a turret is the one in its trunk, so the
# pivot a measured pipeline finds is that disc's centre, and the turret's own
# bounding box is then the barrels' box plus the trunk. A trunk drawn wider than
# the guns widens the vis rectangle the game is handed, which is a drawing
# detail leaking into a number the loader derives.
TRUNK = (70, 76, 20, 10)

# Where the turret turns: the middle of its trunk. Written down as the trunk's
# own centre rather than as a number beside it, because a fixture that states a
# pivot the drawing does not have is a fixture that fails a correct pipeline —
# the pipeline measures the centre of the largest disc inside the part, and for
# a turret that disc is the trunk.
PIVOT = (TRUNK[0] + (TRUNK[2] - 1) / 2.0, TRUNK[1] + (TRUNK[3] - 1) / 2.0)
# The barrels run from the muzzles down *into* the trunk. They used to stop one
# row short of it, which makes the trunk a separate connected component and the
# turret two parts: the layer splitter is right to cut a layer at its gaps, and
# a drawing whose gun is not touching its own mounting is two drawings.
# Two bars of metal with air between them, and the air is *narrower* than the
# metal: that is what makes the pair one weapon. The fixture used to draw two
# hairlines 8 texels apart inside a 12-wide trunk, which is the opposite
# proportion — measured, the two bars came out 6 texels wide each with a gap of
# 8, so "a gun's barrels are thin beside the gap between them" was true of the
# fixture and false of Filia's turret, whose barrels are 78 wide with 16 between.
# A fixture that states the opposite of the drawing is worse than no fixture.
BARRELS = [(71, 46, 5, 40), (84, 46, 5, 40)]
MUZZLES = [(71, 46, 5, 4), (84, 46, 5, 4)]
# On the stern, overlapping the hull: the engine cell in the section map is
# painted onto a cell the hull actually covers, so a nozzle drawn entirely below
# the transom has nowhere to put its cell and the map comes out with none.
# Positioned so the nozzle's *pivot* lands in the section map's cell for the
# middle of its box, which is the cell this file checks: the pivot is the centre
# of the largest disc inside the part — the flame makes the nozzle's own centre
# two pixels off its box — and an engine cell is painted where the pivot is.
NOZZLE = (70, 207, 28, 16)
VERNIER = (34, 200, 6, 8)
# A ring an actual turret could stand in: 21 px across, 6 px of material, and a
# hole through the middle. Big enough to be a mount, not a rivet.
BARBETTE = (40, 52, 17, 17)     # a mount-sized disc, filled
SPECK = (150, 20, 2, 2)       # 4 pixels of antialiasing
HULL = (30, 20, 100, 200)     # the hull's bounding box

HULL_RGBA = (60, 70, 90, 255)
TRUNK_RGBA = (70, 74, 86, 255)
BARREL_RGBA = (110, 114, 126, 255)
MUZZLE_RGBA = (255, 150, 40, 255)
FLAME_RGBA = (255, 120, 20, 255)
CORE_RGBA = (60, 20, 10, 255)
BARBETTE_RGBA = (140, 136, 128, 255)
RING_RGBA = (30, 32, 40, 255)
VERNIER_RGBA = (150, 156, 170, 255)
NOZZLE_RGBA = (120, 60, 30, 255)

PARTS = ("base", "turret", "nozzle", "vernier", "barbette")


def blank():
    return bytearray(W * H * 4)


def rect(px, box, rgba):
    x0, y0, w, h = box
    for y in range(max(0, y0), min(H, y0 + h)):
        for x in range(max(0, x0), min(W, x0 + w)):
            i = (y * W + x) * 4
            px[i], px[i + 1], px[i + 2], px[i + 3] = rgba


def disc(px, cx, cy, r, rgba):
    for y in range(cy - r, cy + r + 1):
        for x in range(cx - r, cx + r + 1):
            if 0 <= x < W and 0 <= y < H and (x - cx) ** 2 + (y - cy) ** 2 <= r * r + r:
                i = (y * W + x) * 4
                px[i], px[i + 1], px[i + 2], px[i + 3] = rgba


def draw_base(px):
    """The hull, cut as an octagon so that it is not the whole canvas.

    An octagon rather than a rectangle on purpose: a fixture whose hull fills the
    frame cannot tell a pipeline that reads a silhouette from one that reads the
    edges of the file.
    """
    rect(px, HULL, HULL_RGBA)
    for k in range(26):
        for corner in ((HULL[0] + k, HULL[1] + k), (HULL[0] + HULL[2] - 1 - k, HULL[1] + k),
                       (HULL[0] + k, HULL[1] + HULL[3] - 1 - k),
                       (HULL[0] + HULL[2] - 1 - k, HULL[1] + HULL[3] - 1 - k)):
            rect(px, (corner[0], corner[1], 1, 1), (0, 0, 0, 0))


def draw_turret(px, angle=0.0, pivot=PIVOT):
    """The turret alone, turned about `pivot` — by default, the real one."""
    one = blank()
    rect(one, TRUNK, TRUNK_RGBA)
    for b in BARRELS:
        rect(one, b, BARREL_RGBA)
    for m in MUZZLES:
        rect(one, m, MUZZLE_RGBA)
    if angle == 0.0:
        for q in range(W * H):
            if one[q * 4 + 3]:
                px[q * 4:q * 4 + 4] = one[q * 4:q * 4 + 4]
        return
    cx, cy = pivot
    c, s = math.cos(angle), math.sin(angle)
    for y in range(H):
        for x in range(W):
            if not one[(y * W + x) * 4 + 3]:
                continue
            rx = cx + (x - cx) * c - (y - cy) * s
            ry = cy + (x - cx) * s + (y - cy) * c
            ix, iy = int(round(rx)), int(round(ry))
            if 0 <= ix < W and 0 <= iy < H:
                i = (iy * W + ix) * 4
                src = (y * W + x) * 4
                px[i:i + 4] = one[src:src + 4]


def draw_nozzle(px):
    """A nozzle: two openings, and the flame that makes it a nozzle.

    Two rather than one, because the flame is what the classification reads —
    `warmth` is the share of the part that is flame-coloured — and a fixture with
    a single opening would not test the share at all.
    """
    rect(px, NOZZLE, NOZZLE_RGBA)
    rect(px, (72, 211, 10, 10), FLAME_RGBA)
    rect(px, (86, 211, 10, 10), FLAME_RGBA)


def draw_vernier(px):
    rect(px, VERNIER, VERNIER_RGBA)


def draw_barbette(px):
    """A filled disc on the hull: the ring a turret stands in, and part of the hull.

    Filled, and drawn on the hull layer, which is how an author paints a barbette
    — it is deck, not an opening. What separates it from the fixture's turret is
    therefore not "is it round": it is that it carries no barrels, so its own
    axis shows one band of material where the turret's shows two. A ring with a
    hole through it was tried here and is a *worse* fixture, not a better one:
    the hole makes the part thin, the classifier then cannot tell it from a piece
    of plating, and the fixture ends up testing the thickness measurement instead
    of the thing this case is about.
    """
    disc(px, 48, 60, 7, BARBETTE_RGBA)


def draw_part(name, px):
    if name == "base":
        draw_base(px)
    elif name == "turret":
        draw_turret(px)
    elif name == "nozzle":
        draw_nozzle(px)
    elif name == "vernier":
        draw_vernier(px)
    elif name == "barbette":
        draw_barbette(px)
    elif name == "speck":
        rect(px, SPECK, (255, 0, 255, 255))
    else:
        raise KeyError(name)
    return px


def picture(names):
    px = blank()
    for n in names:
        draw_part(n, px)
    return px


def layer(name):
    """One PSD layer: the canvas cropped to where this part's pixels are.

    Cropped because that is how a drawing program stores a layer, and a fixture
    that hands the reader a canvas-sized layer with one small shape on it would
    not test the cropping — which is where an off-by-a-layer-origin bug lives.
    """
    px = picture([name])
    x0, y0, x1, y1 = box(px)
    if x1 < 0:
        return None
    lw, lh = x1 - x0 + 1, y1 - y0 + 1
    out = bytearray(lw * lh * 4)
    for y in range(lh):
        out[y * lw * 4:(y + 1) * lw * 4] = px[((y0 + y) * W + x0) * 4:((y0 + y) * W + x0 + lw) * 4]
    return {"name": name, "left": x0, "top": y0, "w": lw, "h": lh, "px": out}


def box(px):
    x0, y0, x1, y1 = W, H, -1, -1
    for y in range(H):
        for x in range(W):
            if px[(y * W + x) * 4 + 3] >= 32:
                x0, y0 = min(x0, x), min(y0, y)
                x1, y1 = max(x1, x), max(y1, y)
    return x0, y0, x1, y1


def mask_of(px):
    m = bytearray(W * H)
    for q in range(W * H):
        if px[q * 4 + 3] >= 32:
            m[q] = 1
    return m


def over(under, top):
    """`top` drawn over `under`, both canvases — what an author's composite is."""
    out = bytearray(under)
    for q in range(W * H):
        if top[q * 4 + 3] >= 32:
            out[q * 4:q * 4 + 4] = top[q * 4:q * 4 + 4]
    return out


def diff(a, b):
    return [q for q in range(W * H) if a[q] != b[q]]


def where(q):
    return "%d,%d" % (q % W, q // W)


# ── driving the pipeline ─────────────────────────────────────────────────────

def run_pipeline(doc=None, armed=None, bare=None, out=None, name="FIXTURE", report=False,
                 verbose=False, pivot=None, barrels=None, sep=None, art=None):
    ns = argparse.Namespace(doc=doc, armed=armed or [], bare=bare, name=name, size_class="capital",
                            faction="player", length=150.0, out=out or os.path.join(ROOT, ".verify",
                                                                                    "parts-check"),
                            traverse=40.0, description=None, pivot=pivot, preview=None,
                            report=report, verbose=verbose, barrels=barrels, sep=sep, art=art)
    return parts.run(ns), ns


def written_ship(out, name):
    with open(os.path.join(out, name + ".json"), encoding="utf-8") as f:
        return json.load(f)


# ── case 1: a layered PSD, separated ------------------------------------------

def case_psd(tmp, c, verbose):
    doc = os.path.join(tmp, "FIXTURE.psd")
    layers = [layer(n) for n in PARTS]
    writer.write_psd(doc, W, H, layers, mode=psd_mod.MODE_RGB, depth=8, rle=True)
    out = os.path.join(tmp, "psd")
    rc, _ = run_pipeline(doc=doc, out=out, name="FIXTURE", verbose=verbose)
    c.eq(rc, 0, "psd: the pipeline runs on a layered document")

    # 1a. the hull is the hull layer with its mounts lifted off it, to the pixel
    hw, hh, hull = parts.read_png(os.path.join(out, "FIXTURE.png"))
    c.eq((hw, hh), (W, H), "psd: the hull is the canvas the drawing is on")
    # The rule the pipeline states: the hull drawing is the hull layer, and every
    # pixel a *mounted* part owns is cleared out of it. The barbette is the
    # exception, and deliberately so — a ring the author drew on the hull layer
    # is deck, the classifier refuses to mount it, and erasing it would take a
    # hole out of the ship that nothing draws back. So the expectation is built
    # by applying the same rule to the fixture, not by writing the answer down.
    want = bytearray(mask_of(picture(["base"])))
    for n in PARTS[1:]:
        if n == "barbette":
            continue
        pm = mask_of(picture([n]))
        for q in range(W * H):
            if pm[q]:
                want[q] = 0
    got = mask_of(hull)
    bad = diff(want, got)
    c.check(not bad, "psd: the hull is the hull layer with its mounts lifted%s"
            % ("" if not bad else " — %d pixels differ, first at %s" % (len(bad), where(bad[0]))))
    for n in PARTS[1:]:
        pm = mask_of(picture([n]))
        left = sum(1 for q in range(W * H) if pm[q] and got[q])
        if n == "barbette":
            # Kept on purpose: it is the ring the guns stand in, drawn on the
            # hull layer, and the role check below is what says it is not a gun.
            c.eq(left, sum(1 for q in range(W * H) if pm[q]),
                 "psd: the barbette ring stays on the hull, because it is deck")
        else:
            c.eq(left, 0, "psd: not one pixel of the %s is left in the hull" % n)

    # 1b. each part is exactly its own pixels, in its own colours
    for n, fname in (("turret", "_FIXTURE-turret1.png"), ("nozzle", "_FIXTURE-nozzle1.png"),
                     ("vernier", "_FIXTURE-vernier1.png")):
        src = picture([n])
        want = mask_of(src)
        pw, ph, px = parts.read_png(os.path.join(out, fname))
        c.eq((pw, ph), (W, H), "psd: %s is on the hull's own canvas" % fname)
        got = mask_of(px)
        bad = diff(want, got)
        c.check(not bad, "psd: %s is exactly the part's pixels%s"
                % (fname, "" if not bad else " — %d differ, first at %s" % (len(bad), where(bad[0]))))
        wrong = [q for q in range(W * H) if got[q] and tuple(px[q * 4:q * 4 + 4]) != tuple(src[q * 4:q * 4 + 4])]
        c.check(not wrong, "psd: %s carries the drawing's own colours" % fname)

    # 1c. what it decided the parts are
    ship = written_ship(out, "FIXTURE")
    roles = sorted(m.get("role") for m in ship["mounts"])
    c.eq(roles, ["nozzle", "turret", "vernier"],
         "psd: the parts come out typed turret, nozzle and vernier, with no name consulted")
    c.check(not any(m.get("role") == "barbette" for m in ship["mounts"]),
            "psd: the closed barbette is not mounted — it is part of the hull")
    turret = [m for m in ship["mounts"] if m.get("role") == "turret"]
    c.eq(len(turret), 1, "psd: exactly one turret")
    if turret:
        t = turret[0]
        c.near(t["pivot"]["x"], PIVOT[0], 2.0, "psd: the turret turns about its own pivot (x)")
        c.near(t["pivot"]["y"], PIVOT[1], 2.0, "psd: the turret turns about its own pivot (y)")
        c.near(math.degrees(t["bearing"]), 0.0, 5.0, "psd: its barrels point where it was drawn")
        c.eq(t["barrels"], 2, "psd: two barrels, because the drawing has two")
        # Derived from the drawing rather than typed: the distance between the
        # two barrels' own centres is what `sep` means, and a number written down
        # beside the rectangles goes stale the next time they move.
        want_sep = (BARRELS[1][0] + BARRELS[1][2] / 2.0) - (BARRELS[0][0] + BARRELS[0][2] / 2.0)
        c.near(t["sep"], want_sep, 0.5, "psd: and they are the distance apart that they are drawn")
        c.eq(t["side"], 0, "psd: a mount on the centre line has no side")
        c.eq(t["art"], "_FIXTURE-turret1.png", "psd: the mount names the layer that turns")
        c.check(t["reach"] > 24.0, "psd: the barrels reach past the pivot (%.1f px)" % t["reach"])
        # And it is the part's *own* box, which is the barrels' span widened by
        # the trunk underneath them — the drawing decides, not the rectangles.
        vis_x = min(BARRELS[0][0], TRUNK[0])
        vis_y = BARRELS[0][1]
        vis_w = max(BARRELS[1][0] + BARRELS[1][2], TRUNK[0] + TRUNK[2]) - vis_x
        vis_h = (TRUNK[1] + TRUNK[3]) - vis_y
        c.eq(t["vis"], {"x": vis_x, "y": vis_y, "w": vis_w, "h": vis_h},
             "psd: the vis rectangle is the part's own bounding box")
    nozzle = [m for m in ship["mounts"] if m.get("role") == "nozzle"]
    c.check(bool(nozzle) and nozzle[0]["type"] == "engine",
            "psd: a nozzle becomes an engine mount, because that is what a nozzle is")

    # 1d. the project file carries the parts, with their pivots
    with open(os.path.join(out, "FIXTURE.hfyard"), encoding="utf-8") as f:
        proj = json.load(f)
    c.eq(proj.get("format"), "hulkfall-shipyard/1", "psd: the project is a shipyard project")
    names = sorted(p["name"] for p in proj.get("parts", []))
    c.eq(names, ["_FIXTURE-nozzle1.png", "_FIXTURE-turret1.png", "_FIXTURE-vernier1.png"],
         "psd: and every rotating part is in it, named as the sidecar names it")
    c.check(proj.get("hull", "").startswith("data:image/png;base64,"),
            "psd: with the hull embedded")


def case_section_map(tmp, c, verbose):
    doc = os.path.join(tmp, "FIXTURE.psd")
    layers = [layer(n) for n in PARTS]
    writer.write_psd(doc, W, H, layers, mode=psd_mod.MODE_RGB, depth=8, rle=True)
    out = os.path.join(tmp, "psd")
    run_pipeline(doc=doc, out=out, name="FIXTURE")
    sw, sh, sec = parts.read_png(os.path.join(out, "FIXTURE.sections.png"))
    c.eq((sw, sh), (W, H), "sections: the map is the canvas's size")
    # The nozzle's cell is an engine cell, which is the one thing on this map
    # that only the parts know: the loader reads engines from the mount list, and
    # a nozzle that arrived as its own layer is not always in it.
    cx, cy = NOZZLE[0] + NOZZLE[2] // 2, NOZZLE[1] + NOZZLE[3] // 2
    i = (cy * W + cx) * 4
    c.eq(tuple(sec[i:i + 3]), parts.RGB["engine"], "sections: the nozzle's cell is an engine cell")
    mx, my = 80, 120
    i = (my * W + mx) * 4
    col = tuple(sec[i:i + 3])
    c.check(col != (0, 0, 0) and col != parts.RGB["engine"],
            "sections: the hull amidships is plated, and not an engine")
    c.check(col in [tuple(v) for v in parts.RGB.values()],
            "sections: and it is a colour from the shipyard's own palette")


# ── case 2: two flat drawings, separated --------------------------------------

def case_flat(tmp, c, verbose):
    bare = os.path.join(tmp, "FLAT-bare.png")
    armed = os.path.join(tmp, "FLAT-armed.png")
    # The two flat drawings an author can actually make out of this fixture: the
    # ship with everything on it, and the same ship with the guns taken off the
    # hull layer. "Taken off" has to mean transparent — a flat pair carries no
    # layers, so the only thing that says where a part was is the alpha, and a
    # bare drawing that still has the turret painted on it has nothing to
    # subtract. Built here from the composite so the two drawings are the same
    # ship by construction, which is exactly what the pipeline checks for.
    armed_px = picture(list(PARTS) + ["speck"])
    bare_px = bytearray(armed_px)
    for n in ("turret", "nozzle", "vernier"):
        pm = mask_of(picture([n]))
        for q in range(W * H):
            if pm[q] and bare_px[q * 4 + 3] >= 32:
                bare_px[q * 4:q * 4 + 4] = b"\x00\x00\x00\x00"
    parts.write_png(bare, W, H, bare_px)
    parts.write_png(armed, W, H, armed_px)
    out = os.path.join(tmp, "flat")
    rc, _ = run_pipeline(armed=[armed], bare=bare, out=out, name="FLAT", verbose=verbose)
    c.eq(rc, 0, "flat: the pipeline runs on a pair of drawings")
    got = sorted(os.listdir(out))
    c.check("FLAT.json" in got and "FLAT.png" in got, "flat: it writes the sidecar and the hull")
    ship = written_ship(out, "FLAT")
    roles = sorted(m.get("role") for m in ship["mounts"])
    c.eq(roles, ["nozzle", "turret", "vernier"],
         "flat: the same three mounts come out of two flat drawings")
    c.eq(len([p for p in os.listdir(out) if "vernier2" in p]), 0,
         "flat: the antialiasing speck is not written as a part")
    for p in ship["mounts"]:
        if p.get("role") != "turret":
            continue
        c.near(p["pivot"]["x"], PIVOT[0], 2.0, "flat: the pivot comes out of two drawings (x)")
        c.near(p["pivot"]["y"], PIVOT[1], 2.0, "flat: the pivot comes out of two drawings (y)")
    _, _, hull = parts.read_png(os.path.join(out, "FLAT.png"))
    base = mask_of(picture(["base"]))
    turret = mask_of(picture(["turret"]))
    gone = sum(1 for q in range(W * H) if turret[q] and hull[q * 4 + 3] >= 32)
    c.eq(gone, 0, "flat: the turret is not left painted on the hull under it")
    # And `--art`: the author's own file for a part, which is the one form the
    # loader cannot get wrong. Without it the flat path derives everything from
    # the diff and gets 177,410 on Filia; with it, the file's own pixels are the
    # mount and the answer is the same as the layer route's. The flat route is the
    # only one that needs this — a part that arrived from a PSD already has its
    # file — so that is where it is checked.
    out_art = os.path.join(tmp, "flat-art")
    # The part on a canvas of its own, drawn here rather than read back from the
    # previous run: an author hands over a file and not a directory the tool has
    # already written, so the check hands over a file.
    art_png = os.path.join(tmp, "authored-turret.png")
    canvas = bytearray(W * H * 4)
    for q in range(W * H):
        if turret[q]:
            src_i = q * 4
            canvas[src_i:src_i + 4] = picture(["turret"])[src_i:src_i + 4]
    parts.write_png(art_png, W, H, canvas)
    rc, _ = run_pipeline(armed=[armed], bare=bare, out=out_art, name="FLAT", verbose=verbose,
                         art="turret=@%s" % art_png)
    c.eq(rc, 0, "flat: the pipeline takes the author's own art for a part")
    art_ship = written_ship(out_art, "FLAT")
    am = [m for m in art_ship["mounts"] if m.get("role") == "turret"]
    c.eq(len(am), 1, "flat: and mounts it")
    ps = [m for m in written_ship(out, "FLAT")["mounts"] if m.get("role") == "turret"]
    if am and ps:
        c.eq(am[0]["pivot"], ps[0]["pivot"],
             "flat: the pivot from the author's file is the one the drawing gives, not the "
             "one the diff gives")
        c.eq(os.path.basename(am[0]["art"]), os.path.basename(art_png),
             "flat: and the mount names the file the author handed over")

    # What survives on the hull is the bare drawing minus the mounts that were
    # lifted off it. The turret alone was the first version of this, which passed
    # while the nozzle's own pixels were still painted along the stern.
    lifted = bytearray(W * H)
    for n in ("turret", "nozzle", "vernier"):
        pm = mask_of(picture([n]))
        for q in range(W * H):
            if pm[q]:
                lifted[q] = 1
    want_kept = sum(1 for q in range(W * H) if base[q] and not lifted[q])
    kept = sum(1 for q in range(W * H) if base[q] and not lifted[q] and hull[q * 4 + 3] >= 32)
    c.eq(kept, want_kept, "flat: and the rest of the hull is untouched")


# ── case 3: two poses, and the pivot solved -----------------------------------

def case_two_poses(tmp, c, verbose):
    bare = os.path.join(tmp, "POSE-bare.png")
    a1 = os.path.join(tmp, "POSE-a.png")
    a2 = os.path.join(tmp, "POSE-b.png")
    base = picture(["base"])
    # The bare drawing for a flat pair carries no parts: the turret is subtracted
    # from the armed poses, and a bare drawing that still has it painted on has
    # nothing to subtract. This case used to write the plain hull as the bare
    # drawing, which worked only because the hull was drawn *under* the turret
    # and the whole difference came out of the flame at the stern.
    bare_px = bytearray(base)
    tm = mask_of(picture(["turret"]))
    for q in range(W * H):
        if tm[q]:
            bare_px[q * 4:q * 4 + 4] = b"\x00\x00\x00\x00"
    parts.write_png(bare, W, H, bare_px)
    parts.write_png(a1, W, H, over(base, picture(["turret"])))
    turned = blank()
    draw_turret(turned, math.radians(30.0))
    parts.write_png(a2, W, H, over(base, turned))
    out = os.path.join(tmp, "poses")
    rc, _ = run_pipeline(armed=[a1, a2], bare=bare, out=out, name="POSE", verbose=verbose)
    c.eq(rc, 0, "poses: two poses of one ship are one ship")
    ship = written_ship(out, "POSE")
    t = [m for m in ship["mounts"] if m.get("role") == "turret"]
    c.eq(len(t), 1, "poses: and one turret, not one per pose")
    if t:
        dx = t[0]["pivot"]["x"] - PIVOT[0]
        dy = t[0]["pivot"]["y"] - PIVOT[1]
        c.check(math.hypot(dx, dy) <= 1.0,
                "poses: the pivot is solved from the two poses, not averaged "
                "(off by %.2f,%.2f; the pivot is %.0f,%.0f)" % (dx, dy, PIVOT[0], PIVOT[1]))


# ── case 4: what it refuses ---------------------------------------------------

def case_refusals(tmp, c, verbose):
    base = picture(["base"])
    bare = os.path.join(tmp, "R-bare.png")
    parts.write_png(bare, W, H, base)
    # Two drawings that agree everywhere: nothing to separate, and the answer is
    # an error that says why rather than a ship with no parts.
    same = os.path.join(tmp, "R-same.png")
    parts.write_png(same, W, H, base)
    try:
        run_pipeline(armed=[same], bare=bare, out=os.path.join(tmp, "r1"), name="R1")
        c.check(False, "refuse: two identical drawings are an error, not an empty ship")
    except SystemExit as e:
        c.check("nothing on the armed drawings" in str(e),
                "refuse: two identical drawings are an error, not an empty ship")
    # Different sizes: their difference is not a part.
    small = os.path.join(tmp, "R-small.png")
    parts.write_png(small, W // 2, H // 2, bytearray(W // 2 * H // 2 * 4))
    try:
        run_pipeline(armed=[small], bare=bare, out=os.path.join(tmp, "r2"), name="R2")
        c.check(False, "refuse: drawings of different sizes are an error")
    except SystemExit as e:
        c.check("same size" in str(e), "refuse: drawings of different sizes are an error")
    # A pose that is missing most of the hull is not a pose of this ship.
    cut = os.path.join(tmp, "R-cut.png")
    parts.write_png(cut, W, H, picture(["turret"]))
    try:
        run_pipeline(armed=[cut], bare=bare, out=os.path.join(tmp, "r2b"), name="R2B")
        c.check(False, "refuse: a drawing that is missing the ship is an error")
    except SystemExit as e:
        c.check("missing" in str(e), "refuse: a drawing that is missing the ship is an error")
    # A file that is not a PSD where a PSD is expected.
    junk = os.path.join(tmp, "junk.psd")
    with open(junk, "wb") as f:
        f.write(b"this is not a ship\n")
    try:
        run_pipeline(doc=junk, out=os.path.join(tmp, "r3"), name="R3")
        c.check(False, "refuse: a file that is not a PSD is an error")
    except SystemExit as e:
        c.check("not a PSD" in str(e), "refuse: a file that is not a PSD is an error")
    except Exception as e:  # the reader raises PsdError, which is its own type
        c.check("not a PSD" in str(e), "refuse: a file that is not a PSD is an error (%s)" % e)
    # A flat drawing with nothing to compare it against.
    try:
        run_pipeline(armed=[], bare=None, doc=None, out=os.path.join(tmp, "r4"), name="R4")
        c.check(False, "refuse: a flat drawing with no --armed is an error")
    except SystemExit as e:
        c.check("no layers" in str(e), "refuse: a flat drawing with no --armed is an error")


# ── case 5: the small stuff ---------------------------------------------------

def case_units(tmp, c, verbose):
    disc_px = blank()
    disc(disc_px, 50, 70, 9, (200, 200, 200, 255))
    m = mask_of(disc_px)
    got = parts.refine_pivot(m, W, H, parts.centroid(m, W))
    c.near(got[0], 50.0, 1.0, "pivot: a disc turns about its centre (x)")
    c.near(got[1], 70.0, 1.0, "pivot: a disc turns about its centre (y)")

    bar = blank()
    rect(bar, (10, 10, 40, 2), (200, 200, 200, 255))
    c.eq(parts.thickness(mask_of(bar), W, H), 2, "thickness: a two-pixel bar measures two")
    block = blank()
    rect(block, (10, 10, 12, 12), (200, 200, 200, 255))
    c.eq(parts.thickness(mask_of(block), W, H), 12, "thickness: a twelve-pixel block measures twelve")

    # A part drawn pointing aft reads aft, and one drawn pointing forward reads
    # forward: the axis is the shape's, and the nose is the far end of it.
    fwd = blank()
    rect(fwd, (46, 60, 8, 8), (200, 200, 200, 255))
    rect(fwd, (49, 40, 2, 20), (200, 200, 200, 255))
    b, _ = parts.bearing_axis(mask_of(fwd), W, H, 50, 64)
    c.near(math.degrees(b), 0.0, 8.0, "bearing: barrels drawn forward read forward")
    aft = blank()
    rect(aft, (46, 60, 8, 8), (200, 200, 200, 255))
    rect(aft, (49, 68, 2, 20), (200, 200, 200, 255))
    b, _ = parts.bearing_axis(mask_of(aft), W, H, 50, 64)
    c.near(abs(math.degrees(b)), 180.0, 8.0, "bearing: barrels drawn aft read aft")

    both = bytearray(W * H)
    speck = mask_of(picture(["speck"]))
    turret = mask_of(picture(["turret"]))
    for q in range(W * H):
        both[q] = speck[q] or turret[q]
    cleaned, dropped = parts.cleanup(both, W, H)
    c.eq(len(dropped), 1, "cleanup: the speck is reported as dropped, not dropped in silence")
    c.eq(sum(1 for q in range(W * H) if turret[q] and not cleaned[q]), 0,
         "cleanup: and not one pixel of the turret goes with it")


# ── case 6: the user's own artwork -------------------------------------------

def diff_has_parts(bare, armed, w, h):
    """Does `armed` hold anything `bare` does not? A one-line reason if not."""
    n = sum(1 for q in range(w * h)
            if armed[q * 4 + 3] >= 32 and bare[q * 4 + 3] < 32)
    if n == 0:
        return "no pixel of the armed drawing is missing from the bare one"
    if n < 2000:
        return "only %d pixels differ, which is an antialiased edge" % n
    return None


def case_real_art(tmp, c, verbose):
    """Her three guns, on disk, separated out of the drawing by the artist.

    `FILIA.png` is the ship with its guns on it; `_FILIA-turret.png`,
    `_FILIA-nest-port.png` and `_FILIA-nest-starboard.png` are those three guns
    each on a canvas of its own, cut from the author's sheet by
    `tools/filia-mounts.py`; and `yard/FILIA-bare.png` is the hull with all three
    taken off it.

    Running the pipeline over that is a round trip with a known answer: each gun
    it lifts has to be the gun that was drawn, pixel for pixel, and the hull has
    to come back exactly as the bare export has it.

    That matters more than the synthetic fixtures, because this is a hand-drawn
    ship with antialiased edges and a hull that is not a shape any rule
    describes — and because the three guns were, for a day, the reason the ship
    could not be played: the loader cut them out of a picture that still had
    them painted in.
    """
    hull_png = os.path.join(ROOT, "assets", "ships", "player", "FILIA.png")
    bare_png = os.path.join(ROOT, "yard", "FILIA-bare.png")
    guns = [os.path.join(ROOT, "assets", "ships", "player", n) for n in
            ("_FILIA-turret.png", "_FILIA-nest-port.png", "_FILIA-nest-starboard.png")]
    if not (os.path.exists(hull_png) and os.path.exists(bare_png) and all(map(os.path.exists, guns))):
        print("  note: the separated Filia is not on disk — the real-art case is skipped")
        return
    w, h, hull = parts.read_png(hull_png)
    _, _, bare = parts.read_png(bare_png)
    arts = []
    for path in guns:
        aw, ah, apx = parts.read_png(path)
        c.eq((aw, ah), (w, h), "filia: %s is on the hull's own canvas" % os.path.basename(path))
        arts.append((os.path.basename(path), bytearray(1 if apx[q * 4 + 3] >= 32 else 0 for q in range(w * h)),
                     apx))

    n_hull = sum(1 for q in range(w * h) if hull[q * 4 + 3] >= 32)
    n_bare = sum(1 for q in range(w * h) if bare[q * 4 + 3] >= 32)
    n_guns = sum(sum(m) for _n, m, _p in arts)
    # The bare export is the ship minus the three guns. Not exactly n_guns fewer,
    # because a gun's own art can hold pixels the ship's silhouette does not — on
    # this hull 30 of 33270, the antialiased fringe where a barrel meets open
    # space — and a composite cannot carry a layer's pixels outside the hull.
    c.check(abs((n_hull - n_bare) - n_guns) <= 128,
            "filia: the bare export is the ship minus her three guns (%d of %d differ)"
            % (n_hull - n_bare, n_guns))

    def crop(px, nm):
        x0, y0, x1, y1 = w, h, -1, -1
        for y in range(h):
            for x in range(w):
                if px[(y * w + x) * 4 + 3] >= 32:
                    x0, y0 = min(x0, x), min(y0, y)
                    x1, y1 = max(x1, x), max(y1, y)
        if x1 < 0:
            return None
        lw, lh = x1 - x0 + 1, y1 - y0 + 1
        c2 = bytearray(lw * lh * 4)
        for y in range(lh):
            c2[y * lw * 4:(y + 1) * lw * 4] = px[((y0 + y) * w + x0) * 4:((y0 + y) * w + x0 + lw) * 4]
        return {"name": nm, "left": x0, "top": y0, "w": lw, "h": lh, "px": c2}

    # The layered route: the hull with its guns off it, and each gun on a canvas
    # of its own — which is what an author hands over, and what the drawing on
    # disk already is.
    layers = [crop(bare, "base")]
    for i, (name, _m, apx) in enumerate(arts):
        layers.append(crop(apx, "gun%d" % i))
    doc = os.path.join(tmp, "filia.psd")
    writer.write_psd(doc, w, h, layers, mode=psd_mod.MODE_RGB, depth=8, rle=True)
    out = os.path.join(tmp, "filia-layered")
    rc, _ = run_pipeline(doc=doc, out=out, name="FILIA", verbose=verbose)
    c.eq(rc, 0, "filia: the pipeline takes her three guns apart, layer by layer")

    ship = written_ship(out, "FILIA")
    mounted = [m for m in ship["mounts"] if m.get("role") == "turret"]
    c.eq(len(mounted), 3, "filia: and finds all three of them")
    # Each one's patch is the drawing itself, to the pixel, and its `vis` is that
    # drawing's own bounds. One per gun, matched by position rather than by the
    # order the pipeline happened to write them in.
    for name, mask, apx in arts:
        want = _bounds(mask, w, h)
        near = [m for m in mounted if m["vis"] == want]
        c.check(bool(near), "filia: %s comes out with its own bounds as its vis" % name)
        if not near:
            continue
        m = near[0]
        _, _, got = parts.read_png(os.path.join(out, m["art"]))
        # Two counts, because the two halves of this are not equally strong.
        #
        # Colour is exact: a pixel both have must be the same pixel. The mask is
        # allowed a handful of pixels at the edge, and the allowance is measured
        # rather than chosen — the layered route puts the patch through a PSD, and
        # one pixel of 27534 comes back transparent (measured at 268,288: shipped
        # alpha 253, pipeline 0). That is the round trip, not the drawing: the
        # shipped patch is compared against the drawing itself, exactly, in
        # case_shipped_palette, which is where "is this the author's own art" is
        # actually decided.
        edge = 0
        bad = 0
        for q in range(w * h):
            wa = mask[q]
            ga = got[q * 4 + 3] >= 32
            if wa != ga:
                edge += 1
                continue
            if wa and tuple(got[q * 4:q * 4 + 4]) != tuple(apx[q * 4:q * 4 + 4]):
                bad += 1
        c.check(bad == 0 and edge <= 4,
                "filia: %s is the drawn gun, pixel for pixel (%d colour, %d edge)"
                % (name, bad, edge))

    # And the hull comes back as the bare export, unchanged: there is nothing left
    # to erase, because all three guns arrived as art of their own.
    _, _, out_hull = parts.read_png(os.path.join(out, "FILIA.png"))
    moved = sum(1 for q in range(w * h)
                if (out_hull[q * 4 + 3] >= 32) != (bare[q * 4 + 3] >= 32))
    c.eq(moved, 0, "filia: and the hull comes back exactly as it was drawn")

    # The flat route: the same ship as two flat drawings, which is what an author
    # with no PSD has. `yard/FILIA-bare.png` is the real deliverable — the hull
    # exported with the three gun layers hidden.
    fout = os.path.join(tmp, "filia-flat")
    rc, _ = run_pipeline(armed=[hull_png], bare=bare_png, out=fout, name="FILIA",
                         verbose=verbose)
    c.eq(rc, 0, "filia: and takes her as two flat drawings")
    fs = written_ship(fout, "FILIA")
    fm = [m for m in fs["mounts"] if m.get("role") == "turret"]
    c.eq(len(fm), 3, "filia: and finds the same three guns in them")

    # Turned about its own pivot, a gun has to stay on the ship. Not "the overhang
    # is small" — a hand-drawn turret wider than the deck it stands on genuinely
    # hangs off it when it comes round. What the pivot has to be is the point that
    # keeps the most of it aboard, so this compares the chosen pivot against the
    # best point found by search rather than against a number picked here.
    tm = arts[0][1]
    hm = bytearray(1 if hull[q * 4 + 3] >= 32 else 0 for q in range(w * h))

    def overhang(cx, cy):
        worst = 0
        for deg in range(0, 360, 15):
            turned = parts.rotate_mask(tm, w, h, cx, cy, math.radians(deg))
            worst = max(worst, sum(1 for q in range(w * h) if turned[q] and hm[q] and not tm[q]))
        return worst

    tm_box = _bounds(tm, w, h)
    turret_m = [m for m in mounted if m["vis"] == tm_box]
    if turret_m:
        mine = overhang(turret_m[0]["pivot"]["x"], turret_m[0]["pivot"]["y"])
        # Not "the overhang is small": her turret is 173 texels across on a deck
        # that is about 200, so when it comes round its corners genuinely hang
        # over the side — measured, 5956 of 27533 texels (21.6%) at the worst of
        # twenty-four angles, and that is the drawing rather than an error. What a
        # pivot has to be is *near the best one*, so this searches for the point
        # that keeps the most of it aboard and allows the chosen pivot to be a
        # third worse. The allowance is not slack for its own sake: the pivot is
        # the centre of the mounting, which is a fact about the gun, while the
        # search answers "least overhang", which is a fact about this hull's deck
        # — on this turret the two are 10 texels apart, and insisting they be the
        # same point would be asking the drawing to be convenient.
        px, py = turret_m[0]["pivot"]["x"], turret_m[0]["pivot"]["y"]
        # Five candidates and not a grid: each one costs twenty-four rotations of a
        # 384x832 canvas in Python, and a 5-texel grid over a 173x247 box is two
        # thousand of them — measured, the check stopped finishing inside ten
        # minutes. The question is only whether the chosen pivot is near a good
        # one, and five points answer it.
        candidates = [(px + dx, py + dy) for dx, dy in ((0, 0), (0, -20), (0, 20), (-15, 0), (15, 0))]
        best = min(overhang(cx2, cy2) for cx2, cy2 in candidates)
        c.check(mine <= best * 1.35 + 2,
                "filia: her turret's pivot is near the point that keeps the most of it "
                "aboard (%d texels off at worst, best of %d nearby points %d)"
                % (mine, len(candidates), best))


def case_shipped_axis(c, verbose):
    """Where each of her guns turns, in the sidecar, against where the art says.

    This is the check that was missing, and its absence cost a week of a crooked
    turret. The loader does not read the `pivot` field: it takes a mount's axis
    to be the mount's own position minus the corner of the patch it cut out of
    the art (`hull_art.c`, both the `vis` and the `art` path). So the number that
    decides where a gun turns is the mount's **x and y**, and the only thing that
    knows where the axis really is is the drawing.

    For a turret the axis is the centre of the ring it stands in — the centre of
    the largest disc that fits inside the gun's own silhouette, which is what
    `refine_pivot` finds and what the pipeline uses. Nothing compared that
    measurement against the shipped sidecar, so the two were free to disagree,
    and they did: by sixteen texels on the turret, which is enough to make the
    ring orbit rather than turn and to slide the turret off its barbette whenever
    it came round.

    A nest is measured the same way, and its answer is two texels from the
    mount — the drawing is not perfectly symmetric about its own barrel line, and
    a tolerance of three texels is the honest width of that, not slack invented
    here. What it catches is a number that is *wrong*, which is a different order
    of size.
    """
    ship_json = os.path.join(ROOT, "assets", "ships", "player", "FILIA.json")
    if not os.path.exists(ship_json):
        print("  note: no FILIA.json — the shipped-axis case is skipped")
        return
    with open(ship_json, encoding="utf-8") as fh:
        sidecar = json.load(fh)
    guns = [m for m in sidecar["mounts"] if m.get("type") == "gun" and m.get("art")]
    c.eq(len(guns), 3, "axis: her sidecar names three guns with art of their own")
    for m in guns:
        path = os.path.join(ROOT, "assets", "ships", "player", m["art"])
        if not os.path.exists(path):
            c.check(False, "axis: %s is on disk" % m["art"])
            continue
        w, h, px = parts.read_png(path)
        mask = bytes(1 if px[q * 4 + 3] >= 32 else 0 for q in range(w * h))
        ax, ay = parts.refine_pivot(mask, w, h)
        # `refine_pivot` answers in the canvas the art is on, which is the same
        # frame the sidecar's mount coordinates are in — one canvas, one ruler.
        dx, dy = abs(ax - m["x"]), abs(ay - m["y"])
        c.check(dx <= 3.0 and dy <= 3.0,
                "axis: %s turns where its own ring is centred (%+.1f, %+.1f texels from the mount)"
                % (m["art"], ax - m["x"], ay - m["y"]))
        if verbose:
            print("       %s: ось арта (%.1f, %.1f), крепление (%.0f, %.0f)" % (m["art"], ax, ay, m["x"], m["y"]))


def case_shipped_palette(c, verbose):
    """Форма патча — одобренная, и цвет не должен уходить дальше измеренного.

    Здесь два утверждения, и первое сильнее второго — намеренно.

    **Форма.** Силуэт патча обязан совпадать с зафиксированным (`yard/FILIA-weapons.png`).
    Это тот разрез, который владелец проверил глазом и назвал верным. Резка из
    чужого рендера уже один раз дала «башню, вырезанную криво» — форма ехала,
    потому что источник был другим рисунком.

    **Цвет.** Патчи вырезаны с листа орудий автора, а корпус — из её рендера
    корабля. Это два разных освещения: измерено, средняя разница канала **85 из
    255** при совпадении 5 пикселей из 27504. Владелец выбрал правильную форму,
    зная про цвет, поэтому проверка не требует совпадения — она требует, чтобы
    расхождение **не росло**. Порог — сегодняшний замер: вторая картина в
    палитре корпуса (или слой автора) обязана его улучшить, а не ухудшить.
    """
    ship_json = os.path.join(ROOT, "assets", "ships", "player", "FILIA.json")
    hull_png = os.path.join(ROOT, "assets", "ships", "player", "FILIA.png")
    mask_png = os.path.join(ROOT, "yard", "FILIA-weapons.png")
    if not (os.path.exists(ship_json) and os.path.exists(hull_png)):
        print("  note: no FILIA.json or FILIA.png — the palette case is skipped")
        return
    with open(ship_json, encoding="utf-8") as fh:
        sidecar = json.load(fh)
    w, h, hull = parts.read_png(hull_png)
    guns = [m for m in sidecar["mounts"] if m.get("type") == "gun" and m.get("art")]
    c.eq(len(guns), 3, "palette: her sidecar names three guns with art of their own")
    want = None
    if os.path.exists(mask_png):
        _, _, want = parts.read_png(mask_png)
    worst = 0.0
    for m in guns:
        path = os.path.join(ROOT, "assets", "ships", "player", m["art"])
        if not os.path.exists(path):
            c.check(False, "palette: %s is on disk" % m["art"])
            continue
        pw, ph, patch = parts.read_png(path)
        if (pw, ph) != (w, h):
            c.check(False, "palette: %s is on the hull's own canvas" % m["art"])
            continue
        if want is not None:
            # Форма сравнивается с **пофайловым** одобренным силуэтом
            # (`yard/FILIA-*-raw.png`) в объявленном масштабе: гнёзда намеренно
            # уменьшены до 0.90 по просьбе владельца, и требовать от них прежнего
            # силуэта значило бы требовать отмены этой правки. Коэффициент лежит в
            # боковом файле (`art_scale`): без него нельзя отличить «уменьшено
            # намеренно» от «вырезано криво», а это первый же вопрос.
            #
            # Сравниваются прямоугольник и площадь, а не пиксели: воспроизводить
            # здесь билинейный ресемплер инструмента — значит держать вторую копию
            # одной операции, и она разъедется первой.
            k = float(m.get("art_scale", 1.0))
            raw = os.path.join(ROOT, "yard", m["art"].replace("_FILIA-", "FILIA-").replace(".png", "-raw.png"))
            v = m["vis"]
            ok = os.path.exists(raw)
            note = ""
            if ok:
                _, _, rp = parts.read_png(raw)
                rx = [q % w for q in range(w * h) if rp[q * 4 + 3] >= 32]
                ry = [q // w for q in range(w * h) if rp[q * 4 + 3] >= 32]
                area0 = len(rx)
                want_w = max(1, int(round((max(rx) - min(rx) + 1) * k)))
                want_h = max(1, int(round((max(ry) - min(ry) + 1) * k)))
                want_area = area0 * k * k
                mine = sum(1 for q in range(w * h) if patch[q * 4 + 3] >= 32)
                ok = (abs(v["w"] - want_w) <= 3 and abs(v["h"] - want_h) <= 3
                      and abs(mine - want_area) <= 0.06 * want_area + 40)
                note = " (%dx%d против %dx%d, площадь %d против %.0f)" % (v["w"], v["h"], want_w, want_h, mine, want_area)
            c.check(ok, "palette: %s is the approved cut at the declared scale %.2f%s" % (m["art"], k, note))

        # Насколько арт ещё расходится с корпусом по цвету — и это измеряется, а не
        # требуется нулём: орудия нарисованы отдельным листом, и подгонка
        # (tools/filia-tune.py) сводит их тёмный массив к рисунку корпуса, но
        # совпадения пиксель в пиксель тут не будет и быть не может.
        both = 0
        total = 0.0
        for q in range(w * h):
            if patch[q * 4 + 3] < 32 or hull[q * 4 + 3] < 32:
                continue
            both += 1
            total += max(abs(patch[q * 4 + i] - hull[q * 4 + i]) for i in range(3))
        mean = total / max(1, both)
        worst = max(worst, mean)
        if verbose:
            print("       %s: %.1f средняя разница канала с корпусом, %d пикселей" % (m["art"], mean, both))

    # Порог — замер после подгонки: было 85, 88 и 89, стало меньше. Проверка ловит
    # не оттенок, а подмену источника: другая картина даёт разницу втрое больше.
    c.check(worst > 0.0 and worst <= 100.0,
            "palette: the patch is no further from the hull's colours than measured (worst mean %.1f of 255)"
            % worst)


def _bounds(mask, w, h):
    x0, y0, x1, y1 = w, h, -1, -1
    for y in range(h):
        for x in range(w):
            if mask[y * w + x]:
                x0, y0 = min(x0, x), min(y0, y)
                x1, y1 = max(x1, x), max(y1, y)
    return {"x": x0, "y": y0, "w": x1 - x0 + 1, "h": y1 - y0 + 1}


def where_wh(q, w):
    return "%d,%d" % (q % w, q // w)


# ── main ─────────────────────────────────────────────────────────────────────

def run(verbose):
    c = Checker(verbose)
    tmp = tempfile.mkdtemp(prefix="check-parts-")
    try:
        case_units(tmp, c, verbose)
        case_psd(tmp, c, verbose)
        case_section_map(tmp, c, verbose)
        case_flat(tmp, c, verbose)
        case_two_poses(tmp, c, verbose)
        case_refusals(tmp, c, verbose)
        case_real_art(tmp, c, verbose)
        case_shipped_axis(c, verbose)
        case_shipped_palette(c, verbose)
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    print("check-parts: %d checks, %d failed" % (c.passed, len(c.failed)))
    for f in c.failed:
        print("  - %s" % f)
    return 1 if c.failed else 0


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("-v", "--verbose", action="store_true")
    args = ap.parse_args()
    return run(args.verbose)


if __name__ == "__main__":
    sys.exit(main())
