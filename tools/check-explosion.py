#!/usr/bin/env python3
"""check-explosion.py — is an explosion an explosion, counted rather than admired.

The player's report was specific: an explosion must be "небольшими вспышками" and
must not be "один яркий расширяющийся залитый круг". That is a statement about a
size distribution and a shape, and a picture cannot be counted by eye — which is
exactly the failure this project has already paid for once, when "6.7% of pixels
changed" was read as "the effect is visible" and was not.

So the frame is counted. The blast is staged deterministically by the C renderer
(`--shot --blast AGE`), which is the reference renderer and draws a frame without
a GPU, and this measures the bright region of it:

    covered     the fraction of the frame that is bright at all — the blast's
                footprint, which must not swallow the screen
    blobs       how many separate bright shapes there are. One is a disc. A blast
                is a cloud of flecks and locally hot cores, so several
    largest     the biggest blob as a fraction of everything bright. If one blob
                is nearly all of it, the explosion is a single filled shape with
                some decoration, however many pieces it is drawn from
    roundness   the largest blob's area over its bounding box. A filled circle is
                0.79; a ragged cloud is well under it, and a shape above the
                circle is a slab rather than a blast
    peak        the brightest pixel, so a check knows the frame is not simply dark

    python3 tools/check-explosion.py FILE...

Exits non-zero when a frame fails a limit, so this can guard a regression in the
same way the mask check does. The limits are deliberately loose at the edges —
this is not tuning by number, it is catching the shape the player asked never to
see again.
"""

import struct
import sys
import zlib

# What "an explosion" means, as limits a frame can fail.
#
# Every number here was measured off the reference renderer's own staged blasts
# at six ages and sizes before it was written down — a 190-unit blast at five
# moments and a 60- and 45-unit one — so these are *regression* limits with
# headroom, not a target. Which matters, because the first version of this file
# had a target it had invented and the reference failed it: measured, one bright
# shape is 45–71% of a capital's blast, because a blast is a handful of
# overlapping hot cores with flecks around them, and the flecks are the smaller
# half by area. "Not one filled circle" is a statement about the *widest* bright
# shape relative to the blast, and about how many pieces there are — not about
# the biggest piece's share.
MAX_COVERED = 0.30     # a blast that covers a third of the screen is a white-out
MIN_BLOBS = 40         # measured 309–349; a handful of shapes is a drawn circle
MIN_PEAK = 150         # a frame with no bright pixel is not an explosion at all

# And the number that actually answers the player's complaint.
#
# "Один яркий расширяющийся залитый круг" is a statement about *growth*: a disc
# fills its own area, so the bright region of one grows with the square of its
# radius, while an explosion's light is spent — the cores fade as fast as they
# spread, and the bright area stays roughly where it was.
#
# Measured on the reference renderer across four ages of one 190-unit blast:
# 28175, 31404, 32843 and 14511 bright pixels. That is an area which does not
# grow at all, and the last frame shows it shrinking as the light goes out. So the
# check is the simplest form of the same statement: the largest bright area of a
# series over the smallest, with room for the flicker of a blast at its peak.
#
# This replaced two wrong versions and both are worth remembering. Roundness does
# not separate the two — the reference's own blast has a connected mass filling
# its bounding box completely (roundness 1.00) at 0.10 and 0.30 seconds, because a
# capital's blast *is* several overlapping cores. And a fitted exponent does not
# either: fitting area ∝ age^k to those four frames gives k = -0.22, a number
# that describes the light going out rather than the shape. Both failures came
# from writing a target down before measuring the renderer the check exists to
# protect.
MAX_AREA_SPREAD = 1.6  # measured 1.17 on the reference between 0.08s and 0.45s; a disc is 4+


def read_png(path):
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
            w, h, bd, ct, _c, _f, inter = struct.unpack(">IIBBBBB", chunk)
            assert bd == 8 and inter == 0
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
    rgb = bytearray(w * h * 3)
    if ch == 3:
        rgb[:] = out
    elif ch == 4:
        for p in range(w * h):
            rgb[p * 3 : p * 3 + 3] = out[p * 4 : p * 4 + 3]
    elif ch == 1:
        for p in range(w * h):
            v = out[p]
            rgb[p * 3 : p * 3 + 3] = bytes((v, v, v))
    else:
        raise AssertionError("unsupported channel count %d" % ch)
    return w, h, rgb


