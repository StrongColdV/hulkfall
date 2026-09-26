#!/usr/bin/env python3
"""Посадить нарисованные орудия Филии на канву её корпуса.

Автор нарисовал три орудия отдельно — две кормовые турели и главную башню — и
сохранил их одним листом. Здесь они вырезаются, масштабируются к канве корпуса и
кладутся на неё каждый вокруг своей точки вращения.

Откуда берутся числа, и почему именно они:

* **Масштаб** — 0.2972, и он измерен, а не выбран. Центры стволов башни стоят на
  листе в 180 точках друг от друга, а на канве корпуса — в 53.5: их отношение и
  есть масштаб. Оно же подтверждается шириной башни: 583 × 0.2972 = 173 против
  175 у прежнего слоя.
* **Точка вращения** каждой детали — центр её основания. У башни это центр
  восьмиугольного кожуха (самая широкая строка листа), у гнезда — центр его
  круглого основания. Крепление садится в эту точку, и загрузчик выводит точку
  вращения патча из неё и из прямоугольника патча, так что второго числа не
  нужно.
* **Позиции креплений** берутся из бокового файла, а не назначаются здесь: 192,360
  у башни и 82,573 / 302,573 у гнёзд. Это координаты автора.

Фон листа — не альфа, а **нарисованная шахматка** (PNG без альфа-канала), и
убирается он заливкой от краёв, а не по цвету: светлые панели самой пушки иначе
превратились бы в дырки. Заливка соединяет только то, что связано с рамкой.

    python3 tools/filia-mounts.py ~/Downloads/Орудия.Филия.png
"""
import argparse
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import importlib.util


def _parts():
    spec = importlib.util.spec_from_file_location(
        "hf_parts", os.path.join(os.path.dirname(os.path.abspath(__file__)), "hf-parts.py"))
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


# Масштаб листа к канве корпуса, измеренный по стволам башни: 53.5 / 180.
SCALE = 53.5 / 180.0


def background(width, height, px):
    """Что на листе фон: заливка от рамки по нейтральному светлому или чёрному.

    """
    # Только светлое и нейтральное, и **без** «или очень тёмное»: у орудий тёмная
    # обводка, и признак, считающий тёмное фоном, разрезает детали на кожух и
    # стволы — замерено, башня распалась на 513x406 и ещё несколько частей.
    # Рамка листа тоже светлая (253), так что одного признака хватает.
    def is_bg(q):
        r, g, b = px[q * 4], px[q * 4 + 1], px[q * 4 + 2]
        return abs(r - g) < 6 and abs(g - b) < 6 and r >= 196

    bg = bytearray(width * height)
    stack = []
    for x in range(width):
        for y in (0, height - 1):
            q = y * width + x
            if is_bg(q) and not bg[q]:
                bg[q] = 1
                stack.append(q)
    for y in range(height):
        for x in (0, width - 1):
            q = y * width + x
            if is_bg(q) and not bg[q]:
                bg[q] = 1
                stack.append(q)
    while stack:
        q = stack.pop()
        x, y = q % width, q // width
        for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1)):
            nx, ny = x + dx, y + dy
            if 0 <= nx < width and 0 <= ny < height:
                j = ny * width + nx
                if not bg[j] and is_bg(j):
                    bg[j] = 1
                    stack.append(j)
    return bg


def _mask_of(group, width, height):
    m = bytearray(width * height)
    for q in group:
        m[q] = 1
    return m


def box_of(mask, width, height, box=None):
    x0, y0, x1, y1 = width, height, -1, -1
    for y in range(height):
        for x in range(width):
            if mask[y * width + x] and (box is None or (box[0] <= x <= box[2] and box[1] <= y <= box[3])):
                x0, y0 = min(x0, x), min(y0, y)
                x1, y1 = max(x1, x), max(y1, y)
    return x0, y0, x1, y1


