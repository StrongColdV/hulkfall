#!/usr/bin/env python3
"""check-profiles.py — the same frame at two quality settings, compared.

The quality profile decides what is drawn and must never decide what happens, and
that claim needs both halves: the simulation is already checked (the C suite runs
the same seed twice and hashes every tick), but nothing checked that the two
profiles still draw *the same fight*. A profile that quietly changed the picture
would not be a rendering difference, it would be a second game — and the one thing
this project has paid for more than any other is two implementations of one
picture drifting apart.

What this measures, on a pair of frames of the same seed at the same second:

    differing   how many pixels are not byte-identical. High is expected and
                fine: `high` adds lit panels, four more lights per hull, a lower
                glow threshold and extra particles, so most of the frame moves a
                little.
    mean        the average channel delta *where they differ*. This is the number
                that matters. A profile that is a quiet difference is a fraction
                of one level; a profile that is a different picture is tens.
    worst       the worst single pixel, reported for information: a very bright
                flash crossing the glow threshold differs a lot at its own centre,
                and that is the effect working rather than a fault.

    python3 tools/check-profiles.py LOW.png HIGH.png

Exits non-zero when the mean delta says the two are not the same frame.
"""

import sys

MAX_MEAN = 12.0   # measured 1.4 between the shipped low and high profiles
MAX_SHARE = 0.995 # measured 0.98: they differ almost everywhere, by almost nothing


def read_png(path):
    import struct
    import zlib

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
    return w, h, rgb


def main(argv):
    if len(argv) < 3:
        print(__doc__)
        return 2
    aw, ah, a = read_png(argv[1])
    bw, bh, b = read_png(argv[2])
    if (aw, ah) != (bw, bh):
        print("FAIL: %s is %dx%d, %s is %dx%d" % (argv[1], aw, ah, argv[2], bw, bh))
        return 1
    n = aw * ah
    diff = 0
    total = 0
    worst = 0
    for i in range(0, len(a), 3):
        d = abs(a[i] - b[i]) + abs(a[i + 1] - b[i + 1]) + abs(a[i + 2] - b[i + 2])
        if d:
            diff += 1
            total += d
            if d > worst:
                worst = d
    share = diff / float(n)
    mean = (total / float(diff) / 3.0) if diff else 0.0
    print("%s  vs  %s" % (argv[1].rsplit("/", 1)[-1], argv[2].rsplit("/", 1)[-1]))
    print("    differing pixels  %d of %d (%.1f%%)" % (diff, n, share * 100.0))
    print("    mean channel delta where they differ  %.2f of 255" % mean)
    print("    worst pixel  %d" % worst)
    bad = 0
    if mean > MAX_MEAN:
        print("FAIL: the two profiles are %.1f levels apart on average, which is a different picture"
              % mean)
        bad += 1
    if share > MAX_SHARE:
        print("FAIL: every pixel differs; one of these frames is not the scene it should be")
        bad += 1
    if not bad:
        print("the two profiles draw the same fight, differing by a fraction of a level")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