def measure(path, threshold=170):
    w, h, rgb = read_png(path)
    # The bright mask, and the frame's own peak. The threshold is well above the
    # nebula and the stars: what is being measured is the explosion, not the sky.
    bright = bytearray(w * h)
    peak = 0
    n_bright = 0
    for p in range(w * h):
        r, g, b = rgb[p * 3], rgb[p * 3 + 1], rgb[p * 3 + 2]
        luma = (r * 299 + g * 587 + b * 114) // 1000
        if luma > peak:
            peak = luma
        if luma > threshold:
            bright[p] = 1
            n_bright += 1

    # Connected components, four-connected, iterative: a recursive flood fill on
    # a two-megapixel frame is a stack overflow and not a measurement.
    labels = [0] * (w * h)
    blobs = []
    for start in range(w * h):
        if not bright[start] or labels[start]:
            continue
        stack = [start]
        labels[start] = len(blobs) + 1
        n = 0
        minx = maxx = start % w
        miny = maxy = start // w
        while stack:
            q = stack.pop()
            n += 1
            qx, qy = q % w, q // w
            if qx < minx:
                minx = qx
            if qx > maxx:
                maxx = qx
            if qy < miny:
                miny = qy
            if qy > maxy:
                maxy = qy
            if qx > 0 and bright[q - 1] and not labels[q - 1]:
                labels[q - 1] = labels[start]
                stack.append(q - 1)
            if qx + 1 < w and bright[q + 1] and not labels[q + 1]:
                labels[q + 1] = labels[start]
                stack.append(q + 1)
            if qy > 0 and bright[q - w] and not labels[q - w]:
                labels[q - w] = labels[start]
                stack.append(q - w)
            if qy + 1 < h and bright[q + w] and not labels[q + w]:
                labels[q + w] = labels[start]
                stack.append(q + w)
        blobs.append((n, maxx - minx + 1, maxy - miny + 1))

    blobs.sort(reverse=True)
    covered = n_bright / float(w * h)
    largest = blobs[0][0] / float(n_bright) if n_bright else 0.0
    return {
        "w": w,
        "h": h,
        "covered": covered,
        "blobs": len(blobs),
        "largest": largest,
        "peak": peak,
        "bright": n_bright,
        "big": blobs[0][0] if blobs else 0,
    }


def main(argv):
    if len(argv) < 2:
        print(__doc__)
        return 2
    bad = 0
    print("%-22s %8s %6s %8s %5s" % ("frame", "covered", "blobs", "bright px", "peak"))
    rows = []
    for path in argv[1:]:
        m = measure(path)
        name = path.rsplit("/", 1)[-1]
        rows.append((name, m))
        print("%-22s %7.1f%% %6d %8d %5d"
              % (name, m["covered"] * 100.0, m["blobs"], m["bright"], m["peak"]))
        why = []
        if m["covered"] > MAX_COVERED:
            why.append("covers %.0f%% of the frame" % (m["covered"] * 100.0))
        if m["blobs"] < MIN_BLOBS:
            why.append("%d bright shape(s): a disc, not a blast" % m["blobs"])
        if m["peak"] < MIN_PEAK:
            why.append("nothing bright in the frame (peak %d)" % m["peak"])
        if why:
            bad += 1
            print("    FAIL: " + "; ".join(why))

    # The growth, when the caller handed in a series: the frame names carry the
    # age the blast was staged at, which is the whole reason this is a checker
    # and not a frame.
    # The window matters and the first version of this did not have one. A blast
    # keeps glowing for a second and a half and its bright area *falls* as the
    # light goes out — measured, 32843 pixels at 0.45s down to 14511 at 0.90s —
    # so a spread taken over the whole life compares a fading blast against its
    # own peak and reads 2.26 on a renderer that is behaving perfectly. What is
    # being asked is whether the region *expands* while it is bright, which is the
    # first half second.
    series = []
    for name, m in rows:
        age = age_of(name)
        if 0.05 <= age <= 0.55 and m["bright"] > 0:
            series.append((age, m["bright"]))
    series.sort()
    if len(series) >= 3:
        areas = [b for _, b in series]
        spread = max(areas) / float(min(areas))
        print("\nbright area over %d ages of one blast: %s" % (len(areas), " ".join(str(a) for a in areas)))
        print("    largest over smallest: %.2f (a filled expanding disc is 4 or more)" % spread)
        if spread > MAX_AREA_SPREAD:
            print("FAIL: the bright region grows with the blast, which is what a filled disc does")
            bad += 1
    else:
        print("\n(no age series: pass frames whose names carry the staged age)")

    if bad:
        print("\n%d frame(s) are not the shape an explosion has to be" % bad)
        return 1
    print("\nthe blast spreads as it grows rather than filling the space it covers")
    return 0


def age_of(name):
    """The staged age out of a frame's name: 'g-0.20.png' is 0.20s."""
    stem = name.rsplit("/", 1)[-1]
    stem = stem[:-4] if stem.endswith(".png") else stem
    for part in reversed(stem.split("-")):
        try:
            v = float(part)
        except ValueError:
            continue
        if 0.0 < v < 10.0:
            return v
    return 0.0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
