#!/usr/bin/env python3
"""filia-layers.py — the drawn hull and its mounts, separated.

The game used to be given one picture of Filia with her turret and her two
machine-gun nests painted onto it, and it had to work out which pixels belonged
to which: a flood fill from the edges of the rectangle the shipyard marked,
stopping at the drawing's own dark contour. It worked, and a segmentation that
*works* is still a guess — the deck under a mount had to be invented to fill the
hole the mount left when it turned.

The author's sheets make the guess unnecessary. `barbet.png` draws the hull with
the turret removed and the barbette left empty, and the old armed sheet still has
the turret and the nests on it, so the parts come apart by construction:

  FILIA.png            the hull, from the sheet with the turret removed
  FILIA-turret.png     the turret, cut from the armed sheet by the shipyard
  FILIA-nest-port.png  the two machine-gun nests, likewise
  FILIA-nest-starboard.png

All four are on the game's own canvas, registered to the coordinates the JSON
already holds — so a mount's `x`,`y` stays its pivot and nothing downstream has
to know that the art arrived in pieces. The registration is measured, not
guessed:

    python3 tools/filia-layers.py --check     # measure and print, change nothing
    python3 tools/filia-layers.py             # write assets/ships/player/*.png

The scale is taken from the two sheets' own units-per-pixel, worked out from the
hull's bounding box against the specification every sheet carries — 100 units
long, 46 wide. Measured, the armed sheet is 8.31 px/unit and the barbette sheet
7.16, so the barbette sheet is scaled by 1.16 and lands on the same canvas; its
aspect is 2.19 against the specification's 2.17, which is what says the two
drawings are the same ship and that one scale is right for both axes.
"""

import argparse
import os
import struct
import subprocess
import sys
import zlib

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SHIP_DIR = os.path.join(ROOT, "assets", "ships", "player")
ARMED = os.path.join(SHIP_DIR, "FILIA.png")
BARBETTE = os.path.expanduser("~/Downloads/barbet.png")
CANVAS_W, CANVAS_H = 384, 832
SPEC_LENGTH, SPEC_WIDTH = 100.0, 46.0


# ── PNG in and out, without a library ────────────────────────────────────────
#
# The project has no imaging dependency and this is not going to add one: what is
# needed is a read and a write of an 8-bit RGBA image, which is sixty lines.

def read_png(path):
    data = open(path, "rb").read()
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        raise SystemExit(f"{path}: not a PNG")
    i, idat, w, h, ct = 8, b"", 0, 0, 0
    while i < len(data):
        ln = struct.unpack(">I", data[i:i + 4])[0]
        typ = data[i + 4:i + 8]
        chunk = data[i + 8:i + 8 + ln]
        i += 12 + ln
        if typ == b"IHDR":
            w, h, bd, ct, _, _, inter = struct.unpack(">IIBBBBB", chunk)
            if bd != 8 or inter != 0:
                raise SystemExit(f"{path}: only 8-bit non-interlaced PNGs")
        elif typ == b"IDAT":
            idat += chunk
        elif typ == b"IEND":
            break
    ch = {0: 1, 2: 3, 4: 2, 6: 4}[ct]
    raw = zlib.decompress(idat)
    stride = w * ch
    out = bytearray(w * h * ch)
    prev = bytearray(stride)
    pos = 0
    for y in range(h):
        f = raw[pos]
        pos += 1
        line = bytearray(raw[pos:pos + stride])
        pos += stride
        for x in range(stride):
            a = line[x - ch] if x >= ch else 0
            b = prev[x]
            c = prev[x - ch] if x >= ch else 0
            if f == 1:
                line[x] = (line[x] + a) & 0xFF
            elif f == 2:
                line[x] = (line[x] + b) & 0xFF
            elif f == 3:
                line[x] = (line[x] + (a + b) // 2) & 0xFF
            elif f == 4:
                p = a + b - c
                pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
                pr = a if (pa <= pb and pa <= pc) else (b if pb <= pc else c)
                line[x] = (line[x] + pr) & 0xFF
        out[y * stride:(y + 1) * stride] = line
        prev = line
    return w, h, ch, bytes(out)


def write_png(path, w, h, rgba):
    raw = bytearray()
    for y in range(h):
        raw.append(0)
        raw += rgba[y * w * 4:(y + 1) * w * 4]

    def chunk(typ, data):
        return (struct.pack(">I", len(data)) + typ + data +
                struct.pack(">I", zlib.crc32(typ + data) & 0xFFFFFFFF))

    png = (b"\x89PNG\r\n\x1a\n" +
           chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0)) +
           chunk(b"IDAT", zlib.compress(bytes(raw), 9)) +
           chunk(b"IEND", b""))
    open(path, "wb").write(png)


