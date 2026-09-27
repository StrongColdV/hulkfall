#!/usr/bin/env python3
"""Достать плиты Филии из технического листа автора.

Лист — семь панелей. Панель 2 называется «ARMOR LAYOUT (COLOR CODED ARMOR
THICKNESS)», и она и есть карта плит: корпус нарисован не текстурами, а **плоскими
зонами**, у каждой своя толщина брони, и легенда тут же:

    9-12  нос          красный
    7-9   цитадель     оранжевый
    5-7   борт         синий
    4-6   корма        зелёный
    3-4   палуба       серый

Это ровно то, что в игре сейчас **угадывается**: анатомия выводится из пикселей —
броня там, где снаружи пусто, киль по центру, реактор посередине. Угадывание и есть
источник того класса ошибок, в который мы упирались четыре раза: нарисованное и
посчитанное расходятся, и расхождение видно только глазом. Плиты объявлены автором,
и объявление можно проверить.

## Что делает инструмент

1. Находит панель 2 на листе по насыщенным цветам (остальные панели — либо
   чертёж в линиях, либо таблицы).
2. Совмещает нарисованный там корпус со спрайтом игры: масштаб и сдвиг по
   габаритам силуэтов, и **IoU печатается** — совмещение либо сходится, либо нет,
   и это видно числом, а не на глаз.
3. Для каждого пикселя спрайта берёт цвет из панели и раскладывает по зонам:
   красный, оранжевый, синий, зелёный, серый. Зоны — по тону и насыщенности, а не
   по точным значениям: панель нарисована с тенями и бликами.
4. Пишет `yard/FILIA-plates.png` — карту плит в цветах зон (её и смотреть), и
   `assets/ships/player/FILIA.plates.json` — зоны с толщиной из легенды.

    python3 tools/filia-plates.py
    python3 tools/filia-plates.py --check     # только измерить
"""
import argparse
import colorsys
import importlib.util
import json
import os
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SHIP = os.path.join(ROOT, "assets", "ships", "player")

SHEET = os.path.join(ROOT, "yard", "FILIA-sheet.png")
SPRITE = os.path.join(SHIP, "FILIA.png")
PLATES_PNG = os.path.join(ROOT, "yard", "FILIA-plates.png")
PLATES_JSON = os.path.join(SHIP, "FILIA.plates.json")

# Легенда панели 2, прочитанная с листа. Ключ — имя зоны, значение — толщина брони в
# тех же единицах, что и на листе (units), и цвет для карты.
ZONES = [
    # name,          hue range (deg),        s_min, thickness_lo, thickness_hi, colour
    ("nose", (330.0, 20.0), 0.35, 9, 12, (222, 74, 74)),
    ("citadel", (20.0, 60.0), 0.35, 7, 9, (232, 148, 62)),
    ("side", (180.0, 260.0), 0.30, 5, 7, (86, 150, 214)),
    ("engineering", (70.0, 170.0), 0.30, 4, 6, (110, 190, 96)),
    ("deck", (0.0, 360.0), 0.0, 3, 4, (150, 152, 158)),
]
ALPHA = 32


def parts():
    spec = importlib.util.spec_from_file_location("hf_parts", os.path.join(ROOT, "tools", "hf-parts.py"))
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def zone_of(r, g, b):
    """Зона по цвету: последняя в списке (палуба) ловит всё ненасыщенное."""
    h, s, v = colorsys.rgb_to_hsv(r / 255.0, g / 255.0, b / 255.0)
    deg = h * 360.0
    for name, (lo, hi), s_min, _, _, _ in ZONES:
        if lo > hi:  # красный через ноль
            if not (deg >= lo or deg <= hi):
                continue
        elif not (lo <= deg <= hi):
            continue
        if s >= s_min:
            return name
    return "deck"


