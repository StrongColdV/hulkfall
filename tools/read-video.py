#!/usr/bin/env python3
"""read-video.py — read a video clip as measurements, not as a slideshow.

A person watches a clip and comes away with a *feel*: it is slower, the ships
are heavier, the rounds are visible. That is not something that can be typed into
a table, and "make it slower" is not something that can be implemented. What can
be implemented is a number, so this turns the clip into numbers and into frames
that carry those numbers on them:

  * **tempo** — the whole field's motion per second, in pixels, measured by block
    matching between consecutive sampled frames. This is the number that says how
    fast the reference game actually reads, and it is comparable with the same
    number measured on our own frames.
  * **rhythm** — how much of the frame changes per sample, as a curve. A fight
    that is a steady drizzle and one that is bursts of violence have the same
    average and completely different feels.
  * **objects** — blobs that are not the background, tracked across samples, with
    their speed, size and lifetime. Sorted by speed they separate themselves into
    hulls (big, slow) and rounds (small, fast), which is exactly the pair of
    numbers the reference has to give up.
  * **the frames themselves**, annotated with the tracks and the ids the report
    names, and as a contact sheet. The numbers say what moved; only the picture
    says what it was.

    tools/read-video.py CLIP.mp4 --out .tmp/ref --fps 5 --width 640
    tools/read-video.py CLIP.mp4 --out .tmp/ref --seconds 12,20 --sheet 4x3

It is pure Python on purpose, like every other tool here: the machine has no
numpy and no Pillow, and a tool that needs them is a tool that does not run where
the work is done. Frames come out of ffmpeg as raw RGB rather than as PNGs, which
is both faster and one decoder fewer. The analysis runs at `--width` (640 by
default) because a 1080p frame carries no more information about where a ship is
than a 640-wide one does, and costs nine times as much to walk in Python.

What it cannot do is tell you what a blob *is*. It reports tracks; naming them —
"that is a hull, that is a plasma bolt, that is a HUD element" — is what the
annotated frames are for.
"""

import argparse
import json
import os
import struct
import subprocess
import sys
import zlib
from collections import defaultdict

# ── the little that is needed to draw on a frame ─────────────────────────────
#
# Digits and a handful of letters, 3x5, as bit rows. Labels are for pointing at
# a track from the report ("track 4", "412 px/s"), and a font that can write
# those is twenty lines; pulling in a real one is a dependency for nothing.
GLYPHS = {
    "0": ("111", "101", "101", "101", "111"),
    "1": ("010", "110", "010", "010", "111"),
    "2": ("111", "001", "111", "100", "111"),
    "3": ("111", "001", "111", "001", "111"),
    "4": ("101", "101", "111", "001", "001"),
    "5": ("111", "100", "111", "001", "111"),
    "6": ("111", "100", "111", "101", "111"),
    "7": ("111", "001", "010", "010", "010"),
    "8": ("111", "101", "111", "101", "111"),
    "9": ("111", "101", "111", "001", "111"),
    "a": ("010", "101", "111", "101", "101"),
    "b": ("110", "101", "110", "101", "110"),
    "c": ("011", "100", "100", "100", "011"),
    "d": ("110", "101", "101", "101", "110"),
    "e": ("111", "100", "110", "100", "111"),
    "f": ("111", "100", "110", "100", "100"),
    "g": ("011", "100", "101", "101", "011"),
    "h": ("101", "101", "111", "101", "101"),
    "i": ("111", "010", "010", "010", "111"),
    "k": ("101", "101", "110", "101", "101"),
    "l": ("100", "100", "100", "100", "111"),
    "m": ("101", "111", "111", "101", "101"),
    "n": ("110", "101", "101", "101", "101"),
    "o": ("010", "101", "101", "101", "010"),
    "p": ("110", "101", "110", "100", "100"),
    "r": ("110", "101", "110", "101", "101"),
    "s": ("011", "100", "010", "001", "110"),
    "t": ("111", "010", "010", "010", "010"),
    "u": ("101", "101", "101", "101", "011"),
    "v": ("101", "101", "101", "101", "010"),
    "w": ("101", "101", "111", "111", "101"),
    "x": ("101", "101", "010", "101", "101"),
    "y": ("101", "101", "010", "010", "010"),
    "z": ("111", "001", "010", "100", "111"),
    "/": ("001", "001", "010", "100", "100"),
    ":": ("000", "010", "000", "010", "000"),
    ".": ("000", "000", "000", "000", "010"),
    "-": ("000", "000", "111", "000", "000"),
    " ": ("000", "000", "000", "000", "000"),
}