def to_rgba(w, h, ch, data):
    if ch == 4:
        return bytearray(data)
    out = bytearray(w * h * 4)
    for p in range(w * h):
        if ch == 3:
            out[p * 4:p * 4 + 3] = data[p * 3:p * 3 + 3]
            out[p * 4 + 3] = 255
        elif ch == 1:
            v = data[p]
            out[p * 4:p * 4 + 3] = bytes((v, v, v))
            out[p * 4 + 3] = 255
        else:  # grey+alpha
            v = data[p * 2]
            out[p * 4:p * 4 + 3] = bytes((v, v, v))
            out[p * 4 + 3] = data[p * 2 + 1]
    return out


# ── what is the ship and what is the sheet it is printed on ──────────────────

def is_background(r, g, b):
    """The sheets print the ship on a dark blue-grey grid.

    The test is the sheet's own channel order — its background is the only thing
    on it that is bluer than it is red *and* dark — and it is a test on colour and
    not on brightness because the ship has dark parts too: nozzles, vents and the
    shadowed side of every plate.
    """
    return b > r + 6 and (r * 30 + g * 59 + b * 11) // 100 < 60


def is_annotation(r, g, b):
    """A label's own paint: bright, and grey.

    The sheets letter their annotations in white, and a label whose last letter
    touches the hull is connected to it — no component filter can take it off,
    which is how "20 L" left an "L" on the port flank through two rounds of this.
    What tells it from the ship is that the ship's artwork is warm: its plating is
    tan, its shadows are brown, and everything genuinely bright on it is warm too.
    A pixel that is bright *and* has no colour at all is the page's lettering.
    """
    return (r * 30 + g * 59 + b * 11) // 100 > 150 and abs(r - b) <= 10


def density_mask(w, h, rgba):
    mask = bytearray(w * h)
    for p in range(w * h):
        o = p * 4
        if not is_background(rgba[o], rgba[o + 1], rgba[o + 2]) and not is_annotation(rgba[o], rgba[o + 1], rgba[o + 2]):
            mask[p] = 1
    return mask


def erode(mask, w, h, n):
    cur = mask
    for _ in range(n):
        nxt = bytearray(w * h)
        for y in range(1, h - 1):
            row = y * w
            for x in range(1, w - 1):
                p = row + x
                if cur[p] and cur[p - 1] and cur[p + 1] and cur[p - w] and cur[p + w]:
                    nxt[p] = 1
        cur = nxt
    return cur


def dilate(mask, w, h, n):
    cur = mask
    for _ in range(n):
        nxt = bytearray(cur)
        for y in range(1, h - 1):
            row = y * w
            for x in range(1, w - 1):
                p = row + x
                if cur[p]:
                    nxt[p - 1] = 1
                    nxt[p + 1] = 1
                    nxt[p - w] = 1
                    nxt[p + w] = 1
        cur = nxt
    return cur


def largest_component(mask, w, h):
    """The ship, and not the page it is printed on.

    The opening above takes the text off — it is thin and the hull is not — but
    the panel's own frame lines survive it: they are three pixels wide and they
    run the whole height of the crop, so a bounding box taken over everything
    left comes out 440x760 for a ship that is 327x716. A component is what tells
    the ship from the furniture.
    """
    seen = bytearray(w * h)
    best = None
    for start in range(w * h):
        if seen[start] or not mask[start]:
            continue
        stack = [start]
        seen[start] = 1
        count = 0
        x0, y0, x1, y1 = w, h, -1, -1
        while stack:
            p = stack.pop()
            count += 1
            x, y = p % w, p // w
            if x < x0:
                x0 = x
            if x > x1:
                x1 = x
            if y < y0:
                y0 = y
            if y > y1:
                y1 = y
            for q in (p - 1, p + 1, p - w, p + w):
                if q < 0 or q >= w * h or seen[q] or not mask[q]:
                    continue
                # A step between rows must not wrap around the edge of the image.
                if abs((q % w) - x) > 1:
                    continue
                seen[q] = 1
                stack.append(q)
        if best is None or count > best[0]:
            best = (count, x0, y0, x1, y1)
    out = bytearray(w * h)
    if best is None:
        return out, (0, 0, -1, -1)
    # Second pass: keep exactly the pixels of the winner.
    stack = [best[2] * w + best[1]]
    keep = bytearray(w * h)
    index = None
    for start in range(w * h):
        if mask[start] and not keep[start]:
            stack = [start]
            keep[start] = 1
            pixels = []
            while stack:
                p = stack.pop()
                pixels.append(p)
                x = p % w
                for q in (p - 1, p + 1, p - w, p + w):
                    if q < 0 or q >= w * h or keep[q] or not mask[q]:
                        continue
                    if abs((q % w) - x) > 1:
                        continue
                    keep[q] = 1
                    stack.append(q)
            if len(pixels) == best[0]:
                index = pixels
                break
    if index:
        for p in index:
            out[p] = 1
    return out, (best[1], best[2], best[3], best[4])


