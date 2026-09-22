#!/usr/bin/env python3
"""look-at-frame.py — what is actually in this frame, in numbers.

"Make it look like the reference" is not a thing that can be built, because it
is not a thing that can be checked. What can be checked is a list of quantities
that a picture has and an opinion does not: how bright it is, how much of it is
bright at all, what colour its darkness is, and — the one that started this —
how many pixels across its projectiles are.

That last one is the reason the file exists. A round is a small bright thing
with a direction, so it is a connected blob with a long side and a short side,
and both of those are countable. Judging "the projectiles are too big" by eye at
1600x900 is guessing; measuring them at 1600x900 against the same measurement of
the reference at 1920x1080 is arithmetic.

    tools/look-at-frame.py shot.png
    tools/look-at-frame.py ref.png ours.png --top 6
    tools/look-at-frame.py shot.png --threshold 200 --crop 400:200:800:500

Reports, per image:

  * brightness — mean, and the percentiles that say how much of the frame is
    lit at all, because a frame can have the same mean as another and be lit
    completely differently
  * the colour of the dark — the mean RGB of the dimmest half. This is the sky,
    and it is the single biggest visual difference between two space games
  * bright blobs — every connected group of pixels over the threshold, sorted by
    area, with bounding box, both sides and mean colour
  * rounds — the subset of those blobs that are round-sized and elongated or
    small, which is what a projectile in flight looks like from above

Sizes are printed in pixels and as a fraction of frame height, so a 900-line
render and a 1080-line reference can be put in the same column.

Exits 0, or 2 if an image could not be read.
"""

import argparse
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)) + "/../godot/tools")

# The PNG decoder already exists and is already tested by being in the
# verification loop. Importing it by path because the module is named with a
# dash, which is not an identifier.
import importlib.util

_spec = importlib.util.spec_from_file_location(
    "compare_png", os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "godot", "tools", "compare-png.py")
)
compare_png = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(compare_png)


def luma_of(pixels, channels):
    """Rec.601 luma, one byte per pixel, built with slices so the loop is over
    three parallel views rather than over strided indices."""
    if channels == 1:
        return pixels
    r = pixels[0::channels]
    g = pixels[1::channels]
    b = pixels[2::channels]
    return bytes((a * 77 + c * 150 + d * 29) >> 8 for a, c, d in zip(r, g, b))


def percentile(hist, total, frac):
    want = total * frac
    seen = 0
    for v in range(256):
        seen += hist[v]
        if seen >= want:
            return v
    return 255


