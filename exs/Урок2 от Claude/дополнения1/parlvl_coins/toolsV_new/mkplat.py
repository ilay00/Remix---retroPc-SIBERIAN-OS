#!/usr/bin/env python3
"""mkplat.py - рисует демо-уровень для урока 2 (твёрдая земля, монетки): PLAT.png 1024x56 (128 x 7 клеток), прозрачный фон, цвета палитры C64,
и маску свойств PLAT_attr.png (красный = шипы, жёлтый = монетки; твёрдое png2bg берёт из --solid-nonblank).
В уровне: ровная земля, яма (клетки 30..33), шипы (40..41), парящая платформа (50..55), ступени вверх (60..64), стена (100..102), 20 монеток.
Потом:  python3 png2bg.py PLAT.png PLAT --first 301 --solid-nonblank --attr-png PLAT_attr.png
Запуск на плате:  PARLVL SKY/4 HILLS/2 PLAT @HERO2   (файлы SKY, HILLS, HERO2 - из samples)"""
import sys
from PIL import Image, ImageDraw

COINS = [(c, 4) for c in (12, 14, 16, 18)] + [(c, 0) for c in (20, 21, 22)] + [(c, 0) for c in (51, 52, 53, 54)] + [(63, 2), (64, 2)] \
    + [(c, 1) for c in (100, 101, 102)] + [(c, 4) for c in (120, 122, 124, 126)]          # (колонка, строка): всего 20
C = {"dirt": (102, 68, 0), "dirt2": (221, 136, 85), "grass": (170, 255, 102), "grass2": (0, 204, 85), "spike": (187, 187, 187), "spike2": (119, 119, 119)}
COLS, ROWS = 128, 7
GROUND_ROW = 5                      # верх обычной земли: строка 5 (2 клетки толщиной: трава + земля)


def cell(d, c, r, kind, top):
    x, y = c * 8, r * 8
    if kind == "dirt":
        d.rectangle([x, y, x + 7, y + 7], fill=C["dirt"])
        for (dx, dy) in ((1, 2), (5, 5), (3, 6), (6, 1)):
            d.point((x + dx, y + dy), fill=C["dirt2"])
    if top:                                          # трава сверху клетки
        d.rectangle([x, y, x + 7, y + 1], fill=C["grass"])
        d.rectangle([x, y + 2, x + 7, y + 2], fill=C["grass2"])


def main():
    out = sys.argv[1] if len(sys.argv) > 1 else "PLAT.png"
    im = Image.new("RGBA", (COLS * 8, ROWS * 8), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    solid = {}                                       # (c, r) -> True
    for c in range(COLS):
        if 30 <= c <= 33:                           # яма
            continue
        for r in range(GROUND_ROW, ROWS):
            solid[(c, r)] = True
    for c in range(50, 56):                         # парящая платформа (строка 1: под ней можно пройти, на неё можно запрыгнуть)
        solid[(c, 1)] = True
    for c in range(60, 65):                         # ступени: земля выше на 1, 2 клетки
        h = 1 if c < 62 else 2
        for k in range(1, h + 1):
            solid[(c, GROUND_ROW - k)] = True
    for c in range(100, 103):                       # стена высотой 3 клетки над землёй
        for r in range(GROUND_ROW - 3, GROUND_ROW):
            solid[(c, r)] = True
    for (c, r) in solid:
        cell(d, c, r, "dirt", (c, r - 1) not in solid)
    for c in (40, 41):                              # шипы: 4 зубца в клетке, сидят на земле (строка 4)
        x, y = c * 8, 4 * 8
        for t in range(2):
            tx = x + t * 4
            d.polygon([(tx, y + 7), (tx + 3, y + 7), (tx + 1, y + 1)], fill=C["spike"])
            d.line([(tx + 1, y + 1), (tx + 1, y + 7)], fill=C["spike2"])
    for (c, r) in COINS:                            # монетка: жёлтый кружок с оранжевой каймой
        x, y = c * 8, r * 8
        d.ellipse([x + 1, y + 1, x + 6, y + 6], fill=(238, 238, 119), outline=(221, 136, 85))
        d.point((x + 3, y + 2), fill=(255, 255, 255))
    im.save(out)
    mask = Image.new("RGBA", im.size, (0, 0, 0, 0))             # маска свойств: красный = опасная, жёлтый = монетка
    md = ImageDraw.Draw(mask)
    for c in (40, 41):
        md.rectangle([c * 8, 4 * 8, c * 8 + 7, 4 * 8 + 7], fill=(255, 0, 0, 255))
    for (c, r) in COINS:
        md.rectangle([c * 8, r * 8, c * 8 + 7, r * 8 + 7], fill=(255, 255, 0, 255))
    mask.save(out.replace(".png", "_attr.png"))
    print(out, im.size, "монеток", len(COINS))


main()
