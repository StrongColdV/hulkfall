#!/usr/bin/env python3
"""Подогнать арт орудий Филии под палитру корпуса и под его размер.

Орудия вырезаны с отдельного листа автора, а корпус — из рендера корабля. Это два
освещения, и разница видна: измерено, у гнёзд средний цвет патча (68, 59, 52), а
той же пушки на рисунке автора — (104, 93, 82). Тридцать с лишним единиц по
каждому каналу: гнездо выглядит чёрным пятном на светлом корпусе.

Что здесь делается, по шагам и в этом порядке:

1. **Масштаб.** Патч масштабируется вокруг своей точки вращения. Коэффициенты — в
   таблице `SCALE` ниже, и это единственное число в файле, которое выбрано
   глазом: у гнёзд 0.90 («чуть уменьшить задние орудия»), у башни 1.00.

2. **Палитра.** По каждому каналу строятся процентили патча и **рисунка автора в
   тех же самых точках**, и цвет пересчитывается кусочно-линейной кривой по узлам
   5/25/50/75/95:

       delta_q = hull_q - patch_q,  обрезанное до [-80, +25]
       out     = in + delta(in)

   То есть совмещается не «оттенок», а вся кривая тона: тёмные места остаются
   тёмными, тело пушки приходит к телу пушки, светлое — к светлому.

   **Обрезка несимметрична, и это измерение, а не осторожность.** Эталон — тот же
   предмет, но нарисованный иначе и стоящий на пару пикселей в другом месте,
   поэтому его верхние проценты засорены светлой обшивкой вокруг пушки: у гнезда
   90-я процентиль 171 против 113 у патча, у башни наоборот — 164 против 211.
   Отсюда правило: **верить эталону, когда он говорит «темнее», и не верить, когда
   «светлее»**. Осветление ограничено двадцатью пятью единицами — тем самым
   сдвигом, который дала десятая процентиль (30 против 6 у гнёзд), — а затемнение
   до восьмидесяти: у башни 90-я процентиль и правда на 47 ниже, и это её тело, а
   не кромка.

   Две первые версии этой подгонки, и обе отброшены измерением: **среднее с
   сигмой** пересветило гнёзда до белого пятна (среднее 139 при медиане рисунка
   81), **одна медиана** промахнулась в другую сторону (медиана эталона 172 из-за
   той же кромки). Силуэт для замера берётся **одобренный**
   (`yard/FILIA-*-raw.png`), а не масштабированный: палитра — свойство рисунка,
   размер — отдельное дело.

Альфа не пересчитывается: она и есть форма, и трогать её палитре незачем.

Исходники — `yard/FILIA-*-raw.png`, одобренная резка. Инструмент всегда читает их,
поэтому его можно гонять сколько угодно: повторный прогон даёт тот же файл. Это не
педантизм — инструмент, который подгоняет уже подогнанное, съезжает на каждом
запуске, и на этом уже была потеряна кромка патчей.

    python3 tools/filia-tune.py
    python3 tools/filia-tune.py --check     # измерить и ничего не писать
"""
import argparse
import importlib.util
import json
import math
import os
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SHIP = os.path.join(ROOT, "assets", "ships", "player")
HULL = os.path.join(SHIP, "FILIA.png")
SIDECAR = os.path.join(SHIP, "FILIA.json")

# Масштаб вокруг точки вращения. Выбрано глазом владельцем: «чуть уменьши задние
# орудия». Меняется здесь и только здесь.
SCALE = {"_FILIA-turret.png": 1.00, "_FILIA-nest-port.png": 0.90, "_FILIA-nest-starboard.png": 0.90}

ALPHA = 32


def parts():
    spec = importlib.util.spec_from_file_location("hf_parts", os.path.join(ROOT, "tools", "hf-parts.py"))
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def scaled(px, w, h, pivot, k):
    """Патч, уменьшенный вокруг точки вращения, билинейно, с альфой."""
    if k == 1.0:
        return bytearray(px)
    out = bytearray(w * h * 4)
    px0, py0 = pivot
    for y in range(h):
        for x in range(w):
            sx = px0 + (x - px0) / k
            sy = py0 + (y - py0) / k
            if sx < 0 or sy < 0 or sx >= w - 1 or sy >= h - 1:
                continue
            ix, iy = int(sx), int(sy)
            fx, fy = sx - ix, sy - iy
            acc = [0.0, 0.0, 0.0, 0.0]
            for dy in (0, 1):
                for dx in (0, 1):
                    q = ((iy + dy) * w + (ix + dx)) * 4
                    wgt = (fx if dx else 1.0 - fx) * (fy if dy else 1.0 - fy)
                    for i in range(4):
                        acc[i] += px[q + i] * wgt
            d = (y * w + x) * 4
            for i in range(4):
                out[d + i] = max(0, min(255, int(acc[i] + 0.5)))
    return out


