#!/usr/bin/env python3
"""hf-parts.py — a layered drawing in, a ship's parts out.

The problem this file exists to end. A ship arrives as a picture: one canvas
with the hull and its gun turrets and its nozzles drawn on it. The game needs
the turrets *separate* — a mount that turns has to be its own picture, and the
hull underneath must have the barbette empty, or the old turret stays painted on
the deck while the new one swings across it. Cutting them out of the flat
picture was tried, twice, and it does not work: a turret is not a shape that can
be found in a photograph of itself, and both attempts at segmenting one out of
the drawing left a rectangle of deck turning with the barrels.

So the parts are not recovered from the picture. They are *handed over*:

  * a layered document — PSD, one layer per part — where Photoshop has already
    done the separation, or
  * two drawings of the same ship at the same size, one with the parts and one
    without, where the difference between them *is* the parts.

Both are read here, and everything downstream is derived rather than asked for:
which part is which, where each one turns, and how far its barrels reach. The
author never cuts a rectangle, never measures a pivot, and never writes down
a coordinate — which is the point, because every one of those was a way to be
wrong by three pixels and only find out in the game.

    tools/hf-parts.py SHIP.psd --name FILIA --class capital --length 150
    tools/hf-parts.py ARMED.png --bare BARE.png --name FILIA ...
    tools/hf-parts.py SHIP.psd --report          # what it would decide, writing nothing

What comes out:

    OUT/NAME.png              the hull, with every part erased from it
    OUT/NAME.sections.png     the shelf map the game reads for anatomy
    OUT/NAME.json             the sidecar, mounts included
    OUT/_NAME-<role>.png      one layer per rotating part, on the hull's canvas
    OUT/NAME.hfyard           all of the above as one project file
    OUT/NAME.parts.png        a picture of the decision, for eyes

The last one matters. A classification is a claim about a drawing, and a claim
about a drawing is checked by looking at it — the preview paints every part over
a dimmed hull, marks its pivot, and turns it through a full circle in eight
steps, which is where a pivot that is off by ten pixels is obvious and in a
table of numbers it is not. tools/check-parts.py is the same claim measured:
fixtures with a known answer, checked pixel for pixel.
"""

import argparse
import base64
import importlib.util
import json
import math
import os
import struct
import sys
import zlib
from collections import deque

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)

# The alpha below which a pixel is not part of anything. 32 is the same
# threshold the game's own loader uses (`colour_at` plus `ca < 32`), and it has
# to be the same number: a pipeline that decides a pixel belongs to the turret
# and a loader that decides it does not is a one-pixel seam of deck along every
# barrel.
ALPHA = 32

# How many connected groups of a part's own pixels are worth reporting. A part
# is usually one group; a twin mount drawn as two barrels that do not touch is
# two, and that is normal rather than broken.
CELL = 16  # the shipyard's module size, which the section map is painted in


# ── pictures ─────────────────────────────────────────────────────────────────

def read_png(path, source=False):
    """(w, h, rgba) for an 8-bit RGBA PNG, or an error that says what to do.

    Only RGBA8 by default, deliberately. A palette or greyscale PNG would need the
    pipeline to invent an alpha channel, and an invented alpha is exactly the kind
    of guess this file exists to remove.

    `source=True` is for a *working* sheet rather than a hull drawing: an author's
    weapons or parts drawn on one canvas before they are placed. Such a sheet is
    often plain RGB with the transparency drawn in as a checkerboard, and filling
    alpha with 255 there invents nothing — it says "every pixel is paint", and the
    caller keys the background out by connectivity, which is the only honest way
    to remove a drawn checkerboard. Every hull drawing still goes through the
    strict path, because a hull with no alpha is a hull whose silhouette is a
    guess.
    """
    try:
        with open(path, "rb") as f:
            data = f.read()
    except OSError as e:
        raise SystemExit("hf-parts: cannot read %s: %s" % (path, e))
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        raise SystemExit("hf-parts: %s is not a PNG" % path)
    pos, idat = 8, bytearray()
    w = h = depth = colour = interlace = None
    while pos + 8 <= len(data):
        (ln,) = struct.unpack(">I", data[pos:pos + 4])
        ctype = data[pos + 4:pos + 8]
        body = data[pos + 8:pos + 8 + ln]
        pos += 12 + ln
        if ctype == b"IHDR":
            w, h, depth, colour, _c, _f, interlace = struct.unpack(">IIBBBBB", body)
        elif ctype == b"IDAT":
            idat += body
        elif ctype == b"IEND":
            break
    if w is None:
        raise SystemExit("hf-parts: %s has no IHDR" % path)
    if depth != 8 or colour not in (6, 2 if source else 6):
        raise SystemExit("hf-parts: %s is %d-bit colour type %s; export it as 8-bit RGBA "
                         "(GIMP: Image > Flatten is not needed, but Image > Mode > RGB and "
                         "no indexed palette are)" % (path, depth, colour))
    bpp = 4 if colour == 6 else 3
    if interlace:
        raise SystemExit("hf-parts: %s is interlaced; re-export without Adam7" % path)
    raw = zlib.decompress(bytes(idat))
    stride = w * bpp
    out = bytearray(w * h * 4)
    prev = bytearray(stride)
    p = 0
    for y in range(h):
        filt = raw[p]
        p += 1
        line = bytearray(raw[p:p + stride])
        p += stride
        # `bpp` and not the literal 4: the reconstruction of every filter refers
        # to the pixel to the left, and an RGB row is three bytes a pixel. With 4
        # written in, a plain RGB sheet decodes to noise — measured, the centre of
        # the turret came back as (15,16,16) in one place and (180,250,88) in
        # another.
        if filt == 1:
            for i in range(bpp, stride):
                line[i] = (line[i] + line[i - bpp]) & 0xFF
        elif filt == 2:
            for i in range(stride):
                line[i] = (line[i] + prev[i]) & 0xFF
        elif filt == 3:
            for i in range(stride):
                a = line[i - bpp] if i >= bpp else 0
                line[i] = (line[i] + ((a + prev[i]) >> 1)) & 0xFF
        elif filt == 4:
            for i in range(stride):
                a = line[i - bpp] if i >= bpp else 0
                b = prev[i]
                c = prev[i - bpp] if i >= bpp else 0
                pa, pb, pc = abs(b - c), abs(a - c), abs(a + b - 2 * c)
                pr = a if (pa <= pb and pa <= pc) else (b if pb <= pc else c)
                line[i] = (line[i] + pr) & 0xFF
        elif filt != 0:
            raise SystemExit("hf-parts: %s has filter %d on row %d" % (path, filt, y))
        if bpp == 3:
            # Written into the buffer by index, not through a slice: `out[a:b]` on
            # a bytearray is a copy, so assigning to it leaves `out` untouched and
            # every pixel reads back as (0,0,0) — a sheet where the whole canvas
            # looks like background.
            base = y * w * 4
            for x in range(w):
                out[base + x * 4] = line[x * 3]
                out[base + x * 4 + 1] = line[x * 3 + 1]
                out[base + x * 4 + 2] = line[x * 3 + 2]
                out[base + x * 4 + 3] = 255
        else:
            out[y * stride:(y + 1) * stride] = line
        prev = line
    return w, h, out


def write_png(path, w, h, rgba):
    raw = b"".join(b"\x00" + bytes(rgba[y * w * 4:(y + 1) * w * 4]) for y in range(h))

    def chunk(tag, body):
        blob = tag + body
        return struct.pack(">I", len(body)) + blob + struct.pack(">I", zlib.crc32(blob) & 0xFFFFFFFF)

    os.makedirs(os.path.dirname(os.path.abspath(path)), exist_ok=True)
    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n"
                + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0))
                + chunk(b"IDAT", zlib.compress(raw, 6))
                + chunk(b"IEND", b""))


# ── psd.py, loaded by path ───────────────────────────────────────────────────
#
# Imported from beside this file rather than duplicated, because psd.py is where
# the format is read and it carries its own evidence (tools/check-psd.py writes
# PSDs by the published layout and asserts every layer comes back byte for byte).

def _load(name, filename):
    path = os.path.join(HERE, filename)
    spec = importlib.util.spec_from_file_location(name, path)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


_PSD = None


def psd_mod():
    global _PSD
    if _PSD is None:
        _PSD = _load("hf_parts_psd", "psd.py")
    return _PSD


# ── what a part is ───────────────────────────────────────────────────────────

class Part(object):
    """One thing that can turn, and where it turns.

    `mask` is the part's own pixels on the hull's canvas — a byte per pixel, and
    never a rectangle. That distinction is the whole reason the game has two
    mount paths: a rectangle has to be segmented again later (and was segmented
    wrong), while a mask is the answer.
    """

    def __init__(self, name, mask, w, h):
        self.name = name          # the layer's name, for the report
        self.mask = mask          # bytearray, w*h, 1 where this part is
        self.w, self.h = w, h
        self.states = [mask]      # the same part in other rotations, when known
        self.role = None
        self.pivot = (0.0, 0.0)   # canvas pixels, sub-pixel
        self.bearing = 0.0        # radians off the nose; 0 = forward
        self.arc = 0.0
        self.traverse = 0.0
        self.side = 0
        self.reach = 0.0
        self.box = (0, 0, 0, 0)   # the part's own bounding box on the canvas
        self.groups = 0
        self.warmth = 0.0
        self.fit = None           # how well the pivot held across the states
        self.barrels = 1          # how many barrels the mount's axis shows
        self.separation = 0.0     # and how far apart they are
        self.long = 0.0           # distance to the farthest pixel from the pivot
        self.disc = 0.0           # radius of the largest disc inside the part
        self.core = 0.0           # fraction of that disc the part fills
        self.why = ""             # one line saying how the role was decided
        self.file = ""            # what it was written as, if anything

    def pixels(self):
        return sum(self.mask)


