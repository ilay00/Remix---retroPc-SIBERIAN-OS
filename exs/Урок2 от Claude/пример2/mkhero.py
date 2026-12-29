#!/usr/bin/env python3
"""mkhero.py - рисует ПРИМЕР листа кадров героя и шипов для урока 2: HEROSH.png (5 кадров по 16 x 24 точки в ряд, палитра C64, прозрачный фон).

Кадры: 0 стоит, 1 шаг A, 2 шаг B, 3 прыжок, 4 шипы (16 x 24, шипы внизу).
Дальше:   python3 png2spr.py HEROSH.png HERO2 --cell 16x24 --header --preview hero2_prev.png
Нужны Python 3.8+ и pillow (pip install pillow); рядом должен лежать png2tiles.py (там палитра).
Свои рисунки кладёшь в такой же лист (кадры одного размера подряд слева направо) и гонишь через тот же png2spr.py.
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
try:
    from PIL import Image, ImageDraw
except ImportError:
    sys.exit("Нужна библиотека:  pip install pillow")
from png2tiles import PALETTE   # noqa: E402

C = lambda i: PALETTE[i] + (255,)
FW, FH = 16, 24


def hero(d, ox, leg, arms_up=False):
    def R(x0, y0, x1, y1, col): d.rectangle([ox + x0, y0, ox + x1, y1], fill=C(col))
    R(7, 0, 8, 0, 2)                                   # перо шлема
    R(4, 1, 11, 4, 12); R(3, 5, 11, 5, 12)             # шлем
    R(5, 5, 10, 8, 10); R(8, 6, 9, 6, 11)              # лицо и глаз (смотрит вправо)
    R(4, 9, 11, 15, 6); R(4, 14, 11, 14, 7)            # туловище и пояс
    if arms_up:
        R(2, 5, 3, 10, 10); R(12, 5, 13, 10, 10)       # руки вверх
    else:
        R(2, 10, 3, 15, 10); R(12, 10, 13, 15, 10)     # руки вдоль тела
    if leg == "stand":
        R(5, 16, 7, 21, 9); R(8, 16, 10, 21, 9); R(4, 22, 7, 23, 11); R(8, 22, 11, 23, 11)
    elif leg == "A":                                    # ноги врозь
        R(3, 16, 5, 21, 9); R(2, 22, 5, 23, 11); R(10, 16, 12, 21, 9); R(10, 22, 13, 23, 11)
    elif leg == "B":                                    # правая нога поднята
        R(5, 16, 7, 21, 9); R(4, 22, 7, 23, 11); R(9, 16, 11, 19, 9); R(9, 20, 12, 21, 11)
    elif leg == "jump":                                 # ноги согнуты
        R(4, 16, 7, 19, 9); R(3, 20, 6, 21, 11); R(9, 16, 12, 19, 9); R(10, 20, 13, 21, 11)


def spikes(d, ox):
    for i in (0, 5, 10):
        d.polygon([(ox + i, 23), (ox + i + 5, 23), (ox + i + 2.5, 12)], fill=C(15))
        d.polygon([(ox + i + 2.5, 12), (ox + i + 5, 23), (ox + i + 3.4, 23)], fill=C(12))
    d.rectangle([ox, 22, ox + 15, 23], fill=C(11))


def main():
    out = sys.argv[1] if len(sys.argv) > 1 else "HEROSH.png"
    im = Image.new("RGBA", (FW * 5, FH), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    hero(d, 0, "stand"); hero(d, 16, "A"); hero(d, 32, "B"); hero(d, 48, "jump", True); spikes(d, 64)
    im.save(out)
    print("%s: 5 кадров по %d x %d (стоит, шаг A, шаг B, прыжок, шипы)" % (out, FW, FH))


if __name__ == "__main__":
    main()
