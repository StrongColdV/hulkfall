#!/usr/bin/env python3
"""hull-slots.py — find a drawn hull's hardpoints.

The slots are the one thing on a drawn ship that cannot be measured the way
everything else here is measured. A silhouette comes from alpha, a module grid
comes from alpha, a world length comes from the sidecar — but "where are the
guns" is a question about what a picture *means*, and no threshold answers it.

Engines are the exception and this file starts with them, because the artist
gave them a tell without meaning to: a nozzle is the only thing on a pirate hull
that glows warm. Amber at the aperture, nowhere else on the ship. So the engines
are found by colour and the guns are not found at all yet.

    tools/hull-slots.py assets/ships/pirate/ --preview /tmp/slots

Writes NAME.slots beside each drawing:

    engine <x> <y> <radius>     # in sprite pixels

and refuses to guess at guns. A wrong gun slot is worse than no gun slot: the
hull still looks right and shoots from somewhere it has no barrel, and the only
person who would notice is the one who drew it.
"""

import argparse
import os
import struct
import sys
import zlib

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "godot", "tools"))
import importlib.util

_spec = importlib.util.spec_from_file_location(
    "compare_png",
    os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "godot", "tools", "compare-png.py"),
)
compare_png = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(compare_png)


def warm_bright(px, ch, i, lo, warm):
    """A pixel of engine glow: warm, and bright with it.

    Warmth alone catches the rust in the plating, which is most of the ship —
    at a low threshold the dreadnought found eight "nozzles" scattered up its
    own hull, which is a description of its paint. The brightness is what
    separates a lit aperture from painted metal.
    """
    j = i * ch
    r, g, b = px[j], px[j + 1], px[j + 2]
    return r > lo and r - b > warm and g > lo * 0.5 and (r + g) > lo * 1.8


def clusters(w, h, px, ch, mask, min_px):
    seen = bytearray(w * h)
    out = []
    for start in range(w * h):
        if not mask[start] or seen[start]:
            continue
        stack = [start]
        seen[start] = 1
        xs = []
        ys = []
        while stack:
            i = stack.pop()
            x, y = i % w, i // w
            xs.append(x)
            ys.append(y)
            for dx in (-1, 0, 1):
                for dy in (-1, 0, 1):
                    nx, ny = x + dx, y + dy
                    if 0 <= nx < w and 0 <= ny < h:
                        k = ny * w + nx
                        if mask[k] and not seen[k]:
                            seen[k] = 1
                            stack.append(k)
        if len(xs) >= min_px:
            out.append((sum(xs) / len(xs), sum(ys) / len(ys), len(xs),
                        max(xs) - min(xs) + 1, max(ys) - min(ys) + 1))

    # One aperture is drawn as a bright crescent, and a crescent is not convex:
    # the dreadnought's three bells came back as six blobs, each pair a few
    # pixels apart on the same rim. Merging by proximity rather than by
    # dilating the mask, because dilation also fuses a nozzle to the rust
    # beside it and there is a lot of rust beside it.
    merged = []
    for c in sorted(out, key=lambda c: -c[2]):
        for m in merged:
            if abs(c[0] - m[0]) < 14 and abs(c[1] - m[1]) < 14:
                n = m[2] + c[2]
                m[0] = (m[0] * m[2] + c[0] * c[2]) / n
                m[1] = (m[1] * m[2] + c[1] * c[2]) / n
                m[2] = n
                m[3] = max(m[3], c[3])
                m[4] = max(m[4], c[4])
                break
        else:
            merged.append(list(c))
    out = [tuple(m) for m in merged]
    out.sort(key=lambda c: (c[1], c[0]))
    return out


def write_png_rgba(path, w, h, px):
    raw = b"".join(b"\x00" + bytes(px[y * w * 4:(y + 1) * w * 4]) for y in range(h))
    def chunk(t, d):
        c = t + d
        return struct.pack(">I", len(d)) + c + struct.pack(">I", zlib.crc32(c) & 0xFFFFFFFF)
    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0))
                + chunk(b"IDAT", zlib.compress(raw, 6)) + chunk(b"IEND", b""))


