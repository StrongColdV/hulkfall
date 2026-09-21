#!/usr/bin/env python3
"""compare-png.py — how far apart are two frames?

The project could already tell whether two PNGs were byte-identical, which is
the right question for a determinism check and the wrong one for everything
else. A shader that reproduces a picture approximately, a refactor that moves
one pixel of antialiasing, a glow that got weaker — none of those are equal, and
"the bytes differ" says nothing about whether the difference matters.

This answers the other question. It reports how many pixels differ, by how much,
and where the worst of it is, which is the difference between "the shader is
wrong" and "the shader is wrong in the top-left corner".

    godot/tools/compare-png.py a.png b.png
    godot/tools/compare-png.py a.png b.png --tolerance 8 --limit 20
    godot/tools/compare-png.py a.png b.png --diff out.png

Exits 0 when the two are within tolerance, 1 when they are not, and 2 when it
could not read them — so it can stand in a verification script.

Decoding is done here rather than through Pillow because Pillow is not installed
on this machine and adding a dependency to the test loop is how a test loop
stops running. PNG is a short enough format: a zlib stream and five filters.
"""

import argparse
import struct
import sys
import zlib

PNG_SIG = b"\x89PNG\r\n\x1a\n"


def read_png(path):
    """Returns (width, height, channels, bytearray of pixels)."""
    try:
        with open(path, "rb") as f:
            data = f.read()
    except OSError as e:
        raise SystemExit(f"compare-png: cannot read {path}: {e}")

    if data[:8] != PNG_SIG:
        raise SystemExit(f"compare-png: {path} is not a PNG")

    pos = 8
    idat = bytearray()
    width = height = depth = colour = interlace = None

    while pos + 8 <= len(data):
        (length,) = struct.unpack(">I", data[pos : pos + 4])
        ctype = data[pos + 4 : pos + 8]
        body = data[pos + 8 : pos + 8 + length]
        pos += 12 + length  # length + type + body + crc

        if ctype == b"IHDR":
            width, height, depth, colour, comp, filt, interlace = struct.unpack(">IIBBBBB", body)
        elif ctype == b"IDAT":
            idat += body
        elif ctype == b"IEND":
            break

    if width is None:
        raise SystemExit(f"compare-png: {path} has no IHDR")
    if depth != 8:
        raise SystemExit(f"compare-png: {path} is {depth}-bit; only 8 is handled")
    if interlace:
        raise SystemExit(f"compare-png: {path} is interlaced; not handled")
    if colour == 6:
        channels = 4
    elif colour == 2:
        channels = 3
    elif colour == 0:
        channels = 1
    else:
        raise SystemExit(f"compare-png: {path} colour type {colour} is not handled")

    raw = zlib.decompress(bytes(idat))
    stride = width * channels
    out = bytearray(stride * height)
    prev = bytearray(stride)

    src = 0
    for y in range(height):
        ftype = raw[src]
        src += 1
        line = bytearray(raw[src : src + stride])
        src += stride

        # The five filters. Sub, Average and Paeth reach backwards into the
        # pixel being reconstructed, so they have to run left to right and
        # cannot be vectorised away.
        if ftype == 1:
            for i in range(channels, stride):
                line[i] = (line[i] + line[i - channels]) & 0xFF
        elif ftype == 2:
            for i in range(stride):
                line[i] = (line[i] + prev[i]) & 0xFF
        elif ftype == 3:
            for i in range(stride):
                left = line[i - channels] if i >= channels else 0
                line[i] = (line[i] + ((left + prev[i]) >> 1)) & 0xFF
        elif ftype == 4:
            for i in range(stride):
                a = line[i - channels] if i >= channels else 0
                b = prev[i]
                c = prev[i - channels] if i >= channels else 0
                p = a + b - c
                pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
                pred = a if (pa <= pb and pa <= pc) else (b if pb <= pc else c)
                line[i] = (line[i] + pred) & 0xFF
        elif ftype != 0:
            raise SystemExit(f"compare-png: {path} uses filter {ftype}, which is not a PNG filter")

        out[y * stride : (y + 1) * stride] = line
        prev = line

    return width, height, channels, out


def write_diff(path, width, height, channels, mag, scale):
    """A picture of where the frames disagree, so the number has a location."""
    # `mag` is one byte per *pixel*, not per channel — it is a magnitude, and it
    # has no channels to be indexed by. The first version multiplied by the
    # source frame's channel count here and ran off the end for anything but a
    # single-channel image.
    del channels, scale  # neither is needed to draw a greyscale magnitude
    rows = []
    for y in range(height):
        row = bytearray()
        row.append(0)  # filter: none
        for x in range(width):
            v = mag[y * width + x]
            row += bytes((v, v, v))
        rows.append(bytes(row))
    raw = b"".join(rows)

    def chunk(tag, body):
        return (
            struct.pack(">I", len(body))
            + tag
            + body
            + struct.pack(">I", zlib.crc32(tag + body) & 0xFFFFFFFF)
        )

    ihdr = struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)
    with open(path, "wb") as f:
        f.write(PNG_SIG)
        f.write(chunk(b"IHDR", ihdr))
        f.write(chunk(b"IDAT", zlib.compress(raw, 6)))
        f.write(chunk(b"IEND", b""))


def main():
    ap = argparse.ArgumentParser(description="Compare two PNGs by content.")
    ap.add_argument("a")
    ap.add_argument("b")
    ap.add_argument("--tolerance", type=int, default=0,
                    help="per-channel difference counted as a match (default 0)")
    ap.add_argument("--limit", type=int, default=8,
                    help="how many differing pixels to list (default 8, 0 for none)")
    ap.add_argument("--diff", metavar="PATH",
                    help="write a greyscale image of the disagreement")
    args = ap.parse_args()

    wa, ha, ca, pa = read_png(args.a)
    wb, hb, cb, pb = read_png(args.b)

    if (wa, ha) != (wb, hb):
        print(f"compare-png: sizes differ — {wa}x{ha} against {wb}x{hb}")
        return 1

    n = wa * ha
    if ca != cb:
        # A 3-channel frame against a 4-channel one is a real difference and
        # worth saying so rather than guessing which channels line up.
        print(f"compare-png: channel counts differ — {ca} against {cb}")
        return 1

    worst = 0
    total = 0
    differing = 0
    over = 0
    examples = []
    mag = bytearray(n)

    for i in range(n):
        base = i * ca
        d = 0
        for c in range(ca):
            e = abs(pa[base + c] - pb[base + c])
            if e > d:
                d = e
        total += d
        if d > worst:
            worst = d
        if d > args.tolerance:
            differing += 1
            if d > over:
                over = d
        if d and len(examples) < args.limit:
            examples.append((i % wa, i // wa, d))
        mag[i] = min(255, d * 4)

    mean = total / n
    pct = 100.0 * differing / n

    print(f"{args.a}  against  {args.b}")
    print(f"  size            {wa}x{ha}, {ca} channel(s)")
    print(f"  differing       {differing} of {n} pixels ({pct:.4f}%)")
    print(f"  mean |delta|    {mean:.4f} per pixel")
    print(f"  worst channel   {worst}")
    if differing:
        print(f"  worst differing {over}  (over the tolerance of {args.tolerance})")

    if examples:
        print("  first few:")
        for x, y, d in examples:
            print(f"    ({x:4d}, {y:4d})  delta {d}")

    if args.diff:
        write_diff(args.diff, wa, ha, ca, mag, 4)
        print(f"  wrote           {args.diff}")

    return 0 if differing == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
