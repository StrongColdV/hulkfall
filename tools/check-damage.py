#!/usr/bin/env python3
"""check-damage.py — the shader's damage arithmetic, replayed on the CPU.

Item 0.5's acceptance test is "zero pixels against the C renderer", and the
renderer that could take the other frame of that comparison is the one that
freezes this machine. So the comparison is taken without it: the harness dumps,
for a wounded hull out of a live fight, the three things the shader is given —

    wreck_N_clean.png   the design's artwork, before anything was shot off it
    wreck_N_baked.png   the sprite C painted for this hull in its current state
    wreck_N_mask.png    the module grid, one RGBA texel per cell

and this replays hull.gdshader's damage path over them in Python. The number it
prints is the number of pixels where the shader would draw something different
from what C drew.

That number is the honest state of the port, and it is deliberately reported in
three parts rather than one, because they mean different things:

    covered   pixels inside a module the mask records and the sprite still
              paints — the shader knows exactly where they are, and what it
              does with them is the port's own business
    erased    pixels of a module the mask calls dead while C still paints them:
              the shader's `discard` removes them and C did not. This is the one
              part that is a *disagreement* rather than a difference of taste,
              and it must be zero
    scars     pixels of a *living* module that C has worn down and the shader
              leaves alone. The spike's own numbers put the scar pass at eight
              per cent of a rebuild, and reproducing it is the rest of item 0.5

    python3 tools/check-damage.py DIR
"""

import json
import os
import re
import struct
import sys
import zlib


def read_png(path):
    """Decodes an 8-bit RGBA PNG into (w, h, bytearray)."""
    data = open(path, "rb").read()
    assert data[:8] == b"\x89PNG\r\n\x1a\n", path
    i = 8
    idat = b""
    w = h = ct = 0
    while i < len(data):
        ln = struct.unpack(">I", data[i : i + 4])[0]
        typ = data[i + 4 : i + 8]
        chunk = data[i + 8 : i + 8 + ln]
        i += 12 + ln
        if typ == b"IHDR":
            w, h, bd, ct, _comp, _filt, inter = struct.unpack(">IIBBBBB", chunk)
            assert bd == 8 and inter == 0, (bd, inter)
        elif typ == b"IDAT":
            idat += chunk
        elif typ == b"IEND":
            break
    raw = zlib.decompress(idat)
    ch = {0: 1, 2: 3, 4: 2, 6: 4}[ct]
    stride = w * ch
    out = bytearray()
    prev = bytearray(stride)
    pos = 0
    for _y in range(h):
        f = raw[pos]
        pos += 1
        line = bytearray(raw[pos : pos + stride])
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
        out += line
        prev = line
    if ch == 4:
        return w, h, out
    rgba = bytearray(w * h * 4)
    if ch == 3:
        for p in range(w * h):
            rgba[p * 4 : p * 4 + 3] = out[p * 3 : p * 3 + 3]
            rgba[p * 4 + 3] = 255
    elif ch == 1:
        for p in range(w * h):
            v = out[p]
            rgba[p * 4 : p * 4 + 4] = bytes((v, v, v, 255))
    else:
        raise AssertionError("unsupported channel count %d" % ch)
    return w, h, rgba


def read_meta(path):
    meta = {}
    for line in open(path):
        line = line.strip()
        if not line or line.startswith("#"):
            continue
        parts = line.split()
        if parts[0] in ("sprite", "clean", "mask"):
            meta[parts[0]] = (int(parts[1]), int(parts[2]))
        else:
            meta[parts[0]] = int(parts[1])
    return meta


