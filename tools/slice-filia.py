#!/usr/bin/env python3
"""slice-filia.py — take Filia's top view off the technical sheet as a hull sprite.

The sheet is one image with seven panels: top-down plan, armour layout, internal
layout, weapon and engine details, and a specification table. Panel 1 is the one
the game wants — straight down, on a flat background, which is exactly what a
hull sprite is. Panels 2 and 3 are the same ship wearing the armour and
component colours, so they are of no use as art and only get in the way of
finding the right blob.

Two things have to be true before the sheet's own pixels can be a sprite, and
both are checked rather than assumed:

  * the view is straight down, because the hull is rotated about its centre
    every frame and any yaw in the art would skew as it turns — tested by
    mirroring the silhouette about its long axis;
  * it fits the module grid, because the engine paints damage one whole cell at
    a time and a ship that is not a whole number of cells wide cannot be
    wounded cleanly — the crop is box-filtered to whole cells, accumulating
    colour only over covered pixels so the flat navy background cannot bleed
    into the edge.

    tools/slice-filia.py SHEET.png --out yard/filia-hull.png --grid 12x26
    tools/slice-filia.py SHEET.png            # measure only, write nothing

The shipped hull was cut from the artist's own top-down render — not from the
seven-panel sheet, which is why `--alpha` is the path taken: the render is RGBA
with a transparent background, so its alpha *is* the silhouette and nothing has
to be guessed about leader lines or dimension text. The numbers below are what
the tool printed when the file in assets/ships/player was made:

    tools/slice-filia.py 39e87245-....png --alpha 8 --grid 12x26 --cell 32 \
        --out assets/ships/player/FILIA.png

    hull: 809x1625 px, aspect 2.01 long/short, fill 74%,
          symmetric to 99.9% (centre drift 11.0 px)
    fitted to 12x26 cells at 32 px = 384x832 px,
          sheet scale 47% x 51% y, sprite 384x832 with 0 px margin

Sixteen pixels to the cell was the first trial and it only holds up to 3x zoom;
at 32 the panel lines and the plating on the turret are still there at 6x, which
is as far in as the camera goes. The 12x26 grid is the sheet's own — 46 units of
beam across twelve columns of 3.85 — so the drawing is squeezed 8% across to fit
it. The alternative was a grid that matches the render and contradicts the
sheet, and the sheet is the document.

The background is taken from the sheet's own commonest colour; the ship is the
largest connected blob of everything that is not it. Leader lines, arrows,
dimension text and the neighbouring panels all fall out of that for free,
because none of them is attached to the hull.
"""

import argparse
import os
import struct
import sys
import zlib
from collections import Counter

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

    def chunk(tag, body):
        return (struct.pack(">I", len(body)) + tag + body
                + struct.pack(">I", zlib.crc32(tag + body) & 0xFFFFFFFF))

    data = (b"\x89PNG\r\n\x1a\n"
            + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0))
            + chunk(b"IDAT", zlib.compress(raw, 9))
            + chunk(b"IEND", b""))
    with open(path, "wb") as f:
        f.write(data)


def to_rgb(w, h, ch, px):
    """Normalise to one RGB buffer; the sheet's alpha, if any, is not needed."""
    if ch == 3:
        return bytearray(px)
    out = bytearray(w * h * 3)
    for i in range(w * h):
        s = i * ch
        d = i * 3
        if ch == 4:
            out[d:d + 3] = px[s:s + 3]
        else:
            out[d] = out[d + 1] = out[d + 2] = px[s]
    return out


def background_colour(w, h, px):
    tally = Counter()
    for y in range(0, h, 3):
        row = y * w * 3
        for x in range(0, w, 3):
            i = row + x * 3
            tally[(px[i], px[i + 1], px[i + 2])] += 1
    return tally.most_common(1)[0][0]


