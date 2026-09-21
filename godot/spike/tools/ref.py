#!/usr/bin/env python3
"""ref.py — the whole rebuild, in Python, with SDL's exact integer arithmetic.

This exists to be wrong cheaply. Every rasterisation rule in it was read out of
the SDL 3.4.16 sources (see sdlsrc/) and it is checked against the per-pass
dumps the C model produced from the real SDL calls. Only once it reproduces all
five passes byte for byte is the same algorithm worth writing in GLSL, where a
mistake costs a slow llvmpipe run and a number instead of a traceback.

Usage: ref.py <data-dir> <out-dir> [--passes pass-00-hull,pass-01-scars,...]
"""
import json
import math
import os
import struct
import sys
import zlib

TAU = 6.2831853
FP = 4
FP_ONE = 1 << FP
WHITE_F = (0.925, 0.941, 0.973, 1.0)
MOD_RGB = (236, 240, 248)


def read_png(path):
    data = open(path, 'rb').read()
    i = 8
    idat = b''
    while i < len(data):
        ln = struct.unpack('>I', data[i:i + 4])[0]
        typ = data[i + 4:i + 8]
        chunk = data[i + 8:i + 8 + ln]
        i += 12 + ln
        if typ == b'IHDR':
            w, h, bd, ct, comp, filt, inter = struct.unpack('>IIBBBBB', chunk)
        elif typ == b'IDAT':
            idat += chunk
        elif typ == b'IEND':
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
        line = bytearray(raw[pos:pos + stride])
        pos += stride
        if f == 1:
            for x in range(ch, stride):
                line[x] = (line[x] + line[x - ch]) & 255
        elif f == 2:
            for x in range(stride):
                line[x] = (line[x] + prev[x]) & 255
        elif f == 3:
            for x in range(stride):
                line[x] = (line[x] + ((line[x - ch] if x >= ch else 0) + prev[x]) // 2) & 255
        elif f == 4:
            for x in range(stride):
                a = line[x - ch] if x >= ch else 0
                b = prev[x]
                c = prev[x - ch] if x >= ch else 0
                p = a + b - c
                pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
                pr = a if (pa <= pb and pa <= pc) else (b if pb <= pc else c)
                line[x] = (line[x] + pr) & 255
        out += line
        prev = line
    return w, h, bytes(out)


def f2c(v):
    """SDL's float colour -> byte, used by SW_QueueGeometry and SETDRAWCOLOR."""
    v = 0.0 if v < 0.0 else (1.0 if v > 1.0 else v)
    return int(math.floor(v * 255.0 + 0.5))


def rgba(r, g, b, a):
    return (r / 255.0, g / 255.0, b / 255.0, a / 255.0)


def col(c):
    return (f2c(c[0]), f2c(c[1]), f2c(c[2]), f2c(c[3]))


# ── SDL arithmetic ──────────────────────────────────────────────────────────
# ALPHA_BLEND_CHANNEL from SDL_blit.h, which is what the tmp->dst blit of a
# filled triangle uses (via ALPHA_BLEND_RGBA / FACTOR_BLEND_8888).
def alpha_blend_channel(sC, dC, sA):
    x = (sC - dC) * sA + dC * 255
    x += 1
    x += x >> 8
    return x >> 8


# The SSE4.1 path's rounding for the same thing: ((x+1)*257)>>16.
def alpha_blend_channel_simd(sC, dC, sA):
    x = sC * sA + dC * (255 - sA) + 1
    return (x * 257) >> 16


# DRAW_MUL from SDL_draw.h — truncating, used for lines and points.
def draw_mul(a, b):
    return (a * b) // 255


class Img:
    def __init__(self, w, h):
        self.w = w
        self.h = h
        self.px = bytearray(w * h * 4)

    def get(self, x, y):
        i = (y * self.w + x) * 4
        return tuple(self.px[i:i + 4])

    def put(self, x, y, c):
        i = (y * self.w + x) * 4
        self.px[i:i + 4] = bytes(c)

    def blend_fan(self, x, y, r, g, b, a):
        """One pixel of a filled triangle's tmp->dst blit."""
        if a == 0:
            return
        dR, dG, dB, dA = self.get(x, y)
        self.put(x, y, (alpha_blend_channel(r, dR, a), alpha_blend_channel(g, dG, a),
                        alpha_blend_channel(b, dB, a), alpha_blend_channel(255, dA, a)))

    def blend_point(self, x, y, r, g, b, a):
        """SDL_BlendPoint / SDL_BlendLines pixel: premultiply, then DRAW_SETPIXEL_BLEND."""
        pr, pg, pb = draw_mul(r, a), draw_mul(g, a), draw_mul(b, a)
        inva = a ^ 0xff
        dR, dG, dB, dA = self.get(x, y)
        self.put(x, y, (draw_mul(inva, dR) + pr, draw_mul(inva, dG) + pg,
                        draw_mul(inva, dB) + pb, draw_mul(inva, dA) + a))


def cross(ax, ay, bx, by, cx, cy):
    return (bx - ax) * (cy - ay) - (by - ay) * (cx - ax)


def is_top_left(a, b, clockwise):
    if clockwise:
        if a[1] == b[1] and a[0] < b[0]:
            return True
        return b[1] < a[1]
    if a[1] == b[1] and b[0] < a[0]:
        return True
    return a[1] < b[1]


def snap(p):
    """SW_QueueGeometry: (int)(xy * scale), then trianglepoint_2_fixedpoint."""
    return (int(p[0]) * FP_ONE, int(p[1]) * FP_ONE)


def fill_tri(img, p0, p1, p2, blend_none, c0, c1, c2):
    """SDL_SW_FillTriangle, pixel for pixel."""
    d0, d1, d2 = snap(p0), snap(p1), snap(p2)
    area = cross(d0[0], d0[1], d1[0], d1[1], d2[0], d2[1])
    if area == 0:
        return
    uniform = (c0 == c1 == c2)

    minx = min(d0[0], d1[0], d2[0]) >> FP
    maxx = max(d0[0], d1[0], d2[0]) >> FP
    miny = min(d0[1], d1[1], d2[1]) >> FP
    maxy = max(d0[1], d1[1], d2[1]) >> FP
    x0 = max(0, minx)
    x1 = min(img.w, maxx + 1)
    y0 = max(0, miny)
    y1 = min(img.h, maxy + 1)
    if x0 >= x1 or y0 >= y1:
        return

    clockwise = area > 0
    if area < 0:
        area = -area
    bias0 = 0 if is_top_left(d1, d2, clockwise) else -1
    bias1 = 0 if is_top_left(d2, d0, clockwise) else -1
    bias2 = 0 if is_top_left(d0, d1, clockwise) else -1

    for y in range(y0, y1):
        py = y * FP_ONE + FP_ONE // 2
        for x in range(x0, x1):
            px = x * FP_ONE + FP_ONE // 2
            w0 = cross(d1[0], d1[1], d2[0], d2[1], px, py)
            w1 = cross(d2[0], d2[1], d0[0], d0[1], px, py)
            w2 = cross(d0[0], d0[1], d1[0], d1[1], px, py)
            if not clockwise:
                w0, w1, w2 = -w0, -w1, -w2
            if w0 + bias0 < 0 or w1 + bias1 < 0 or w2 + bias2 < 0:
                continue
            if blend_none:
                img.put(x, y, (c0[0], c0[1], c0[2], c0[3]))
                continue
            if uniform:
                img.blend_fan(x, y, c0[0], c0[1], c0[2], c0[3])
            else:
                r = (w0 * c0[0] + w1 * c1[0] + w2 * c2[0]) // area
                g = (w0 * c0[1] + w1 * c1[1] + w2 * c2[1]) // area
                b = (w0 * c0[2] + w1 * c1[2] + w2 * c2[2]) // area
                a = (w0 * c0[3] + w1 * c1[3] + w2 * c2[3]) // area
                img.blend_fan(x, y, r, g, b, a)


def fan(img, pts, cols, hub_col, blend_none=False):
    """hf_fan: hub at the centroid of the perimeter points, n triangles."""
    n = len(pts)
    hx = sum(p[0] for p in pts) / float(n)
    hy = sum(p[1] for p in pts) / float(n)
    hub = (hx, hy)
    for i in range(n):
        c1 = hub_col if cols is None else cols[i]
        c2 = hub_col if cols is None else cols[(i + 1) % n]
        fill_tri(img, hub, pts[i], pts[(i + 1) % n], blend_none, hub_col, c1, c2)


def line(img, x0, y0, x1, y1, c):
    """SDL_RenderLine through the software renderer's line path."""
    r, g, b, a = col(c)
    sx, sy, ex, ey = int(x0), int(y0), int(x1), int(y1)
    # Clip to the surface (SDL_GetRectAndLineIntersection) — Liang-Barsky.
    x1i, y1i, x2i, y2i, ok = clip_rect_line(0, 0, img.w, img.h, sx, sy, ex, ey)
    if not ok:
        return
    draw_end = (x2i != ex or y2i != ey)
    # BLINE
    deltax = abs(x2i - x1i)
    deltay = abs(y2i - y1i)
    if deltax >= deltay:
        numpixels = deltax + 1
        d = 2 * deltay - deltax
        dinc1, dinc2 = deltay * 2, (deltay - deltax) * 2
        xinc1, xinc2, yinc1, yinc2 = 1, 1, 0, 1
    else:
        numpixels = deltay + 1
        d = 2 * deltax - deltay
        dinc1, dinc2 = deltax * 2, (deltax - deltay) * 2
        xinc1, xinc2, yinc1, yinc2 = 0, 1, 1, 1
    if x1i > x2i:
        xinc1, xinc2 = -xinc1, -xinc2
    if y1i > y2i:
        yinc1, yinc2 = -yinc1, -yinc2
    x, y = x1i, y1i
    if not draw_end:
        numpixels -= 1
    for _i in range(numpixels):
        if 0 <= x < img.w and 0 <= y < img.h:
            img.blend_point(x, y, r, g, b, a)
        if d < 0:
            d += dinc1
            x += xinc1
            y += yinc1
        else:
            d += dinc2
            x += xinc2
            y += yinc2
    # SDL_BlendLines draws the final point again with SDL_BlendPoint, but only
    # when the two *queued* points differ (ints, before clipping).
    if (ex, ey) != (sx, sy):
        if 0 <= ex < img.w and 0 <= ey < img.h:
            img.blend_point(ex, ey, r, g, b, a)


def clip_rect_line(rx, ry, rw, rh, x1, y1, x2, y2):
    """SDL_GetRectAndLineIntersection, as SDL3 implements it."""
    left, top, right, bottom = rx, ry, rx + rw - 1, ry + rh - 1
    if (x1 < left and x2 < left) or (x1 > right and x2 > right) or \
       (y1 < top and y2 < top) or (y1 > bottom and y2 > bottom):
        return x1, y1, x2, y2, False
    if x1 < left:
        y1 += (y2 - y1) * (left - x1) // (x2 - x1)
        x1 = left
    elif x1 > right:
        y1 += (y2 - y1) * (right - x1) // (x2 - x1)
        x1 = right
    if x2 < left:
        y2 += (y1 - y2) * (left - x2) // (x1 - x2)
        x2 = left
    elif x2 > right:
        y2 += (y1 - y2) * (right - x2) // (x1 - x2)
        x2 = right
    if y1 < top:
        x1 += (x2 - x1) * (top - y1) // (y2 - y1)
        y1 = top
    elif y1 > bottom:
        x1 += (x2 - x1) * (bottom - y1) // (y2 - y1)
        y1 = bottom
    if y2 < top:
        x2 += (x1 - x2) * (top - y2) // (y1 - y2)
        y2 = top
    elif y2 > bottom:
        x2 += (x1 - x2) * (bottom - y2) // (y1 - y2)
        y2 = bottom
    return x1, y1, x2, y2, True


# ── the damage renderer ─────────────────────────────────────────────────────
H_BORE, H_BITE = 0, 11
H_SPLIT_A, H_SPLIT_B, H_RIB, H_BEND_A, H_BEND_B = 20, 21, 22, 23, 24
H_SOOT, H_SOOT2, H_HEAT = 25, 34, 43
H_SCAR = 52  # four bytes of the raw hf_mod_hash(seed, idx), little-endian


class Spike:
    def __init__(self, data_dir):
        self.data_dir = data_dir
        self.d = json.load(open(os.path.join(data_dir, 'spike.json')))
        self.w = self.d['sprite_w']
        self.h = self.d['sprite_h']
        self.n = self.d['n_mods']
        self.c = float(self.d['px_per_cell'])
        self.rim = self.d['rim_px']
        self.metal = self.d['material'] != 1
        w, h, px = read_png(os.path.join(data_dir, 'mods.png'))
        # R = index + 1, 0 = no module.
        self.map = bytes(px[i * 4 + 0] for i in range(w * h))
        w, h, px = read_png(os.path.join(data_dir, 'hash.png'))
        self.hash = [list(px[i * w * 4:(i + 1) * w * 4]) for i in range(h)]
        self.alive = self.d['alive']
        self.hp = self.d['hp']
        self.vis = self.d['dmg_vis']
        self.marks = self.d['dmg_marks']
        self.px = [m['px'] for m in self.d['mods']]
        self.py = [m['py'] for m in self.d['mods']]
        self.pw = [m['pw'] for m in self.d['mods']]
        self.ph = [m['ph'] for m in self.d['mods']]
        d = self.d
        self.gx = [(m['px'] - d['margin']) // d['px_per_cell'] for m in d['mods']]
        self.gy = [(m['py'] - d['margin']) // d['px_per_cell'] for m in d['mods']]

    def hs(self, idx, slot):
        return self.hash[idx][slot]

    def scar_hash(self, idx):
        """The raw per-module hash, as the C renderer's uint32_t."""
        b = self.hash[idx][H_SCAR:H_SCAR + 4]
        return b[0] | (b[1] << 8) | (b[2] << 16) | (b[3] << 24)

    def tier_step(self, idx):
        v = self.vis[idx]
        return v >> 6, (v >> 4) & 3

    def module_at(self, x, y):
        if x < 0 or x >= self.w or y < 0 or y >= self.h:
            return -1
        v = self.map[y * self.w + x]
        return -1 if v == 0 else v - 1

    def living_hull(self, x, y):
        m = self.module_at(int(x), int(y))
        return m >= 0 and self.alive[m]

    def nbr(self, idx, k):
        DX = (-1, 0, 1, -1, 1, -1, 0, 1)
        DY = (-1, -1, -1, 0, 0, 1, 1, 1)
        gx, gy = self.gx[idx] + DX[k], self.gy[idx] + DY[k]
        if gx < 0 or gy < 0 or gx >= self.d['grid_w'] or gy >= self.d['grid_h']:
            return -1
        m = self.module_at(self.d['margin'] + gx * self.d['px_per_cell'],
                           self.d['margin'] + gy * self.d['px_per_cell'])
        return m

    def hit_direction(self, idx):
        marks = self.marks[idx]
        x = y = 0.0
        marked = 0
        for oct_ in range(8):
            if not (marks & (1 << oct_)):
                continue
            a = -3.14159265 + (oct_ + 0.5) * 0.78539816
            x += math.cos(a)
            y += math.sin(a)
            marked += 1
        if marked == 0:
            # Hurt by a blast without ever being hit: burn from a hash direction.
            a = (self.scar_hash(idx) % 628) * 0.01
            x = math.cos(a)
            y = math.sin(a)
            marked = 1
        ln = math.sqrt(x * x + y * y)
        if ln > 1e-4:
            x /= ln
            y /= ln
        return marked, x, y

    def soot_patch(self, img, idx, slot0, cx, cy, r, squash, core, edge):
        SEG = 9
        pts = []
        cols = []
        for i in range(SEG):
            a = TAU * i / SEG
            k = 0.74 + 0.52 * self.hs(idx, slot0 + i) / 255.0
            pts.append((cx + math.cos(a) * r * k, cy + math.sin(a) * r * k * squash))
            cols.append(edge)
        fan(img, pts, cols, core)

    def scar(self, img, idx):
        tier, step = self.tier_step(idx)
        if tier <= 0 and step <= 0:
            return
        c = self.c
        marked, mx, my = self.hit_direction(idx)
        cx = self.px[idx] + c * 0.5
        cy = self.py[idx] + c * 0.5
        surrounded = marked / 8.0
        if self.metal:
            a = 88 + 26 * tier + 8 * step + int(22.0 * surrounded)
            r = c * (0.28 + 0.05 * (tier + step) + 0.05 * surrounded)
            self.soot_patch(img, idx, H_SOOT, cx + mx * c * 0.18, cy + my * c * 0.18, r, 0.86,
                            col(rgba(20, 14, 11, min(a, 165))), col(rgba(20, 14, 11, 0)))
            self.soot_patch(img, idx, H_SOOT2, cx + mx * c * 0.30, cy + my * c * 0.30,
                            c * (0.19 + 0.05 * step), 0.9, col(rgba(10, 7, 6, 96 + 18 * tier)),
                            col(rgba(10, 7, 6, 0)))
        else:
            # Wounds: dark red, wet, and never a square.
            a = 118 + 30 * tier + 10 * step
            r = c * (0.28 + 0.06 * (tier + step) + 0.05 * surrounded)
            self.soot_patch(img, idx, H_SOOT, cx + mx * c * 0.18, cy + my * c * 0.18, r, 0.8,
                            col(rgba(84, 10, 20, a)), col(rgba(52, 6, 14, 0)))
            line(img, cx + mx * c * 0.34 - 1.4, cy + my * c * 0.34 - 1.6,
                 cx + mx * c * 0.05 + 1.2, cy + my * c * 0.05 - 1.8,
                 rgba(232, 168, 176, 120 + 22 * tier))
            h = self.scar_hash(idx)
            for k in range(1 + tier // 2):
                ox = ((-1.6 if k == 0 else 1.5)) + ((h >> (k * 5)) % 3) - 1.0
                y0 = cy + my * c * 0.22 + 1.0
                line(img, cx + ox, y0, cx + ox + 0.4, y0 + 1.6 + 0.9 * step, rgba(120, 14, 26, 150))
            if tier >= 2:
                # Pale tissue at the rim.
                line(img, cx - mx * c * 0.30 - 1.0, cy - my * c * 0.30,
                     cx - mx * c * 0.30 + 1.0, cy - my * c * 0.30 + 1.0, rgba(196, 168, 170, 110))

    def bore(self, idx):
        SEG = 11
        cx = self.px[idx] + self.pw[idx] * 0.5
        cy = self.py[idx] + self.ph[idx] * 0.5
        dead = live = 0
        for k in range(8):
            nb = self.nbr(idx, k)
            if nb < 0:
                continue
            if self.alive[nb]:
                live += 1
            else:
                dead += 1
        total = dead + live
        openness = dead / float(total) if total > 0 else 0.0
        bore, charred = [], []
        for i in range(SEG):
            a = TAU * i / SEG
            ca, sa = math.cos(a), math.sin(a)
            k = 0.90 + 0.22 * self.hs(idx, H_BORE + i) / 255.0
            circle_r = self.pw[idx] * (0.42 + 0.10 * openness) * k
            square_r = self.pw[idx] * 0.54 / max(abs(ca), abs(sa))
            r = circle_r + (square_r - circle_r) * openness
            rc = r + self.rim
            rcx, rcy = cx + ca * rc, cy + sa * rc
            bore.append((cx + ca * r, cy + sa * r))
            charred.append((rcx, rcy) if self.living_hull(rcx, rcy) else bore[-1])
        return bore, charred

    def bite(self, idx):
        tier, step = self.tier_step(idx)
        if tier <= 0:
            return None
        BSEG = 9
        c = self.c
        NX = (-0.7071, 0.0, 0.7071, -1.0, 1.0, -0.7071, 0.0, 0.7071)
        NY = (-0.7071, -1.0, -0.7071, 0.0, 0.0, 0.7071, 1.0, 0.7071)
        ox = oy = 0.0
        openn = 0
        for k in range(8):
            if self.nbr(idx, k) >= 0:
                continue
            ox += NX[k]
            oy += NY[k]
            openn += 1
        if openn > 0:
            ln = math.sqrt(ox * ox + oy * oy) + 1e-4
            ox /= ln
            oy /= ln
            push = c * 0.38
            r = c * (0.44 if tier >= 3 else (0.30 if tier >= 2 else 0.17))
        else:
            if tier < 2:
                return None
            _, hx, hy = self.hit_direction(idx)
            ox, oy = hx, hy
            push = c * 0.15
            r = c * (0.30 if tier >= 3 else 0.17)
        cx = self.px[idx] + c * 0.5 + ox * push
        cy = self.py[idx] + c * 0.5 + oy * push
        grow = 0.82 + 0.14 * step
        bite, rim = [], []
        for i in range(BSEG):
            a = TAU * i / BSEG
            k = (0.76 + 0.48 * self.hs(idx, H_BITE + i) / 255.0) * grow
            bx = cx + math.cos(a) * r * k
            by = cy + math.sin(a) * r * k * 0.94
            bite.append((bx, by))
            rx = cx + math.cos(a) * (r * k + self.rim)
            ry = cy + math.sin(a) * (r * k * 0.94 + self.rim)
            rim.append((rx, ry) if self.living_hull(rx, ry) else bite[-1])
        return {'bite': bite, 'rim': rim, 'cx': cx, 'cy': cy, 'r': r * grow}

    def splits(self, img, idx, geo):
        tier, step = self.tier_step(idx)
        if tier < 1 and step <= 0:
            return
        c = self.c
        cx = self.px[idx] + c * 0.5
        cy = self.py[idx] + c * 0.5
        bitten = geo is not None
        bx = geo['cx'] if bitten else cx
        by = geo['cy'] if bitten else cy
        br = geo['r'] if bitten else 0.0
        if bitten:
            rib = rgba(206, 214, 228, 150) if self.metal else rgba(214, 200, 178, 150)
            a = TAU * self.hs(idx, H_RIB) / 255.0
            dx, dy = math.cos(a), math.sin(a)
            for k in (-1, 0, 1):
                ox = -dy * k * br * 0.42
                oy = dx * k * br * 0.42
                line(img, bx + ox - dx * br * 0.62, by + oy - dy * br * 0.62,
                     bx + ox + dx * br * 0.62, by + oy + dy * br * 0.62, rib)
        if tier < 2 and step < 3:
            return
        for k in range(2):
            n = self.hs(idx, H_SPLIT_A if k == 0 else H_SPLIT_B)
            a = TAU * n / 255.0
            dx, dy = math.cos(a), math.sin(a)
            ppx, ppy = -dy, dx
            inner = br * 0.7 if bitten else c * 0.10
            outer = c * (0.34 + 0.06 * (tier + step))
            bend = (self.hs(idx, H_BEND_A if k == 0 else H_BEND_B) / 100.0 - 1.0) * c * 0.20
            x0 = bx + dx * inner
            y0 = by + dy * inner
            x1 = bx + dx * (inner + outer) * 0.5 + ppx * bend
            y1 = by + dy * (inner + outer) * 0.5 + ppy * bend
            x2 = bx + dx * outer
            y2 = by + dy * outer
            if tier >= 3:
                glow = rgba(255, 176, 74, 226) if self.metal else rgba(255, 104, 146, 226)
                line(img, x0 + ppx, y0 + ppy, x1 + ppx, y1 + ppy, rgba(6, 5, 5, 220))
                line(img, x0 - ppx, y0 - ppy, x1 - ppx, y1 - ppy, rgba(6, 5, 5, 220))
                line(img, x0, y0, x1, y1, glow)
                line(img, x1, y1, x2, y2, glow)
            else:
                line(img, x0, y0, x1, y1, rgba(8, 6, 6, 180))
                line(img, x1, y1, x2, y2, rgba(8, 6, 6, 180))
        if bitten:
            critical = tier >= 3
            core = rgba(255, 158, 62, 196 if critical else 96) if self.metal else \
                rgba(255, 88, 132, 186 if critical else 92)
            edge = rgba(255, 104, 26, 0) if self.metal else rgba(220, 40, 100, 0)
            self.soot_patch(img, idx, H_HEAT, bx, by, br * 0.78 + c * 0.04, 1.0, col(core), col(edge))

    def base(self):
        img = Img(self.w, self.h)
        w, h, px = read_png(os.path.join(self.data_dir, 'hull.png'))
        for i in range(self.w * self.h):
            for ch in range(3):
                s = (px[i * 4 + ch] * MOD_RGB[ch]) // 255
                a = px[i * 4 + 3]
                x = s * a
                x += 1
                x += x >> 8
                img.px[i * 4 + ch] = x >> 8
            a = px[i * 4 + 3]
            x = 255 * a
            x += 1
            x += x >> 8
            img.px[i * 4 + 3] = x >> 8
        return img

    def run(self, dump):
        img = self.base()
        dump('00-hull', img)
        bites = {}
        for i in range(self.n):
            if not self.alive[i]:
                continue
            self.scar(img, i)
            g = self.bite(i)
            if g:
                bites[i] = g
        dump('01-scars', img)
        for i in range(self.n):
            if self.alive[i]:
                continue
            bore, charred = self.bore(i)
            fan(img, charred, None, col(rgba(24, 18, 14, 195)))
        for i in sorted(bites):
            fan(img, bites[i]['rim'], None,
                col(rgba(24, 18, 14, 200) if self.metal else rgba(58, 8, 16, 200)))
        dump('02-charred', img)
        for i in range(self.n):
            if self.alive[i]:
                continue
            bore, charred = self.bore(i)
            fan(img, bore, None, (0, 0, 0, 0), blend_none=True)
        for i in sorted(bites):
            fan(img, bites[i]['bite'], None, (0, 0, 0, 0), blend_none=True)
        dump('03-erased', img)
        for i in range(self.n):
            if not self.alive[i]:
                continue
            self.splits(img, i, bites.get(i))
        dump('04-splits', img)
        return img


def main():
    data_dir = sys.argv[1]
    out_dir = sys.argv[2]
    only = None
    if '--passes' in sys.argv:
        only = set(sys.argv[sys.argv.index('--passes') + 1].split(','))

    def dump(tag, img):
        if only and ('pass-' + tag) not in only:
            return
        path = os.path.join(out_dir, 'ref-%s.rgba' % tag)
        open(path, 'wb').write(bytes(img.px))
        print('ref: wrote', path)

    s = Spike(data_dir)
    s.run(dump)


if __name__ == '__main__':
    main()
