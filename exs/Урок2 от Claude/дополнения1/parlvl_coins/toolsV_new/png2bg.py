#!/usr/bin/env python3
"""png2bg.py - картинка (PNG/JPG) -> фоновые тайлы и карта для Siberian OS v8 (до 1023 тайлов, карта из u16).

Нужны Python 3.8+ и две библиотеки:   pip install pillow numpy

Что получается
  NAME.TL8   набор тайлов 8x8, 16 цветов палитры C64, 32 байта на тайл
  NAME.MP8   карта: номер тайла в каждой клетке (u16, готовый к sg8_row16 / sg8_load_map)
  NAME.AT8   (только с --solid / --hazard / --solid-nonblank) свойства клеток: 0 воздух, 1 твёрдая, 2 опасная (шипы), 3 монетка (предмет); читает PARLVL для основного слоя
  PREVIEW    (с --preview a.png) как будет выглядеть на экране (на чёрном фоне, x2);  --tiles-png t.png - все тайлы одним листом

Примеры
  Ночной фон Helsing из скриншота, 304 точки в ширину, упорядоченный дизеринг (мало разных тайлов), посветлить тёмное:
      python3 png2bg.py night.png NIGHT --width 304 --dither bayer --gamma 1.6 --preview n.png
  Нарисованное в палитре C64 (без изменений цветов):
      python3 png2bg.py tomb.png TOMB --dither none
  Бюджет: не больше 200 разных тайлов (редкие сливаются с похожими, это потеря точности):
      python3 png2bg.py level.png LEVEL1 --width 1520 --merge 200
  Несколько картинок в одном уровне (небо, деревья, земля) - у каждой свой диапазон номеров тайлов:
      python3 png2bg.py sky.png SKY --first 1 ;  python3 png2bg.py trees.png TREES --first 101
  Потом:   python3 sibsend.py auto NIGHT.TL8 NIGHT.MP8 apps/bgview.bin        и на плате:   BGVIEW NIGHT

Твёрдость и опасность клеток (для основного слоя PARLVL, по клеткам карты, а не по номерам тайлов)
  --solid-nonblank          каждая клетка, где что-то нарисовано (не пустая), твёрдая: герой стоит на ней и не проходит сквозь
  --solid COL,ROW,W,H       твёрдый прямоугольник в клетках готовой карты (можно несколько раз; ROW считается сверху карты, 0 = верхняя строка)
  --hazard COL,ROW,W,H      опасные клетки (шипы): не твёрдые, но касание бьёт героя; сильнее --solid, если пересеклись (можно несколько раз)
  --coin COL,ROW,W,H        монетки (предметы): не твёрдые, герой подбирает касанием (клетка пустеет, счётчик COINS в шапке растёт); можно несколько раз
  --attr-png MASK.png       всё то же рисунком: картинка-маска ТОГО ЖЕ размера, что готовая карта (клетка 8x8 = 8 точек маски); цвет любой непрозрачной точки клетки:
                            красный (255,0,0) = опасная, синий (0,0,255) = твёрдая, жёлтый (255,255,0) = монетка; прозрачное и другие цвета не меняют клетку. Маска сильнее остальных ключей.
  Пример (земля с платформами, шипы в клетках 40..41 пятой строки):  python3 png2bg.py plat.png PLAT --first 301 --solid-nonblank --hazard 40,4,2,1
  Пример с маской (шипы и монетки нарисованы цветом в PLAT_attr.png):  python3 png2bg.py plat.png PLAT --first 301 --solid-nonblank --attr-png PLAT_attr.png
  Без AT8 PARLVL ставит героя на ровный пол (#N). Формат: "SAT8", u16 W, u16 H, затем W*H байт (по строкам), размеры такие же, как у MP8.

Размер картинки (выбери один способ; по умолчанию - как есть)
  --width W | --height H | --fit WxH | --scale S     масштаб с сохранением пропорций (--fit вписывает в рамку, пустого поля не добавляет).
                  Картинка дополняется до кратного 8 (справа и снизу прозрачным). Экран: 38x30 клеток = 304x240 точек.
  --resample lanczos|area|nearest                    как уменьшать (lanczos по умолчанию, nearest для пиксель-арта)

Цвета
  --palset 0|1|2   под какой набор цветов подбирать: 0 яркий, 1 C64 Pepto, 2 C64 Colodore (то, что переключает F8)
  --dither none|bayer|fs   none = ближайший цвет; bayer = упорядоченный 4x4, привязан к сетке тайлов: ровные места дают ОДИНАКОВЫЕ тайлы, их мало (лучший выбор
                  для фото и градиентов); fs = Floyd-Steinberg (красивее, но почти каждый тайл уникален)
  --dither-strength N   сила узора bayer (по умолчанию 40; меньше - чище, больше - заметнее узор)
  --lumw W         вес яркости при подборе цвета (1 = как есть). В палитре C64 нет тёмно-зелёного: при 1.0 тёмная зелень уходит в коричневый/серый, при 0.3 выцветает
                  до светло-зелёного. Хороший старт для травы и листвы: --lumw 0.7 --dither bayer --dither-strength 60
  --gamma G        посветлить (G>1) или затемнить (G<1) до подбора цветов: тёмные ночные сцены без этого уходят в чёрный (рекомендую 1.4-2.0)
  --levels LO,HI   растянуть яркость: LO станет чёрным, HI белым (0..255)
  --sat X, --contrast X, --hue D   насыщенность, контраст, сдвиг цвета по кругу в градусах (как в png2spr.py)
  --black bg|dark  bg (по умолчанию) = чёрный это цвет 0, фон экрана (на плате фон чёрный, F5 меняет его);  dark = чёрный рисуется тёмно-серым (11), цвет 0 только у прозрачного
  --key RRGGBB     этот цвет = пусто (цвет 0), можно несколько раз;   --alpha N  прозрачность ниже N (0..255, по умолчанию 128) = пусто
  --bgauto TOL     убрать однотонный фон по краям картинки (допуск TOL 0..255, обычно 30-60)

Вырезка
  --cut X,Y,W,H    взять из картинки только прямоугольник (точки, все четыре числа кратны 8; считается после масштабирования). Нужен, чтобы из высокого неба взять
                   только полосу с луной: --cut 0,96,432,136 (с 96-й точки сверху, 432 в ширину, 136 в высоту = 17 клеток).
                   Номера строк: точка Y = строка x 8. Вырезка делается до --canvas.

Холст и положение картинки
  --canvas WxH     положить картинку на холст большего размера в точках (кратно 8), пустое место = фон и тайлов не стоит.
                   Нужно, когда картинка ниже экрана: земля внизу, небо сверху. Экран без строки шапки (HUD): 304x232 (29 клеток), с шапкой в 1 строку
  --at COL,ROW     клетка холста, куда встаёт левый верхний угол картинки (столбец, строка; клетка 8x8)
  --valign top|middle|bottom, --halign left|center|right    вместо --at: прижать к краю или по центру (по умолчанию top, left)
  Пример (картинка 1520x104 внизу холста 1520x232 - высота игрового поля при шапке в 1 строку):  python3 png2bg.py level.png EXS --canvas 1520x232 --valign bottom

Бюджет тайлов
  --merge N        оставить не больше N разных тайлов: самые редкие заменяются самыми похожими (потеря точности). Без ключа предупреждает, если тайлов больше лимита.
  --first F        порядковый номер первого тайла этого файла (1..1020). Тайлы нумеруются по порядку, страницы по 255: номер n лежит на странице (n-1)//255, внутри неё номер (n-1)%255+1.
  Лимиты: сейчас программа TILES держит 224 тайла, движок v8 и BGVIEW - 1020 (4 страницы по 255).

Форматы (little-endian)
  TL8: "STL8", u16 NTILES, u16 FIRST (порядковый номер первого тайла), затем NTILES тайлов по 32 байта (8 строк по 4 байта, в байте две точки, старшая половина - левая;
       цвет 0 = фон). Тайл k из файла имеет порядковый номер FIRST+k.
  MP8: "SMP8", u16 W, u16 H (клетки), затем W*H слов u16: готовое значение клетки = страница*256 + номер на странице (0 = пусто).
       Эти значения идут прямо в sg8_row16 / sg8_col16 (они сами переключают страницы тайлов).
"""
import argparse
import os
import struct
import sys