class Frame:
    """One RGB frame, with the two operations the analysis needs."""

    def __init__(self, w, h, px):
        self.w = w
        self.h = h
        self.px = px  # bytearray, w*h*3

    def luma_row(self, y):
        row = y * self.w * 3
        p = self.px
        return [p[row + x * 3] + p[row + x * 3 + 1] + p[row + x * 3 + 2] for x in range(self.w)]


def probe(path):
    out = subprocess.run(
        ["ffprobe", "-v", "error", "-select_streams", "v:0", "-show_entries",
         "stream=width,height,r_frame_rate,nb_frames,duration,codec_name", "-of", "json", path],
        capture_output=True, text=True, check=True).stdout
    s = json.loads(out)["streams"][0]
    num, _, den = s.get("r_frame_rate", "0/1").partition("/")
    fps = float(num) / float(den) if den and float(den) else 0.0
    return {
        "codec": s.get("codec_name", "?"),
        "width": int(s.get("width", 0)),
        "height": int(s.get("height", 0)),
        "fps": fps,
        "frames": int(s.get("nb_frames", 0) or 0),
        "duration": float(s.get("duration", 0.0) or 0.0),
    }


def frames(path, width, fps, start, end):
    """Sampled frames as raw RGB, straight out of ffmpeg's pipe."""
    vf = "fps=%g" % fps
    if width:
        vf = "scale=%d:-2," % width + vf
    cmd = ["ffmpeg", "-v", "error"]
    if start:
        cmd += ["-ss", str(start)]
    cmd += ["-i", path]
    if end:
        cmd += ["-t", str(max(0.0, end - (start or 0.0)))]
    cmd += ["-vf", vf, "-f", "rawvideo", "-pix_fmt", "rgb24", "-"]
    p = subprocess.Popen(cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    # The output size is known only after the filter chain has run, so the first
    # frame is read with the source's aspect: `scale=W:-2` keeps the ratio and
    # rounds the height to an even number, which is what -2 means.
    return p


def read_exact(stream, n):
    buf = b""
    while len(buf) < n:
        chunk = stream.read(n - len(buf))
        if not chunk:
            return None
        buf += chunk
    return buf


def down_luma(frame, step):
    """A luma plane at 1/step resolution — what every measurement here walks."""
    w, h = frame.w // step, frame.h // step
    out = [0] * (w * h)
    px = frame.px
    for y in range(h):
        row = (y * step) * frame.w * 3
        base = y * w
        for x in range(w):
            i = row + (x * step) * 3
            out[base + x] = (px[i] + px[i + 1] + px[i + 2]) // 3
    return out, w, h


def block_shift(a, b, w, h, search, step):
    """How far the whole frame moved, in analysis pixels, between two frames.

    Coarse and then fine: the field's motion is what a clip's *tempo* is, and it
    does not need a subpixel answer. The score is the mean absolute difference
    over a centred window — the cheapest thing that cannot be fooled by a single
    bright pixel, which a sum of differences can.
    """
    best, bx, by = None, 0, 0
    x0, x1 = w // 4, w - w // 4
    y0, y1 = h // 4, h - h // 4
    for dy in range(-search, search + 1, 2):
        for dx in range(-search, search + 1, 2):
            acc = n = 0
            for y in range(y0, y1, step):
                ay = y * w
                byy = (y + dy) * w
                for x in range(x0, x1, step):
                    d = a[ay + x] - b[byy + x + dx]
                    acc += d if d >= 0 else -d
                    n += 1
            score = acc / max(1, n)
            if best is None or score < best:
                best, bx, by = score, dx, dy
    # One refinement pass around the winner, at full analysis resolution.
    cx, cy = bx, by
    for dy in range(cy - 2, cy + 3):
        for dx in range(cx - 2, cx + 3):
            acc = n = 0
            for y in range(y0, y1, step):
                ay = y * w
                byy = (y + dy) * w
                for x in range(x0, x1, step):
                    d = a[ay + x] - b[byy + x + dx]
                    acc += d if d >= 0 else -d
                    n += 1
            score = acc / max(1, n)
            if score < best:
                best, bx, by = score, dx, dy
    return bx, by, best


def motion_energy(a, b):
    """How much of the frame changed, 0..1 — the rhythm of the clip."""
    acc = 0
    n = 0
    for i in range(0, len(a), 7):
        d = a[i] - b[i]
        acc += d if d >= 0 else -d
        n += 1
    return acc / max(1, n) / 255.0


def blobs(mask, w, h, min_area):
    """4-connected components of a binary mask, largest first."""
    seen = bytearray(w * h)
    out = []
    for start in range(w * h):
        if not mask[start] or seen[start]:
            continue
        stack = [start]
        seen[start] = 1
        n = 0
        sx = sy = 0
        x0 = x1 = start % w
        y0 = y1 = start // w
        while stack:
            p = stack.pop()
            n += 1
            x = p % w
            y = p // w
            sx += x
            sy += y
            if x < x0: x0 = x
            if x > x1: x1 = x
            if y < y0: y0 = y
            if y > y1: y1 = y
            for q in (p - 1, p + 1, p - w, p + w):
                if q < 0 or q >= w * h or seen[q] or not mask[q]:
                    continue
                # A row wrap would join the two ends of the picture.
                if (q == p - 1 and x == 0) or (q == p + 1 and x == w - 1):
                    continue
                seen[q] = 1
                stack.append(q)
        if n >= min_area:
            out.append({"n": n, "cx": sx / n, "cy": sy / n, "box": (x0, y0, x1 + 1, y1 + 1)})
    out.sort(key=lambda b: -b["n"])
    return out


def foreground(cur, bg, w, h, thresh, block):
    """Everything that is not the background, at block resolution.

    The background is a per-cell median over the whole clip: a starfield is
    constant, a HUD is constant, and a ship is not. Median rather than mean so
    that a hull parked in one place for ten seconds does not become background —
    it is present in half the samples at most, and the median still calls the
    empty space behind it the background.
    """
    bw, bh = w // block, h // block
    mask = bytearray(bw * bh)
    for by in range(bh):
        for bx in range(bw):
            acc = 0
            n = 0
            for y in range(by * block, (by + 1) * block):
                row = y * w
                for x in range(bx * block, (bx + 1) * block):
                    # The background is one number per *cell*; a pixel is
                    # compared with the cell it is in, which is what makes this a
                    # background model rather than a reference frame.
                    d = cur[row + x] - bg[by * bw + bx]
                    acc += d if d >= 0 else -d
                    n += 1
            if acc / max(1, n) >= thresh:
                mask[by * bw + bx] = 1
    return mask, bw, bh


# ── drawing on a frame ───────────────────────────────────────────────────────

def put_px(px, w, h, x, y, col):
    if 0 <= x < w and 0 <= y < h:
        i = (y * w + x) * 3
        px[i], px[i + 1], px[i + 2] = col


def rect(px, w, h, x0, y0, x1, y1, col):
    for x in range(x0, x1):
        put_px(px, w, h, x, y0, col)
        put_px(px, w, h, x, y1 - 1, col)
    for y in range(y0, y1):
        put_px(px, w, h, x0, y, col)
        put_px(px, w, h, x1 - 1, y, col)


def line(px, w, h, x0, y0, x1, y1, col):
    dx = abs(x1 - x0)
    dy = -abs(y1 - y0)
    sx = 1 if x0 < x1 else -1
    sy = 1 if y0 < y1 else -1
    err = dx + dy
    while True:
        put_px(px, w, h, x0, y0, col)
        if x0 == x1 and y0 == y1:
            break
        e2 = 2 * err
        if e2 >= dy:
            err += dy
            x0 += sx
        if e2 <= dx:
            err += dx
            y0 += sy


def text(px, w, h, x, y, s, col, scale=2):
    cx = x
    for ch in s.lower():
        g = GLYPHS.get(ch)
        if g is None:
            cx += 4 * scale
            continue
        for ry, rowbits in enumerate(g):
            for rx, bit in enumerate(rowbits):
                if bit != "1":
                    continue
                for sy in range(scale):
                    for sx in range(scale):
                        put_px(px, w, h, cx + rx * scale + sx, y + ry * scale + sy, col)
        cx += 4 * scale


def write_png_rgba(path, w, h, px):
    raw = b"".join(b"\x00" + bytes(px[y * w * 4:(y + 1) * w * 4]) for y in range(h))

    def chunk(tag, body):
        return struct.pack(">I", len(body)) + tag + body + struct.pack(">I", zlib.crc32(tag + body) & 0xFFFFFFFF)

    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n"
                + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0))
                + chunk(b"IDAT", zlib.compress(raw, 6))
                + chunk(b"IEND", b""))