def not_background(w, h, px, bg, box, thresh):
    """Everything that is not the flat colour the sheet is drawn on.

    A flood fill from the frame was the obvious way to do this and is the wrong
    way: the dimension rules fence the hull in on all four sides, so the navy
    between the fence and the ship is sealed off from the frame and comes back
    as ship. The background here is flat to within two levels, measured, so a
    plain distance test separates it cleanly, and the rules and labels are dealt
    with afterwards by the opening and by where they sit.
    """
    x0, y0, x1, y1 = box
    bw, bh = x1 - x0, y1 - y0
    br, bgn, bb = bg
    ink = bytearray(bw * bh)
    for y in range(y0, y1):
        src = (y * w + x0) * 3
        dst = (y - y0) * bw
        for x in range(bw):
            i = src + x * 3
            d = px[i] - br
            if d < 0:
                d = -d
            e = px[i + 1] - bgn
            if e < 0:
                e = -e
            if e > d:
                d = e
            e = px[i + 2] - bb
            if e < 0:
                e = -e
            if e > d:
                d = e
            if d > thresh:
                ink[dst + x] = 1
    return ink, bw, bh


def _erode(mask, bw, bh, r):
    """Ink only where the whole (2r+1) square is ink; a pen stroke does not survive."""
    tmp = bytearray(bw * bh)
    for y in range(bh):
        row = y * bw
        for x in range(bw):
            if x - r < 0 or x + r >= bw:
                continue
            keep = 1
            for d in range(-r, r + 1):
                if not mask[row + x + d]:
                    keep = 0
                    break
            tmp[row + x] = keep
    out = bytearray(bw * bh)
    for y in range(bh):
        for x in range(bw):
            if y - r < 0 or y + r >= bh:
                continue
            keep = 1
            for d in range(-r, r + 1):
                if not tmp[(y + d) * bw + x]:
                    keep = 0
                    break
            out[y * bw + x] = keep
    return out


def _dilate(mask, bw, bh, r):
    """Ink where any of the square is ink: grows the survivors back to size."""
    tmp = bytearray(bw * bh)
    for y in range(bh):
        row = y * bw
        for x in range(bw):
            hit = 0
            for d in range(-r, r + 1):
                xx = x + d
                if 0 <= xx < bw and mask[row + xx]:
                    hit = 1
                    break
            tmp[row + x] = hit
    out = bytearray(bw * bh)
    for y in range(bh):
        for x in range(bw):
            hit = 0
            for d in range(-r, r + 1):
                yy = y + d
                if 0 <= yy < bh and tmp[yy * bw + x]:
                    hit = 1
                    break
            out[y * bw + x] = hit
    return out


def thin_strokes_gone(mask, bw, bh, r):
    """Opening: erode then dilate, which deletes anything thinner than 2r+1.

    The sheet labels each section with a leader line whose arrow touches the
    hull, so in the raw mask the text, the arrow and the ship are one connected
    blob and the ship's bounding box grows to take in the whole margin. Panel
    frames, dimension rules and text are all a few pixels thick; the hull is
    hundreds. Eroding and dilating back leaves the mass and deletes the pen.
    """
    return _dilate(_erode(mask, bw, bh, r), bw, bh, r)


def density_filter(mask, bw, bh, r, frac):
    """Drop ink that has too little ink around it to be part of a solid body.

    The last of the sheet's habits to survive every other step: a leader line
    whose arrow touches the hull is joined to it, so the label at the other end
    of that line is inside the hull's own component no matter how the component
    is chosen. Thickness alone does not separate them — the text is as thick as
    the arrow. Density does. A stroke a few pixels wide covers a third of the
    square around it; the hull covers nearly all of it.
    """
    step = bw + 1
    acc = [0] * (step * (bh + 1))
    for y in range(bh):
        row = y * bw
        up = y * step
        cur = (y + 1) * step
        run = 0
        for x in range(bw):
            run += mask[row + x]
            acc[cur + x + 1] = acc[up + x + 1] + run
    out = bytearray(bw * bh)
    for y in range(bh):
        row = y * bw
        y0 = y - r if y > r else 0
        y1 = y + r + 1 if y + r + 1 < bh else bh
        for x in range(bw):
            if not mask[row + x]:
                continue
            x0 = x - r if x > r else 0
            x1 = x + r + 1 if x + r + 1 < bw else bw
            n = acc[y1 * step + x1] - acc[y0 * step + x1] - acc[y1 * step + x0] + acc[y0 * step + x0]
            if n >= frac * (y1 - y0) * (x1 - x0):
                out[row + x] = 1
    return out