def blobs(lum, w, h, threshold, min_area):
    """Connected groups of pixels at or above `threshold`, 8-connected.

    Raster order with a union-find over labels, because the alternative — an
    explicit flood fill with a stack — visits the same pixel many times on a
    frame with a large bright region, and an explosion is one very large bright
    region.
    """
    parent = []

    def find(a):
        while parent[a] != a:
            parent[a] = parent[parent[a]]
            a = parent[a]
        return a

    def union(a, b):
        ra, rb = find(a), find(b)
        if ra != rb:
            parent[rb] = ra

    labels = {}  # index -> label
    for y in range(h):
        row = y * w
        prev_row = row - w
        for x in range(w):
            if lum[row + x] < threshold:
                continue
            left = labels.get(row + x - 1) if x > 0 else None
            up = labels.get(prev_row + x) if y > 0 else None
            ul = labels.get(prev_row + x - 1) if (y > 0 and x > 0) else None
            ur = labels.get(prev_row + x + 1) if (y > 0 and x + 1 < w) else None
            near = [n for n in (left, up, ul, ur) if n is not None]
            if not near:
                lab = len(parent)
                parent.append(lab)
            else:
                lab = find(near[0])
                for n in near[1:]:
                    union(lab, n)
                lab = find(lab)
            labels[row + x] = lab

    groups = {}
    for idx, lab in labels.items():
        root = find(lab)
        g = groups.get(root)
        if g is None:
            groups[root] = [idx, idx, idx % w, idx % w, idx // w, idx // w, 0]
        else:
            if idx < g[0]:
                g[0] = idx
            if idx > g[1]:
                g[1] = idx
            x = idx % w
            y = idx // w
            if x < g[2]:
                g[2] = x
            if x > g[3]:
                g[3] = x
            if y < g[4]:
                g[4] = y
            if y > g[5]:
                g[5] = y
            g[6] += 1
    # g[6] was never incremented for the first pixel of each group.
    out = []
    for g in groups.values():
        out.append((g[6] + 1, g[2], g[3], g[4], g[5]))
    out.sort(reverse=True)
    return [b for b in out if b[0] >= min_area]


def mean_colour(pixels, channels, w, mask):
    if not mask:
        return (0, 0, 0)
    n = len(mask)
    if channels == 1:
        s = sum(pixels[i] for i in mask)
        v = s // n
        return (v, v, v)
    r = g = b = 0
    for i in mask:
        j = i * channels
        r += pixels[j]
        g += pixels[j + 1]
        b += pixels[j + 2]
    return (r // n, g // n, b // n)


def describe(path, threshold, top, min_area, crop, quiet):
    w, h, ch, px = compare_png.read_png(path)
    note = ""
    if crop:
        cw, chh, cx, cy = crop
        if cx + cw > w or cy + chh > h:
            print(f"{path}: crop {crop} does not fit in {w}x{h}", file=sys.stderr)
            return 2
        out = bytearray()
        for y in range(cy, cy + chh):
            a = (y * w + cx) * ch
            out += px[a : a + cw * ch]
        px = out
        w, h = cw, chh
        note = f"  crop {cw}x{chh}+{cx}+{cy}"

    lum = luma_of(px, ch)
    total = w * h
    hist = [lum.count(i) for i in range(256)]
    mean = sum(i * hist[i] for i in range(256)) / total

    print(f"\n{os.path.basename(path)}{note}")
    print(f"  {w}x{h}  mean luma {mean:6.1f}   p50 {percentile(hist,total,0.50):3d}  p90 {percentile(hist,total,0.90):3d}"
          f"  p99 {percentile(hist,total,0.99):3d}  p99.9 {percentile(hist,total,0.999):3d}  max {max(i for i in range(256) if hist[i])}")
    for t in (32, 64, 128, 200):
        n = sum(hist[t:])
        print(f"    >= {t:3d}: {n:9d} px  {100.0*n/total:6.3f}%")
    # The colour of what is lit, band by band. Two space games can have the same
    # brightness histogram and be nothing alike: one lights its ships with a
    # white sun and the other with a fire, and this is the row that says which.
    print("  lit colour by band:")
    for lo, hi in ((32, 64), (64, 128), (128, 200), (200, 256)):
        mask = [i for i, v in enumerate(lum) if lo <= v < hi]
        if not mask:
            print(f"    {lo:3d}-{hi - 1:3d}: none")
            continue
        r, g, b = mean_colour(px, ch, w, mask)
        print(f"    {lo:3d}-{hi - 1:3d}: {len(mask):8d} px  rgb({r:3d},{g:3d},{b:3d})  r/b {r / max(1, b):4.2f}")

    # The dark half, and the very dark tenth. The sky is what the first of these
    # says; the second is the floor the renderer is leaving under everything.
    order = []
    for i in range(256):
        order.extend([i] * min(hist[i], 4000))
    order.sort()
    if order:
        half = order[: len(order) // 2]
        dark = [i for i, v in enumerate(lum) if v <= half[len(half) // 2]]
        deep = [i for i, v in enumerate(lum) if v <= order[len(order) // 10]]
        print(f"  darkest half mean RGB {mean_colour(px,ch,w,dark)}   darkest tenth {mean_colour(px,ch,w,deep)}")
    del order

    found = blobs(lum, w, h, threshold, min_area)
    print(f"  blobs >= {threshold}: {len(found)}")
    if quiet:
        return 0

    print(f"    {'area':>7} {'w':>5} {'h':>5}  {'x,y':>13}  {'%h':>6}  mean RGB")
    for area, x0, x1, y0, y1 in found[:top]:
        bw, bh = x1 - x0 + 1, y1 - y0 + 1
        idx = [y * w + x for y in range(y0, y1 + 1) for x in range(x0, x1 + 1) if lum[y * w + x] >= threshold]
        col = mean_colour(px, ch, w, idx)
        print(f"    {area:7d} {bw:5d} {bh:5d}  {x0:6d},{y0:<6d}  {100.0*max(bw,bh)/h:5.2f}%  rgb{col}")

    # Rounds: a projectile is bright, and it is either a dash (one side short,
    # the other long) or a small dot. Ships are big in both directions, stars are
    # one or two pixels in both, and neither is a round.
    rounds = []
    for area, x0, x1, y0, y1 in found:
        bw, bh = x1 - x0 + 1, y1 - y0 + 1
        short, long_ = min(bw, bh), max(bw, bh)
        if short > 6:
            continue
        if long_ >= 5 or (2 <= short and area >= 3):
            rounds.append((area, bw, bh))
    if rounds:
        widths = sorted(min(b, hh) for _, b, hh in rounds)
        longs = sorted(max(b, hh) for _, b, hh in rounds)
        n = len(widths)
        print(f"  round-like blobs: {n}"
              f"   short side p50 {widths[n//2]} max {widths[-1]}"
              f"   long side p50 {longs[n//2]} max {longs[-1]}")
    else:
        print("  round-like blobs: 0")
    return 0


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("images", nargs="+")
    ap.add_argument("--threshold", type=int, default=180, help="luma at or above which a pixel counts as bright (default 180)")
    ap.add_argument("--top", type=int, default=8, help="how many blobs to list (default 8)")
    ap.add_argument("--min-area", type=int, default=3, help="ignore blobs smaller than this (default 3)")
    ap.add_argument("--crop", default="", help="W:H:X:Y — measure only this region")
    ap.add_argument("--quiet", action="store_true", help="summary only, no blob list")
    args = ap.parse_args()

    crop = None
    if args.crop:
        try:
            crop = tuple(int(v) for v in args.crop.replace(":", " ").split())
            if len(crop) != 4:
                raise ValueError
        except ValueError:
            raise SystemExit("look-at-frame: --crop wants W:H:X:Y")

    rc = 0
    for p in args.images:
        rc |= describe(p, args.threshold, args.top, args.min_area, crop, args.quiet)
    return rc


if __name__ == "__main__":
    sys.exit(main())