try:
    import numpy as np
    from PIL import Image, ImageEnhance
except ImportError:
    sys.exit("Нужны библиотеки:  pip install pillow numpy")

PALETTE = [(0, 0, 0), (255, 255, 255), (136, 0, 0), (170, 255, 238), (204, 68, 204), (0, 204, 85), (0, 0, 170), (238, 238, 119),
           (221, 136, 85), (102, 68, 0), (255, 119, 119), (51, 51, 51), (119, 119, 119), (170, 255, 102), (0, 136, 255), (187, 187, 187)]
PEPTO = [(0, 0, 0), (255, 255, 255), (0x68, 0x37, 0x2B), (0x70, 0xA4, 0xB2), (0x6F, 0x3D, 0x86), (0x58, 0x8D, 0x43), (0x35, 0x28, 0x79), (0xB8, 0xC7, 0x6F),
         (0x6F, 0x4F, 0x25), (0x43, 0x39, 0x00), (0x9A, 0x67, 0x59), (0x44, 0x44, 0x44), (0x6C, 0x6C, 0x6C), (0x9A, 0xD2, 0x84), (0x6C, 0x5E, 0xB5), (0x95, 0x95, 0x95)]
COLODORE = [(0, 0, 0), (255, 255, 255), (0x81, 0x33, 0x38), (0x75, 0xCE, 0xC8), (0x8E, 0x3C, 0x97), (0x56, 0xAC, 0x4D), (0x2E, 0x2C, 0x9B), (0xED, 0xF1, 0x71),
            (0x8E, 0x50, 0x29), (0x55, 0x38, 0x00), (0xC4, 0x6C, 0x71), (0x4A, 0x4A, 0x4A), (0x7B, 0x7B, 0x7B), (0xA9, 0xFF, 0x9F), (0x70, 0x6D, 0xEB), (0xB2, 0xB2, 0xB2)]