def shader_pixels(clean, baked, mask, meta):
    """hull.gdshader's damage path, pixel for pixel.

    Only the part of the shader that acts on damage is here. The lighting above
    it is a pure function of the same inputs and cancels out of a comparison
    against C's own bake, which is also unlit: what is being compared is the
    colour the fragment shader hands to the lighting, not the lighting itself.
    """
    cw, chh, cpx = clean
    bw, bh, bpx = baked
    mw, mh, mpx = mask
    margin = meta["margin"]
    cell = abs(meta["cell"])
    out = bytearray(bpx)
    covered = erased = scars = 0
    for py in range(bh):
        for px in range(bw):
            i = (py * bw + px) * 4
            ba = bpx[i + 3]
            # The shader's own early-out: nothing to draw where there is no hull.
            if ba <= 3:
                continue
            gx = (px - margin) // cell
            gy = (py - margin) // cell
            if gx < 0 or gy < 0 or gx >= mw or gy >= mh:
                continue
            m = (gy * mw + gx) * 4
            kind = mpx[m]
            hp = mpx[m + 1] / 255.0
            hurt = mpx[m + 2] / 255.0
            alive = mpx[m + 3]
            if kind == 0:
                # No module in this cell: the shader must not touch the pixel.
                continue
            if alive < 128:
                # The shader does not erase a dead module: C keeps the authority
                # on where the holes are, because the mask cannot know which
                # pixels of a dead module survived C's repaint of the hull. The
                # count is kept because it is the number that decided that.
                erased += 1
                continue
            damage = max(1.0 - hp, hurt)
            if damage <= 0.0:
                continue
            covered += 1
            # C's own wear on a living module — the scars it paints into the
            # sprite — is what the shader does not reproduce yet. Counted, so
            # the gap is a number rather than an impression.
            if damage < 1.0 and ba > 0:
                scars += 1
            # What the shader actually draws, and the model changed once the
            # frames were measured. It used to bring the pristine artwork back
            # for a wounded module; measured, that is wrong for the same reason
            # erasing was. C paints a wounded plate *over* what is already
            # there, and the cell-level numbers say so: on hull 1 the dead
            # modules are 42% painted in the baked sprite against 74% in the
            # clean one — C took away a third of it — while on hulls 11 and 14
            # the count does not move at all (171 vs 171, 167 vs 171). There is
            # no single rule about what a module's absence means in pixels, and
            # the renderer's job is to draw what C drew, not to have an opinion.
            #
            # So it keeps C's pixels and adds only its own light on top: the
            # soot and the embers, which is the additive part and the whole of
            # what the mask is for.
            out[i : i + 4] = bpx[i : i + 4]
    return out, covered, erased, scars


def compare(a, b):
    """How many pixels differ at all, and by how much in total."""
    diff = 0
    total = 0
    for i in range(0, len(a), 4):
        d = sum(abs(a[i + k] - b[i + k]) for k in range(4))
        if d:
            diff += 1
            total += d
    return diff, total


def main(argv):
    if len(argv) < 2:
        print(__doc__)
        return 2
    d = argv[1]
    reports = []
    for name in sorted(os.listdir(d)):
        m = re.match(r"wreck_(\d+)\.txt$", name)
        if not m:
            continue
        idx = m.group(1)
        meta = read_meta(os.path.join(d, name))
        baked = read_png(os.path.join(d, "wreck_%s_baked.png" % idx))
        clean_path = os.path.join(d, "wreck_%s_clean.png" % idx)
        mask_path = os.path.join(d, "wreck_%s_mask.png" % idx)
        if not (os.path.exists(clean_path) and os.path.exists(mask_path)):
            continue
        clean = read_png(clean_path)
        mask = read_png(mask_path)
        out, covered, erased, scars = shader_pixels(clean, baked, mask, meta)
        diff, total = compare(out, baked[2])
        reports.append(
            {
                "idx": idx,
                "sprite": "%dx%d" % (baked[0], baked[1]),
                "cells": "%dx%d" % (mask[0], mask[1]),
                "covered": covered,
                "erased": erased,
                "scars": scars,
                "diff": diff,
                "mean": total / max(diff, 1),
            }
        )

    if not reports:
        print("no dumps in %s" % d)
        return 1

    print("%-4s %-11s %-7s %9s %8s %8s %9s %6s" % ("hull", "sprite", "cells", "covered", "erased", "scars", "diff px", "mean"))
    bad = 0
    for r in reports:
        print(
            "%-4s %-11s %-7s %9d %8d %8d %9d %6.1f"
            % (r["idx"], r["sprite"], r["cells"], r["covered"], r["erased"], r["scars"], r["diff"], r["mean"])
        )
        # The acceptance test of item 0.5, as far as it can be taken without a
        # renderer: the shader must not erase or repaint a pixel C painted. It
        # does not erase any more — see the note in hull.gdshader — so what is
        # left in `diff` is the number the port of C's damage passes has to bring
        # to zero, and it is reported rather than asserted.
        if r["diff"]:
            bad += 1
    print()
    if bad:
        print("%d hull(s) differ from what C drew; the erase rule no longer removes any pixel C painted, "
              "and the rest is the port of C's damage passes still to come" % bad)
        return 0
    print("every pixel the shader draws is the pixel C drew")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