def stats(px, idx):
    """Десятая процентиль по каналам — тёмный массив, то есть тело пушки."""
    if not idx:
        return [0.0] * 3, [0.0] * 3
    out = []
    for i in range(3):
        vals = sorted(px[q * 4 + i] for q in idx)
        out.append(float(vals[max(0, int(len(vals) * 0.10) - 1)]))
    return out, [0.0] * 3


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--check", action="store_true", help="измерить и ничего не писать")
    a = ap.parse_args()
    P = parts()

    w, h, hull = P.read_png(HULL)
    with open(SIDECAR, encoding="utf-8") as fh:
        sidecar = json.load(fh)
    guns = [g for g in sidecar["mounts"] if g.get("type") == "gun" and g.get("art")]

    for g in guns:
        name = g["art"]
        raw_path = os.path.join(ROOT, "yard", name.replace("_FILIA-", "FILIA-").replace(".png", "-raw.png"))
        if not os.path.exists(raw_path):
            print("нет исходника %s" % os.path.relpath(raw_path, ROOT))
            return 1
        _, _, raw = P.read_png(raw_path)
        # Точка вращения — от рамки **исходника**, а не из бокового файла: боковой
        # файл переписывает этот же инструмент, и чтение из него делало прогон
        # неидемпотентным (второй прогон давал другие числа: 139 против 137).
        rx0, ry0, rx1, ry1 = w, h, -1, -1
        for q in range(w * h):
            if raw[q * 4 + 3] >= ALPHA:
                x, y = q % w, q // w
                rx0, ry0 = min(rx0, x), min(ry0, y)
                rx1, ry1 = max(rx1, x), max(ry1, y)
        if rx1 < 0:
            print("пустой исходник %s" % os.path.relpath(raw_path, ROOT))
            return 1
        # Центр масштабирования — **на канве**, то есть сама объявленная позиция
        # крепления. Локальная точка вращения здесь не годится: патч лежит на
        # канве 384x832, и масштаб вокруг локальной координаты (33, 66) уводит
        # форму к этому углу — измерено, гнездо уезжало на 44 пикселя вверх и
        # пивот оказывался за пределами патча.
        k = SCALE.get(name, 1.0)
        patch = scaled(raw, w, h, (g["x"], g["y"]), k)

        # Палитра мерится по одобренному силуэту, а не по масштабированному:
        # масштаб — отдельное дело, и мерить цвет по уменьшенной копии значит
        # мерить его по другой выборке пикселей.
        idx = [q for q in range(w * h) if raw[q * 4 + 3] >= ALPHA and hull[q * 4 + 3] >= ALPHA]
        knots = (0.05, 0.25, 0.50, 0.75, 0.95)
        lut = []
        for i in range(3):
            pv = sorted(raw[q * 4 + i] for q in idx)
            hv = sorted(hull[q * 4 + i] for q in idx)
            f = lambda a, t: float(a[min(len(a) - 1, int(len(a) * t))]) if a else 0.0
            xs = [f(pv, t) for t in knots]
            ys = [min(255.0, max(0.0, xs[j] + max(-80.0, min(25.0, f(hv, t) - xs[j])))) for j, t in enumerate(knots)]
            lut.append((xs, ys))

        def curve(i, v):
            xs, ys = lut[i]
            if v <= xs[0]:
                return ys[0]
            for j in range(1, len(xs)):
                if v <= xs[j]:
                    span = xs[j] - xs[j - 1]
                    t = 0.0 if span <= 0.0 else (v - xs[j - 1]) / span
                    return ys[j - 1] + (ys[j] - ys[j - 1]) * t
            return ys[-1]

        before = stats(raw, idx)
        for q in idx:
            for i in range(3):
                patch[q * 4 + i] = max(0, min(255, int(curve(i, raw[q * 4 + i]) + 0.5)))
        after = stats(patch, idx)
        print("%-26s k=%.2f  медиана %s -> %s   (рисунок автора %s)  сдвиги по узлам %s"
              % (name, k, [int(x) for x in before[0]], [int(x) for x in after[0]], [int(x) for x in stats(hull, idx)[0]],
                 [[int(y - x) for x, y in zip(lut[i][0], lut[i][1])] for i in range(3)][0]))

        if a.check:
            continue
        P.write_png(os.path.join(SHIP, name), w, h, patch)
        # Прямоугольник и вылет стволов объявляются заново — **по записанному**
        # патчу, а не по исходному: масштаб их меняет, и объявить одно, а
        # нарисовать другое — это ровно тот расход бокового файла с артом, из-за
        # которого тест `every patch is the rectangle its sidecar declares` и
        # существует. Первая версия так и сделала: считала vis по сырому силуэту.
        out = [q for q in range(w * h) if patch[q * 4 + 3] >= ALPHA]
        xs = [q % w for q in out]
        ys = [q // w for q in out]
        g["vis"] = {"x": min(xs), "y": min(ys), "w": max(xs) - min(xs) + 1, "h": max(ys) - min(ys) + 1}
        b = float(g.get("bearing", 0.0))
        dx, dy = math.sin(b), -math.cos(b)
        px0, py0 = g["x"] - g["vis"]["x"], g["y"] - g["vis"]["y"]
        reach = 0.0
        for q in out:
            x, y = q % w - g["vis"]["x"], q // w - g["vis"]["y"]
            reach = max(reach, (x - px0) * dx + (y - py0) * dy)
        g["reach"] = round(reach, 2)
        # И сам коэффициент: без него нельзя отличить «уменьшено намеренно» от
        # «вырезано криво», а это ровно тот вопрос, который возникает первым.
        g["art_scale"] = k

    if not a.check:
        # И голая версия — из тех же патчей: пара «с орудиями / без орудий» должна
        # оставаться согласованной, а масштаб её меняет. Проверка
        # `the bare export is the ship minus her three guns` это и держит.
        bare = bytearray(hull)
        for g in guns:
            _, _, p = P.read_png(os.path.join(SHIP, g["art"]))
            for q in range(w * h):
                if p[q * 4 + 3] >= ALPHA:
                    bare[q * 4:q * 4 + 4] = b"\0\0\0\0"
        P.write_png(os.path.join(ROOT, "yard", "FILIA-bare.png"), w, h, bare)
        with open(SIDECAR, "w", encoding="utf-8") as fh:
            json.dump(sidecar, fh, ensure_ascii=False, indent=2)
            fh.write("\n")
        print("патчи, голая версия и боковой файл перезаписаны")
    return 0


if __name__ == "__main__":
    sys.exit(main())