PALSETS = [PALETTE, PEPTO, COLODORE]
BAYER4 = np.array([[0, 8, 2, 10], [12, 4, 14, 6], [3, 11, 1, 9], [15, 7, 13, 5]], dtype=np.float32)

MAX_TILES = 1020          # 4 страницы по 255 (номер 0 на странице не используется)


class Fail(Exception):
    pass


def gid_of(n):
    """порядковый номер тайла (1..1020) -> значение клетки: страница*256 + номер на странице"""
    return ((n - 1) // 255) * 256 + ((n - 1) % 255 + 1)


def parse_wh(s, what):
    try:
        a, b = s.lower().split("x")
        return int(a), int(b)
    except Exception:
        raise Fail("%s: ожидается WxH, например 304x240" % what)


# ------------------------------------------------------------------ подготовка картинки
def load(path):
    try:
        im = Image.open(path)
    except Exception as e:
        raise Fail("не открыть %s: %s" % (path, e))
    return im.convert("RGBA")


def resize(im, args):
    w, h = im.size
    nw, nh = w, h
    if args.width:
        nw = args.width; nh = max(1, round(h * args.width / w))
    elif args.height:
        nh = args.height; nw = max(1, round(w * args.height / h))
    elif args.fit:
        bw, bh = parse_wh(args.fit, "--fit")
        s = min(bw / w, bh / h)
        nw, nh = max(1, round(w * s)), max(1, round(h * s))
    elif args.scale:
        nw, nh = max(1, round(w * args.scale)), max(1, round(h * args.scale))
    if (nw, nh) != (w, h):
        mode = {"lanczos": Image.LANCZOS, "area": Image.BOX, "nearest": Image.NEAREST}[args.resample]
        # цвет считаем с премножением альфы, чтобы прозрачные края не темнили картинку
        arr = np.asarray(im).astype(np.float32)
        a = arr[:, :, 3:4] / 255.0
        pm = Image.fromarray(np.concatenate([arr[:, :, :3] * a, arr[:, :, 3:4]], axis=2).round().clip(0, 255).astype(np.uint8), "RGBA")
        pm = pm.resize((nw, nh), mode)
        p = np.asarray(pm).astype(np.float32)
        al = p[:, :, 3:4] / 255.0
        rgb = np.where(al > 0.004, p[:, :, :3] / np.maximum(al, 0.004), 0)
        im = Image.fromarray(np.concatenate([rgb, p[:, :, 3:4]], axis=2).round().clip(0, 255).astype(np.uint8), "RGBA")
    pw, ph = (nw + 7) // 8 * 8, (nh + 7) // 8 * 8
    if (pw, ph) != (nw, nh):
        canvas = Image.new("RGBA", (pw, ph), (0, 0, 0, 0))
        canvas.paste(im, (0, 0))
        im = canvas
    return im


def bg_auto(arr, tol):
    """однотонный фон: цвет по четырём углам, заливка от краёв"""
    h, w = arr.shape[:2]
    rgb = arr[:, :, :3].astype(np.int32)
    corners = [rgb[0, 0], rgb[0, w - 1], rgb[h - 1, 0], rgb[h - 1, w - 1]]
    ref = np.median(np.array(corners), axis=0)
    close = (np.abs(rgb - ref).max(axis=2) <= tol)
    seen = np.zeros((h, w), bool)
    stack = []
    for x in range(w):
        for y in (0, h - 1):
            if close[y, x] and not seen[y, x]:
                seen[y, x] = True; stack.append((y, x))
    for y in range(h):
        for x in (0, w - 1):
            if close[y, x] and not seen[y, x]:
                seen[y, x] = True; stack.append((y, x))
    while stack:
        y, x = stack.pop()
        for dy, dx in ((1, 0), (-1, 0), (0, 1), (0, -1)):
            yy, xx = y + dy, x + dx
            if 0 <= yy < h and 0 <= xx < w and close[yy, xx] and not seen[yy, xx]:
                seen[yy, xx] = True; stack.append((yy, xx))
    return seen


def adjust(arr, args):
    """цветовая коррекция до подбора палитры; arr float32 (H,W,3) 0..255"""
    if args.hue:
        im = Image.fromarray(arr.round().clip(0, 255).astype(np.uint8), "RGB").convert("HSV")
        hsv = np.asarray(im).astype(np.int32)
        hsv[:, :, 0] = (hsv[:, :, 0] + int(round(args.hue * 256 / 360))) % 256
        arr = np.asarray(Image.fromarray(hsv.astype(np.uint8), "HSV").convert("RGB")).astype(np.float32)
    if args.sat != 1.0 or args.contrast != 1.0:
        im = Image.fromarray(arr.round().clip(0, 255).astype(np.uint8), "RGB")
        if args.sat != 1.0:
            im = ImageEnhance.Color(im).enhance(args.sat)
        if args.contrast != 1.0:
            im = ImageEnhance.Contrast(im).enhance(args.contrast)
        arr = np.asarray(im).astype(np.float32)
    if args.levels:
        lo, hi = [float(v) for v in args.levels.split(",")]
        arr = (arr - lo) * 255.0 / max(1.0, hi - lo)
    if args.gamma != 1.0:
        arr = 255.0 * (np.clip(arr, 0, 255) / 255.0) ** (1.0 / args.gamma)
    return np.clip(arr, 0, 255)


LUMW = 1.0                  # вес яркости при подборе цвета (<1: цвет важнее яркости, тёмная зелень не становится серой)


def to_lab(a):
    """sRGB 0..255 (...,3) -> CIE Lab (приближённо, D65)"""
    c = np.clip(a, 0, 255).astype(np.float32) / 255.0
    c = np.where(c > 0.04045, ((c + 0.055) / 1.055) ** 2.4, c / 12.92)
    x = (c[..., 0] * 0.4124 + c[..., 1] * 0.3576 + c[..., 2] * 0.1805) / 0.95047
    y = c[..., 0] * 0.2126 + c[..., 1] * 0.7152 + c[..., 2] * 0.0722
    z = (c[..., 0] * 0.0193 + c[..., 1] * 0.1192 + c[..., 2] * 0.9505) / 1.08883
    f = lambda t: np.where(t > 0.008856, np.cbrt(t), 7.787 * t + 16.0 / 116.0)
    fx, fy, fz = f(x), f(y), f(z)
    return np.stack([116.0 * fy - 16.0, 500.0 * (fx - fy), 200.0 * (fy - fz)], axis=-1)


def dist_to(flat, p):
    """расстояния (N,K) от точек flat (N,3) до цветов p (K,3)"""
    if LUMW == 1.0:                                              # "redmean"
        rm = (flat[:, None, 0] + p[None, :, 0]) / 2.0
        d = flat[:, None, :] - p[None, :, :]
        return (2 + rm / 256.0) * d[:, :, 0] ** 2 + 4 * d[:, :, 1] ** 2 + (2 + (255 - rm) / 256.0) * d[:, :, 2] ** 2
    lf, lp = to_lab(flat), to_lab(p)
    d = lf[:, None, :] - lp[None, :, :]
    return (d[:, :, 0] * LUMW) ** 2 + d[:, :, 1] ** 2 + d[:, :, 2] ** 2


def nearest(arr, pal, cand):
    """arr (...,3) -> индексы ближайших цветов среди cand"""
    p = np.array([pal[i] for i in cand], dtype=np.float32)
    flat = arr.reshape(-1, 3)
    idx = np.array(cand, dtype=np.uint8)[dist_to(flat, p).argmin(axis=1)]
    return idx.reshape(arr.shape[:-1])


def quantize(arr, empty, pal, args):
    """arr float32 (H,W,3), empty bool (H,W) -> индексы 0..15 (H,W)"""
    cand = list(range(0, 16)) if args.black == "bg" else list(range(1, 16))
    h, w = arr.shape[:2]
    if args.dither == "none":
        idx = nearest(arr, pal, cand)
    elif args.dither == "bayer":
        thr = (BAYER4[np.arange(h) % 4][:, np.arange(w) % 4] / 16.0 - 0.5) * args.dither_strength
        idx = nearest(np.clip(arr + thr[:, :, None], 0, 255), pal, cand)
    else:                                                       # Floyd-Steinberg
        p = np.array([pal[i] for i in cand], dtype=np.float32)
        work = arr.copy()
        idx = np.zeros((h, w), np.uint8)
        for y in range(h):
            for x in range(w):
                c = np.clip(work[y, x], 0, 255)
                k = int(dist_to(c[None, :], p)[0].argmin())
                idx[y, x] = cand[k]
                if empty[y, x]:
                    continue
                e = c - p[k]
                if x + 1 < w: work[y, x + 1] += e * 7 / 16
                if y + 1 < h:
                    if x > 0: work[y + 1, x - 1] += e * 3 / 16
                    work[y + 1, x] += e * 5 / 16
                    if x + 1 < w: work[y + 1, x + 1] += e * 1 / 16
    idx[empty] = 0
    return idx


# ------------------------------------------------------------------ тайлы
def place(idx, args):
    """--canvas WxH: положить картинку на пустой холст (пустые клетки = фон, тайлов не стоят); где - см. --at / --valign / --halign"""
    if not args.canvas:
        if args.at or args.valign != "top" or args.halign != "left":
            raise Fail("--at / --valign / --halign работают вместе с --canvas WxH (размер всего холста в точках, например --canvas 304x240)")
        return idx
    cw, ch = parse_wh(args.canvas, "--canvas")
    if cw % 8 or ch % 8 or cw < 8 or ch < 8:
        raise Fail("--canvas: ширина и высота кратны 8 (клетка 8x8), например 304x240")
    h, w = idx.shape
    if w > cw or h > ch:
        raise Fail("картинка %dx%d не помещается в холст %dx%d (уменьши её: --width/--height/--fit или увеличь --canvas)" % (w, h, cw, ch))
    if args.at:
        try:
            col, row = [int(v) for v in args.at.split(",")]
        except ValueError:
            raise Fail("--at COL,ROW: номер столбца и строки в клетках, например --at 0,17")
        x, y = col * 8, row * 8
        if col < 0 or row < 0 or x + w > cw or y + h > ch:
            raise Fail("--at %d,%d: картинка (%dx%d клеток) не помещается в холст %dx%d клеток" % (col, row, w // 8, h // 8, cw // 8, ch // 8))
    else:
        x = {"left": 0, "center": ((cw - w) // 16) * 8, "right": cw - w}[args.halign]
        y = {"top": 0, "middle": ((ch - h) // 16) * 8, "bottom": ch - h}[args.valign]
    out = np.zeros((ch, cw), idx.dtype)
    out[y:y + h, x:x + w] = idx
    print("холст %dx%d клеток; картинка %dx%d клеток стоит в клетке (столбец %d, строка %d)" % (cw // 8, ch // 8, w // 8, h // 8, x // 8, y // 8))
    return out


def color_dist_table(pal):
    p = np.array(pal, dtype=np.float32)
    rm = (p[:, None, 0] + p[None, :, 0]) / 2.0
    d = p[:, None, :] - p[None, :, :]
    return (2 + rm / 256.0) * d[:, :, 0] ** 2 + 4 * d[:, :, 1] ** 2 + (2 + (255 - rm) / 256.0) * d[:, :, 2] ** 2


def split_tiles(idx):
    h, w = idx.shape
    rows, cols = h // 8, w // 8
    t = idx.reshape(rows, 8, cols, 8).transpose(0, 2, 1, 3).reshape(rows * cols, 64)
    return t, cols, rows


def merge_tiles(tiles, inv, counts, limit, dist16):
    """tiles (U,64) уникальные, inv (клетки -> номер уникального), counts (U); слить до limit штук"""
    alive = np.ones(len(tiles), bool)
    cnt = counts.astype(np.int64).copy()
    remap = np.arange(len(tiles))
    n_alive = len(tiles)
    order_rare = np.argsort(cnt, kind="stable")
    ptr = 0
    while n_alive > limit and ptr < len(order_rare):
        r = order_rare[ptr]; ptr += 1
        if not alive[r]:
            continue
        d = dist16[tiles[r][None, :], tiles].sum(axis=1)       # (U,) расстояние до остальных
        d[r] = np.inf
        d[~alive] = np.inf
        # не сливаем в тайлы, которые сами реже: берём ближайший из живых
        j = int(d.argmin())
        alive[r] = False
        remap[remap == r] = j
        cnt[j] += cnt[r]
        n_alive -= 1
    return remap[inv], alive


def pack_tile(t64):
    out = bytearray(32)
    for y in range(8):
        for x in range(4):
            out[y * 4 + x] = (int(t64[y * 8 + x * 2]) << 4) | int(t64[y * 8 + x * 2 + 1])
    return bytes(out)


def main():
    ap = argparse.ArgumentParser(description="картинка -> фоновые тайлы и карта v8 (TL8/MP8)", formatter_class=argparse.RawDescriptionHelpFormatter, epilog=__doc__)
    ap.add_argument("image")
    ap.add_argument("name", help="имя результата без расширения (на карте 8.3: до 8 символов)")
    g = ap.add_mutually_exclusive_group()
    g.add_argument("--width", type=int); g.add_argument("--height", type=int); g.add_argument("--fit"); g.add_argument("--scale", type=float)
    ap.add_argument("--resample", choices=["lanczos", "area", "nearest"], default="lanczos")
    ap.add_argument("--palset", type=int, choices=[0, 1, 2], default=0)
    ap.add_argument("--dither", choices=["none", "bayer", "fs"], default="none")
    ap.add_argument("--dither-strength", dest="dither_strength", type=float, default=40.0)
    ap.add_argument("--gamma", type=float, default=1.0)
    ap.add_argument("--levels")
    ap.add_argument("--lumw", type=float, default=1.0, help="вес яркости при подборе цвета: 1 = как есть, 0.3..0.5 = цвет важнее яркости (тёмная зелень/красное дерево не уходят в серый)")
    ap.add_argument("--sat", type=float, default=1.0)
    ap.add_argument("--contrast", type=float, default=1.0)
    ap.add_argument("--hue", type=float, default=0.0)
    ap.add_argument("--black", choices=["bg", "dark"], default="bg")
    ap.add_argument("--key", action="append", default=[])
    ap.add_argument("--alpha", type=int, default=128)
    ap.add_argument("--bgauto", type=int)
    ap.add_argument("--merge", type=int)
    ap.add_argument("--first", type=int, default=1)
    ap.add_argument("--cut", help="X,Y,W,H в точках (кратно 8): взять из картинки только этот прямоугольник (после масштабирования --width/--scale/...), остальное отбросить")
    ap.add_argument("--canvas", help="WxH точек: положить картинку на холст большего размера (пустое = фон, тайлов не стоит), например 304x240")
    ap.add_argument("--at", help="COL,ROW: в какую клетку холста встаёт левый верхний угол картинки (как --moon в mksky.py)")
    ap.add_argument("--valign", choices=["top", "middle", "bottom"], default="top", help="по вертикали на холсте (если нет --at)")
    ap.add_argument("--halign", choices=["left", "center", "right"], default="left", help="по горизонтали на холсте (если нет --at)")
    ap.add_argument("--solid-nonblank", dest="solid_nonblank", action="store_true", help="все непустые клетки карты твёрдые (файл NAME.AT8)")
    ap.add_argument("--solid", action="append", default=[], help="COL,ROW,W,H в клетках карты: твёрдый прямоугольник (несколько раз можно)")
    ap.add_argument("--coin", action="append", default=[], help="COL,ROW,W,H в клетках карты: монетки (предметы), которые герой подбирает (несколько раз можно)")
    ap.add_argument("--attr-png", dest="attr_png", help="картинка-маска свойств клеток размером с готовую карту: красный = опасная, синий = твёрдая, жёлтый = монетка")
    ap.add_argument("--hazard", action="append", default=[], help="COL,ROW,W,H в клетках карты: опасные клетки, например шипы (несколько раз можно)")
    ap.add_argument("--preview")
    ap.add_argument("--tiles-png", dest="tiles_png")
    ap.add_argument("--pscale", type=int, default=2, help="масштаб предпросмотра (по умолчанию 2)")
    ap.add_argument("--out-dir", default=".")
    args = ap.parse_args()
    try:
        run(args)
    except Fail as e:
        sys.exit("Ошибка: %s" % e)


def run(args):
    global LUMW
    LUMW = args.lumw
    pal = PALSETS[args.palset]
    im = resize(load(args.image), args)
    if args.cut:
        try:
            cx, cy, cw, ch = [int(v) for v in args.cut.split(",")]
        except ValueError:
            raise Fail("--cut X,Y,W,H: четыре числа в точках, например --cut 0,64,432,136")
        if min(cx, cy) < 0 or cw < 8 or ch < 8 or cx % 8 or cy % 8 or cw % 8 or ch % 8:
            raise Fail("--cut: все четыре числа кратны 8 (клетка 8x8), W и H не меньше 8")
        if cx + cw > im.size[0] or cy + ch > im.size[1]:
            raise Fail("--cut %d,%d,%d,%d выходит за картинку %dx%d (размер считается после --width/--scale/--fit)" % (cx, cy, cw, ch, im.size[0], im.size[1]))
        im = im.crop((cx, cy, cx + cw, cy + ch))
        print("вырезано: x %d, y %d, %dx%d точек (%dx%d клеток)" % (cx, cy, cw, ch, cw // 8, ch // 8))
    arr = np.asarray(im).astype(np.float32)
    h, w = arr.shape[:2]
    empty = arr[:, :, 3] < args.alpha
    for k in args.key:
        try:
            r, g_, b = int(k[0:2], 16), int(k[2:4], 16), int(k[4:6], 16)
        except Exception:
            raise Fail("--key: ожидается RRGGBB")
        empty |= (np.abs(arr[:, :, :3] - np.array([r, g_, b], np.float32)).max(axis=2) < 3)
    if args.bgauto is not None:
        empty |= bg_auto(arr, args.bgauto)
    rgb = adjust(arr[:, :, :3], args)
    idx = quantize(rgb, empty, pal, args)
    idx = place(idx, args)
    tiles, cols, rows = split_tiles(idx)
    uniq, first_pos, inv, counts = np.unique(tiles, axis=0, return_index=True, return_inverse=True, return_counts=True)
    inv = inv.reshape(-1)
    blank = np.where((uniq == 0).all(axis=1))[0]
    blank_u = int(blank[0]) if len(blank) else -1
    n_u = len(uniq) - (1 if blank_u >= 0 else 0)
    lost = ""
    if args.merge and n_u > args.merge:
        dist16 = color_dist_table(pal).astype(np.float32)
        counts2 = counts.copy()
        if blank_u >= 0:
            counts2[blank_u] = 1 << 40                          # пустой тайл не сливаем
        inv, alive = merge_tiles(uniq, inv, counts2, args.merge + (1 if blank_u >= 0 else 0), dist16)
        lost = " (слито %d редких тайлов в похожие)" % (n_u - args.merge)
    # порядок тайлов: по первому появлению на карте
    used = np.unique(inv)
    used = [u for u in used if u != blank_u]
    first_seen = {}
    for pos, u in enumerate(inv):
        if u not in first_seen:
            first_seen[u] = pos
    used.sort(key=lambda u: first_seen[u])
    n_tiles = len(used)
    if args.first < 1 or args.first + n_tiles - 1 > MAX_TILES:
        raise Fail("тайлов %d, начиная с номера %d выходит за %d (4 страницы по 255). Уменьши --merge или поставь меньший --first" % (n_tiles, args.first, MAX_TILES))
    ordinal = {u: args.first + k for k, u in enumerate(used)}
    mp = np.zeros(rows * cols, np.uint16)
    for i, u in enumerate(inv):
        if u != blank_u:
            mp[i] = gid_of(ordinal[u])
    os.makedirs(args.out_dir, exist_ok=True)
    base = os.path.join(args.out_dir, args.name.upper())
    with open(base + ".TL8", "wb") as f:
        f.write(b"STL8" + struct.pack("<HH", n_tiles, args.first))
        for u in used:
            f.write(pack_tile(uniq[u]))
    with open(base + ".MP8", "wb") as f:
        f.write(b"SMP8" + struct.pack("<HH", cols, rows) + mp.astype("<u2").tobytes())
    at_note = ""
    if args.solid_nonblank or args.solid or args.hazard or args.coin or args.attr_png:
        at = np.zeros((rows, cols), np.uint8)
        if args.solid_nonblank:
            at[(mp.reshape(rows, cols) != 0)] = 1
        for kind, lst in ((1, args.solid), (3, args.coin), (2, args.hazard)):
            for spec in lst:
                try:
                    c0, r0, cw, rh = [int(v) for v in spec.split(",")]
                except ValueError:
                    raise Fail("%s: нужно COL,ROW,W,H в клетках, например 40,4,2,1" % spec)
                if cw < 1 or rh < 1 or c0 < 0 or r0 < 0 or c0 + cw > cols or r0 + rh > rows:
                    raise Fail("%s: выходит за карту %dx%d клеток (колонки 0..%d, строки 0..%d)" % (spec, cols, rows, cols - 1, rows - 1))
                at[r0:r0 + rh, c0:c0 + cw] = kind
        if args.attr_png:
            m = Image.open(args.attr_png).convert("RGBA")
            if m.size != (cols * 8, rows * 8):
                raise Fail("маска %s: размер %dx%d, а карта %dx%d точек (%dx%d клеток)" % (args.attr_png, m.size[0], m.size[1], cols * 8, rows * 8, cols, rows))
            ma = np.array(m)
            rules = {(255, 0, 0): 2, (0, 0, 255): 1, (255, 255, 0): 3}
            for r in range(rows):
                for c in range(cols):
                    blk = ma[r * 8:r * 8 + 8, c * 8:c * 8 + 8].reshape(-1, 4)
                    for px in blk:
                        if px[3] >= 128 and (int(px[0]), int(px[1]), int(px[2])) in rules:
                            at[r, c] = rules[(int(px[0]), int(px[1]), int(px[2]))]
                            break
        with open(base + ".AT8", "wb") as f:
            f.write(b"SAT8" + struct.pack("<HH", cols, rows) + at.tobytes())
        at_note = "%s.AT8: твёрдых клеток %d, опасных %d, монеток %d (размер файла %d байт)" % (os.path.basename(base), int((at == 1).sum()), int((at == 2).sum()), int((at == 3).sum()), 8 + cols * rows)
    # --- отчёт
    pages = sorted(set(((args.first + k - 1) // 255) for k in range(n_tiles))) if n_tiles else []
    cells = rows * cols
    nblank = int((mp == 0).sum())
    print("%s.TL8: %d тайлов (номера %d..%d, страницы %s)%s" % (os.path.basename(base), n_tiles, args.first, args.first + n_tiles - 1, ",".join(str(p) for p in pages), lost))
    print("%s.MP8: карта %dx%d клеток, пустых %d%%; размеры файлов: TL8 %d байт, MP8 %d байт" % (os.path.basename(base), cols, rows, 100 * nblank // max(1, cells), 8 + 32 * n_tiles, 8 + 2 * cells))
    if at_note:
        print(at_note)
    print("ESP32: хранение %.0f КБ (32 байта на тайл) + картинки только тех тайлов, что сейчас на экране (до ~1100 клеток, около 100 байт каждая; при нехватке памяти кэш сбрасывается сам, на железе не мерялось);" % (n_tiles * 32 / 1024))
    print("       лимит сейчас: TILES 224, BGVIEW/движок v8 1020")
    if n_tiles > 224:
        print("Предупреждение: больше 224 тайлов - старая программа TILES это не покажет, нужен BGVIEW (v8).")
    if n_tiles > 800:
        print("Предупреждение: очень много тайлов - упрости картинку (--dither bayer / --merge N).")
    # --- предпросмотр
    if args.preview:
        out = np.zeros((rows * 8, cols * 8), np.uint8)
        for r in range(rows):
            for c in range(cols):
                u = inv[r * cols + c]
                out[r * 8:r * 8 + 8, c * 8:c * 8 + 8] = uniq[u].reshape(8, 8)
        rgbimg = np.array(pal, np.uint8)[out]
        pim = Image.fromarray(rgbimg, "RGB").resize((cols * 8 * args.pscale, rows * 8 * args.pscale), Image.NEAREST)
        pim.save(args.preview)
        print("предпросмотр: %s" % args.preview)
    if args.tiles_png:
        per = 32
        nrow = (n_tiles + per - 1) // per
        sheet = np.zeros((max(1, nrow) * 9, per * 9, 3), np.uint8) + 40
        for k, u in enumerate(used):
            ty, tx = divmod(k, per)
            sheet[ty * 9:ty * 9 + 8, tx * 9:tx * 9 + 8] = np.array(pal, np.uint8)[uniq[u].reshape(8, 8)]
        Image.fromarray(sheet, "RGB").resize((per * 9 * 3, max(1, nrow) * 9 * 3), Image.NEAREST).save(args.tiles_png)
        print("лист тайлов: %s" % args.tiles_png)


if __name__ == "__main__":
    main()
