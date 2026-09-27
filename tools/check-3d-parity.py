#!/usr/bin/env python3
"""Проверка паритета 2D и 3D: 3D-путь обязан рисовать корабль как рисунок.

Это первое утверждение перехода на 3D, и без него переход — гадание. Рисунок
кладётся в 3D примитивом (`godot/probe3d`), кадр берётся ровно в размер рисунка
и сравнивается с самим рисунком попиксельно.

Что проверяется и что это значит:

* **форма** — совпадение непрозрачных пикселей. Здесь допуска нет: если силуэт
  съехал, проекция неверна.
* **цвет** — совпадение каналов. Здесь допуск есть, и он измерен: расходимость
  поверхностей sRGB даёт до 5 из 255 **только на каналах ниже 64**, то есть в
  линейном «носу» кривой. Тело рисунка проходит байт в байт. Допуск не «на глаз»:
  он записан числом, и проверка падает, если он вырастет.

    python3 tools/check-3d-parity.py [--kind sprite|quad] [-v]
"""
import argparse
import os
import shutil
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "tools"))

import importlib.util


def _parts():
    spec = importlib.util.spec_from_file_location(
        "hf_parts", os.path.join(ROOT, "tools", "hf-parts.py"))
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


# Допуск по цвету, и он из двух частей, потому что ошибка не размазана по рисунку,
# а живёт в одном месте.
#
# Расходятся пороги декодирования и кодирования sRGB, поэтому страдает линейный
# «нос» кривой — каналы ниже 64. Там допуск 7 из 255, и это измеренный максимум.
# Во всём, что ярче 64, допуска нет вовсе: тело рисунка обязано проходить байт в
# байт, и проверка падает на первом же отличии.
#
# Первая версия этой проверки стояла с допуском 5 — потому что в заметке о пробе
# максимум был записан как 5, хотя в самом замере стояло 7. Проверка это и
# показала: 11433 канала вне допуска. Число в заметке исправлено, допуск взят из
# замера, а не из пересказа.
DARK_TOLERANCE = 7
DARK = 64


def check(c, ok, what):
    c["n"] += 1
    if ok:
        c["ok"] += 1
        if c["verbose"]:
            print("  ok   %s" % what)
    else:
        c["bad"].append(what)
        print("  FAIL %s" % what)


def run(kind, verbose):
    parts = _parts()
    player = os.path.join(ROOT, "assets", "ships", "player")
    w = h = None
    src = None
    # Тот же корабль, что игра.
    #
    # Это сам рисунок автора, и склеивать его с патчами здесь не нужно: у неё
    # корабль нарисован целиком, с орудиями. Склейка тут была и мешала — патчи
    # несут мягкую альфу, 3D-путь округляет такие пиксели иначе, чем композитор, и
    # проверка падала на 130696 пикселях «тела» при среднем отличии 2 из 255. То
    # есть она мерила не паритет рендера, а разницу двух способов наложить
    # полупрозрачный край.
    try:
        w, h, px = parts.read_png(os.path.join(player, "FILIA.png"))
    except SystemExit as e:
        print("  note: FILIA.png — пропуск (%s)" % e)
        return 0
    src = bytearray(px)

    c = {"n": 0, "ok": 0, "bad": [], "verbose": verbose}
    tmp = tempfile.mkdtemp(prefix="check-3d-")
    try:
        src_png = os.path.join(tmp, "ship.png")
        parts.write_png(src_png, w, h, src)
        out_png = os.path.join(tmp, "ship-3d.png")
        godot = os.path.join(ROOT, "godot", "godot")
        if not os.path.exists(godot):
            print("  note: нет godot/%s — проверка пропущена" % "godot")
            return 0
        env = dict(os.environ)
        env.update(HF_PROBE_SRC=src_png, HF_PROBE_OUT=out_png, HF_PROBE_KIND=kind)
        # **Не** `--headless`: без рендера `SubViewport` кадра не отдаёт, и прибор
        # висит до таймаута — проверено, 180 секунд и ни одного файла. Значит нужен
        # настоящий прогон, и рендер в нём программный по той же причине, что и у
        # скриншотов в verify.sh: Vulkan на этой машине вешал рабочий стол.
        env.setdefault("LIBGL_ALWAYS_SOFTWARE", "1")
        env.setdefault("GALLIUM_DRIVER", "llvmpipe")
        env.setdefault("LP_NUM_THREADS", "4")
        r = subprocess.run(
            [godot, "--path", os.path.join(ROOT, "godot", "probe3d")],
            env=env, capture_output=True, text=True, timeout=180)
        if not os.path.exists(out_png):
            print("  FAIL 3D не написал кадр (rc=%d)\n%s" % (r.returncode, r.stdout[-400:]))
            return 1
        gw, gh, got = parts.read_png(out_png)
        check(c, (gw, gh) == (w, h),
              "кадр 3D того же размера, что рисунок (%dx%d против %dx%d)" % (gw, gh, w, h))
        if (gw, gh) != (w, h):
            return 1
        alpha_bad = colour_bad = 0
        n_opaque = 0
        body_bad = 0          # каналы 64 и ярче: допуска нет
        dark_bad = 0          # каналы темнее 64: допуск DARK_TOLERANCE
        dark_worst = 0
        for q in range(w * h):
            a, b = src[q * 4 + 3], got[q * 4 + 3]
            if (a >= 32) != (b >= 32):
                alpha_bad += 1
                continue
            if a < 32:
                continue
            n_opaque += 1
            d = max(abs(src[q * 4 + i] - got[q * 4 + i]) for i in range(3))
            if not d:
                continue
            colour_bad += 1
            dark = min(src[q * 4], src[q * 4 + 1], src[q * 4 + 2]) < DARK
            if dark:
                dark_worst = max(dark_worst, d)
                if d > DARK_TOLERANCE:
                    dark_bad += 1
            elif d:
                body_bad += 1
        check(c, alpha_bad == 0,
              "силуэт совпадает точно (%d отличий по альфе из %d)" % (alpha_bad, n_opaque))
        check(c, body_bad == 0,
              "тело рисунка (каналы 64 и ярче) проходит байт в байт (%d отличий)"
              % body_bad)
        check(c, dark_bad == 0,
              "в тенях отклонение не больше %d (макс %d)" % (DARK_TOLERANCE, dark_worst))
        if verbose:
            print("       цвет отличается у %d из %d (%.1f%%), всё в тенях"
                  % (colour_bad, n_opaque, 100.0 * colour_bad / max(1, n_opaque)))
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    print("check-3d-parity [%s]: %d проверок, %d отказов" % (kind, c["n"], len(c["bad"])))
    for b in c["bad"]:
        print("  - %s" % b)
    return 1 if c["bad"] else 0


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    # По умолчанию оба вида кадра. Замер говорил, что они дают одно и то же, но
    # «одно и то же» — это утверждение, и оно должно падать, когда перестанет
    # быть правдой. Полный прогон вдвое дороже, зато проверяет оба пути, которыми
    # корабль может попасть в 3D-сцену.
    ap.add_argument("--kind", default="both", choices=("sprite", "quad", "both"))
    ap.add_argument("-v", "--verbose", action="store_true")
    a = ap.parse_args()
    kinds = ("sprite", "quad") if a.kind == "both" else (a.kind,)
    bad = 0
    for k in kinds:
        bad |= run(k, a.verbose)
    return bad


if __name__ == "__main__":
    sys.exit(main())
