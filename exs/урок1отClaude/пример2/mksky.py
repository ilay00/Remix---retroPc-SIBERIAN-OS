#!/usr/bin/env python3
"""mksky.py - звёздное небо (и луна) -> PNG -> готовые тайлы фона TL8/MP8 одной командой.

Нужны Python 3.8+ и   pip install pillow numpy      (рядом должен лежать png2bg.py)

Зачем: случайные звёзды-точки дают почти столько тайлов, сколько звёзд (каждая звезда в клетке сама по себе уникальна).
mksky берёт звёзды из небольшого НАБОРА вариантов (положение точки в клетке x цвет): тайлов будет столько, сколько вариантов + луна (9), как бы много звёзд ни было.

Примеры
  Небо для слоя параллакса 1/4 при уровне 1024 точки (504 x 80 точек = 63 x 10 клеток), луна в клетке (столбец 29, строка 3):
      python3 mksky.py SKY --width 504 --height 80 --moon 29,3
  Неподвижное небо на весь экран (304 x 240), 12 вариантов звёзд, редкие звёзды:
      python3 mksky.py SKY --width 304 --height 240 --density 0.06 --variants 12
  Своя луна из PNG 24x24 (прозрачный фон):   python3 mksky.py SKY --width 504 --height 80 --moon 29,3 --moon-png moon24.png
  Только PNG, без конвертации (дорисовать что-то в редакторе):   python3 mksky.py SKY --png-only

Что получается:  NAME.png (холст с прозрачным фоном), NAME.TL8 + NAME.MP8 (через png2bg.py, --dither none), NAME_prev.png (как на экране, x2).
Ключи
  --width W --height H     размер холста в точках, кратно 8 (по умолчанию 504 x 80)
  --density D              доля клеток со звездой, 0..1 (по умолчанию 0.10)
  --variants N             сколько разных тайлов-звёзд (по умолчанию 12; каждая звезда = точка в одном из 8x8 положений, цвет белый/серый/голубой)
  --moon COL,ROW           луна 24x24 (3x3 клетки) с левым верхним углом в клетке (COL, ROW): ровно 9 тайлов, звёзд вокруг неё нет в этих клетках
  --moon-png FILE          своя луна вместо нарисованной (любой размер; будет вписана в 24x24 без сглаживания, прозрачное остаётся прозрачным)
  --seed S                 случайное зерно (то же число = то же небо)
  --first F                порядковый номер первого тайла (как у png2bg, чтобы небо, деревья и земля имели свои диапазоны)
"""
import argparse
import os
import random
import subprocess
import sys

try:
    from PIL import Image, ImageDraw
except ImportError:
    sys.exit("Нужны библиотеки:  pip install pillow numpy")

WHITE = (255, 255, 255, 255)
GREY = (187, 187, 187, 255)
CYAN = (170, 255, 238, 255)


def draw_moon(im, x, y):
    d = ImageDraw.Draw(im)
    d.ellipse([x, y, x + 23, y + 23], fill=(187, 187, 187, 255))
    for cx, cy, r in ((7, 8, 3), (15, 6, 2), (14, 15, 4), (6, 16, 2)):          # кратеры
        d.ellipse([x + cx - r, y + cy - r, x + cx + r, y + cy + r], fill=(119, 119, 119, 255))


def main():
    ap = argparse.ArgumentParser(description="звёздное небо и луна -> PNG и тайлы v8", formatter_class=argparse.RawDescriptionHelpFormatter, epilog=__doc__)
    ap.add_argument("name", help="имя результата, до 8 символов")
    ap.add_argument("--width", type=int, default=504)
    ap.add_argument("--height", type=int, default=80)
    ap.add_argument("--density", type=float, default=0.10)
    ap.add_argument("--variants", type=int, default=12)
    ap.add_argument("--moon")
    ap.add_argument("--moon-png", dest="moon_png")
    ap.add_argument("--seed", type=int, default=1)
    ap.add_argument("--first", type=int, default=1)
    ap.add_argument("--png-only", dest="png_only", action="store_true")
    ap.add_argument("--out-dir", default=".")
    a = ap.parse_args()
    if a.width % 8 or a.height % 8 or a.width < 8 or a.height < 8:
        sys.exit("Ошибка: ширина и высота кратны 8 (клетка 8x8)")
    if not 0 <= a.density <= 1 or a.variants < 1:
        sys.exit("Ошибка: --density 0..1, --variants >= 1")
    cols, rows = a.width // 8, a.height // 8
    rnd = random.Random(a.seed)

    moon_cells = set()
    mc = mr = None
    if a.moon:
        try:
            mc, mr = [int(v) for v in a.moon.split(",")]
        except ValueError:
            sys.exit("Ошибка: --moon COL,ROW, например --moon 29,3")
        if mc < 0 or mr < 0 or mc + 3 > cols or mr + 3 > rows:
            sys.exit("Ошибка: луна 3x3 клетки не помещается: холст %d x %d клеток" % (cols, rows))
        moon_cells = {(mc + i, mr + j) for i in range(3) for j in range(3)}

    variants = []
    for _ in range(a.variants):
        variants.append((rnd.randrange(8), rnd.randrange(8), rnd.choice((WHITE, WHITE, GREY, CYAN))))   # белых больше
    im = Image.new("RGBA", (a.width, a.height), (0, 0, 0, 0))
    n_stars = 0
    for cy in range(rows):
        for cx in range(cols):
            if (cx, cy) in moon_cells or rnd.random() >= a.density:
                continue
            px, py, col = rnd.choice(variants)
            im.putpixel((cx * 8 + px, cy * 8 + py), col)
            n_stars += 1
    if a.moon:
        if a.moon_png:
            mi = Image.open(a.moon_png).convert("RGBA")
            mi.thumbnail((24, 24), Image.NEAREST)
            im.alpha_composite(mi, (mc * 8 + (24 - mi.width) // 2, mr * 8 + (24 - mi.height) // 2))
        else:
            draw_moon(im, mc * 8, mr * 8)

    os.makedirs(a.out_dir, exist_ok=True)
    png = os.path.join(a.out_dir, a.name + ".png")
    im.save(png)
    print("%s: %d x %d точек (%d x %d клеток), звёзд %d, вариантов %d%s" % (png, a.width, a.height, cols, rows, n_stars, a.variants, ", луна в клетке %d,%d" % (mc, mr) if a.moon else ""))
    if a.png_only:
        return
    conv = os.path.join(os.path.dirname(os.path.abspath(__file__)), "png2bg.py")
    if not os.path.exists(conv):
        sys.exit("Нет png2bg.py рядом со скриптом")
    r = subprocess.run([sys.executable, conv, png, a.name, "--dither", "none", "--first", str(a.first), "--out-dir", a.out_dir,
                        "--preview", os.path.join(a.out_dir, a.name + "_prev.png")])
    sys.exit(r.returncode)


if __name__ == "__main__":
    main()