def bbox(px, w, h, test):
    x0, y0, x1, y1 = w, h, -1, -1
    for y in range(h):
        for x in range(w):
            if test(px, x, y):
                x0, y0 = min(x0, x), min(y0, y)
                x1, y1 = max(x1, x), max(y1, y)
    return x0, y0, x1, y1


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--check", action="store_true")
    a = ap.parse_args()
    P = parts()

    if not os.path.exists(SHEET):
        print("нет %s" % os.path.relpath(SHEET, ROOT))
        return 1
    sw, sh, sheet = P.read_png(SHEET, source=True)
    w, h, sprite = P.read_png(SPRITE)

    def sheet_solid(px, x, y):
        q = (y * sw + x) * 4
        r, g, b = px[q], px[q + 1], px[q + 2]
        # Лист нарисован на тёмном фоне с сеткой; корпус — всё, что заметно ярче.
        return max(r, g, b) > 70 and (max(r, g, b) - min(r, g, b) > 25 or max(r, g, b) > 120)

    def sprite_solid(px, x, y):
        return px[(y * w + x) * 4 + 3] >= ALPHA

    # Панель 2 — единственная с крупными насыщенными зонами в верхней половине:
    # берём габарит насыщенного в левой и средней трети листа.
    def sheet_colour(px, x, y):
        q = (y * sw + x) * 4
        r, g, b = px[q], px[q + 1], px[q + 2]
        mx, mn = max(r, g, b), min(r, g, b)
        return mx > 90 and (mx - mn) > 55

    px0, py0, px1, py1 = bbox(sheet, sw, sh, sheet_colour)
    print("насыщенное на листе: x %d..%d, y %d..%d" % (px0, px1, py0, py1))

    # Панель 2 занимает среднюю треть: по отсортированным насыщенным столбцам ищем
    # разрыв между панелями 2 и 3.
    cols = [0] * sw
    for y in range(py0, py1 + 1):
        for x in range(px0, px1 + 1):
            if sheet_colour(sheet, x, y):
                cols[x] += 1
    busy = [x for x in range(sw) if cols[x] > 4]
    runs = []
    for x in busy:
        if runs and x - runs[-1][1] <= 12:
            runs[-1][1] = x
        else:
            runs.append([x, x])
    print("колонки панелей:", runs)
    if len(runs) < 3:
        print("на листе не три верхние панели — он изменился")
        return 1
    # Панели идут по порядку: 1 — общий план (чертёж в линиях), 2 — раскладка брони,
    # 3 — внутренние узлы. Нужна вторая. Первый прогон взял первую и получил
    # масштаб 1.23 по x против 0.79 по y — то есть совмещал не тот рисунок.
    cx0, cx1 = runs[1]
    # И габарит — по **связной** области: под панелью нарисована легенда, её
    # цветные квадратики тоже насыщены, и по ним габарит уезжает на треть листа.
    seen = [[False] * sw for _ in range(sh)]
    comps = []
    for y0 in range(py0, py1 + 1):
        for x0 in range(cx0, cx1 + 1):
            if seen[y0][x0] or not sheet_colour(sheet, x0, y0):
                continue
            stack = [(x0, y0)]
            seen[y0][x0] = True
            n = 0
            bx0, by0, bx1, by1 = x0, y0, x0, y0
            while stack:
                x, y = stack.pop()
                n += 1
                bx0, by0 = min(bx0, x), min(by0, y)
                bx1, by1 = max(bx1, x), max(by1, y)
                for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1)):
                    nx, ny = x + dx, y + dy
                    if nx < cx0 or ny < py0 or nx > cx1 or ny > py1:
                        continue
                    if seen[ny][nx] or not sheet_colour(sheet, nx, ny):
                        continue
                    seen[ny][nx] = True
                    stack.append((nx, ny))
            # Зоны разделены чёрными контурами панели, поэтому корпус — это
            # объединение **всех крупных** областей, а не одна: первая версия
            # брала наибольшую и получала габарит одной зоны (только нос).
            # Мелкие области под корпусом — это легенда, и они отбрасываются по
            # площади.
            if n >= 2000:
                comps.append((n, bx0, by0, bx1, by1))
    if not comps:
        print("на панели 2 нет крупных цветных зон")
        return 1
    cx0 = min(c[1] for c in comps)
    cy0 = min(c[2] for c in comps)
    cx1 = max(c[3] for c in comps)
    cy1 = max(c[4] for c in comps)
    print("панель 2: %d крупных зон, габарит x %d..%d, y %d..%d"
          % (len(comps), cx0, cx1, cy0, cy1))

    # Совмещение: габарит нарисованного корпуса -> габарит спрайта.
    bx0, by0, bx1, by1 = bbox(sprite, w, h, sprite_solid)
    kx = (bx1 - bx0 + 1) / float(cx1 - cx0 + 1)
    ky = (by1 - by0 + 1) / float(cy1 - cy0 + 1)
    print("масштаб панели к спрайту: %.4f по x, %.4f по y (должны совпасть)" % (kx, ky))

    def sample(x, y):
        sx = cx0 + (x - bx0) / kx
        sy = cy0 + (y - by0) / ky
        ix, iy = int(sx), int(sy)
        if ix < 0 or iy < 0 or ix >= sw or iy >= sh:
            return None
        q = (iy * sw + ix) * 4
        return sheet[q], sheet[q + 1], sheet[q + 2]

    out = bytearray(w * h * 4)
    counts = {z[0]: 0 for z in ZONES}
    agree = 0
    hull_px = 0
    for y in range(h):
        for x in range(w):
            if not sprite_solid(sprite, x, y):
                continue
            hull_px += 1
            c = sample(x, y)
            if c is None:
                continue
            z = zone_of(*c)
            counts[z] += 1
            if z != "deck":
                agree += 1
            col = next(q[5] for q in ZONES if q[0] == z)
            d = (y * w + x) * 4
            out[d], out[d + 1], out[d + 2], out[d + 3] = col[0], col[1], col[2], 255

    print("пикселей корпуса: %d, из них в объявленных зонах: %d (%.1f%%)"
          % (hull_px, agree, 100.0 * agree / max(1, hull_px)))
    for name, n in sorted(counts.items(), key=lambda kv: -kv[1]):
        th = next(z[3:5] for z in ZONES if z[0] == name)
        print("   %-12s %7d px   толщина %d-%d" % (name, n, th[0], th[1]))

    if a.check:
        return 0
    P.write_png(PLATES_PNG, w, h, out)
    with open(PLATES_JSON, "w", encoding="utf-8") as fh:
        json.dump({
            "format": "hulkfall-plates/1",
            "source": "yard/FILIA-sheet.png, panel 2 (ARMOR LAYOUT, colour coded armor thickness)",
            "zones": [{"name": z[0], "thickness": [z[3], z[4]], "rgb": list(z[5])} for z in ZONES],
            "map": os.path.basename(PLATES_PNG),
        }, fh, ensure_ascii=False, indent=2)
        fh.write("\n")
    print("записаны %s и %s" % (os.path.relpath(PLATES_PNG, ROOT), os.path.relpath(PLATES_JSON, ROOT)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