def cross(out, w, h, cx, cy, colour, arm=7):
    for d in range(-arm, arm + 1):
        for x, y in ((int(cx) + d, int(cy)), (int(cx), int(cy) + d)):
            if 0 <= x < w and 0 <= y < h:
                k = (y * w + x) * 4
                out[k:k + 3] = bytes(colour)
                out[k + 3] = 255


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("path")
    ap.add_argument("--min-px", type=int, default=24, help="smaller warm blobs are rust, not apertures")
    ap.add_argument("--lo", type=int, default=110, help="red floor for a lit aperture")
    ap.add_argument("--warm", type=int, default=35, help="how far red must beat blue")
    ap.add_argument("--stern", type=float, default=0.62,
                    help="engines live below this fraction of the hull's height; "
                         "searching the whole ship is what finds paint")
    ap.add_argument("--preview", default="")
    ap.add_argument("--write", action="store_true", help="write the .slots files")
    ap.add_argument("--verify", default="",
                    help="read the .slots files back and draw them on the sprites. A slot "
                         "file whose coordinates are in the wrong space is worse than no "
                         "slot file, because it looks like data.")
    ap.add_argument("-v", "--verbose", action="store_true")
    args = ap.parse_args()

    files = ([os.path.join(args.path, f) for f in sorted(os.listdir(args.path)) if f.endswith(".png")]
             if os.path.isdir(args.path) else [args.path])

    for f in files:
        base = os.path.basename(f)[:-4]
        w, h, ch, px = compare_png.read_png(f)

        if args.verify:
            # Read the file that was written, not the detection that wrote it:
            # the point is to catch a coordinate space disagreement between the
            # tool and whatever consumes the file, and re-running the detector
            # would agree with itself.
            slot_path = f[:-4] + ".slots"
            if not os.path.exists(slot_path):
                continue
            out = bytearray(w * h * 4)
            for i in range(w * h):
                j = i * ch
                out[i * 4 + 0] = px[j] // 3
                out[i * 4 + 1] = px[j + 1] // 3
                out[i * 4 + 2] = px[j + 2] // 3
                out[i * 4 + 3] = px[j + 3] if ch == 4 else 255
            n = 0
            for line in open(slot_path):
                if line.startswith("#") or not line.strip():
                    continue
                parts = line.split()
                if len(parts) < 4:
                    continue
                cross(out, w, h, float(parts[1]), float(parts[2]),
                      (0, 255, 255) if parts[0] == "engine" else (255, 90, 90))
                n += 1
            os.makedirs(args.verify, exist_ok=True)
            dst = os.path.join(args.verify, base + "_verify.png")
            write_png_rgba(dst, w, h, out)
            print(f"{base:<24} {n:>2} slots drawn -> {dst}")
            continue
        ys = [i // w for i in range(w * h) if (ch != 4 or px[i * ch + 3] >= 128)]
        stern_from = min(ys) + (max(ys) - min(ys)) * args.stern if ys else 0
        mask = bytearray(w * h)
        for i in range(w * h):
            if ch == 4 and px[i * ch + 3] < 128:
                continue
            if i // w < stern_from:
                continue
            if warm_bright(px, ch, i, args.lo, args.warm):
                mask[i] = 1
        found = clusters(w, h, px, ch, mask, args.min_px)
        print(f"{base:<24} {len(found):>2} nozzles: " +
              "  ".join(f"({c[0]:.0f},{c[1]:.0f} r{max(c[3], c[4]) / 2:.0f})" for c in found))
        if args.write and found:
            # The gun lines are kept, not rebuilt. Both tools write this one
            # file and each owns half of it; the first version of this rewrote
            # the whole thing and silently deleted every gun slot the other tool
            # had found, which is only visible as ships that stop shooting.
            sp = f[:-4] + ".slots"
            guns = []
            if os.path.exists(sp):
                guns = [l for l in open(sp).read().splitlines()
                        if l.strip().startswith("gun ")]
            lines = ["# written by tools/hull-slots.py (engines) and tools/hull-guns.py (guns)",
                     "# x y radius, in sprite pixels, origin top-left, nose up"]
            for c in found:
                lines.append(f"engine {c[0]:.0f} {c[1]:.0f} {max(c[3], c[4]) / 2:.0f}")
            lines.extend(guns)
            with open(sp, "w") as out:
                out.write("\n".join(lines) + "\n")
        if args.preview and found:
            os.makedirs(args.preview, exist_ok=True)
            out = bytearray(w * h * 4)
            for i in range(w * h):
                j = i * ch
                out[i * 4 + 0] = px[j] // 3
                out[i * 4 + 1] = px[j + 1] // 3
                out[i * 4 + 2] = px[j + 2] // 3
                out[i * 4 + 3] = px[j + 3] if ch == 4 else 255
            for k, c in enumerate(found):
                cross(out, w, h, c[0], c[1], (0, 255, 255))
            write_png_rgba(os.path.join(args.preview, base + "_slots.png"), w, h, out)
    return 0


if __name__ == "__main__":
    sys.exit(main())