def box_of(mask, w, h):
    x0, y0, x1, y1 = w, h, -1, -1
    for y in range(h):
        row = y * w
        for x in range(w):
            if mask[row + x]:
                if x < x0:
                    x0 = x
                if x > x1:
                    x1 = x
                if y < y0:
                    y0 = y
                if y > y1:
                    y1 = y
    if x1 < x0:
        return (0, 0, 0, 0)
    return (x0, y0, x1 - x0 + 1, y1 - y0 + 1)


def crop(mask, w, box):
    """The part alone, on a canvas of its own bounding box."""
    x0, y0, bw, bh = box
    out = bytearray(bw * bh)
    for y in range(bh):
        src = (y0 + y) * w + x0
        out[y * bw:(y + 1) * bw] = mask[src:src + bw]
    return out


def components(mask, w, h, want=0):
    """Connected groups of set pixels, eight-way, largest first.

    Eight-way and not four: two barrels that meet at a corner are one mount.
    """
    seen = bytearray(w * h)
    out = []
    for start in range(w * h):
        if not mask[start] or seen[start]:
            continue
        seen[start] = 1
        region = []
        q = deque([start])
        while q:
            p = q.popleft()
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
                    k = ny * w + nx
                    if mask[k] and not seen[k]:
                        seen[k] = 1
                        q.append(k)
        out.append(region)
    out.sort(key=len, reverse=True)
    return out[:want] if want else out


def centroid(mask, w):
    n = sx = sy = 0
    for p in range(len(mask)):
        if not mask[p]:
            continue
        n += 1
        sx += p % w
        sy += p // w
    if not n:
        return (0.0, 0.0)
    return (sx / float(n), sy / float(n))


def spread(mask, w, h, cx, cy):
    """Mean squared distance from every own pixel to (cx, cy)."""
    n = 0
    acc = 0.0
    for y in range(h):
        row = y * w
        dy = y - cy
        for x in range(w):
            if not mask[row + x]:
                continue
            dx = x - cx
            n += 1
            acc += dx * dx + dy * dy
    return acc / n if n else 0.0


def distance_map(mask, w, h):
    """For every part pixel, how far it is from the nearest pixel that is not.

    A two-pass 3-4-5 chamfer. The metric matters: a map that measures the
    diagonal at 1.0 instead of 1.414 reports an eight-pixel square as a part
    eleven pixels thick, and thickness is what decides whether something is a
    mount or a piece of plating.

    The map converges *outward* from the background — a pixel next to a hole is
    one step away from it, a pixel in the middle of a ten-pixel trunk is five —
    and the direction is the whole function. An earlier version relaxed the
    distance *inward* from the edge, which is the same two sweeps with the
    recurrence the wrong way round: it reaches a fixed point, it is stable under
    every later correction, and it says a ten-pixel trunk is half a pixel thick.
    That is how the turret's pivot ended up two rows above where the fixture
    puts it, and it is not a bug any assertion about a *solid* part would have
    caught, because a solid part is where both versions agree.
    """
    INF = 1 << 24
    # Distances accumulate in tenths of a pixel: a straight step is 10 and a
    # diagonal 14, which is 1.414 to within a hundredth.
    A, B = 10, 14
    d = [INF] * (w * h)
    for q in range(w * h):
        if not mask[q]:
            d[q] = 0

    def relax(q, nq, step):
        v = d[nq] + step
        if v < d[q]:
            d[q] = v

    # Forward: neighbours already settled in this pass.
    for y in range(h):
        for x in range(w):
            q = y * w + x
            if not mask[q]:
                continue
            if y > 0:
                relax(q, q - w, A)
                if x > 0:
                    relax(q, q - w - 1, B)
                if x + 1 < w:
                    relax(q, q - w + 1, B)
            if x > 0:
                relax(q, q - 1, A)
    # Backward: the same, from the far corner.
    for y in range(h - 1, -1, -1):
        for x in range(w - 1, -1, -1):
            q = y * w + x
            if not mask[q]:
                continue
            if y + 1 < h:
                relax(q, q + w, A)
                if x > 0:
                    relax(q, q + w - 1, B)
                if x + 1 < w:
                    relax(q, q + w + 1, B)
            if x + 1 < w:
                relax(q, q + 1, A)
    return d


