#!/usr/bin/env python3
"""Рисует пример уровня demo.png (800x240 = 100x30 клеток) палитрой платы. Нужен Pillow только для этого примера: pip install pillow
Дальше:  python3 ../tools/png2tiles.py demo.png DEMO --preview demo_preview.png"""
import math, random, sys
from PIL import Image
PAL = [(0, 0, 0), (255, 255, 255), (136, 0, 0), (170, 255, 238), (204, 68, 204), (0, 204, 85), (0, 0, 170), (238, 238, 119),
       (221, 136, 85), (102, 68, 0), (255, 119, 119), (51, 51, 51), (119, 119, 119), (170, 255, 102), (0, 136, 255), (187, 187, 187)]
W, H = 800, 240
g = [[0] * W for _ in range(H)]
rnd = random.Random(2026)

def px(x, y, c):
    if 0 <= x < W and 0 <= y < H: g[y][x] = c

def disc(cx, cy, rx, ry, c):
    for y in range(int(cy - ry), int(cy + ry) + 1):
        for x in range(int(cx - rx), int(cx + rx) + 1):
            if ((x - cx) / rx) ** 2 + ((y - cy) / ry) ** 2 <= 1: px(x, y, c)

def rect(x, y, w, h, c):
    for yy in range(y, y + h):
        for xx in range(x, x + w): px(xx, yy, c)

def brick(x0, y0):                      # кирпич 8x8 как в TILES
    pat = ["88898888", "88898888", "99999999", "88888988", "88888988", "99999999", "88898888", "99999999"]
    for y in range(8):
        for x in range(8): px(x0 + x, y0 + y, int(pat[y][x], 16))

# холмы (дальний план)
for cx, rx, ry in ((60, 70, 36), (230, 90, 46), (420, 60, 30), (610, 100, 50), (760, 55, 34)):
    disc(cx, 208, rx, ry, 13)
    disc(cx + 8, 208, rx - 14, ry - 10, 5)
# облака
for cx, cy in ((40, 30), (150, 56), (290, 24), (400, 70), (520, 36), (660, 60), (740, 20)):
    for dx, dy, r in ((0, 0, 11), (13, 3, 9), (-13, 4, 8), (24, 7, 6), (-22, 8, 6)):
        disc(cx + dx, cy + dy, r, r * 0.7, 1)
    rect(cx - 26, cy + 8, 56, 3, 15)
# земля: трава, земля с шумом
for x in range(W):
    px(x, 208, 13 if x % 2 == 0 else 5); px(x, 209, 5)
    for y in range(210, 240):
        px(x, y, 9 if rnd.random() > 0.08 else 8)
for x in range(W):
    px(x, 208, 13 if (x // 2) % 2 == 0 else 5)
# ямы с водой
for x0 in (296, 560):
    rect(x0, 208, 32, 32, 0)
    rect(x0, 224, 32, 16, 14)
    for x in range(x0, x0 + 32, 4): px(x, 224, 1)
# платформы из кирпича
for (bx, by, n) in ((96, 152, 4), (176, 128, 3), (352, 152, 5), (448, 120, 3), (504, 96, 3), (640, 144, 6), (232, 176, 2)):
    for i in range(n): brick(bx + i * 8, by)
# деревья
for tx in (24, 200, 330, 470, 700):
    rect(tx, 184, 6, 24, 9)
    disc(tx + 3, 176, 14, 14, 5); disc(tx - 2, 170, 8, 8, 13)
# монеты над платформами
COINS = ((96, 136), (104, 136), (176, 112), (184, 112), (352, 136), (360, 136), (368, 136), (448, 104), (504, 80), (640, 128), (648, 128))
for (cx, cy) in COINS:                      # монета ровно в одной клетке 8x8 (чтобы собиралась целиком)
    disc(cx + 3.5, cy + 3.5, 3, 4, 7); px(cx + 3, cy + 2, 8); px(cx + 3, cy + 3, 8)
# замок справа
for cx in (730, 746):
    rect(cx, 168, 16, 40, 12)
    for yy in range(168, 208, 8):
        for xx in range(cx, cx + 16, 8): rect(xx + 1, yy + 6, 6, 1, 11)
    for k in range(0, 16, 8): rect(cx + k, 160, 4, 8, 12)
rect(738, 184, 16, 24, 11)
disc(746, 184, 8, 8, 11)
img = Image.new("RGBA", (W, H))
img.putdata([(0, 0, 0, 0) if v == 0 else PAL[v] + (255,) for row in g for v in row])
out = sys.argv[1] if len(sys.argv) > 1 else "demo.png"
img.save(out)

# картинка свойств клеток (для png2tiles --attr): белый = твёрдое, красный = опасное (вода), жёлтый = монета, фиолетовый = старт
at = Image.new("RGBA", (W, H), (0, 0, 0, 0))
def cell(c, r, col):
    for y in range(8):
        for x in range(8): at.putpixel((c * 8 + x, r * 8 + y), col + (255,))
pits = [(296 // 8 + i) for i in range(4)] + [(560 // 8 + i) for i in range(4)]
for c in range(W // 8):
    if c in pits:
        cell(c, 28, PAL[2]); cell(c, 29, PAL[2])          # вода: возврат на старт
    else:
        for r in range(26, 30): cell(c, r, PAL[1])        # земля
for (bx, by, n) in ((96, 152, 4), (176, 128, 3), (352, 152, 5), (448, 120, 3), (504, 96, 3), (640, 144, 6), (232, 176, 2)):
    for i in range(n): cell(bx // 8 + i, by // 8, PAL[1])   # кирпичи
for (cx, cy) in COINS: cell(cx // 8, cy // 8, PAL[7])
cell(3, 25, PAL[4])                                         # старт: клетка у ног героя
at.save(out.replace(".png", "_attr.png"))
print(out, W, H, "и", out.replace(".png", "_attr.png"))