def bbox(mask, w, h):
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
    return x0, y0, x1, y1


def drop_small(mask, w, h, min_px):
    """Blobs that are not the ship: a label's last letter, a stray speck.

    The gate above is a silhouette test with a two-pixel tolerance, and a bold
    label that ends *inside* the old hull's outline passes it — which is how a
    fragment of "20 L" ended up printed on the port flank in the game's own art.
    It is six pixels across; the hull is a hundred and seventy thousand. Size is
    what tells them apart.
    """
    seen = bytearray(w * h)
    dropped = 0
    for start in range(w * h):
        if seen[start] or not mask[start]:
            continue
        stack = [start]
        seen[start] = 1
        pixels = []
        while stack:
            p = stack.pop()
            pixels.append(p)
            x = p % w
            for q in (p - 1, p + 1, p - w, p + w):
                if q < 0 or q >= w * h or seen[q] or not mask[q]:
                    continue
                if abs((q % w) - x) > 1:
                    continue
                seen[q] = 1
                stack.append(q)
        if len(pixels) < min_px:
            for p in pixels:
                mask[p] = 0
            dropped += len(pixels)
    return dropped


def gate_to_silhouette(mask, sw, sh, box, scale, old_alpha, ow, oh, cx, cy):
    """Keep only what falls inside the ship the game already has.

    The opening above takes the labels off the page, but a label that runs *into*
    the hull is not thin there: "ENGINEERING 20 L" ends inside the ship's port
    flank, the two are one component, and the first run of this printed a fragment
    of the word on the bow. What separates them is the silhouette of the armed
    sheet, which has no labels on it by construction — the old art was cut from a
    page that had none. The two agree to within a couple of pixels everywhere
    else, so a small tolerance is all it takes.
    """
    scx = (box[0] + box[2]) * 0.5
    scy = (box[1] + box[3]) * 0.5
    kept = 0
    for y in range(sh):
        cy_ = int(round(cy + (y - scy) * scale))
        for x in range(sw):
            p = y * sw + x
            if not mask[p]:
                continue
            cx_ = int(round(cx + (x - scx) * scale))
            inside = False
            for dy in (-2, 0, 2):
                for dx in (-2, 0, 2):
                    qx, qy = cx_ + dx, cy_ + dy
                    if 0 <= qx < ow and 0 <= qy < oh and old_alpha[qy * ow + qx]:
                        inside = True
            if inside:
                kept += 1
            else:
                mask[p] = 0
    return kept


def resample(src, sw, sh, mask, box, scale, out_w, out_h, cx, cy):
    """`src` placed on the canvas: scaled about the ship's own centre.

    Nearest neighbour, and not for speed: the art arrives at 7.2 pixels a unit and
    the game draws it at 8.3, so this is an upscale of a drawing by 16% — a
    filtered one would soften every panel line on the hull, and the whole point of
    the new sheet is that those lines are sharper than the old art's.
    """
    x0, y0, x1, y1 = box
    out = bytearray(out_w * out_h * 4)
    scx = (x0 + x1) * 0.5
    scy = (y0 + y1) * 0.5
    for y in range(out_h):
        sy = int(round(scy + (y - cy) / scale))
        if sy < 0 or sy >= sh:
            continue
        for x in range(out_w):
            sx = int(round(scx + (x - cx) / scale))
            if sx < 0 or sx >= sw:
                continue
            p = sy * sw + sx
            if not mask[p]:
                continue
            o = p * 4
            q = (y * out_w + x) * 4
            out[q:q + 4] = src[o:o + 4]
    return out


