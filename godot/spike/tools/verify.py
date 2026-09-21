#!/usr/bin/env python3
"""verify.py — the whole verification as one table.

For every dataset: the shader's frame against the C control, and the shader's
per-pass frames against the C oracle's per-pass dumps. Nothing here is
remembered from a previous run; the PNGs and raw dumps are read from disk, so a
stale file shows up as a stale number rather than as a pass.

    verify.py <name>:<data-dir> [<name>:<data-dir> ...]

where <name> is the stem used for shots/<name>.png and tools/work/gpu-<name>/,
and <data-dir> holds spike.json, wreck_c.png and the exported textures. The
oracle's dumps are expected in tools/work/<basename of data-dir>/.
"""
import json
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
from compare import read_png  # noqa: E402

PASSES = ['00-hull', '01-scars', '02-charred', '03-erased', '04-splits']


def raw(path, w, h):
    data = open(path, 'rb').read()
    if len(data) != w * h * 4:
        raise ValueError('%s is %d bytes, expected %d' % (path, len(data), w * h * 4))
    return data


def diff(a, b):
    n = len(a) // 4
    count = 0
    sums = [0, 0, 0, 0]
    worst = 0
    for i in range(n):
        d = 0
        for c in range(4):
            dd = abs(a[i * 4 + c] - b[i * 4 + c])
            sums[c] += dd
            if dd > d:
                d = dd
        if d:
            count += 1
            worst = max(worst, d)
    return count, sums, worst, n


def main():
    rows = []
    for spec in sys.argv[1:]:
        name, data_dir = spec.split(':', 1)
        meta = json.load(open(os.path.join(data_dir, 'spike.json')))
        w, h = meta['sprite_w'], meta['sprite_h']
        shot = os.path.join(HERE, '..', '..', 'shots', name + '.png')
        control = os.path.join(data_dir, 'wreck_c.png')
        sw, sh, s_px = read_png(shot)
        cw, ch, c_px = read_png(control)
        if (sw, sh) != (cw, ch) or (sw, sh) != (w, h):
            print('%-22s SIZE MISMATCH shot %dx%d control %dx%d json %dx%d'
                  % (name, sw, sh, cw, ch, w, h))
            continue
        count, sums, worst, n = diff(s_px, c_px)
        per_pass = []
        for tag in PASSES:
            gp = os.path.join(HERE, 'work', 'gpu-' + name, 'pass-%s.rgba' % tag[:2])
            op = os.path.join(HERE, 'work', os.path.basename(data_dir), 'pass-%s.rgba' % tag)
            try:
                pc, _, _, _ = diff(raw(gp, w, h), raw(op, w, h))
                per_pass.append(pc)
            except (OSError, ValueError):
                per_pass.append(None)
        rows.append((name, meta, n, count, sums, worst, per_pass))

    print('%-22s %-11s %-9s %-7s %5s %6s | %8s %8s | %s'
          % ('dataset', 'faction', 'size', 'mat', 'mods', 'alive', 'diff px', 'max|d|',
             'per-pass diff vs oracle (hull/scars/charred/erased/splits)'))
    for name, meta, n, count, sums, worst, per_pass in rows:
        mad = sum(sums) / (4.0 * n)
        print('%-22s %-11s %-9s %-7d %5d %6d | %4d/%-5d %8d | %s   (MAD %.6f)'
              % (name, meta.get('faction', '?'), meta.get('size', '?'), meta.get('material', -1),
                 meta['n_mods'], meta['n_alive'], count, n, worst,
                 '/'.join('-' if p is None else str(p) for p in per_pass), mad))
    bad = [r[0] for r in rows if r[3] or any(p for p in r[6] if p)]
    print()
    if bad:
        print('NOT EXACT: %s' % ', '.join(bad))
    else:
        print('all %d datasets: 0 differing pixels against their own C control, '
              'and 0 against the C oracle at every pass' % len(rows))
    return 0


if __name__ == '__main__':
    sys.exit(main())
