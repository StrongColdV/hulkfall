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
4. Пишет три вещи: `yard/FILIA-plates-zones.png` — карту зон в цветах легенды (её
   и смотреть), `assets/ships/player/FILIA-plates.png` — карту номеров плит для
   движка (номер в двух младших байтах, номер зоны в третьем) и
   `assets/ships/player/FILIA.plates.json` — зоны с толщиной из легенды, список
   плит и граф смежности.

    python3 tools/filia-plates.py
    python3 tools/filia-plates.py --check     # перегнать и сверить с закоммиченным
"""
import argparse
import collections
import colorsys
import importlib.util
import json
import os
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SHIP = os.path.join(ROOT, "assets", "ships", "player")

SHEET = os.path.join(ROOT, "yard", "FILIA-sheet.png")
SPRITE = os.path.join(SHIP, "FILIA.png")
# Голый корпус: спрайт без трёх орудий. Панель 2 на листе нарисована без них
# («Weapons: none (turret removed)»), и совмещать силуэты надо с корпусом, иначе
# пушки тянут моменты на себя, а IoU упирается в 0.83 — в разницу, которой на
# панели просто нет. Полотно у голого экспорта то же самое, поэтому найденное
# совмещение годится и для спрайта с пушками.
BARE = os.path.join(ROOT, "yard", "FILIA-bare.png")
# Карта зон для человека — в yard/ (он в .gitignore, карта выводится из листа).
PLATES_PNG = os.path.join(ROOT, "yard", "FILIA-plates-zones.png")
PLATES_JSON = os.path.join(SHIP, "FILIA.plates.json")
# Карта номеров плит — ассет: её читает движок.
PLATES_IDS = os.path.join(SHIP, "FILIA-plates.png")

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
# Мельче этого участок считается бликом или заклёпкой, а не плитой.
MIN_PLATE = 24
# Насколько далеко в спрайте контур может быть дотянут к плите.
SPRITE_FILL = 16


def parts():
    spec = importlib.util.spec_from_file_location("hf_parts", os.path.join(ROOT, "tools", "hf-parts.py"))
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


# Порог яркости, отделяющий корпус от фона панели. Замерено на листе: фон — это
# rgb(9,22,29) при v=0.11, серые плиты палубы — rgb(106,106,104) при v=0.42.
# Без порога по яркости тёмно-синий фон попадал в синюю зону «side» по тону (его
# насыщенность 0.69), то есть фон размечался как броня.
DARK = 0.32

# Порог «это ещё фон» для заливки снаружи, отдельный от DARK. Замерено прогоном
# порога: между v=0.16 (снаружи 61 874 px) и v=0.17 (снаружи 71 442 px) ступенька
# в 9 568 px — это светлые линии сетки на фоне; выше начинают выедать тёмные
# детали самого корпуса (при 0.32 снаружи уже 103 415 px, и корпус худеет с
# 176 782 до 135 241 px). Берём 0.165 — между ступенькой и корпусом.
BACKDROP = 0.165


def zone_of(r, g, b):
    """Зона по цвету или None, если пиксель не размечен. Палуба (последняя в
    списке) ловит всё ненасыщенное и достаточно светлое внутри корпуса."""
    h, s, v = colorsys.rgb_to_hsv(r / 255.0, g / 255.0, b / 255.0)
    if v < DARK:
        return None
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
    if not os.path.exists(BARE):
        print("нет %s — совмещать не с чем" % os.path.relpath(BARE, ROOT))
        return 1
    bw, bh, bare = P.read_png(BARE)
    if (bw, bh) != (w, h):
        print("голый корпус %dx%d, спрайт %dx%d — полотна разошлись" % (bw, bh, w, h))
        return 1

    def sheet_solid(px, x, y):
        q = (y * sw + x) * 4
        r, g, b = px[q], px[q + 1], px[q + 2]
        # Лист нарисован на тёмном фоне с сеткой; корпус — всё, что заметно ярче.
        return max(r, g, b) > 70 and (max(r, g, b) - min(r, g, b) > 25 or max(r, g, b) > 120)

    def sprite_solid(px, x, y):
        return px[(y * w + x) * 4 + 3] >= ALPHA

    def bare_solid(x, y):
        return sprite_solid(bare, x, y)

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

    # Совмещение — по **моментам силуэта**, а не по габаритам.
    #
    # Габариты давали масштабы 1.13 по x против 1.18 по y, то есть панель
    # нарисована чуть иначе по пропорциям, чем рендер, с которого сделан спрайт, и
    # у краёв зоны уезжали на полтора десятка пикселей. Моменты дают масштаб по
    # каждой оси отдельно (это и есть поправка на пропорции), а сдвиг — из центров
    # масс, и всё это аналитически, без перебора.
    bx0, by0, bx1, by1 = bbox(bare, w, h, lambda px, x, y: bare_solid(x, y))

    def moments(test, x0, y0, x1, y1, W, H):
        n = 0
        sx = sy = 0.0
        for y in range(y0, y1 + 1):
            for x in range(x0, x1 + 1):
                if test(x, y):
                    n += 1
                    sx += x
                    sy += y
        if n == 0:
            return None
        mx, my = sx / n, sy / n
        vx = vy = 0.0
        for y in range(y0, y1 + 1):
            for x in range(x0, x1 + 1):
                if test(x, y):
                    vx += (x - mx) ** 2
                    vy += (y - my) ** 2
        return n, mx, my, (vx / n) ** 0.5, (vy / n) ** 0.5

    # Маска корпуса на панели — это объявленные зоны, раздутые на 25 пикселей:
    # так затягиваются тёмные выемки внутри корпуса, но не подписи и размерные
    # линии, разбросанные по панели. Классификация самих зон по-прежнему берёт
    # цвет автора, а не догадку по яркости.
    W, H = cx1 - cx0 + 1, cy1 - cy0 + 1
    dist = [[10 ** 6] * W for _ in range(H)]
    for y in range(cy0, cy1 + 1):
        for x in range(cx0, cx1 + 1):
            if sheet_colour(sheet, x, y):
                dist[y - cy0][x - cx0] = 0
    for j in range(H):
        row, up = dist[j], dist[j - 1] if j else None
        for i in range(W):
            v = row[i]
            if up is not None:
                v = min(v, up[i] + 1, (up[i - 1] if i else 10 ** 6) + 1, (up[i + 1] if i + 1 < W else 10 ** 6) + 1)
            if i:
                v = min(v, row[i - 1] + 1)
            row[i] = v
    for j in range(H - 1, -1, -1):
        row, dn = dist[j], dist[j + 1] if j + 1 < H else None
        for i in range(W - 1, -1, -1):
            v = row[i]
            if dn is not None:
                v = min(v, dn[i] + 1, (dn[i - 1] if i else 10 ** 6) + 1, (dn[i + 1] if i + 1 < W else 10 ** 6) + 1)
            if i + 1 < W:
                v = min(v, row[i + 1] + 1)
            row[i] = v

    # Корпус на панели — это то, что не заливается снаружи. Заливка идёт от края
    # панели по пикселям темнее BACKDROP: фон отделяется, а внутренние выемки и
    # тёмные узлы остаются корпусом, потому что отрезаны от края корпусом.
    #
    # Было две неверных попытки. Первая считала барьером «дальше 25 px от зоны»:
    # кольцо фона шириной в эти 25 px само не дальнее, поэтому попадало в корпус
    # целиком, и силуэт раздувался до всего габарита панели (238 656 px). Вторая
    # ставила барьером сами зоны, раздутые на 4 px: тёмная сеть внутри корпуса
    # местами касается края, заливка по ней утекала внутрь и корпус худел до
    # 132 230 px.
    def dark_px(x, y):
        q = (y * sw + x) * 4
        return colorsys.rgb_to_hsv(sheet[q] / 255.0, sheet[q + 1] / 255.0,
                                   sheet[q + 2] / 255.0)[2] < BACKDROP

    bg = [[False] * W for _ in range(H)]
    stack = []
    for i in range(W):
        for j in (0, H - 1):
            if not bg[j][i] and dark_px(cx0 + i, cy0 + j):
                bg[j][i] = True
                stack.append((i, j))
    for j in range(H):
        for i in (0, W - 1):
            if not bg[j][i] and dark_px(cx0 + i, cy0 + j):
                bg[j][i] = True
                stack.append((i, j))
    while stack:
        i, j = stack.pop()
        for di, dj in ((1, 0), (-1, 0), (0, 1), (0, -1)):
            ni, nj = i + di, j + dj
            if 0 <= ni < W and 0 <= nj < H and not bg[nj][ni] and dark_px(cx0 + ni, cy0 + nj):
                bg[nj][ni] = True
                stack.append((ni, nj))
    holes = sum(1 for j in range(H) for i in range(W) if not bg[j][i])
    print("силуэт панели: %d px (габарит панели %d)" % (holes, W * H))

    def panel_hull(x, y):
        """Силуэт корпуса: всё, что не залито снаружи (включая тёмные узлы внутри)."""
        if not (cx0 <= x <= cx1 and cy0 <= y <= cy1):
            return False
        return not bg[y - cy0][x - cx0]

    def panel_bright(x, y):
        """То же, но без залитых внутренних выемок: только светлое."""
        if not (cx0 <= x <= cx1 and cy0 <= y <= cy1):
            return False
        return not bg[y - cy0][x - cx0] and not dark_px(x, y)

    # Масштаб по габаритам: бокс панели 339x704 переводится им ровно в полотно
    # спрайта 384x832, а голый корпус занимает это полотно целиком (его габарит и
    # есть полотно). Это независимая от моментов оценка.
    bkx = (bx1 - bx0 + 1) / float(cx1 - cx0 + 1)
    bky = (by1 - by0 + 1) / float(cy1 - cy0 + 1)
    box = (bkx, bky, bx0 - cx0 * bkx, by0 - cy0 * bky)
    print("масштаб по габаритам: %.4f x, %.4f y (бокс панели -> полотно спрайта)"
          % (bkx, bky))

    mp = moments(panel_hull, cx0, cy0, cx1, cy1, sw, sh)
    ms = moments(bare_solid, bx0, by0, bx1, by1, w, h)
    if not mp or not ms:
        print("силуэт не измеряется")
        return 1
    kx = ms[3] / mp[3]
    ky = ms[4] / mp[4]
    ox = ms[1] - mp[1] * kx
    oy = ms[2] - mp[2] * ky
    print("совмещение по моментам: kx=%.4f ky=%.4f, сдвиг %.1f,%.1f" % (kx, ky, ox, oy))

    def place(px_, py_):
        return px_ * kx + ox, py_ * ky + oy

    # IoU — качество совмещения числом: сколько площади корпуса попало в корпус.
    # Считается по честному силуэту панели. Силуэтов два (с внутренними выемками и
    # без), начальных приближений два (габариты и моменты) — считаем все четыре и
    # спускаемся с лучшего: у отрисованной от руки панели и рендера силуэты всё
    # равно чуть разные, и выбрать «правильную» пару расчётом, а не мерой, нельзя.
    def iou_with(mask):
        def f(kx_, ky_, ox_, oy_):
            inter = uni = 0
            for y in range(by0, by1 + 1):
                for x in range(bx0, bx1 + 1):
                    sx = int(round((x - ox_) / kx_))
                    sy = int(round((y - oy_) / ky_))
                    in_sprite = bare_solid(x, y)
                    in_panel = (cx0 <= sx <= cx1 and cy0 <= sy <= cy1 and mask(sx, sy))
                    if in_sprite and in_panel:
                        inter += 1
                    if in_sprite or in_panel:
                        uni += 1
            return inter / float(max(1, uni))
        return f

    iou_hull = iou_with(panel_hull)
    iou_bright = iou_with(panel_bright)

    def iou(kx_, ky_, ox_, oy_):
        inter = uni = 0
        for y in range(by0, by1 + 1):
            for x in range(bx0, bx1 + 1):
                sx = int(round((x - ox_) / kx_))
                sy = int(round((y - oy_) / ky_))
                in_sprite = bare_solid(x, y)
                in_panel = (cx0 <= sx <= cx1 and cy0 <= sy <= cy1 and panel_hull(sx, sy))
                if in_sprite and in_panel:
                    inter += 1
                if in_sprite or in_panel:
                    uni += 1
        return inter / float(max(1, uni))

    cands = [("габариты+выемки", box, iou_hull), ("габариты+светлое", box, iou_bright),
             ("моменты+выемки", (kx, ky, ox, oy), iou_hull),
             ("моменты+светлое", (kx, ky, ox, oy), iou_bright)]
    scored = [(f(*c), n, c, f) for n, c, f in cands]
    scored.sort(reverse=True, key=lambda t: t[0])
    for v, n, c, _ in scored:
        print("   %-18s kx=%.4f ky=%.4f сдвиг %.1f,%.1f -> IoU %.4f"
              % (n, c[0], c[1], c[2], c[3], v))
    start_iou, fit_name, fit, iou = scored[0]
    kx, ky, ox, oy = fit
    print("старт: %s, IoU %.4f (панель %d px, голый корпус %d px)"
          % (fit_name, start_iou, mp[0], ms[0]))

    # Моменты дают масштаб по каждой оси, но всё же приблизительно: панель нарисована
    # от руки, силуэт у неё местами шире спрайта. Дальше — покоординатный спуск по
    # четырём числам (kx, ky, ox, oy) с шагом, который дважды уменьшается: каждый шаг
    # принимается, только если IoU вырос. Перебор «в лоб» занял бы часы, поэтому
    # спуск по одной координате.
    def descend(kx_, ky_, ox_, oy_):
        best = iou(kx_, ky_, ox_, oy_)
        for step in (0.02, 0.008, 0.003, 0.001):
            improved = True
            while improved:
                improved = False
                for d in (step, -step):
                    for cand in ((kx_ + d, ky_, ox_, oy_), (kx_, ky_ + d, ox_, oy_),
                                 (kx_, ky_, ox_ + d, oy_), (kx_, ky_, ox_, oy_ + d)):
                        v = iou(*cand)
                        if v > best + 1e-6:
                            best, (kx_, ky_, ox_, oy_) = v, cand
                            improved = True
        return kx_, ky_, ox_, oy_, best

    kx, ky, ox, oy, best_iou = descend(kx, ky, ox, oy)
    print("после спуска: kx=%.4f ky=%.4f сдвиг %.1f,%.1f, IoU %.4f (+%.4f от старта)"
          % (kx, ky, ox, oy, best_iou, best_iou - start_iou))
    # Порог приёмки. 0.79 — это предел пары, а не недоработка совмещения: площадь
    # панели, приведённая габаритным масштабом, на 5% больше площади голого корпуса
    # (212k против 202k), то есть отрисованный от руки корпус толще рендера, и
    # расхождение целиком лежит на контуре — в среднем около пяти пикселей. Спуск
    # по IoU из габаритного приближения не сдвигает ничего (+0.0000), из моментного
    # — поднимает до 0.769, то есть габаритное приближение и есть оптимум. Плиты
    # шириной в десятки пикселей такую ошибку контура терпят.
    if best_iou < 0.75:
        print("совмещение плохое: панель 2 и спрайт разошлись по силуэту")
        return 1

    # Разметка панели: семена — пиксели объявленных зон, остальное внутри корпуса
    # (чёрные контуры между плитами, надписи, тени) затягивается ростом от
    # ближайшего семени. До этой правки `zone_of` возвращал «палубу» на всё
    # неопознанное, и покрытие 100% было неправдой: под «палубой» прятались и фон,
    # и контуры.
    W, H = cx1 - cx0 + 1, cy1 - cy0 + 1
    label = [[None] * W for _ in range(H)]
    lbl_dist = [[-1] * W for _ in range(H)]
    q_fill = collections.deque()
    seeds = 0
    for y in range(cy0, cy1 + 1):
        for x in range(cx0, cx1 + 1):
            if dist[y - cy0][x - cx0] > 25:
                continue
            q = (y * sw + x) * 4
            z = zone_of(sheet[q], sheet[q + 1], sheet[q + 2])
            if z is None:
                continue
            label[y - cy0][x - cx0] = z
            lbl_dist[y - cy0][x - cx0] = 0
            q_fill.append((x - cx0, y - cy0))
            seeds += 1
    filled = farthest = 0
    fill_by_zone = {z[0]: 0 for z in ZONES}
    while q_fill:
        i, j = q_fill.popleft()
        for di, dj in ((1, 0), (-1, 0), (0, 1), (0, -1)):
            ni, nj = i + di, j + dj
            if ni < 0 or nj < 0 or ni >= W or nj >= H:
                continue
            if label[nj][ni] is not None or dist[nj][ni] > 25:
                continue
            q = ((nj + cy0) * sw + (ni + cx0)) * 4
            if colorsys.rgb_to_hsv(sheet[q] / 255.0, sheet[q + 1] / 255.0,
                                   sheet[q + 2] / 255.0)[2] < DARK:
                continue  # тёмный контур — не броня
            label[nj][ni] = label[j][i]
            lbl_dist[nj][ni] = lbl_dist[j][i] + 1
            farthest = max(farthest, lbl_dist[nj][ni])
            fill_by_zone[label[j][i]] += 1
            filled += 1
            q_fill.append((ni, nj))
    print("разметка панели: семян %d, достроено ростом %d (дальше всего на %d px)"
          % (seeds, filled, farthest))

    def label_at(x, y):
        ix, iy = int(round((x - ox) / kx)), int(round((y - oy) / ky))
        if ix < cx0 or iy < cy0 or ix > cx1 or iy > cy1:
            return None
        return label[iy - cy0][ix - cx0]

    # Чёрные контуры между плитами на листе корпусом не считаются (они тёмные), но
    # на карте плит каждый пиксель корпуса должен принадлежать плите: дотягиваем
    # оставшееся ростом **в пространстве спрайта** от ближайшего размеченного
    # пикселя, не дальше SPRITE_FILL пикселей. Так контур достаётся той плите, к
    # которой он ближе, — это геометрия, а не догадка по цвету.
    sprite_zone = [[None] * w for _ in range(h)]
    grown_at = [[False] * w for _ in range(h)]
    grow = collections.deque()
    for y in range(h):
        for x in range(w):
            if not bare_solid(x, y):
                continue
            z = label_at(x, y)
            if z is not None:
                sprite_zone[y][x] = z
                grow.append((x, y, 0))
    grew = 0
    grow_far = 0
    while grow:
        x, y, d = grow.popleft()
        if d >= SPRITE_FILL:
            continue
        for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1)):
            nx, ny = x + dx, y + dy
            if nx < 0 or ny < 0 or nx >= w or ny >= h:
                continue
            if sprite_zone[ny][nx] is not None or not bare_solid(nx, ny):
                continue
            sprite_zone[ny][nx] = sprite_zone[y][x]
            grown_at[ny][nx] = True
            grow_far = max(grow_far, d + 1)
            grew += 1
            grow.append((nx, ny, d + 1))

    # Плита — это участок корпуса, ограниченный чёрными контурами листа, а не вся
    # зона: зона задаёт только толщину. Поэтому сначала нарезаем связные области
    # **прямо прочитанных** пикселей одной зоны (контуры их и разделяют), а потом
    # дотягиваем до них контуры ростом. Мелкие области (< MIN_PLATE) в плиты не
    # идут: это заклёпки и блики, а не броня.
    plate_id = [[0] * w for _ in range(h)]
    direct = [[sprite_zone[y][x] if not grown_at[y][x] else None
               for x in range(w)] for y in range(h)]
    plates = []
    for y0 in range(h):
        for x0 in range(w):
            z = direct[y0][x0]
            if z is None or plate_id[y0][x0]:
                continue
            stack = [(x0, y0)]
            plate_id[y0][x0] = -1
            cells = []
            while stack:
                x, y = stack.pop()
                cells.append((x, y))
                for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1)):
                    nx, ny = x + dx, y + dy
                    if nx < 0 or ny < 0 or nx >= w or ny >= h:
                        continue
                    if plate_id[ny][nx] == 0 and direct[ny][nx] == z:
                        plate_id[ny][nx] = -1
                        stack.append((nx, ny))
            if len(cells) < MIN_PLATE:
                for x, y in cells:
                    plate_id[y][x] = -2      # мелкое: зона есть, плиты нет
                continue
            nid = len(plates) + 1
            for x, y in cells:
                plate_id[y][x] = nid
            xs = [c[0] for c in cells]
            ys = [c[1] for c in cells]
            plates.append((nid, z, len(cells), min(xs), min(ys), max(xs), max(ys)))

    # Дотягиваем контуры до ближайшей плиты — рост внутри корпуса.
    grow2 = collections.deque()
    for y in range(h):
        for x in range(w):
            if plate_id[y][x] > 0:
                grow2.append((x, y))
    while grow2:
        x, y = grow2.popleft()
        for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1)):
            nx, ny = x + dx, y + dy
            if nx < 0 or ny < 0 or nx >= w or ny >= h:
                continue
            if plate_id[ny][nx] != 0 or not bare_solid(nx, ny):
                continue
            plate_id[ny][nx] = plate_id[y][x]
            grow2.append((nx, ny))

    # Граф: две плиты соседние, если их пиксели касаются.
    edges = set()
    for y in range(h):
        for x in range(w):
            pa = plate_id[y][x]
            if pa <= 0:
                continue
            for dx, dy in ((1, 0), (0, 1)):
                nx, ny = x + dx, y + dy
                if nx >= w or ny >= h:
                    continue
                pb = plate_id[ny][nx]
                if pb > 0 and pb != pa:
                    edges.add((min(pa, pb), max(pa, pb)))
    by_zone = collections.Counter(p[1] for p in plates)
    print("плит: %d (мелких участков отброшено), связей в графе: %d"
          % (len(plates), len(edges)))
    print("   " + ", ".join("%s %d" % (k, v) for k, v in sorted(by_zone.items())))

    # Карта плит для движка: номер плиты в двух младших байтах, зона в третьем.
    zone_ix = {z[0]: i + 1 for i, z in enumerate(ZONES)}
    ids = bytearray(w * h * 4)
    for y in range(h):
        for x in range(w):
            n = plate_id[y][x]
            if n <= 0:
                continue
            d = (y * w + x) * 4
            ids[d] = n & 255
            ids[d + 1] = (n >> 8) & 255
            ids[d + 2] = zone_ix[sprite_zone[y][x]] if sprite_zone[y][x] else 0
            ids[d + 3] = 255

    out = bytearray(w * h * 4)
    counts = {z[0]: 0 for z in ZONES}
    hull_px = unmarked = 0
    for y in range(h):
        for x in range(w):
            # Только корпус: три орудия — это не броня, у них свои крепления, и
            # плит у них нет. Иначе рост в спрайте раздавал бы пушкам плиты
            # соседнего корпуса.
            if not bare_solid(x, y):
                continue
            hull_px += 1
            z = sprite_zone[y][x]
            if z is None:
                unmarked += 1
                continue
            counts[z] += 1
            col = next(q[5] for q in ZONES if q[0] == z)
            d = (y * w + x) * 4
            out[d], out[d + 1], out[d + 2], out[d + 3] = col[0], col[1], col[2], 255

    marked = hull_px - unmarked
    print("корпус: %d px, размечено %d (%.2f%%), вне плит %d (%.2f%%)"
          % (hull_px, marked, 100.0 * marked / max(1, hull_px), unmarked,
             100.0 * unmarked / max(1, hull_px)))
    print("из размеченных ростом в спрайте: %d (%.1f%%), дальше всего на %d px"
          % (grew, 100.0 * grew / max(1, marked), grow_far))
    for name, n in sorted(counts.items(), key=lambda kv: -kv[1]):
        th = next(z[3:5] for z in ZONES if z[0] == name)
        print("   %-12s %7d px   толщина %d-%d, ростом достроено %d"
              % (name, n, th[0], th[1], fill_by_zone[name]))

    doc = {
        "format": "hulkfall-plates/1",
        "source": "yard/FILIA-sheet.png, panel 2 (ARMOR LAYOUT, colour coded armor thickness)",
        "zones": [{"name": z[0], "thickness": [z[3], z[4]], "rgb": list(z[5])} for z in ZONES],
        "map": os.path.basename(PLATES_PNG),
        # Карта номеров плит: номер в двух младших байтах, номер зоны в третьем.
        # По ней движок и узнаёт, в какую плиту попал удар.
        "ids": os.path.basename(PLATES_IDS),
        "min_plate_px": MIN_PLATE,
        # core_px — площадь самой плиты без чёрных швов между плитами; в карте
        # номеров швы дотянуты к ближайшей плите, поэтому площади по карте больше.
        "plates": [{"id": pid, "zone": z, "core_px": n, "bbox": [x0, y0, x1, y1]}
                   for pid, z, n, x0, y0, x1, y1 in plates],
        "adjacency": sorted(edges),
        # Совмещение панели со спрайтом: x_спрайта = x_панели * kx + ox.
        "fit": {"kx": round(kx, 6), "ky": round(ky, 6), "ox": round(ox, 3),
                "oy": round(oy, 3), "iou": round(best_iou, 4),
                "mask": "hull", "start": fit_name},
        "coverage": {"hull_px": hull_px, "marked": marked,
                     "grown": grew, "grown_farthest_px": grow_far},
    }
    text = json.dumps(doc, ensure_ascii=False, indent=2) + "\n"

    if a.check:
        bad = 0
        if best_iou < 0.75:
            print("IoU ниже порога: %.4f" % best_iou)
            bad = 1
        if not os.path.exists(PLATES_PNG):
            print("нет %s" % os.path.relpath(PLATES_PNG, ROOT))
            return 1
        pw, ph, have = P.read_png(PLATES_PNG)
        if (pw, ph) != (w, h) or bytes(have) != bytes(out):
            print("карта плит на диске разошлась с листом: %dx%d против %dx%d"
                  % (pw, ph, w, h))
            return 1
        iw, ih, ihave = P.read_png(PLATES_IDS)
        if (iw, ih) != (w, h) or bytes(ihave) != bytes(ids):
            print("карта номеров плит на диске разошлась с листом: %dx%d против %dx%d"
                  % (iw, ih, w, h))
            return 1
        with open(PLATES_JSON, encoding="utf-8") as fh:
            if fh.read() != text:
                print("%s разошёлся с листом" % os.path.relpath(PLATES_JSON, ROOT))
                return 1
        print("плиты сходятся с листом: IoU %.4f, %d плит, карты и %s совпадают"
              % (best_iou, len(plates), os.path.relpath(PLATES_JSON, ROOT)))
        return bad

    P.write_png(PLATES_PNG, w, h, out)
    P.write_png(PLATES_IDS, w, h, ids)
    with open(PLATES_JSON, "w", encoding="utf-8") as fh:
        fh.write(text)
    print("записаны %s, %s и %s"
          % (os.path.relpath(PLATES_PNG, ROOT), os.path.relpath(PLATES_IDS, ROOT),
             os.path.relpath(PLATES_JSON, ROOT)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