def coarse_region(ink, bw, bh, block, frac, min_area):
    """The hull as a mass, found on a block-averaged copy of the mask.

    Eroding the full-resolution mask was the first attempt and it is not enough:
    the section rules on this sheet are three and four pixels thick, so an
    opening wide enough to delete them also cuts the hull in half, and one
    narrow enough to keep the hull leaves the rules behind and drags a dimension
    line into the sprite. Averaging into blocks separates by coverage instead of
    by width. A rule of any thickness up to `block` covers less than half of
    every block it crosses and disappears; the hull fills its blocks. The
    survivors are grown back by one block so the silhouette keeps its edges.
    """
    cw, ch = (bw + block - 1) // block, (bh + block - 1) // block
    dens = [0] * (cw * ch)
    for y in range(bh):
        row = y * bw
        cy = y // block
        for x in range(bw):
            if ink[row + x]:
                dens[cy * cw + x // block] += 1
    cm = bytearray(cw * ch)
    for i in range(cw * ch):
        if dens[i] >= frac * block * block:
            cm[i] = 1
    blobs = components(cm, cw, ch, max(1, min_area // (block * block)))
    if not blobs:
        return None, None
    hull = blobs[0]
    region = bytearray(bw * bh)
    for p in hull["pixels"]:
        cy, cx = divmod(p, cw)
        for y in range(cy * block, min(bh, (cy + 1) * block)):
            row = y * bw
            for x in range(cx * block, min(bw, (cx + 1) * block)):
                region[row + x] = 1
    for _ in range(block):
        region = _dilate(region, bw, bh, 1)
    return region, hull


def components(mask, bw, bh, min_area):
    """4-connected blobs of ink, largest first, each carrying its own pixels."""
    seen = bytearray(bw * bh)
    found = []
    for start in range(bw * bh):
        if not mask[start] or seen[start]:
            continue
        stack = [start]
        seen[start] = 1
        area = 0
        pixels = []
        x0 = x1 = start % bw
        y0 = y1 = start // bw
        while stack:
            p = stack.pop()
            area += 1
            if len(pixels) < 4000000:
                pixels.append(p)
            x = p % bw
            y = p // bw
            if x < x0:
                x0 = x
            if x > x1:
                x1 = x
            if y < y0:
                y0 = y
            if y > y1:
                y1 = y
            if x > 0 and mask[p - 1] and not seen[p - 1]:
                seen[p - 1] = 1
                stack.append(p - 1)
            if x + 1 < bw and mask[p + 1] and not seen[p + 1]:
                seen[p + 1] = 1
                stack.append(p + 1)
            if y > 0 and mask[p - bw] and not seen[p - bw]:
                seen[p - bw] = 1
                stack.append(p - bw)
            if y + 1 < bh and mask[p + bw] and not seen[p + bw]:
                seen[p + bw] = 1
                stack.append(p + bw)
        if area >= min_area:
            found.append({"area": area, "box": (x0, y0, x1 + 1, y1 + 1), "pixels": pixels})
    found.sort(key=lambda c: -c["area"])
    return found


def symmetry(bw, bh, box, pixels, origin):
    """Mirror mismatch about the long axis, plus how far the centre wanders.

    A straight-down view of a ship that is symmetric about its centreline gives
    a near-constant centre and few disagreeing pixels; a three-quarter view
    drifts from bow to stern and mismatches everywhere. Only the hull's own
    pixels are tested: anything else left in the box, such as a detached shadow
    or a label, would pull the centre about and libel the drawing.
    """
    x0, y0, x1, y1 = box
    ox, oy = origin
    mask = bytearray(bw * bh)
    for p in pixels:
        mask[p] = 1
    at = lambda x, y: mask[(y - oy) * bw + (x - ox)]
    centres = []
    for y in range(y0, y1):
        left = right = -1
        for x in range(x0, x1):
            if at(x, y):
                if left < 0:
                    left = x
                right = x
        if left >= 0:
            centres.append((left + right) * 0.5)
    if not centres:
        return 1.0, 0.0, 0.0
    axis = sorted(centres)[len(centres) // 2]
    bad = total = 0
    for y in range(y0, y1):
        for x in range(x0, x1):
            mx = int(2 * axis - x + 0.5)
            if mx < x0 or mx >= x1:
                continue
            total += 1
            if at(x, y) != at(mx, y):
                bad += 1
    drift = max(centres) - min(centres)
    return (bad / total if total else 1.0), axis, drift


def crop(sheet, w, x0, y0, x1, y1, mask, bw, srcalpha=None):
    """Pull the hull out: colour kept, everything else transparent.

    When the sheet already carries its own alpha, that alpha is kept rather than
    replaced by a hard one. A render comes with two or three levels of softness
    along every edge, and throwing them away to a 0-or-255 mask is what makes a
    cut-out look like a sticker.
    """
    cw, chh = x1 - x0, y1 - y0
    out = bytearray(cw * chh * 4)
    for y in range(chh):
        row = (y0 + y) * bw
        for x in range(cw):
            if mask[row + x0 + x]:
                src = ((y0 + y) * w + x0 + x) * 3
                dst = (y * cw + x) * 4
                out[dst] = sheet[src]
                out[dst + 1] = sheet[src + 1]
                out[dst + 2] = sheet[src + 2]
                out[dst + 3] = srcalpha[(y0 + y) * w + x0 + x] if srcalpha else 255
    return out


def fit(cw, chh, rgba, gw, gh):
    """Box-filter the crop onto whole cells.

    Colour is averaged over covered pixels only, and alpha carries the coverage,
    so the flat navy background never darkens the silhouette's edge. Sampling at
    the centre of each destination pixel's source rectangle keeps a downscale
    this large from skipping the thin panel lines the art is made of.
    """
    out = bytearray(gw * gh * 4)
    for ty in range(gh):
        sy0 = ty * chh / gh
        sy1 = (ty + 1) * chh / gh
        for tx in range(gw):
            sx0 = tx * cw / gw
            sx1 = (tx + 1) * cw / gw
            r = g = b = a = n = 0
            y = sy0
            while y < sy1:
                yy = int(y)
                if yy >= chh:
                    break
                x = sx0
                while x < sx1:
                    xx = int(x)
                    if xx >= cw:
                        break
                    i = (yy * cw + xx) * 4
                    n += 1
                    av = rgba[i + 3]
                    if av:
                        r += rgba[i] * av
                        g += rgba[i + 1] * av
                        b += rgba[i + 2] * av
                        a += av
                    x += 0.5
                y += 0.5
            d = (ty * gw + tx) * 4
            if a:
                out[d] = r // a
                out[d + 1] = g // a
                out[d + 2] = b // a
            out[d + 3] = a // max(1, n)
    return out


def scale_to(rgba, w, h, pad):
    """Place the fitted hull inside a padded sprite, as the engine lays sprites out."""
    sw, sh = w + pad * 2, h + pad * 2
    out = bytearray(sw * sh * 4)
    for y in range(h):
        src = y * w * 4
        dst = ((y + pad) * sw + pad) * 4
        out[dst:dst + w * 4] = rgba[src:src + w * 4]
    return out, sw, sh


def map_lines(mask, bw, box, origin, cols, rows):
    """A coarse picture of what the mask kept, for when a cut comes out wrong."""
    x0, y0, x1, y1 = box
    ox, oy = origin
    out = []
    for r in range(rows):
        cy0 = y0 + r * (y1 - y0) // rows
        cy1 = max(cy0 + 1, y0 + (r + 1) * (y1 - y0) // rows)
        line = []
        for c in range(cols):
            cx0 = x0 + c * (x1 - x0) // cols
            cx1 = max(cx0 + 1, x0 + (c + 1) * (x1 - x0) // cols)
            n = tot = 0
            for y in range(cy0, cy1):
                row = (y - oy) * bw
                for x in range(cx0, cx1):
                    tot += 1
                    n += mask[row + x - ox]
            line.append(" .:-=+*#%@"[min(9, int(16 * n / max(1, tot)))])
        out.append("".join(line))
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("sheet")
    ap.add_argument("--window", default=None,
                    help="fractional x0,y0,x1,y1 to search; defaults to panel 1, or to the whole image with --alpha")
    ap.add_argument("--alpha", type=int, default=0,
                    help="use the image's own alpha above this value as the mask, whole image, nothing else")
    ap.add_argument("--flood", type=int, default=8,
                    help="how close to the background colour still counts as background")
    ap.add_argument("--min-area", type=int, default=2000, help="smallest blob worth calling a ship")
    ap.add_argument("--grid", default=None, help="cell counts WxL, e.g. 12x26, to fit the hull onto")
    ap.add_argument("--cell", type=int, default=16, help="pixels per cell when fitting")
    ap.add_argument("--pad", type=int, default=0, help="transparent border, in pixels")
    ap.add_argument("--block", type=int, default=6,
                    help="block size for finding the hull; rules up to this thick vanish")
    ap.add_argument("--frac", type=float, default=0.5,
                    help="how much of a block must be ink for it to count as hull")
    ap.add_argument("--density", type=int, default=4,
                    help="radius of the neighbourhood a pixel needs company in")
    ap.add_argument("--dense-frac", type=float, default=0.4,
                    help="share of that neighbourhood that must be ink to keep a pixel")
    ap.add_argument("--map", action="store_true", help="print a coarse picture of what the mask kept")
    ap.add_argument("--out", help="where to write the sprite")
    args = ap.parse_args()

    w, h, ch, px = compare_png.read_png(args.sheet)
    sheet = to_rgb(w, h, ch, px)
    bg = background_colour(w, h, sheet)
    print(f"sheet {w}x{h}, {ch} channels, background rgb{bg}")

    spec = args.window if args.window else ("0,0,1,1" if args.alpha else "0.01,0.01,0.30,0.72")
    fx0, fy0, fx1, fy1 = (float(v) for v in spec.split(","))
    box = (int(fx0 * w), int(fy0 * h), int(fx1 * w), int(fy1 * h))
    print(f"searching {box[2]-box[0]}x{box[3]-box[1]} at {box[0]},{box[1]}")

    srcalpha = None
    if args.alpha:
        if ch != 4:
            raise SystemExit("slice-filia: --alpha needs an image with an alpha channel")
        srcalpha = bytes(px[3::4])
        bw, bh = box[2] - box[0], box[3] - box[1]
        mask = bytearray(bw * bh)
        kept = 0
        for y in range(box[1], box[3]):
            src = y * w
            dst = (y - box[1]) * bw
            for x in range(box[0], box[2]):
                if srcalpha[src + x] > args.alpha:
                    mask[dst + x - box[0]] = 1
                    kept += 1
        print(f"{kept} px of {bw*bh} carry alpha over {args.alpha}")
    else:
        ink, bw, bh = not_background(w, h, sheet, bg, box, args.flood)
        region, hull = coarse_region(ink, bw, bh, args.block, args.frac, args.min_area)
        if region is None:
            raise SystemExit("slice-filia: nothing ship-sized in that window")
        mask = bytearray(bw * bh)
        dropped = 0
        for i in range(bw * bh):
            if ink[i]:
                if region[i]:
                    mask[i] = 1
                else:
                    dropped += 1
    if not args.alpha:
        hb = hull["box"]
        print(f"hull found at {hb[0]*args.block+box[0]},{hb[1]*args.block+box[1]} on a {args.block} px grid; "
              f"{dropped} px of labels and rules dropped outside it")
    if not args.alpha:
        mask = density_filter(mask, bw, bh, args.density, args.dense_frac)
    blobs = components(mask, bw, bh, 1)
    if len(blobs) > 1:
        # Grown back by a full block, the hull's edge reaches label text that
        # sits against it, so trim to the hull itself and to anything solid
        # enough to be part of it, and let the rest go.
        big = blobs[0]
        bx0, by0, bx1, by1 = big["box"]
        keep = bytearray(bw * bh)
        parts = 0
        for b in blobs:
            bb = b["box"]
            if b is big or (b["area"] >= big["area"] * 0.02
                            and bx0 <= bb[0] and by0 <= bb[1] and bb[2] <= bx1 and bb[3] <= by1):
                if b is not big:
                    parts += 1
                for p in b["pixels"]:
                    keep[p] = 1
        mask = keep
        print(f"trimmed to the hull plus {parts} part(s) of its own size")
        blobs = components(mask, bw, bh, args.min_area)
    print(f"{len(blobs)} blobs over {args.min_area} px:")
    for b in blobs[:5]:
        bx = b["box"]
        print(f"  area {b['area']:8d}  {bx[2]-bx[0]:4d}x{bx[3]-bx[1]:4d} px  "
              f"aspect {(bx[3]-bx[1])/max(1, bx[2]-bx[0]):.2f}  at {bx[0]+box[0]},{bx[1]+box[1]}")
    if not blobs:
        raise SystemExit("slice-filia: nothing ship-sized in that window")

    if args.map:
        cols = 56
        rows = max(8, int(round(cols * (box[3] - box[1]) / (box[2] - box[0]) / 2)))
        print(f"mask over the search window ({cols}x{rows} chars):")
        for line in map_lines(mask, bw, box, box[:2], cols, rows):
            print("  " + line)

    ship = blobs[0]
    bx0, by0, bx1, by1 = ship["box"]
    sw, sh = bx1 - bx0, by1 - by0
    mism, axis, drift = symmetry(bw, bh, ship["box"], ship["pixels"], box[:2])
    print(f"hull: {sw}x{sh} px, aspect {sh/sw:.2f} long/short, "
          f"fill {100*ship['area']/(sw*sh):.0f}%, symmetric to {100*(1-mism):.1f}% "
          f"(centre drift {drift:.1f} px)")

    if args.map:
        cols = 56
        rows = max(8, int(round(cols * sh / sw / 2)))
        print(f"largest blob alone ({cols}x{rows} chars):")
        only = bytearray(bw * bh)
        for p in ship["pixels"]:
            only[p] = 1
        for line in map_lines(only, bw, ship["box"], box[:2], cols, rows):
            print("  " + line)

    if args.grid:
        gw, gh = (int(v) for v in args.grid.lower().split("x"))
    else:
        gw = gh = None
    if gw:
        pad = args.pad
        tw, th = gw * args.cell, gh * args.cell
        sprite, sw2, sh2 = scale_to(fit(sw, sh, crop(sheet, w, bx0, by0, bx1, by1, mask, bw, srcalpha), tw, th),
                                    tw, th, pad)
        print(f"fitted to {gw}x{gh} cells at {args.cell} px = {tw}x{th} px, "
              f"sheet scale {100*tw/sw:.0f}% x {100*th/sh:.0f}% y, "
              f"sprite {sw2}x{sh2} with {pad} px margin")
        out_px, ow, oh = sprite, sw2, sh2
    else:
        out_px = crop(sheet, w, bx0, by0, bx1, by1, mask, bw, srcalpha)
        ow, oh = sw, sh

    if args.out:
        os.makedirs(os.path.dirname(os.path.abspath(args.out)), exist_ok=True)
        write_png_rgba(args.out, ow, oh, out_px)
        cover = sum(1 for i in range(0, len(out_px), 4) if out_px[i + 3])
        print(f"wrote {args.out} ({ow}x{oh}, {cover} opaque px, "
              f"{100*cover/(ow*oh):.0f}% of the frame)")
    else:
        print("nothing written: give --out")


if __name__ == "__main__":
    main()
