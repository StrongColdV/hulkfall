#!/usr/bin/env python3
"""magnify.py — crop a region of a frame and blow it up, without smoothing.

    tools/magnify.py IN.png OUT.png X Y W H [SCALE]

No interpolation on purpose. The thing being looked for is usually a row that
sits in the wrong place, a seam between two hulls, or a colour that is one step
off — and a smooth upscale hides all three by smearing them into something that
looks deliberate. A nearest-neighbour blow-up is the only honest enlargement of
a measurement.

Coordinates are in the source image's own pixels. Careful with a frame that has
already been through a preview: a 1600x900 shot shown at 1066x600 makes every
coordinate read off the picture wrong by a factor of 1.5, which has sent at
least one crop into empty sky.
"""
import importlib.util
import os
import struct
import sys
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
spec = importlib.util.spec_from_file_location("cp", os.path.join(ROOT, "godot/tools/compare-png.py"))
cp = importlib.util.module_from_spec(spec)
spec.loader.exec_module(cp)


def write_png_rgba(path, w, h, px):
    def chunk(tag, data):
        c = tag + data
        return struct.pack(">I", len(data)) + c + struct.pack(">I", zlib.crc32(c) & 0xFFFFFFFF)

    raw = bytearray()
    for y in range(h):
        raw.append(0)
        raw += px[y * w * 4 : (y + 1) * w * 4]
    out = b"\x89PNG\r\n\x1a\n"
    out += chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0))
    out += chunk(b"IDAT", zlib.compress(bytes(raw), 6))
    out += chunk(b"IEND", b"")
    open(path, "wb").write(out)


src, dst = sys.argv[1], sys.argv[2]
x, y, w, h = (int(v) for v in sys.argv[3:7])
scale = int(sys.argv[7]) if len(sys.argv) > 7 else 3

iw, ih, ch, px = cp.read_png(src)
x = max(0, min(x, iw - 1))
y = max(0, min(y, ih - 1))
w = min(w, iw - x)
h = min(h, ih - y)

out = bytearray()
for oy in range(h * scale):
    sy = y + oy // scale
    row = bytearray()
    for ox in range(w * scale):
        sx = x + ox // scale
        i = (sy * iw + sx) * ch
        if ch == 4:
            row += px[i : i + 4]
        else:
            row += px[i : i + 3] + b"\xff"
    out += row

write_png_rgba(dst, w * scale, h * scale, bytes(out))
print("%s  %dx%d from %s +%d+%d  x%d" % (dst, w * scale, h * scale, os.path.basename(src), x, y, scale))