def base_centre(mask, width, height, box):
    """Центр основания детали: середина самой широкой строки её нижней половины."""
    x0, y0, x1, y1 = box
    best, at = -1, (x0, y0)
    for y in range(y0 + (y1 - y0) // 2, y1 + 1):
        xs = [x for x in range(x0, x1 + 1) if mask[y * width + x]]
        if xs and len(xs) > best:
            best = len(xs)
            at = ((min(xs) + max(xs)) / 2.0, y)
    return at


def downscale(px, width, height, box, scale, keep=None):
    """Область листа, уменьшенная усреднением по площадке.

    Усреднение, а не выборка: уменьшение здесь в 3.4 раза, и точечная выборка
    выбросила бы три пикселя из четырёх — по краях стволов и медных колец это
    ровно тот мусор, из-за которого потом режут башни криво.
    """
    x0, y0, x1, y1 = box
    ow = max(1, int(round((x1 - x0 + 1) * scale)))
    oh = max(1, int(round((y1 - y0 + 1) * scale)))
    out = bytearray(ow * oh * 4)
    for oy in range(oh):
        sy0 = y0 + int(oy / scale)
        sy1 = min(y1 + 1, y0 + int((oy + 1) / scale) + 1)
        for ox in range(ow):
            sx0 = x0 + int(ox / scale)
            sx1 = min(x1 + 1, x0 + int((ox + 1) / scale) + 1)
            n = ar = ag = ab = aa = 0
            for sy in range(sy0, sy1):
                for sx in range(sx0, sx1):
                    q = (sy * width + sx) * 4
                    # Только пиксели самой детали. Без этого в патч попадало всё
                    # не-фоновое внутри прямоугольника, включая пиксели шахматки,
                    # замкнутые кромкой орудия: замерено — 197 связных частей в
                    # патче башни, из них 196 мусорных по 10-16 точек цвета
                    # (209,208,214), и на кадре это белая крупа вокруг башни.
                    if keep is not None and not keep[sy * width + sx]:
                        continue
                    if keep is None and px[q + 3] < 32:
                        continue
                    ar += px[q]; ag += px[q + 1]; ab += px[q + 2]; aa += px[q + 3]
                    n += 1
            if n == 0:
                continue
            j = (oy * ow + ox) * 4
            out[j] = ar // n; out[j + 1] = ag // n; out[j + 2] = ab // n; out[j + 3] = aa // n
    return ow, oh, out


def place(canvas, cw, ch, ow, oh, patch, left, top):
    for y in range(oh):
        cy = top + y
        if not (0 <= cy < ch):
            continue
        for x in range(ow):
            cx = left + x
            if not (0 <= cx < cw):
                continue
            i = (y * ow + x) * 4
            if patch[i + 3] < 32:
                continue
            j = (cy * cw + cx) * 4
            canvas[j:j + 4] = patch[i:i + 4]


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("sheet", help="лист с орудиями (Орудия.Филия.png)")
    ap.add_argument("--out", default=None, help="куда писать (по умолчанию assets/ships/player)")
    args = ap.parse_args()

    parts = _parts()
    root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    out = args.out or os.path.join(root, "assets", "ships", "player")

    w, h, px = parts.read_png(args.sheet, source=True)
    print("лист: %dx%d" % (w, h))
    bg = background(w, h, px)
    art = bytearray(w * h * 4)
    for q in range(w * h):
        if not bg[q]:
            art[q * 4:q * 4 + 4] = px[q * 4:q * 4 + 4]
    mask = bytearray(1 if art[q * 4 + 3] >= 32 else 0 for q in range(w * h))

    # Три детали листа: две боковые и центральная. Ищем их как крупные связные
    # части, а не по координатам — лист может быть перерисован.
    comps = sorted(parts.components(mask, w, h), key=len, reverse=True)[:3]
    if len(comps) < 3:
        raise SystemExit("на листе меньше трёх деталей")
    pieces = []
    for c in comps:
        # Только самая крупная связная часть детали: вокруг орудий остаётся
        # антиалиасинговая пыль от того, что фон — нарисованная шахматка, и она
        # попадала в патч белыми точками. Замерено: их видно вокруг гнёзд.
        sub = parts.components(_mask_of(c, w, h), w, h)
        if len(sub) > 1:
            c = max(sub, key=len)
        cm = bytearray(w * h)
        for q in c:
            cm[q] = 1
        bx = box_of(cm, w, h)
        pieces.append({"mask": cm, "box": bx, "px": art, "cx": sum(q % w for q in c) / len(c)})
    # центр — башня, он и есть средняя по x
    pieces.sort(key=lambda p: p["cx"])

    hull_w, hull_h, _ = parts.read_png(os.path.join(out, "FILIA.png"))
    # крепления из бокового файла: башня и два гнезда
    import json
    side = json.load(open(os.path.join(out, "FILIA.json"), encoding="utf-8"))
    nests = [m for m in side["mounts"] if m["type"] == "gun" and not m.get("art")]
    turret = [m for m in side["mounts"] if m.get("art")]
    nests.sort(key=lambda m: m["x"])
    plan = []
    if len(nests) == 2:
        plan.append((pieces[0], nests[0], "_FILIA-nest-port.png"))
        plan.append((pieces[2], nests[1], "_FILIA-nest-starboard.png"))
    if turret:
        plan.append((pieces[1], turret[0], "_FILIA-turret.png"))
    if len(plan) != 3:
        raise SystemExit("в боковом файле не нашлось двух гнёзд и башни")

    # Первые два пункта плана — гнёзда, третий — башня: он собирается ниже, и
    # именно поэтому индексы гнёзд тут 0 и 1, а не 0 и 2. Перепутанный индекс
    # применял к башне смещение гнезда, и она уезжала на полкорпуса — замерено,
    # «_FILIA-turret.png на (159,294)» вместо (106,212).
    def offset_of(piece):
        bx = piece["box"]
        ccx, ccy = base_centre(piece["mask"], w, h, bx)
        return ccx - bx[0], ccy - bx[1]

    # Два гнезда — одно и то же орудие, отражённое, и стоять они должны на одной
    # высоте: их вертикальное смещение усредняется. Без этого левое садилось на
    # 26 точек листа выше правого.
    nest_y = None
    if len(plan) == 3:
        nest_y = (offset_of(plan[0][0])[1] + offset_of(plan[1][0])[1]) / 2.0

    for i, (piece, mount, name) in enumerate(plan):
        bx = piece["box"]
        offx, offy = offset_of(piece)
        if nest_y is not None and i < 2:
            offy = nest_y
        ow, oh, patch = downscale(piece["px"], w, h, bx, SCALE, keep=piece["mask"])
        # левый верх патча так, чтобы центр основания лёг на позицию крепления
        left = int(round(mount["x"] - offx * SCALE))
        top = int(round(mount["y"] - offy * SCALE))
        canvas = bytearray(hull_w * hull_h * 4)
        place(canvas, hull_w, hull_h, ow, oh, patch, left, top)
        parts.write_png(os.path.join(out, name), hull_w, hull_h, canvas)
        n = sum(1 for q in range(hull_w * hull_h) if canvas[q * 4 + 3] >= 32)
        print("  %-28s %3dx%-3d  на (%4d,%4d)  точка вращения патча (%d,%d)  %d точек"
              % (name, ow, oh, left, top, mount["x"] - left, mount["y"] - top, n))
    print("готово: три файла в %s" % out)
    print("башня ждёт среза направляющих, если они в листе есть")


if __name__ == "__main__":
    sys.exit(main())
