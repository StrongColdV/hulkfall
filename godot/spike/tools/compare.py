#!/usr/bin/env python3
"""Compares two RGBA images (PNG or raw ABGR8888 memory dump) pixel by pixel.

    compare.py a.png b.png
    compare.py out/pass-04-splits.rgba ../data/wreck_c.png
    compare.py a.png b.png --diff diff.png --box 8,8,40,120

Prints the count of differing pixels, the max and mean absolute difference per
channel, and where the differences are. PNG decoding is hand-rolled (zlib +
struct) because there is no PIL on this machine; the files here are all 8-bit
RGBA, non-interlaced, so the five filter types are the whole format.
"""
import struct
import sys
import zlib


def read_png(path):
    data = open(path, 'rb').read()
    if data[:8] != b'\x89PNG\r\n\x1a\n':
        raise ValueError('not a png: ' + path)
    i = 8
    idat = b''
    w = h = ct = None
    while i < len(data):
        ln = struct.unpack('>I', data[i:i + 4])[0]
        typ = data[i + 4:i + 8]
        chunk = data[i + 8:i + 8 + ln]
        i += 12 + ln
        if typ == b'IHDR':
            w, h, bd, ct, comp, filt, inter = struct.unpack('>IIBBBBB', chunk)
            if bd != 8 or inter != 0:
                raise ValueError('only 8-bit non-interlaced')
        elif typ == b'IDAT':
            idat += chunk
        elif typ == b'IEND':
            break
    raw = zlib.decompress(idat)
    ch = {0: 1, 2: 3, 4: 2, 6: 4}[ct]
    if ch != 4:
        raise ValueError('only RGBA for now')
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


def read_any(path):
    if path.endswith('.png'):
        return read_png(path)
    data = open(path, 'rb').read()
    return None, None, data


def write_png(path, w, h, px):
    raw = bytearray()
    for y in range(h):
        raw.append(0)
        raw += px[y * w * 4:(y + 1) * w * 4]
    comp = zlib.compress(bytes(raw), 9)

    def chunk(typ, data):
        return (struct.pack('>I', len(data)) + typ + data +
                struct.pack('>I', zlib.crc32(typ + data) & 0xffffffff))

    out = b'\x89PNG\r\n\x1a\n'
    out += chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 6, 0, 0, 0))
    out += chunk(b'IDAT', comp)
    out += chunk(b'IEND', b'')
    open(path, 'wb').write(out)


def main():
    args = sys.argv[1:]
    diff_path = None
    box = None
    if '--diff' in args:
        i = args.index('--diff')
        diff_path = args[i + 1]
        del args[i:i + 2]
    if '--box' in args:
        i = args.index('--box')
        box = [int(v) for v in args[i + 1].split(',')]
        del args[i:i + 2]
    size = (76, 156)
    if '--size' in args:
        i = args.index('--size')
        size = tuple(int(v) for v in args[i + 1].split('x'))
        del args[i:i + 2]
    a_path, b_path = args[0], args[1]

    w, h, a = read_any(a_path)
    w2, h2, b = read_any(b_path)
    # A raw dump has no dimensions of its own: take them from the PNG when
    # there is one, otherwise from --size.
    if w is not None and w2 is None:
        w2, h2 = w, h
    elif w2 is not None and w is None:
        w, h = w2, h2
    elif w is None and w2 is None:
        w, h = size
        w2, h2 = size
    for px, ww, hh, name in ((a, w, h, a_path), (b, w2, h2, b_path)):
        if len(px) != ww * hh * 4:
            print('raw %s is %d bytes, not %dx%dx4=%d; pass --size WxH'
                  % (name, len(px), ww, hh, ww * hh * 4))
            return 1
    if (w, h) != (w2, h2):
        print('SIZE MISMATCH: %s is %dx%d, %s is %dx%d' % (a_path, w, h, b_path, w2, h2))
        return 1
    if len(a) != len(b):
        print('BYTE LENGTH MISMATCH: %d vs %d' % (len(a), len(b)))
        return 1

    n = w * h
    diff_px = 0
    chan_diff = [0, 0, 0, 0]
    chan_total = [0, 0, 0, 0]
    chan_max = [0, 0, 0, 0]
    hist = {}
    worst = []
    for i in range(n):
        d = 0
        for c in range(4):
            va = a[i * 4 + c]
            vb = b[i * 4 + c]
            dd = abs(va - vb)
            chan_total[c] += dd
            if dd > chan_max[c]:
                chan_max[c] = dd
            d = max(d, dd)
            if va != vb:
                hist[(i % w, i // w, c)] = dd
        if d:
            diff_px += 1
            worst.append((d, i % w, i // w, tuple(a[i * 4:i * 4 + 4]), tuple(b[i * 4:i * 4 + 4])))

    print('image      : %dx%d (%d px)' % (w, h, n))
    print('A          : %s' % a_path)
    print('B          : %s' % b_path)
    print('differing  : %d px  (%.3f%%)' % (diff_px, 100.0 * diff_px / n))
    for c, name in enumerate('RGBA'):
        print('  %s: mean|d| %.6f   max|d| %d   sum %d' %
              (name, chan_total[c] / n, chan_max[c], chan_total[c]))
    print('  all-channel mean|d| (over 4*n samples): %.6f'
          % (sum(chan_total) / (4.0 * n)))
    worst.sort(reverse=True)
    print('worst pixels:')
    for d, x, y, ca, cb in worst[:10]:
        print('   (%3d,%3d) A=%s B=%s' % (x, y, ca, cb))
    if box:
        x0, y0, x1, y1 = box
        sub = [k for k in hist if x0 <= k[0] < x1 and y0 <= k[1] < y1]
        print('box %d,%d..%d,%d : %d differing channel samples' % (x0, y0, x1, y1, len(sub)))
    if diff_path:
        out = bytearray(n * 4)
        for i in range(n):
            for c in range(4):
                va = a[i * 4 + c]
                vb = b[i * 4 + c]
                dd = abs(va - vb)
                if dd:
                    out[i * 4 + c] = 255
                    out[i * 4 + 3] = 255
        write_png(diff_path, w, h, bytes(out))
        print('diff written to %s' % diff_path)
    return 0


if __name__ == '__main__':
    sys.exit(main())