def measure(mask, w, h, label):
    x0, y0, x1, y1 = bbox(mask, w, h)
    bw, bh = x1 - x0 + 1, y1 - y0 + 1
    print(f"  {label}: bbox {x0},{y0} {bw}x{bh}  aspect {bh / bw:.3f}  "
          f"{bh / SPEC_LENGTH:.3f} px/unit long, {bw / SPEC_WIDTH:.3f} wide")
    return x0, y0, x1, y1


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--barbette", default=BARBETTE, help="the sheet with the turret removed")
    ap.add_argument("--armed", default=ARMED, help="the sheet as it is today, with the mounts on it")
    ap.add_argument("--check", action="store_true", help="measure and print, write nothing")
    args = ap.parse_args()

    print("the armed sheet (the canvas everything else is registered to):")
    aw, ah, ach, adata = read_png(args.armed)
    argb = to_rgba(aw, ah, ach, adata)
    amask = bytearray(aw * ah)
    for p in range(aw * ah):
        if argb[p * 4 + 3] > 40:
            amask[p] = 1
    abox = measure(amask, aw, ah, "armed")

    print("the barbette sheet (the hull, no turret):")
    bw, bh, bch, bdata = read_png(args.barbette)
    brgba = to_rgba(bw, bh, bch, bdata)
    bmask = density_mask(bw, bh, brgba)
    # One panel of a page. The sheet is three views of the same hull side by side
    # with a detail strip under them, and only the first panel is the ship at the
    # scale this is registered against; the rest of the page would stretch the
    # bounding box across the paper.
    for y in range(bh):
        for x in range(bw):
            if x < 60 or x > 500 or y < 30 or y > 870:
                bmask[y * bw + x] = 0
    # The sheet is a page: the ship, and beside it the labels and the dimension
    # lines. Text is thin and the ship is not, so an opening takes the annotations
    # off and leaves the hull — measured on this sheet, it turns a bounding box of
    # 396x731 that includes the labels into the ship's own 327x716.
    #
    # Five pixels and not three: at three, a bold label's stroke and the tick line
    # that runs from it to the hull both survive, and the label comes with them —
    # the first run of this left a fragment of "ENGINEERING" printed on the port
    # bow in the game's own art. At five the strokes are gone and the hull is
    # untouched, because the narrowest thing on it is the nose's aerial and that
    # is twelve pixels across.
    thin = bmask
    bmask = dilate(erode(bmask, bw, bh, 5), bw, bh, 5)
    bmask, _ = largest_component(bmask, bw, bh)
    kept = sum(bmask)
    print(f"  annotations and furniture removed: {sum(thin) - kept} of {sum(thin)} pixels")
    bbox_ = measure(bmask, bw, bh, "barbette")

    armed_ppu = (abox[3] - abox[1] + 1) / SPEC_LENGTH
    barb_ppu = (bbox_[3] - bbox_[1] + 1) / SPEC_LENGTH
    scale = armed_ppu / barb_ppu
    print(f"  scale: {scale:.4f} (armed {armed_ppu:.3f} px/unit, barbette {barb_ppu:.3f})")
    print(f"  the scaled hull lands at "
          f"{(bbox_[2] - bbox_[0] + 1) * scale:.0f}x{(bbox_[3] - bbox_[1] + 1) * scale:.0f} "
          f"against the armed sheet's {abox[2] - abox[0] + 1}x{abox[3] - abox[1] + 1}")

    cx = (abox[0] + abox[2]) * 0.5
    cy = (abox[1] + abox[3]) * 0.5
    gated = gate_to_silhouette(bmask, bw, bh, bbox_, scale, amask, aw, ah, cx, cy)
    specks = drop_small(bmask, bw, bh, 200)
    print(f"  inside the ship the game already has: {gated} pixels, {specks} dropped as specks")
    bbox_ = bbox(bmask, bw, bh)
    hull = resample(brgba, bw, bh, bmask, bbox_, scale, CANVAS_W, CANVAS_H, cx, cy)
    opaque = sum(1 for p in range(CANVAS_W * CANVAS_H) if hull[p * 4 + 3] > 40)
    print(f"  hull on the canvas: {opaque} opaque pixels")

    if args.check:
        print("--check: nothing written")
        return 0

    out = os.path.join(SHIP_DIR, "FILIA.png")
    write_png(out, CANVAS_W, CANVAS_H, hull)
    print(f"wrote {os.path.relpath(out, ROOT)}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