def render_rgb(frame, overlays):
    """An annotated frame as an RGBA buffer, with `overlays` = [(kind, args)]."""
    w, h = frame.w, frame.h
    out = bytearray(w * h * 4)
    src = frame.px
    for i in range(w * h):
        out[i * 4] = src[i * 3]
        out[i * 4 + 1] = src[i * 3 + 1]
        out[i * 4 + 2] = src[i * 3 + 2]
        out[i * 4 + 3] = 255
    for kind, a in overlays:
        if kind == "rect":
            rect(out, w, h, a[0], a[1], a[2], a[3], a[4])
        elif kind == "line":
            line(out, w, h, a[0], a[1], a[2], a[3], a[4])
        elif kind == "text":
            text(out, w, h, a[0], a[1], a[2], a[3], a[4] if len(a) > 4 else 2)
    return out


def save_rgb(path, frame, overlays):
    write_png_rgba(path, frame.w, frame.h, render_rgb(frame, overlays))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("clip")
    ap.add_argument("--out", required=True)
    ap.add_argument("--fps", type=float, default=5.0, help="samples a second (default 5)")
    ap.add_argument("--width", type=int, default=640, help="analysis width (default 640)")
    ap.add_argument("--seconds", default="", help="A,B to read only that stretch")
    ap.add_argument("--block", type=int, default=4, help="foreground block, analysis px")
    ap.add_argument("--thresh", type=float, default=26.0, help="how far from the background counts")
    ap.add_argument("--min-area", type=int, default=3, help="smallest blob worth reporting, in blocks")
    ap.add_argument("--sheet", default="4x3", help="contact sheet grid, COLSxROWS")
    ap.add_argument("--keep-frames", action="store_true", help="write every annotated frame")
    ap.add_argument("--match", type=int, default=40, help="how far a track may jump between samples")
    args = ap.parse_args()

    os.makedirs(args.out, exist_ok=True)
    info = probe(args.clip)
    start = end = None
    if args.seconds:
        parts = args.seconds.split(",")
        start = float(parts[0]) if parts[0] else None
        end = float(parts[1]) if len(parts) > 1 and parts[1] else None

    p = frames(args.clip, args.width, args.fps, start, end)
    # The stream's own geometry: read one frame's worth of bytes and work it out.
    src_w = args.width if args.width else info["width"]
    src_h = int(round(info["height"] * src_w / max(1, info["width"]) / 2.0)) * 2
    nbytes = src_w * src_h * 3
    raw = read_exact(p.stdout, nbytes)
    if raw is None:
        sys.exit("read-video: ffmpeg produced no frames")
    frames_list = []
    while raw is not None:
        frames_list.append(Frame(src_w, src_h, bytearray(raw)))
        raw = read_exact(p.stdout, nbytes)
    p.stdout.close()
    p.wait()
    if len(frames_list) < 2:
        sys.exit("read-video: fewer than two frames came out; is that a video?")

    # ── measurements ────────────────────────────────────────────────────────
    step = 2
    lumas = [down_luma(fr, step) for fr in frames_list]
    w, h = lumas[0][1], lumas[0][2]

    shifts = []
    energy = []
    for i in range(1, len(lumas)):
        dx, dy, score = block_shift(lumas[i - 1][0], lumas[i][0], w, h, 14, 2)
        shifts.append((dx * step, dy * step, score))
        energy.append(motion_energy(lumas[i - 1][0], lumas[i][0]))

    # Background: per-cell median over the whole clip, at block resolution.
    bw, bh = w // args.block, h // args.block
    samples = []
    for luma in (l[0] for l in lumas):
        cell = [0] * (bw * bh)
        for by in range(bh):
            for bx in range(bw):
                acc = 0
                for y in range(by * args.block, (by + 1) * args.block):
                    row = y * w
                    for x in range(bx * args.block, (bx + 1) * args.block):
                        acc += luma[row + x]
                cell[by * bw + bx] = acc // (args.block * args.block)
        samples.append(cell)
    bg = [0] * (bw * bh)
    for i in range(bw * bh):
        col = sorted(s[i] for s in samples)
        bg[i] = col[len(col) // 2]

    # Tracks: blobs of each sample matched to the nearest live track.
    dt = 1.0 / args.fps
    tracks = []
    active = {}
    frames_boxes = []
    for idx, luma in enumerate(lumas):
        mask, _, _ = foreground(luma[0], bg, w, h, args.thresh, args.block)
        found = blobs(mask, bw, bh, args.min_area)
        used = set()
        for b in found:
            # Block cell -> analysis pixel -> *source* pixel. The last factor is
            # the one that is easy to forget and impossible to notice: everything
            # here walks a plane that was already halved, so a speed reported
            # without it is exactly half the truth and looks entirely plausible.
            bx, by = b["cx"] * args.block * step, b["cy"] * args.block * step
            best, bd = None, args.match
            for tid, tr in active.items():
                if tid in used:
                    continue
                d = ((tr["x"] - bx) ** 2 + (tr["y"] - by) ** 2) ** 0.5
                if d < bd:
                    best, bd = tid, d
            if best is None:
                tid = len(tracks)
                tracks.append({"id": tid, "path": [], "area": [], "first": idx, "last": idx})
                active[tid] = {"x": bx, "y": by}
                best = tid
            else:
                active[best] = {"x": bx, "y": by}
            used.add(best)
            tracks[best]["path"].append((idx, bx, by))
            tracks[best]["area"].append(b["n"])
            tracks[best]["last"] = idx
        # Forget tracks that have not been seen for a second: a wreck drifting
        # out of frame is not the same object as a round that appears next to it.
        for tid in list(active):
            if tracks[tid]["last"] < idx - int(args.fps):
                del active[tid]
        frames_boxes.append(found)

    # ── the report ──────────────────────────────────────────────────────────
    lines = []
    lines.append("clip        %s" % args.clip)
    lines.append("source      %dx%d %s, %.2f fps, %.1f s" %
                 (info["width"], info["height"], info["codec"], info["fps"], info["duration"]))
    lines.append("analysis    %dx%d at %.1f samples/s, %d frames" %
                 (src_w, src_h, args.fps, len(frames_list)))
    speeds = [((dx * dx + dy * dy) ** 0.5) * args.fps for dx, dy, _ in shifts]
    speeds.sort()
    med = speeds[len(speeds) // 2] if speeds else 0.0
    lines.append("tempo       field motion: median %.1f px/s, peak %.1f px/s" %
                 (med, speeds[-1] if speeds else 0.0))
    lines.append("            (in ship lengths per second, once a hull's own length is known:"
                 " %.2f lengths/s if a hull is 100 px)" % (med / 100.0))
    # The curve is scaled so that what it shows is readable: a fight in which a
    # tenth of the picture changes per sample is a violent one, and a tenth of a
    # per cent is a drifting wreck. Percent of the frame, ten bands.
    spark = ""
    for e in energy:
        spark += " .:-=+*#%@"[min(9, int(e * 100.0 * 0.6))]
    pct = [e * 100.0 for e in energy]
    lines.append("rhythm      %s" % spark)
    lines.append("            each char is one sample; peak frames changed %.2f%%, median %.2f%%" %
                 (max(pct) if pct else 0.0, sorted(pct)[len(pct) // 2] if pct else 0.0))
    lines.append("")
    lines.append("tracks      %d found; the fastest are rounds and the biggest are hulls" % len(tracks))
    lines.append("  id  samples  size(blocks)  mean speed px/s  path length px")
    rows = []
    for tr in tracks:
        n = len(tr["path"])
        if n < 3:
            continue
        dist = 0.0
        for k in range(1, n):
            _, ax, ay = tr["path"][k - 1]
            _, bx2, by2 = tr["path"][k]
            dist += ((bx2 - ax) ** 2 + (by2 - ay) ** 2) ** 0.5
        speed = dist / max(1e-6, (n - 1) * dt)
        area = sum(tr["area"]) / n
        rows.append((speed, tr["id"], n, area, dist))
    rows.sort(reverse=True)
    for speed, tid, n, area, dist in rows[:24]:
        lines.append("  %3d %7d %10.1f %16.1f %14.0f" % (tid, n, area, speed, dist))
    rounds = [r for r in rows if r[3] <= 6.0]
    hulls = [r for r in rows if r[3] > 6.0]
    if rounds:
        rs = sorted(r[0] for r in rounds)
        lines.append("  rounds   %d tracks, size<=6 blocks: median %.1f px/s (fastest %.1f)" %
                     (len(rounds), rs[len(rs) // 2], rs[-1]))
    if hulls:
        hs = sorted(r[0] for r in hulls)
        lines.append("  hulls    %d tracks, size>6 blocks: median %.1f px/s (fastest %.1f)" %
                     (len(hulls), hs[len(hs) // 2], hs[-1]))
    if hulls and rounds:
        hmed = sorted(r[0] for r in hulls)[len(hulls) // 2]
        rmed = sorted(r[0] for r in rounds)[len(rounds) // 2]
        if hmed > 1e-6:
            lines.append("  ratio    a round travels %.1fx a hull's speed" % (rmed / hmed))

    report = os.path.join(args.out, "report.txt")
    with open(report, "w", encoding="utf-8") as f:
        f.write("\n".join(lines) + "\n")
    print("\n".join(lines))
    print("\nreport: %s" % report)

    # ── the frames, annotated ───────────────────────────────────────────────
    cols, rows_n = (int(v) for v in args.sheet.lower().split("x"))
    per_sheet = cols * rows_n
    # One annotated frame every sample is a lot of files; the sheet takes a
    # spread across the clip and `--keep-frames` writes all of them for a close
    # read of the moment that turned out to matter.
    tiles = []
    for idx, fr in enumerate(frames_list):
        ov = []
        for b in frames_boxes[idx] if idx < len(frames_boxes) else []:
            x0, y0, x1, y1 = [v * args.block * step for v in b["box"]]
            small = b["n"] <= 6
            col = (255, 90, 60) if small else (90, 220, 255)
            ov.append(("rect", (x0, y0, max(x0 + 2, x1), max(y0 + 2, y1), col)))
        t = (idx / args.fps) + (start or 0.0)
        ov.append(("text", (6, 6, "%05.2fs" % t, (255, 255, 255), 2)))
        if idx < len(shifts):
            dx, dy, _ = shifts[idx - 1] if idx > 0 else (0, 0, 0)
            ov.append(("text", (6, 24, "mv %d/%d" % (dx, dy), (255, 220, 120), 2)))
        name = os.path.join(args.out, "frames", "f%05d.png" % idx)
        if args.keep_frames:
            os.makedirs(os.path.dirname(name), exist_ok=True)
            save_rgb(name, fr, ov)
        tiles.append((idx, fr, ov))

    # Contact sheet: a grid of tiles, each scaled down by an integer factor so
    # that the text stays legible.
    scale = 2 if src_w >= 640 else 1
    tw, th = src_w // scale, src_h // scale
    sheets = 0
    for s0 in range(0, len(tiles), per_sheet):
        chunk = tiles[s0:s0 + per_sheet]
        sw, sh = tw * cols, th * rows_n
        px = bytearray(sw * sh * 4)
        for i in range(sw * sh):
            px[i * 4 + 3] = 255
        for k, (idx, fr, ov) in enumerate(chunk):
            tile = render_rgb(fr, ov)
            ox, oy = (k % cols) * tw, (k // cols) * th
            for y in range(th):
                srow = (y * scale) * src_w * 4
                prow = (oy + y) * sw * 4
                for x in range(tw):
                    si = srow + (x * scale) * 4
                    d = prow + (ox + x) * 4
                    px[d] = tile[si]
                    px[d + 1] = tile[si + 1]
                    px[d + 2] = tile[si + 2]
        out = os.path.join(args.out, "sheet-%02d.png" % sheets)
        write_png_rgba(out, sw, sh, px)
        print("sheet: %s" % out)
        sheets += 1



if __name__ == "__main__":
    main()