def distance_map_px(mask, w, h):
    """`distance_map` as whole pixels, for the callers that want a thickness."""
    return [v // 10 if mask[q] else 0 for q, v in enumerate(distance_map(mask, w, h))]


def refine_pivot(mask, w, h, start=None, radius=3):
    """Where a part turns, from its own shape.

    The answer is the middle of the part's thickest material — the centre of the
    largest disc that fits inside it. For a turret that is the trunk the barrels
    stand on, for a barbette ring it is the ring's centre, for a thruster it is
    the middle of the block, and for every one of them it is the point the thing
    was drawn to revolve about, because that is what the thick part of a turning
    part *is*.

    It took three wrong answers to get here, and they are worth writing down
    because each looks reasonable:

      * the centroid — which sits between the barrels, on a turret drawn with
        long ones, and is not inside the part at all;
      * the point that minimises the distance to every pixel, which *is* the
        centroid, by definition;
      * the centre of the bounding box, which is off by half the barrels.

    The distance map is what makes the right answer cheap: the part's thickest
    pixel is the one farthest from anything that is not the part, and the centre
    of the disc around it is a mean over a handful of pixels.
    """
    d = distance_map(mask, w, h)
    best = max(d) if d else 0
    if best <= 0:
        return start if start else (0.0, 0.0)
    # `d` is in tenths of a pixel, so the radius has to come back to pixels before
    # it is squared: comparing a squared pixel distance against a tenths value
    # makes the disc ten times too wide and the "refinement" a second centroid of
    # the whole part.
    radius_px = best / 10.0
    core = [q for q in range(w * h) if d[q] >= best - 1]
    cx = sum(q % w for q in core) / float(len(core))
    cy = sum(q // w for q in core) / float(len(core))
    # And once more about the disc, because the pixels at the maximum are a
    # band and not a point: for a round part the band is a ring and its mean is
    # the centre, for a square one it is a plus sign and its mean is the centre.
    for _ in range(3):
        near = [q for q in core
                if (q % w - cx) ** 2 + (q // w - cy) ** 2 <= radius_px * radius_px]
        if not near:
            break
        cx = sum(q % w for q in near) / float(len(near))
        cy = sum(q // w for q in near) / float(len(near))
    return (cx, cy)


def rotate_mask(mask, w, h, cx, cy, radians):
    """The same mask, turned about (cx, cy), nearest neighbour.

    Nearest neighbour because it is what the game's own blit does under a
    rotation, and because a bilinear hole in a mask is a pixel that stops being
    part of the turret — which is the class of bug this whole file is about.
    """
    out = bytearray(w * h)
    c, s = math.cos(radians), math.sin(radians)
    for y in range(h):
        row = y * w
        dy = y - cy
        for x in range(w):
            if not mask[row + x]:
                continue
            rx = cx + (x - cx) * c - dy * s
            ry = cy + (x - cx) * s + dy * c
            ix, iy = int(round(rx)), int(round(ry))
            if 0 <= ix < w and 0 <= iy < h:
                out[iy * w + ix] = 1
    return out


def pivot_from_states(states, w, h, start):
    """The pivot the rotation states agree on, by mismatched area.

    With the same part in two poses, "where does it turn" stops being an average
    and becomes an equation: the right pivot is the one that, used to rotate one
    pose onto the other, makes them coincide. The score is mismatched pixels, and
    the reason this exists is that it is a measurement rather than a preference —
    a pivot that is four pixels out is visibly wrong here and invisible in a list
    of coordinates.

    The angles are searched too, and the search is two-pass on purpose: a coarse
    sweep to find the pose, then a fine one around it. Every candidate pivot
    walking all 72 angles of a 360-degree turn is how this took minutes per part.
    """
    if len(states) < 2:
        return start, None
    base = [p for p in range(w * h) if states[0][p]]
    if not base:
        return start, None

    def miss(cx, cy, pose=None):
        """Mismatched pixels between the first pose, turned about (cx, cy), and
        every other pose.

        `pose` pins the angle, which is what the fine pass needs: once the pose
        has been found, searching the whole turn again for every candidate pivot
        is where the minutes went.
        """
        bad = 0
        for other in states[1:]:
            if pose is None:
                angles = [math.radians(d) for d in range(0, 360, 5)]
            else:
                angles = [a + math.radians(d) for a in pose for d in range(-5, 6)]
            best = None
            for th in angles:
                c, s = math.cos(th), math.sin(th)
                m = 0
                for p in base:
                    x, y = p % w, p // w
                    rx = cx + (x - cx) * c - (y - cy) * s
                    ry = cy + (x - cx) * s + (y - cy) * c
                    ix, iy = int(round(rx)), int(round(ry))
                    if ix < 0 or iy < 0 or ix >= w or iy >= h or not other[iy * w + ix]:
                        m += 1
                if best is None or m < best[0]:
                    best = (m, th)
            bad += best[0]
        return bad

    best = (miss(start[0], start[1]), start[0], start[1])
    # Coarse: how the pose is found at all. Which rotation the author drew is not
    # written down anywhere, so it is searched — and at this step size a pivot
    # four pixels out already loses to the right one.
    step = 4.0
    while step >= 1.0:
        improved = False
        for dx, dy in ((step, 0), (-step, 0), (0, step), (0, -step),
                       (step, step), (-step, -step), (step, -step), (-step, step)):
            cx, cy = best[1] + dx, best[2] + dy
            v = miss(cx, cy)
            if v < best[0]:
                best = (v, cx, cy)
                improved = True
        if not improved:
            step /= 2.0
    # Fine: the pose is known, so the angles are searched around it and the pivot
    # is walked in half-pixel steps. Sub-pixel matters: this becomes the centre
    # of a rotation the game draws on every frame.
    poses = [math.radians(d) for d in range(-10, 11)]
    step = 0.5
    while step >= 0.25:
        improved = False
        for dx, dy in ((step, 0), (-step, 0), (0, step), (0, -step)):
            cx, cy = best[1] + dx, best[2] + dy
            v = miss(cx, cy, poses)
            if v < best[0]:
                best = (v, cx, cy)
                improved = True
        if not improved:
            step /= 2.0
    total = sum(sum(1 for v in s if v) for s in states[1:]) or 1
    return (best[1], best[2]), 1.0 - best[0] / float(total)


# ── bearing, reach, warmth ───────────────────────────────────────────────────

def spread_from(mask, w, h, cx, cy):
    """How far the part's farthest pixel is from (cx, cy), at all."""
    best = 0.0
    for y in range(h):
        row = y * w
        for x in range(w):
            if not mask[row + x]:
                continue
            d = (x - cx) ** 2 + (y - cy) ** 2
            if d > best:
                best = d
    return math.sqrt(best)


def bearing_axis(mask, w, h, cx, cy, warm=None):
    """The direction the barrels lie along, as an angle off the nose.

    A gun is a long thin thing on a small ring, so the barrels' axis is the
    direction the part is most spread out in — the principal axis of its own
    pixels, which is a covariance and not a guess about where the muzzle is. The
    pivot then splits that axis into a short side and a long side, and the long
    side is the barrels.

    The sign is settled by the warm pixels when the part has any (a muzzle is
    hot, a barbette is grey) and by the part's own asymmetry when it has not.
    The axis itself does not need either: it comes out of the shape, which is
    why a turret drawn pointing 30 degrees off the centre line gets a bearing of
    30 degrees rather than the 0 it was drawn at on some other ship.
    """
    xs, ys = [], []
    for y in range(h):
        row = y * w
        for x in range(w):
            if mask[row + x]:
                xs.append(x)
                ys.append(y)
    n = len(xs)
    if n < 4:
        return 0.0, 0.0
    mx, my = sum(xs) / float(n), sum(ys) / float(n)
    sxx = syy = sxy = 0.0
    for i in range(n):
        dx, dy = xs[i] - mx, ys[i] - my
        sxx += dx * dx
        syy += dy * dy
        sxy += dx * dy
    # The principal axis of a 2x2 covariance, in closed form.
    theta = 0.5 * math.atan2(2.0 * sxy, sxx - syy)
    ex, ey = math.cos(theta), math.sin(theta)
    proj = sum((xs[i] - cx) * ex + (ys[i] - cy) * ey for i in range(n))
    if proj < 0.0:
        ex, ey = -ex, -ey
    if warm:
        # The mean position of the flame-coloured pixels, projected on the axis:
        # if the hot end is behind the pivot, the part is drawn facing aft. A
        # turret with a muzzle brake on one barrel is otherwise pointed by its
        # brake, which is a real drawing and a wrong answer.
        hx = hy = hn = 0
        for i in range(n):
            if warm(xs[i], ys[i]):
                hx += xs[i]
                hy += ys[i]
                hn += 1
        # Only if the flame is *decisively* forward of the pivot. A muzzle drawn
        # end-on sits in the middle of its own part and its mean lands on the
        # pivot: measured on Filia, the hot mean is 1.8 px from the pivot while
        # the barrels run 170 px, and flipping the axis on that residual pointed
        # her whole turret backwards. "The muzzle is behind the pivot" is a
        # statement about a drawing where the muzzle is somewhere at all, so the
        # test is against the part's own size and not against zero.
        if hn:
            hot = ((hx / hn) - cx) * ex + ((hy / hn) - cy) * ey
            reach_hot = max(1.0, spread_from(mask, w, h, cx, cy))
            if hot < -0.05 * reach_hot:
                ex, ey = -ex, -ey
    # The second return value used to be `hypot(sxx, syy)` — the magnitude of the
    # covariance, which is a spread and not a length, and on Filia's turret comes
    # out as 171,754,478. It was read as "how long the part is" and used to bound
    # a search, so the search ran to the canvas diagonal; the barrels it then
    # found were whatever the slices happened to hit. What the callers want is the
    # distance to the farthest pixel, which is what this returns.
    return math.atan2(ex, -ey), spread_from(mask, w, h, cx, cy)


def reach_along(mask, w, h, cx, cy, bearing):
    dx, dy = math.sin(bearing), -math.cos(bearing)
    best = 0.0
    for y in range(h):
        row = y * w
        for x in range(w):
            if not mask[row + x]:
                continue
            proj = (x - cx) * dx + (y - cy) * dy
            if proj > best:
                best = proj
    return best


def warmth_of(rgba, w, h, mask):
    """How much of a part is flame-coloured: 1 for a nozzle, 0 for plating.

    The one classification cue that is a property of the *drawing* rather than
    of the layout: an exhaust is painted warm — orange, yellow, rust — and no
    other part of a ship is. Measured as the share of the part's opaque pixels
    that `warm_mask` calls flame, which is how the prefill tool has found engines
    on twelve hand-drawn hulls already.

    And it goes through `warm_mask` rather than repeating the test, because it
    *did* repeat it and the two drifted: `warm_mask` was tightened to stop beige
    armour counting as flame and this copy was not, so Filia's turret — which has
    brass rings on its barrels — came out 32% warm and the classifier called her
    gun an engine. Two copies of one rule is one copy too many.
    """
    warm = warm_mask(rgba, w)
    hot = n = 0
    for y in range(h):
        row = y * w
        for x in range(w):
            if not mask[row + x]:
                continue
            n += 1
            if warm(x, y):
                hot += 1
    return hot / float(n) if n else 0.0


def warm_mask(rgba, w):
    """A predicate for "this pixel is flame-coloured".

    The one cue in a drawing that says which end of a part is the front: a muzzle
    is hot and a barbette is grey.

    Red must lead *green* by a wide margin as well as blue, and that second
    comparison is the whole of the difference: flame is orange (255,150,40 — red
    ahead of green by 105) while beige armour is (200,180,150), which leads blue
    by 50 and green by only 20. Tested on blue alone, Filia's tan housing counted
    as flame, its mean landed 11 texels *below* her pivot, and the axis was
    flipped — her barrels pointed aft by 180 degrees.
    """
    def warm(x, y):
        i = (y * w + x) * 4
        return (rgba[i] > rgba[i + 2] + 40 and rgba[i] > rgba[i + 1] + 40
                and rgba[i] > 70)
    return warm if rgba is not None else None


# ── separating a document into parts ─────────────────────────────────────────

def layers_of_psd(path):
    """Every layer with pixels, as a crop of the canvas it was drawn on.

    Hidden layers are kept. Hiding a turret is how the hull underneath it gets
    drawn in the first place, and a pipeline that drops hidden layers drops
    exactly the parts that were authored by hiding them — the reader already
    refuses to drop them (see tools/check-psd.py) and this is the consumer that
    would have thrown them away one step later.

    The crop is kept rather than the canvas-sized buffer `psd.decode` returns,
    because a forty-layer ship on a 1774x887 canvas is 250 MB of mostly-empty
    bytearrays, and every one of them is a copy of the same coordinates.
    """
    psd = psd_mod().Psd.read(path)
    out = []
    for layer in psd.layers:
        if layer.is_group or layer.width <= 0 or layer.height <= 0:
            continue
        canvas = psd.decode(layer)
        # `decode` hands back the whole canvas with the layer drawn where it
        # belongs; the crop is taken here, once, because every consumer below —
        # `mask_from_layer`, `layer_crop`, the part writer — indexes the layer's
        # own rectangle and not the canvas. Handing out canvas-sized buffers made
        # `mask_from_layer` read the layer's first rows as if they were its own,
        # so every part below the hull landed on the wrong rows and the pipeline
        # found one part on a five-layer ship.
        lw, lh = layer.width, layer.height
        px = bytearray(lw * lh * 4)
        for y in range(lh):
            cy = layer.top + y
            if cy < 0 or cy >= psd.height:
                continue
            src_row = (cy * psd.width + layer.left) * 4
            px[y * lw * 4:(y + 1) * lw * 4] = canvas[src_row:src_row + lw * 4]
        out.append({"name": layer.name, "left": layer.left, "top": layer.top,
                    "w": lw, "h": lh, "px": px,
                    "hidden": not layer.visible})
    return psd.width, psd.height, out


def canvas_from_layers(w, h, layers):
    """All layers drawn onto one RGBA canvas, in document order."""
    out = bytearray(w * h * 4)
    for layer in layers:
        lw, lh, px = layer["w"], layer["h"], layer["px"]
        for y in range(lh):
            cy = layer["top"] + y
            if cy < 0 or cy >= h:
                continue
            for x in range(lw):
                cx = layer["left"] + x
                if cx < 0 or cx >= w:
                    continue
                i = (y * lw + x) * 4
                a = px[i + 3]
                if a < ALPHA:
                    continue
                j = (cy * w + cx) * 4
                # Source-over, with the layer's own alpha: a part drawn at 60%
                # opacity is still that part.
                sa = a / 255.0
                da = out[j + 3] / 255.0
                oa = sa + da * (1.0 - sa)
                if oa <= 0.0:
                    continue
                for c in range(3):
                    out[j + c] = int(round((px[i + c] * sa + out[j + c] * da * (1.0 - sa)) / oa))
                out[j + 3] = int(round(oa * 255.0))
    return out


def mask_from_layer(w, h, layer):
    mask = bytearray(w * h)
    lw, lh, px = layer["w"], layer["h"], layer["px"]
    for y in range(lh):
        cy = layer["top"] + y
        if cy < 0 or cy >= h:
            continue
        for x in range(lw):
            cx = layer["left"] + x
            if cx < 0 or cx >= w:
                continue
            if px[(y * lw + x) * 4 + 3] >= ALPHA:
                mask[cy * w + cx] = 1
    return mask


def layer_crop(layer):
    """One layer as pixels on the canvas, for drawing a part into a picture."""
    w, h, px = layer["w"], layer["h"], layer["px"]
    return {"left": layer["left"], "top": layer["top"], "px": px}


def diff_mask(w, h, armed, bare):
    """The parts, as everything in `armed` that `bare` does not have.

    The comparison is on alpha and only on alpha. An author who redraws a pixel
    of plating in the turretless export has changed the hull, not the turret,
    and a colour comparison would report the whole deck as a part — measured,
    that is what the first attempt at this did.
    """
    out = bytearray(w * h)
    for p in range(w * h):
        if armed[p * 4 + 3] >= ALPHA and bare[p * 4 + 3] < ALPHA:
            out[p] = 1
    return out


def cleanup(mask, w, h, min_pixels=24, min_fraction=2e-5):
    """Drop specks: antialiasing dust, a stray pixel, a watermark's corner.

    Every removal is reported. A part that disappears silently is the failure
    this whole pipeline is against, and a speck that is *not* removed shows up
    as a turret the size of a pinhead in the game — both are worth a line.
    """
    comps = components(mask, w, h)
    if not comps:
        return mask, []
    total = sum(len(c) for c in comps)
    keep = bytearray(w * h)
    dropped = []
    for c in comps:
        if len(c) < min_pixels or len(c) < total * min_fraction:
            cx = sum(p % w for p in c) / float(len(c))
            cy = sum(p // w for p in c) / float(len(c))
            dropped.append((len(c), int(cx), int(cy)))
            continue
        for p in c:
            keep[p] = 1
    return keep, dropped


def split_layer(mask, w, h, min_pixels=24, min_fraction=2e-5):
    """A layer holding several parts, separated into them.

    One PSD layer with four turrets on it is a normal way to draw, and the layer
    boundary is then not the part boundary. Groups of pixels that do not touch
    are the parts, which is the same rule the drawing itself obeys — and a layer
    that holds one part comes back as itself.
    """
    comps = components(mask, w, h)
    total = sum(len(c) for c in comps) or 1
    out = []
    for c in comps:
        if len(c) < min_pixels or len(c) < total * min_fraction:
            continue
        m = bytearray(w * h)
        for p in c:
            m[p] = 1
        out.append(m)
    return out


# ── saying what each part is ─────────────────────────────────────────────────

# The roles a part can have, and what the game does with each.
#   hull      the ship itself: what everything else is placed relative to
#   turret    a mount whose barrels swing; the game turns it to its target
#   barbette  the fixed ring a turret stands in — it does not turn, and a part
#             that is only a ring is reported rather than mounted, because a
#             mount that cannot move is a gun drawn on the hull
#   nozzle    a main engine: legible from outside when shot off
#   vernier   a manoeuvring thruster: costs agility, not speed
#   part      a separate piece that is none of the above — reported, not mounted

def thickness(mask, w, h):
    """How fat the thickest part of this shape is, in pixels.

    The diameter of the largest disc that fits inside it. A gun barrel is one or
    two pixels of that and a hundred long; a barbette ring is ten and ten.

    It is the third cue, and it exists because the first two cannot tell a ring
    from a strip. A strip along the hull's edge is small and outboard, exactly
    like a manoeuvring thruster, and mounting it would have the ship turning a
    piece of its own plating. What separates them is that a strip is thin.
    """
    d = distance_map_px(mask, w, h)
    return 2 * max(d) if d else 0


def classify(parts, w, h, hull_mask, rgba):
    """Give every part a role, and say in one line why.

    The cues are deliberately few and all of them measurable: where the part
    sits on the hull, how big it is next to the hull, whether its colour is
    flame, and whether it is a fat thing or a thin one. Layer names are read
    last and only as a tie-break, because a drawing named in Russian, in
    capitals, or not named at all has to load the same as one named `turret_01`.
    """
    hull_px = max(1, sum(hull_mask))
    for p in parts:
        n = p.pixels()
        p.share = n / float(hull_px)
        # The box is measured here rather than assumed: it is what every cue
        # below is relative to, and a part with no box would make the disc
        # measurement walk off the canvas.
        p.box = box_of(p.mask, w, h)
        bx, by, bw, bh = p.box
        p.cx = bx + bw * 0.5
        p.cy = by + bh * 0.5
        p.warmth = warmth_of(rgba, w, h, p.mask)
        p.fill = n / float(max(1, bw * bh))
        p.thick = thickness(p.mask, w, h)
        # The disc the part could turn on, and how much of it is really there.
        #
        # This is the criterion that decides whether a part can be mounted, and
        # it took three wrong ones to get to. "Is it compact" mounts a barrel;
        # "is its bounding box full" refuses a turret, because a turret is two
        # thin barrels on a small trunk and its box is mostly empty air. What
        # matters is what the part has *at the point it would turn about*: a
        # mount needs a disc of its own material there, and a plate, a strip or
        # a barrel does not have one. Measured against the disc, 0.5 and up is a
        # turret, a barbette ring or a thruster; a plate is a tenth of that.
        p.pivot = refine_pivot(p.mask, w, h)
        r = max(1, p.thick // 2)
        p.disc = max(1, int(round(math.pi * r * r)))
        p.core = sum(1 for y in range(bh) for x in range(bw)
                     if p.mask[(by + y) * w + bx + x] and
                     (bx + x - p.pivot[0]) ** 2 + (by + y - p.pivot[1]) ** 2 <= r * r)
        p.solid = p.core >= 0.5 * p.disc
        # How much of the part the disc actually holds. One number, and it is the
        # one that separates a ring on the hull from a gun standing in it.
        p.inside = sum(1 for y in range(bh) for x in range(bw)
                       if p.mask[(by + y) * w + bx + x] and
                       (bx + x - p.pivot[0]) ** 2 + (by + y - p.pivot[1]) ** 2 <= r * r)
    hx0, hy0, hw, hh = box_of(hull_mask, w, h)
    nose, tail = hy0, hy0 + hh
    for p in parts:
        p.span = (p.box[2] / float(max(1, hw)), p.box[3] / float(max(1, hh)))
        p.up = (nose + (tail - nose) * 0.5 - p.cy) / float(max(1, hh))  # +1 bow, -1 stern
        p.out = abs(p.cx - (hx0 + hw * 0.5)) / float(max(1, hw)) * 2.0  # 0 centre, 1 rail

    biggest = max(parts, key=lambda p: p.pixels()) if parts else None
    for p in parts:
        name = p.name.lower()
        if p is biggest and p.share > 0.4:
            p.role = "hull"
            p.why = "the largest layer: %.0f%% of the drawing" % (100 * p.share)
        elif name in ("hull", "корпус", "ship", "body", "base"):
            p.role = "hull"
            p.why = "the name says hull"
        elif p.warmth >= 0.18 and p.up < 0.25 and p.span[0] >= 0.06:
            p.role = "nozzle"
            p.why = "%.0f%% of it is flame-coloured and it sits aft" % (100 * p.warmth)
        elif p.share < 0.012 and p.out >= 0.72 and p.solid:
            # Checked *before* the turret branch, because the two conditions
            # overlap: a manoeuvring thruster is small and solid and therefore
            # mount-like, and a turret is not out at the rail and not this small.
            # The order of these branches is the classification.
            p.role = "vernier"
            p.why = "%.2f%% of the hull, out at the rail, on a %d px disc" % (100 * p.share, p.thick)
        elif p.solid and p.inside >= 0.9 * p.pixels():
            # A barbette is a disc the turret stands in: *all* of it is inside
            # the largest circle that fits it. A gun never is — its barrels
            # stick out along its axis, and the disc that fits its trunk holds
            # a third to a half of it. Filia's own turret, measured: 54% of it
            # inside its own disc, against 100% for the ring drawn under it.
            #
            # That ratio is the whole test, and it took several wrong ones to
            # find. "Is it round" mounts a barbette *and* a round piece of deck.
            # "Is its box full" distinguishes nothing at all: a disc fills 68%
            # of its box and Filia's turret fills 72% of hers. The band count on
            # the axis is close — a barbette shows one band and a gun usually
            # shows more — but Filia's turret shows four bands only because her
            # drawing is elaborate, and a plain twin shows two.
            p.role = "barbette"
            p.why = ("%d of its %d px are inside its own disc (%d px of disc) — a "
                     "ring on the hull, not a gun that leaves the ring"
                     % (p.inside, p.pixels(), p.disc))
        elif p.solid:
            # Everything solid that is not a thruster and not a ring on the hull
            # is a gun. There is deliberately no size condition here any more,
            # and removing it is the fix that made Filia's turret mountable: the
            # rule used to refuse any part wider than 45% of the hull, and her
            # twin turret measures 45.6% — a drawing detail one pixel wide
            # deciding whether the ship has a gun. A turret that is genuinely too
            # big to turn is a fact about the design, not about the pixels, and
            # the loader's own mount table already says where it stands.
            p.role = "turret"
            p.why = ("a mount: %d px of disc under its pivot, %.0f%%x%.0f%% of the hull"
                     % (p.core, 100 * p.span[0], 100 * p.span[1]))
        else:
            p.role = "part"
            p.why = ("not mountable: %d px of disc under its pivot where a mount needs %d, "
                     "%.0f%%x%.0f%% of the hull" % (p.core, p.disc, 100 * p.span[0], 100 * p.span[1]))
    return parts


def hull_of(parts):
    return max(parts, key=lambda p: p.pixels()) if parts else None


# ── assembly ─────────────────────────────────────────────────────────────────

def barrel_bands(part, w, h, depth=3):
    """A mount's barrels, as the two bands its own axis shows.

    `components` counts *connected* groups, and on a turret the barrels are joined
    by their own trunk: the whole gun is one component and the count comes out
    one. What separates the barrels is a gap across the mount's own axis, and that
    gap only exists far enough forward — nearer the pivot the slice is the trunk
    and reads as one band.

    So the mount is sliced at increasing depths ahead of the pivot, and a slice
    proposes a pair when its two widest bands look like a barrel pair: thin beside
    the gap between them, and close enough together to be one weapon. The pair
    returned is the one that holds for the most slices.

    **This is a heuristic and it is defeated by some drawings.** Filia's own
    turret, measured: her side bulges read as barrel-shaped bands 84 and 83 wide
    with 147 between them and hold that shape for 29 slices, while her actual
    barrels are a 78-wide pair with 16 between and hold for 15. Both pairs pass
    every test that can be stated without a model of what a turret looks like, and
    the longer-lived one is the bulges. So for a drawing like hers this returns
    the wrong pair, or nothing, and the honest answer is the one the game uses
    anyway: `--barrels NAME=N` and `--sep NAME=D` on the command line, which are
    what an author who knows their own drawing should reach for. The synthetic
    fixture — one pair and nothing else — is what this is written for and it
    answers it exactly.
    """
    cx, cy = part.pivot
    bx, by = math.sin(part.bearing), -math.cos(part.bearing)
    reach = max(2, int(part.long if part.long else (w + h) / 2.0))
    best_run, best_at = 0, None
    total_run = 0
    run = 0
    for d in range(2, min(reach, max(w, h)) + 1, depth):
        seen = {}
        hit = False
        for y in range(h):
            row = y * w
            for x in range(w):
                if not part.mask[row + x]:
                    continue
                dx, dy = x - cx, y - cy
                along = dx * bx + dy * by
                if along <= d or along > d + depth:
                    continue
                hit = True
                perp = int(round(-dx * by + dy * bx))
                seen[perp] = seen.get(perp, 0) + 1
        if not hit:
            break
        bands, r = [], None
        for v in sorted(seen):
            if r is not None and v == r[1] + 1:
                r[1] = v
                r[2] += seen[v]
            else:
                if r is not None:
                    bands.append(r)
                r = [v, v, seen[v]]
        if r is not None:
            bands.append(r)
        # A band of a few texels is antialiasing or a rivet, not a barrel.
        bands = [b for b in bands if b[2] >= 2 * depth]
        pair = None
        if len(bands) >= 2:
            two = sorted(bands, key=lambda b: -b[2])[:2]
            two.sort(key=lambda b: b[0])
            gap = two[1][0] - two[0][1] - 1
            span = two[1][1] - two[0][0] + 1
            wide = two[0][2] + two[1][2]
            # One weapon, not two things at opposite ends of a hull, and each
            # barrel thin beside the gap it stands next to. The second test is
            # what keeps a nozzle's two openings from reading as a twin gun.
            if gap >= 2 and gap * 2 <= span and gap < wide:
                pair = two
        if pair is None:
            run = 0
            continue
        run += 1
        total_run += 1
        if run > best_run:
            best_run, best_at = run, pair
    # A pair that only exists in one slice is a coincidence of the drawing. The
    # floor is a count of texels and not a fraction of the mount: measured, the
    # synthetic twin holds its two barrels for about ten texels of its
    # thirty-five, and a rule demanding a quarter of the mount refused it.
    if best_at is None or best_run * depth < max(6.0, 0.2 * reach):
        return []
    return best_at


def separation_of(part, w, h):
    """How far apart a twin mount's two barrels are, in pixels.

    Zero when the part has one barrel, which is what the game's own `sep` field
    means: the two barrel centres on the mount's axis, or nothing.
    """
    bands = barrel_bands(part, w, h)
    if len(bands) != 2:
        return 0.0
    return float(bands[1][0] - bands[0][0])


def centroid_of_group(group, w):
    return (sum(p % w for p in group) / float(len(group)),
            sum(p // w for p in group) / float(len(group)))


def build_parts(w, h, part_masks, names, rgba, traverse):
    """Masks in, classified and measured parts out."""
    parts = [Part(nm, m, w, h) for nm, m in zip(names, part_masks)]
    return parts


def measure(parts, w, h, hull_mask, traverse, rgba=None):
    """Where each part turns, which way its barrels point, and how far they go.

    Called after classification because the hull is one of the masks: a pivot is
    measured against the ship, not against the layer it arrived in.
    """
    moving = []
    warm = warm_mask(rgba, w)
    for p in parts:
        if p.role == "hull":
            continue
        p.box = box_of(p.mask, w, h)
        if len(p.states) > 1:
            p.pivot, p.fit = pivot_from_states(p.states, w, h, p.pivot)
        else:
            p.fit = None
        p.bearing, p.long = bearing_axis(p.mask, w, h, p.pivot[0], p.pivot[1], warm)
        p.reach = reach_along(p.mask, w, h, p.pivot[0], p.pivot[1], p.bearing)
        p.groups = len(components(p.mask, w, h))
        # The barrels are counted on the mount's own axis, not on connectivity:
        # a twin gun whose barrels are joined by its trunk is one connected
        # group and two barrels. See `barrel_bands`.
        p.barrels = len(barrel_bands(p, w, h))
        p.separation = separation_of(p, w, h)
        if p.role == "turret":
            # A gun on the port side may not fire through the bridge. The arc is
            # generous — 100 degrees to either side of the bearing — because the
            # field of fire is a property of the weapon and the mount, and this
            # only has to stop a mount shooting backwards through its own ship.
            p.arc = math.radians(100.0)
            p.traverse = traverse
            # Port or starboard measured from the hull's own centre line, not
            # from the middle of the canvas: a ship drawn off-centre in its file
            # has every mount appear to be on the same side, and a centre-line
            # mount then reports a side it does not have.
            hx0, _, hw, _ = box_of(hull_mask, w, h)
            mid = hx0 + hw * 0.5
            p.side = -1 if p.cx < mid - 1 else (1 if p.cx > mid + 1 else 0)
            moving.append(p)
        elif p.role in ("nozzle", "vernier", "barbette", "part"):
            moving.append(p)
    return moving


def erase_under_parts(w, h, rgba, hull_mask, parts):
    """The hull drawing: the ship as drawn, with the mounted parts lifted off it.

    Two rules, and each was got wrong on its own here in turn.

    The pixels are the hull layer's — `hull_mask` — and only those. A part's mask
    reaches wherever the part is drawn, including out past the silhouette, and
    copying the composite without the clamp leaves the outboard half of a flame
    in the hull drawing, where the game then draws it *and* draws the engine mount
    over it: one part of the ship, two copies of it, and no error anywhere.

    Inside the hull, every pixel a *mounted* part owns is cleared. A barbette is
    a ring of hull the author drew on the hull layer, and the classifier refuses
    to mount it precisely because it is deck and not a gun; clearing it as well
    takes a hole out of the ship that nothing draws back, which is what the hull
    check in tools/check-parts.py sees as hundreds of missing pixels. And the
    clear cannot be skipped for the parts that *are* mounted, or the guns stay
    painted on the deck underneath the mounts — the exact bug this file exists to
    end.
    """
    out = bytearray(w * h * 4)
    for q in range(w * h):
        if hull_mask[q] and rgba[q * 4 + 3]:
            out[q * 4:q * 4 + 4] = rgba[q * 4:q * 4 + 4]
    for p in parts:
        if p.role in ("hull", "barbette", "part", None):
            # `p.file` is assigned at the end of the walk, so it is empty here
            # and cannot be the test for "is this mounted" — filtering on it
            # skipped every mount and the hull came out with its guns still on it.
            continue
        for q in range(w * h):
            if p.mask[q]:
                out[q * 4:q * 4 + 4] = b"\x00\x00\x00\x00"
    return out


def part_png(w, h, rgba, part):
    """One part on the hull's own canvas: registered by construction.

    The canvas is the hull's, so the game finds the part where it was drawn
    without a coordinate being written down anywhere — and the loader's own crop
    (the opaque rectangle) plus the pivot it derives from the mount's position
    are then the only two numbers involved, both measured rather than typed.
    """
    out = bytearray(w * h * 4)
    for q in range(w * h):
        if part.mask[q]:
            out[q * 4:q * 4 + 4] = rgba[q * 4:q * 4 + 4]
    return out


def parts_png(w, h, rgba, parts, hull_mask, scale=2):
    """The decision, drawn: every part in its own colour, pivot marked, and a
    ring of eight rotations of it about that pivot.

    The ring is the part of this picture worth the pixels. A pivot that is ten
    pixels off looks *fine* in a list of numbers and is obvious here: the barrels
    swing out past the hull's edge, or the trunk crosses the deck, or the whole
    turret walks off its own barbette one step at a time.
    """
    COL = {"hull": (40, 44, 56), "turret": (255, 96, 64), "barbette": (240, 190, 70),
           "nozzle": (255, 170, 60), "vernier": (120, 210, 255), "part": (200, 120, 255)}
    base = bytearray(w * h * 4)
    for q in range(w * h):
        if not rgba[q * 4 + 3]:
            continue
        i = q * 4
        if hull_mask[q]:
            # The hull dimmed, so the parts read on top of it.
            base[i], base[i + 1], base[i + 2] = rgba[i] // 3, rgba[i + 1] // 3, rgba[i + 2] // 3
        else:
            base[i], base[i + 1], base[i + 2] = rgba[i] // 2, rgba[i + 1] // 2, rgba[i + 2] // 2
        base[i + 3] = 255
    for p in parts:
        if p.role == "hull":
            continue
        col = COL.get(p.role, (255, 255, 255))
        for q in range(w * h):
            if p.mask[q]:
                i = q * 4
                base[i], base[i + 1], base[i + 2], base[i + 3] = col[0], col[1], col[2], 255
        px, py = int(round(p.pivot[0])), int(round(p.pivot[1]))
        for d in range(-4, 5):
            for (x, y) in ((px + d, py), (px, py + d)):
                if 0 <= x < w and 0 <= y < h:
                    i = (y * w + x) * 4
                    base[i], base[i + 1], base[i + 2], base[i + 3] = 255, 255, 255, 255

    turning = [p for p in parts if p.role in ("turret", "nozzle", "vernier")]
    if not turning:
        return _scaled(w, h, base, scale)
    cd = max(max(p.box[2], p.box[3]) for p in turning) + 8
    rows = 2 if len(turning) * 4 > 4 else 1
    cols_n = 4
    ow, oh = max(w, cols_n * cd), h + rows * cd
    out = bytearray(ow * oh * 4)
    for y in range(h):
        out[y * ow * 4:(y * ow + w) * 4] = base[y * w * 4:(y + 1) * w * 4]
    def dot(x, y):
        if 0 <= x < ow and 0 <= y < oh:
            i = (y * ow + x) * 4
            out[i], out[i + 1], out[i + 2], out[i + 3] = 255, 255, 255, 255
    for k, p in enumerate(turning):
        bx0 = p.box[0] - 4
        by0 = p.box[1] - 4
        for step in range(8):
            cnt = k * 8 + step
            cx0 = (cnt % cols_n) * cd
            cy0 = h + (cnt // cols_n) * cd
            th = math.radians(45.0 * step)
            c, s = math.cos(th), math.sin(th)
            for y in range(p.box[1], p.box[1] + p.box[3]):
                for x in range(p.box[0], p.box[0] + p.box[2]):
                    if not p.mask[y * w + x]:
                        continue
                    rx = p.pivot[0] + (x - p.pivot[0]) * c - (y - p.pivot[1]) * s
                    ry = p.pivot[1] + (x - p.pivot[0]) * s + (y - p.pivot[1]) * c
                    tx = int(round(cx0 + cd * 0.5 + rx - p.pivot[0]))
                    ty = int(round(cy0 + cd * 0.5 + ry - p.pivot[1]))
                    if 0 <= tx < ow and 0 <= ty < oh:
                        i = (ty * ow + tx) * 4
                        src = (y * w + x) * 4
                        out[i], out[i + 1], out[i + 2], out[i + 3] = rgba[src], rgba[src + 1], rgba[src + 2], 255
            # The pivot of this copy, so the ring reads as turning in place.
            dot(int(cx0 + cd * 0.5), int(cy0 + cd * 0.5))
    return _scaled(ow, oh, out, scale)


def _scaled(w, h, px, scale):
    if scale <= 1:
        return w, h, px
    sw, sh = w * scale, h * scale
    big = bytearray(sw * sh * 4)
    for y in range(sh):
        sy = y // scale
        for x in range(sw):
            si = (sy * w + x // scale) * 4
            di = (y * sw + x) * 4
            big[di:di + 4] = px[si:si + 4]
    return sw, sh, big


# ── the section map ──────────────────────────────────────────────────────────

KINDS = [
    ("armor", "#5b6472"), ("armor_heavy", "#39404c"), ("structure", "#7d6a52"),
    ("spar", "#a2844f"), ("weapon", "#c2503c"), ("engine", "#3f8f5a"),
    ("reactor", "#c9a227"), ("bridge", "#7a5cc0"), ("fuel", "#b06a2c"),
    ("magazine", "#8c2f2f"), ("hangar", "#3d7fa8"), ("sensor", "#59a6a0"),
    ("rcs", "#8a8f9e"),
]
RGB = {k: (int(c[1:3], 16), int(c[3:5], 16), int(c[5:7], 16)) for k, c in KINDS}


def cover_cells(w, h, rgba):
    cols, rows = (w + CELL - 1) // CELL, (h + CELL - 1) // CELL
    cover = [[0.0] * cols for _ in range(rows)]
    for r in range(rows):
        for c in range(cols):
            n = 0
            for y in range(r * CELL, min(h, (r + 1) * CELL)):
                for x in range(c * CELL, min(w, (c + 1) * CELL)):
                    if rgba[(y * w + x) * 4 + 3] > ALPHA:
                        n += 1
            cover[r][c] = n / float(CELL * CELL)
    return cover, cols, rows


def shelf_map(w, h, rgba, parts, moving):
    """The shelf map, painted from the drawing and the parts.

    Plating on the contour and frame inside, which is what tools/yard-prefill.py
    has done for the twelve hand-drawn pirate hulls — and then the thing only the
    parts know: an engine cell under every nozzle, and a thruster cell under
    every vernier. Both come from the parts' own pixels, so a nozzle drawn half a
    cell off is marked where it *is*.

    A gun mount's own cell is deliberately left to the loader. It paints
    HF_CELL_WEAPON where the mount stands and turns the plating around it into a
    casemate, which is the right anatomy for a turret and not something a colour
    map should be guessing at from sixteen pixels.
    """
    cover, cols, rows = cover_cells(w, h, rgba)
    kinds = [[None] * cols for _ in range(rows)]
    for r in range(rows):
        for c in range(cols):
            if cover[r][c] <= 0:
                continue
            edge = cover[r][c] < 0.985
            for dr, dc in ((-1, 0), (1, 0), (0, -1), (0, 1)):
                nr, nc = r + dr, c + dc
                if nr < 0 or nc < 0 or nr >= rows or nc >= cols or cover[nr][nc] <= 0:
                    edge = True
            kinds[r][c] = "armor" if edge else "structure"
    # A keel down the centre line — the damage model counts spars to decide the
    # frame has failed, and a hull that is all plating can never come apart.
    keel = []
    for r in range(rows):
        marked = [c for c in range(cols) if kinds[r][c]]
        if not marked:
            continue
        mid = marked[len(marked) // 2]
        if kinds[r][mid] == "armor":
            kinds[r][mid] = "spar"
        keel.append((r, mid))
    if keel:
        mr, mc = keel[len(keel) // 2]
        kinds[mr][mc] = "reactor"
        for i in (len(keel) // 2 - 3, len(keel) // 2 + 3):
            if 0 <= i < len(keel):
                r, c = keel[i]
                if kinds[r][c] == "spar":
                    kinds[r][c] = "magazine"
        for i in range(len(keel) - 1, max(-1, len(keel) - 4), -1):
            r, c = keel[i]
            if kinds[r][c] == "spar":
                kinds[r][c] = "fuel"
                break
    # The engine and thruster cells are painted *after* the keel has been
    # decorated, and that order is the whole of it: a nozzle standing on the cell
    # the keel called fuel is an engine, not a fuel bunker, and the parts know
    # that while the keel does not. Painted before, the fuel colour wins and the
    # section map has no engine on it at all.
    for p in moving:
        if p.role not in ("nozzle", "vernier"):
            continue
        c = int(p.pivot[0] // CELL)
        r = int(p.pivot[1] // CELL)
        if 0 <= r < rows and 0 <= c < cols:
            kinds[r][c] = "engine" if p.role == "nozzle" else "rcs"
    px = bytearray(w * h * 4)
    for r in range(rows):
        for c in range(cols):
            kind = kinds[r][c]
            if not kind:
                continue
            col = RGB[kind]
            for y in range(r * CELL, min(h, (r + 1) * CELL)):
                for x in range(c * CELL, min(w, (c + 1) * CELL)):
                    i = (y * w + x) * 4
                    px[i], px[i + 1], px[i + 2], px[i + 3] = col[0], col[1], col[2], 255
    return bytes(px), kinds, cols, rows


# ── the sidecar and the project ──────────────────────────────────────────────

def tower_name(index, role):
    return "-%s-%d" % (role, index)


def sidecar(name, size_class, faction, length, w, h, moving, description, from_doc, traverse):
    mounts = []
    for p in moving:
        x, y = int(round(p.pivot[0])), int(round(p.pivot[1]))
        if p.role == "nozzle":
            mounts.append({"type": "engine", "x": x, "y": y, "r": max(5, int(p.box[2] / 4)),
                           "art": p.file, "role": p.role, "why": p.why,
                           "pivot": {"x": round(p.pivot[0], 2), "y": round(p.pivot[1], 2)},
                           "reach": round(p.reach, 2),
                           "vis": {"x": p.box[0], "y": p.box[1], "w": p.box[2], "h": p.box[3]}})
        elif p.role == "vernier":
            mounts.append({"type": "rcs", "x": x, "y": y, "r": max(4, int(p.box[2] / 4)),
                           "art": p.file, "role": p.role, "why": p.why,
                           "pivot": {"x": round(p.pivot[0], 2), "y": round(p.pivot[1], 2)},
                           "reach": round(p.reach, 2),
                           "vis": {"x": p.box[0], "y": p.box[1], "w": p.box[2], "h": p.box[3]}})
        elif p.role == "turret":
            mounts.append({
                "type": "gun", "x": x, "y": y, "r": max(6, int(max(p.box[2], p.box[3]) / 3)),
                "side": p.side,
                "bearing": round(p.bearing, 4),
                "arc": round(p.arc, 4),
                "traverse": round(p.traverse, 4),
                "barrels": max(1, p.barrels),
                "sep": round(p.separation, 2) if getattr(p, "separation", 0) else 0,
                "art": p.file,
                "vis": {"x": p.box[0], "y": p.box[1], "w": p.box[2], "h": p.box[3]},
                # Not read by the game: where it turns, how far its barrels
                # reach, and how the pivot was arrived at. Written down because
                # a number that is derived is a number worth being able to check
                # without opening the drawing again.
                "pivot": {"x": round(p.pivot[0], 2), "y": round(p.pivot[1], 2)},
                "reach": round(p.reach, 2),
                "role": p.role,
                "why": p.why,
            })
    ship = {
        "format": "hulkfall-ship/1",
        "name": name,
        "class": size_class,
        "faction": faction,
        "length": length,
        "hp_mul": 1.0,
        "speed_mul": 1.0,
        "turn_mul": 1.0,
        "size": {"w": w, "h": h},
        "description": description,
        "parts_from": from_doc,
        "sections": [{"kind": k, "rgb": c} for k, c in KINDS],
        "mounts": mounts,
    }
    return ship


def url(blob):
    return "data:image/png;base64," + base64.b64encode(blob).decode("ascii")


# ── the walk ─────────────────────────────────────────────────────────────────

def collect(args):
    """Every piece of the drawing, however it arrived, in one coordinate system.

    Returns (w, h, rgba, masks, names, bare, from_doc). `bare` is the drawing
    with the parts off it — a file the caller passed, or the PSD's own hull
    layer — and None when it has to be derived from the masks.
    """
    if args.doc and args.doc.lower().endswith((".psd", ".psb")):
        w, h, layers = layers_of_psd(args.doc)
        if args.bare or args.armed:
            raise SystemExit("hf-parts: --bare/--armed are for flat drawings; a PSD has its layers")
        from_doc = os.path.basename(args.doc)
        rgba = canvas_from_layers(w, h, layers)
        masks, names = [], []
        for layer in layers:
            m = mask_from_layer(w, h, layer)
            if not any(m):
                continue
            pieces = split_layer(m, w, h)
            for i, piece in enumerate(pieces):
                names.append(layer["name"] if len(pieces) == 1 else "%s.%d" % (layer["name"], i))
                masks.append(piece)
        hull = hull_layer_of(w, h, rgba, masks)
        return w, h, rgba, masks, names, None, from_doc, hull
    if not args.armed:
        raise SystemExit("hf-parts: a flat drawing has no layers — hand over the ship *with* its\n"
                         "           parts as --armed, and the same ship without them as --bare")
    w, h, bare = read_png(args.bare)
    states = []
    for path in args.armed:
        aw, ah, armed = read_png(path)
        if (aw, ah) != (w, h):
            raise SystemExit("hf-parts: %s is %dx%d and %s is %dx%d — every drawing of one ship has\n"
                             "           to be the same size, or their difference is not a part"
                             % (path, aw, ah, args.bare, w, h))
        # A pose that covers less than the bare hull is not a pose of this ship.
        missing = sum(1 for q in range(w * h) if bare[q * 4 + 3] >= ALPHA and armed[q * 4 + 3] < ALPHA)
        if missing > w * h // 100:
            raise SystemExit("hf-parts: %s is missing %d pixels the bare drawing has — the two are\n"
                             "           not the same ship, so their difference is not a part"
                             % (path, missing))
        states.append(armed)

    # One pixel is a part when it is drawn in some pose and *not* drawn in the
    # bare drawing. Alpha decides, and only alpha: an author who redrew a pixel
    # of plating in the turretless export has changed the hull, not the turret,
    # and a colour comparison reports the whole deck as a part.
    diff = bytearray(w * h)
    for armed in states:
        for q in range(w * h):
            if armed[q * 4 + 3] >= ALPHA and bare[q * 4 + 3] < ALPHA:
                diff[q] = 1
    covered = sum(1 for q in range(w * h) if any(s[q * 4 + 3] >= ALPHA for s in states))
    if not any(diff):
        raise SystemExit(
            "hf-parts: nothing on the armed drawings is missing from the bare one.\n"
            "           The bare export is not the hull with its parts *off* it — it still has\n"
            "           them painted in, and no arithmetic can tell a turret from the deck it\n"
            "           was drawn on. Two ways out, and both are cheap:\n"
            "             * hide the part layers and export the hull again, or\n"
            "             * hand over the layered PSD and skip the two drawings entirely.")
    diff, dropped = cleanup(diff, w, h)
    for n, bx, by in dropped:
        print("  hf-parts: dropped a %d-pixel speck at %d,%d — antialiasing, not a part" % (n, bx, by))
    masks, names = [], []
    for i, piece in enumerate(split_layer(diff, w, h)):
        names.append("part-%d" % (i + 1))
        masks.append(piece)
    rgba = states[0] if len(states) == 1 else canvas_from_pngs(w, h, states)
    return w, h, rgba, masks, names, bare, "%s - %s" % (
        os.path.basename(args.armed[0]), os.path.basename(args.bare or args.armed[0])), None


def canvas_from_pngs(w, h, states):
    """Every pose drawn onto one canvas, for the pivot report and the preview.

    Union alpha, not the first pose's: the canvas is the ship as the pipeline
    understands it — everywhere any pose put a pixel — and a report that showed
    one pose and measured another would disagree with itself.
    """
    out = bytearray(w * h * 4)
    for s in states:
        for q in range(w * h):
            if s[q * 4 + 3] >= ALPHA:
                out[q * 4:q * 4 + 4] = s[q * 4:q * 4 + 4]
    return out


def alpha_mask(w, h, rgba):
    out = bytearray(w * h)
    for q in range(w * h):
        if rgba[q * 4 + 3] >= ALPHA:
            out[q] = 1
    return out


def hull_layer_of(w, h, rgba, masks):
    """Which layer is the ship, from the drawing rather than from a name.

    The hull layer is the one drawn underneath every part: the biggest thing on
    the canvas, and the only one that is not sitting on something else.

    It is also checked, because the interesting failure is silent. A hull whose
    author drew the barbette *closed* — the ring painted on the hull layer, and
    the turret layer on top of it — composites to a ship that looks right and
    produces a turret that turns with a ring of deck attached to it. The count is
    of pixels covered by some other layer and transparent on this one, which is
    zero for a hull drawn with its barbettes open, and it is printed rather than
    acted on: only a person knows whether a closed barbette was meant.
    """
    best, best_cover = None, -1
    for m in masks:
        n = sum(m)
        if n > best_cover:
            best, best_cover = m, n
    if best is None:
        return bytearray(w * h)
    out = bytearray(best)
    for q in range(w * h):
        if not rgba[q * 4 + 3]:
            out[q] = 0
    return out


def run(args):
    if args.doc and not os.path.exists(args.doc):
        raise SystemExit("hf-parts: no such file: %s" % args.doc)
    w, h, rgba, masks, names, bare, from_doc, hull_layer = collect(args)
    stem = args.doc or (args.armed[0] if args.armed else "ship")
    name = (args.name or os.path.splitext(os.path.basename(stem))[0]).upper()
    name = "".join(ch if ch.isalnum() or ch in "-_" else "_" for ch in name)
    hull_mask = alpha_mask(w, h, bare) if bare is not None else (hull_layer if hull_layer is not None
                                                                else hull_mask_of(w, h, rgba, masks))
    if hull_layer is not None:
        # A closed barbette: pixels some part covers and the hull layer does not
        # have under it. Reported, not fixed — the honest fix is in the drawing.
        underneath = sum(1 for m in masks for q in range(w * h) if m[q] and not hull_mask[q])
        if underneath:
            print("  hf-parts: note: %d pixels of parts stand on nothing — the hull layer does not\n"
                  "            reach under them. A turret whose ring is painted on the hull rather\n"
                  "            than left open will carry that ring around with it." % underneath)
    parts = build_parts(w, h, masks, names, rgba, math.radians(args.traverse))
    classify(parts, w, h, hull_mask, rgba)
    moving = measure(parts, w, h, hull_mask, math.radians(args.traverse), rgba)
    if args.pivot:
        # `--pivot ROLE=name@x,y` for the one case the measurement cannot settle:
        # a part drawn in a single pose whose shape does not say where it turns.
        for spec in args.pivot.split():
            role, _, rest = spec.partition("=")
            who, _, xy = rest.partition("@")
            px, _, py = xy.partition(",")
            for p in moving:
                if p.role == role and (not who or who.lower() in p.name.lower()):
                    p.pivot = (float(px), float(py))
                    p.bearing, p.long = bearing_axis(p.mask, w, h, p.pivot[0], p.pivot[1],
                                                     warm_mask(rgba, w))
                    p.reach = reach_along(p.mask, w, h, p.pivot[0], p.pivot[1], p.bearing)
    for spec in (args.barrels or "").split():
        role, _, n = spec.partition("@")
        for p in moving:
            if p.role == role:
                p.barrels = max(1, int(n))
    for spec in (args.sep or "").split():
        role, _, d = spec.partition("@")
        for p in moving:
            if p.role == role:
                p.separation = float(d)
    counting = {"turret": 0, "nozzle": 0, "vernier": 0}
    for p in moving:
        if p.role in counting:
            counting[p.role] += 1
            p.file = "_%s-%s%d.png" % (name, p.role, counting[p.role])
    # A part the author cut out themselves: the file name they gave, and its own
    # pixels as the part's mask rather than a rectangle to segment. This is the
    # one form the loader cannot get wrong — see the `art` branch in
    # `hf_hull_art_design` — so it is worth being able to say.
    for spec in (args.art or "").split():
        role, _, rest = spec.partition("=")
        who, _, path = rest.partition("@")
        for p in moving:
            if p.role != role or path == "":
                continue
            if who and who.lower() not in p.name.lower():
                continue
            full = path if os.path.isabs(path) else os.path.join(args.out or ".", path)
            if not os.path.exists(full):
                # Also try it beside the drawing, which is where an author will
                # have put it and where the loader will look for it.
                alt = os.path.join(os.path.dirname(args.doc or (args.armed[0] if args.armed else "")), path)
                if os.path.exists(alt):
                    full = alt
                else:
                    raise SystemExit("hf-parts: --art %s names %s, which is not at %s or %s"
                                     % (spec, path, full, alt))
            aw, ah, apx = read_png(full)
            if (aw, ah) != (w, h):
                raise SystemExit("hf-parts: %s is %dx%d and the hull is %dx%d — a mount's art "
                                 "is the hull's own canvas or it cannot be registered to it"
                                 % (path, aw, ah, w, h))
            p.mask = bytearray(1 if apx[q * 4 + 3] >= ALPHA else 0 for q in range(w * h))
            p.file = path
            p.pivot = refine_pivot(p.mask, w, h) if any(p.mask) else p.pivot
            warm = warm_mask(apx, w)
            p.bearing, p.long = bearing_axis(p.mask, w, h, p.pivot[0], p.pivot[1], warm)
            p.reach = reach_along(p.mask, w, h, p.pivot[0], p.pivot[1], p.bearing)
            p.box = box_of(p.mask, w, h)
            print("  %s: art from %s, %d px, pivot %.1f,%.1f" % (
                p.name, path, sum(p.mask), p.pivot[0], p.pivot[1]))

    print("%s: %dx%d on %s" % (name, w, h, from_doc))
    for p in parts:
        line = "  %-8s %-18s %6d px  pivot %.1f,%.1f  bearing %6.1f deg  reach %5.1f" % (
            p.role, p.name[:18], p.pixels(), p.pivot[0], p.pivot[1], math.degrees(p.bearing), p.reach)
        if p.fit is not None:
            line += "  fit %.3f" % p.fit
        print(line)
        if args.verbose:
            print("           %s" % p.why)
    if args.report:
        if args.preview:
            write_preview(args.preview, w, h, rgba, parts, hull_mask)
        return 0

    out = args.out
    os.makedirs(out, exist_ok=True)
    # Erase the parts out of the hull, and only inside it: a part's mask reaches
    # wherever the part is drawn, and on the bare drawing the hull is the only
    # thing there is to take a pixel out of.
    # The hull drawing is the hull layer itself, with the mounts lifted off it.
    # `moving` is what classification decided is a mount, so a barbette ring the
    # author painted on the hull stays where it was drawn — it is deck, and a
    # turret standing in it will be drawn on top of it at whatever angle it
    # points, which is the whole reason the ring is painted rather than cut.
    hull_rgba = erase_under_parts(w, h, rgba, hull_mask, moving)
    hull_blob = _png_blob(w, h, hull_rgba)
    sec_px, kinds, cols, rows = shelf_map(w, h, hull_rgba, parts, moving)
    sec_blob = _png_blob(w, h, sec_px)
    for p in moving:
        if p.file:
            write_png(os.path.join(out, p.file), w, h, part_png(w, h, rgba, p))
    write_png(os.path.join(out, name + ".png"), w, h, hull_rgba)
    write_png(os.path.join(out, name + ".sections.png"), w, h, sec_px)
    ship = sidecar(name, args.size_class, args.faction, args.length, w, h, moving,
                   args.description or "части разделены hf-parts: %d вращающихся, %d сопел"
                   % (counting["turret"], counting["nozzle"]),
                   from_doc, math.radians(args.traverse))
    project = dict(ship)
    project["format"] = "hulkfall-shipyard/1"
    project["hull"] = url(hull_blob)
    project["sections"] = url(sec_blob)
    project["parts"] = [{"name": p.file, "role": p.role, "png": url(part_png(w, h, rgba, p)),
                         "pivot": [round(p.pivot[0], 2), round(p.pivot[1], 2)],
                         "box": list(p.box), "reach": round(p.reach, 2),
                         "bearing": round(p.bearing, 4), "states": len(p.states),
                         "why": p.why} for p in moving if p.file]
    with open(os.path.join(out, name + ".json"), "w", encoding="utf-8") as f:
        json.dump(ship, f, ensure_ascii=False, indent=2)
        f.write("\n")
    with open(os.path.join(out, name + ".hfyard"), "w", encoding="utf-8") as f:
        json.dump(project, f, ensure_ascii=False)
        f.write("\n")
    if args.preview:
        write_preview(args.preview, w, h, rgba, parts, hull_mask)
    print("  %d rotating parts, %d nozzles, %d verniers; grid %dx%d cells" % (
        counting["turret"], counting["nozzle"], counting["vernier"], cols, rows))
    print("  written: %s" % ", ".join(sorted(os.listdir(out))))
    return 0


def _png_blob(w, h, rgba):
    raw = b"".join(b"\x00" + bytes(rgba[y * w * 4:(y + 1) * w * 4]) for y in range(h))

    def chunk(tag, body):
        blob = tag + body
        return struct.pack(">I", len(body)) + blob + struct.pack(">I", zlib.crc32(blob) & 0xFFFFFFFF)

    return (b"\x89PNG\r\n\x1a\n"
            + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0))
            + chunk(b"IDAT", zlib.compress(raw, 6))
            + chunk(b"IEND", b""))


def write_preview(path, w, h, rgba, parts, hull_mask):
    pw, ph, px = parts_png(w, h, rgba, parts, hull_mask)
    write_png(path, pw, ph, px)
    print("  preview: %s (%dx%d)" % (path, pw, ph))


def main():
    ap = argparse.ArgumentParser(
        description="Split a layered drawing into a hull and its rotating parts.",
        formatter_class=argparse.RawDescriptionHelpFormatter, epilog=__doc__.split("What comes out:")[-1])
    ap.add_argument("doc", nargs="?", default=None,
                    help="the layered PSD; with --armed/--bare, leave it out")
    ap.add_argument("--armed", action="append", default=[], metavar="PNG",
                    help="the ship with its parts on it; repeat for each pose you have, "
                         "which is what lets the pivot be solved rather than estimated")
    ap.add_argument("--bare", default=None, metavar="PNG",
                    help="the same ship exported with the part layers hidden")
    ap.add_argument("--name", default=None)
    ap.add_argument("--class", dest="size_class", default="capital",
                    choices=["fighter", "frigate", "destroyer", "cruiser", "capital"])
    ap.add_argument("--faction", default="player", choices=["player", "pirate", "hegemony"])
    ap.add_argument("--length", type=float, default=150.0, help="hull length in world units")
    ap.add_argument("--out", default=None, help="where the files go (default: assets/ships/<faction>)")
    ap.add_argument("--traverse", type=float, default=40.0, help="degrees a second the barrels swing")
    ap.add_argument("--description", default=None)
    ap.add_argument("--pivot", default=None,
                    help='override one pivot: ROLE=name@x,y (e.g. turret=part-2@305,120)')
    ap.add_argument("--barrels", default=None,
                    help='override the barrel count: ROLE=name@N (e.g. turret@2). The '
                         'count is measured from the drawing, and some drawings defeat '
                         'the measurement — see barrel_bands.')
    ap.add_argument("--sep", default=None,
                    help='override the distance between twin barrels: ROLE=name@D, in texels')
    ap.add_argument("--art", default=None,
                    help='say which file holds a part the author cut out themselves: '
                         'ROLE=name@FILE (e.g. turret=nest-port@_FILIA-nest-port.png). The '
                         'file is the part alone on the hull canvas, which is the one form '
                         'the loader cannot get wrong. Parts that arrive from a PSD already '
                         'have their file; this is for the ones that do not, and it is also '
                         'the escape hatch for a rectangle the measurement cannot settle.')
    ap.add_argument("--preview", default=None, help="write the decision as a picture here")
    ap.add_argument("--report", action="store_true", help="say what it decided; write nothing")
    ap.add_argument("-v", "--verbose", action="store_true")
    args = ap.parse_args()
    if not args.doc and not args.armed:
        ap.error("hand over a PSD, or --armed PNGs with the --bare one")
    if args.armed and not args.bare:
        ap.error("--armed needs --bare: the parts are what the two drawings disagree about")
    if args.out is None:
        args.out = os.path.join(ROOT, "assets", "ships", args.faction)
    if args.preview is None and not args.report:
        args.preview = os.path.join(ROOT, ".verify", "parts", "%s-parts.png" %
                                    (args.name or "ship").upper())
    return run(args)


if __name__ == "__main__":
    sys.exit(main())
