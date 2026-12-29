#!/usr/bin/env python3
"""png2spr.py - картинка (PNG, фото JPG) -> спрайты Siberian OS v8 (банк спрайтов ESP32, до 32x32 точек на спрайт).

Что получается
  NAME.SPR   файл спрайтов (формат ниже); на плате его читает sg8_load_spr() из sibgfx8.h или программа SPRVIEW
  NAME.H     (с --header) C-заголовок: номера тайлов и размеры кадров, чтобы не считать вручную
  PREVIEW    (с --preview file.png) как это будет выглядеть на экране: результат x4, на цвете фона платы

Примеры
  Фото драконьего фрукта -> снаряд 16x16, убрать фон по углам, сгладить цвета точками (дизеринг):
      python3 png2spr.py fruit.jpg FRUIT --fit 16x16 --bgauto 40 --dither fs --preview fruit_prev.png --header
  Призрак из готового рисунка (уже в палитре C64) без дизеринга:
      python3 png2spr.py ghost.png GHOST --fit 16x16 --preview g.png
  Лист кадров анимации (кадры по 16x32 в ряд и в столбик):
      python3 png2spr.py hero_sheet.png HERO --cell 16x32 --first 0 --header
  Герой 14x20 (рисунок), в кадре 16x24, ноги внизу по центру (все кадры листа одним размером):
      python3 png2spr.py hero14.png HERO --frame 16x24
      python3 png2spr.py hero_sheet.png HERO --cell 14x20 --frame 16x24 --crop
  Потом:   python3 sibsend.py auto FRUIT.SPR GHOST.SPR     и на плате:   SPRVIEW FRUIT

Ключи
  --fit WxH       вписать картинку в рамку W x H точек (кратно 8, не больше 32x32) с сохранением пропорций; лишнее - прозрачное.
                  Уменьшение усредняет цвета (фото);
  --cell WxH      резать картинку на кадры WxH (кратно 8, до 32x32), слева направо, сверху вниз. Пустые кадры (всё прозрачное) пропускаются с ключом --skip-empty.
                  Без --fit и --cell вся картинка = один кадр (должна быть не больше 32x32).
  --frame WxH     положить картинку (или каждый кадр листа --cell) БЕЗ изменения масштаба в кадр WxH (кратно 8, до 32x32); пустое прозрачное. Все кадры анимации
                  получают один размер и общую линию ног: герой разной высоты не прыгает при смене кадра. С --frame размер --cell может быть любым (например 14x20),
                  а --crop обрежет прозрачные поля у каждого кадра перед укладкой.
  --at X,Y        где в кадре лежит левый верхний угол картинки (точки), вместо --halign / --valign
  --halign left|center|right, --valign top|middle|bottom   выравнивание в кадре, по умолчанию center и bottom (ноги внизу)
  --crop          перед вписыванием обрезать прозрачные поля (удобно для фото с фоном, убранным --bgauto).
  --bgauto TOL    убрать фон: цвет берётся по углам картинки, прозрачными становятся точки, связанные с краем и похожие на него (допуск TOL, 0..255, обычно 30-60).
  --lasso         фото с ОБВЕДЁННЫМ от руки контуром (тонкая тёмная линия вокруг предмета): всё снаружи линии прозрачное. Дырки в линии закрываются сами;
                  --lasso-thr N (чувствительность, 14), --lasso-trim K (0.985: чуть сжать контур, чтобы линия не попала в спрайт). Нужен Pillow.
  --key R,G,B     этот цвет = прозрачный (можно несколько раз).
  --alpha N       точки с прозрачностью ниже N (0..255) становятся прозрачными (по умолчанию 128).
  --palset 0|1|2  под какой набор цветов подбирать: 0 яркий (по умолчанию), 1 C64 Pepto, 2 C64 Colodore (то, что переключает F8).
  --dither none|fs|bayer   none = ближайший цвет (для рисунков в палитре), fs = Floyd-Steinberg, bayer = упорядоченный 4x4 (для фото; bayer не "плывёт" при анимации).
  --hue D         сдвиг цвета по кругу в градусах (-180..180) до подбора: у C64 нет малинового, розовое фото плода уходит в красный/оранжевый; --hue -30 возвращает малиново-фиолетовый (минус = в сторону пурпурного, плюс = в сторону оранжевого)
  --sat X         насыщенность до подбора цветов (1.0 = как есть; для фото полезно 1.2-1.5), --contrast X   контраст (1.0 = как есть).
  --black bg      чёрный (0,0,0) тоже считать фоном (прозрачным); по умолчанию чёрный = тёмно-серый контур (цвет 11).
  --first N       номер первого тайла этого файла в банке спрайтов 0..1023 (по умолчанию 0). Несколько файлов в одной программе: давай им разные диапазоны.
  --pal-out       напечатать, какие цвета палитры использованы.

Формат SPR (всё little-endian)
  "SSP8", u16 FIRST (номер первого тайла в банке спрайтов), u16 NTILES, u8 NFRAMES, u8 PALSET (под какой набор цветов сделан),
  затем NFRAMES записей по 4 байта: u8 W, u8 H (в тайлах 1..4), u16 TILE (абсолютный номер первого тайла кадра: тайлы кадра идут подряд по строкам),
  затем NTILES тайлов по 32 байта (8 строк по 4 байта, в байте два пикселя, старший - левый; цвет 0 = прозрачно).
  Кадр показывается так:  sg8_spr(id, x, y, frame.tile, SG8_VISIBLE, frame.w, frame.h, 0)
"""
import argparse
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from png2tiles import PALETTE, read_png, write_png, _dist, pack_tile, PngError, PREVIEW_BG   # noqa: E402

PEPTO = [(0, 0, 0), (255, 255, 255), (0x68, 0x37, 0x2B), (0x70, 0xA4, 0xB2), (0x6F, 0x3D, 0x86), (0x58, 0x8D, 0x43), (0x35, 0x28, 0x79), (0xB8, 0xC7, 0x6F),
         (0x6F, 0x4F, 0x25), (0x43, 0x39, 0x00), (0x9A, 0x67, 0x59), (0x44, 0x44, 0x44), (0x6C, 0x6C, 0x6C), (0x9A, 0xD2, 0x84), (0x6C, 0x5E, 0xB5), (0x95, 0x95, 0x95)]
COLODORE = [(0, 0, 0), (255, 255, 255), (0x81, 0x33, 0x38), (0x75, 0xCE, 0xC8), (0x8E, 0x3C, 0x97), (0x56, 0xAC, 0x4D), (0x2E, 0x2C, 0x9B), (0xED, 0xF1, 0x71),
            (0x8E, 0x50, 0x29), (0x55, 0x38, 0x00), (0xC4, 0x6C, 0x71), (0x4A, 0x4A, 0x4A), (0x7B, 0x7B, 0x7B), (0xA9, 0xFF, 0x9F), (0x70, 0x6D, 0xEB), (0xB2, 0xB2, 0xB2)]
PALSETS = [PALETTE, PEPTO, COLODORE]
BAYER4 = [[0, 8, 2, 10], [12, 4, 14, 6], [3, 11, 1, 9], [15, 7, 13, 5]]


class Fail(Exception):
    pass


def load_image(path):
    """(w, h, [(r,g,b,a)...]): PNG своим читателем, остальное (JPG...) через Pillow, если он есть."""
    try:
        with open(path, "rb") as f:
            sig = f.read(8)
    except OSError as e:
        raise Fail("не могу открыть %s: %s" % (path, e))
    if sig == b"\x89PNG\r\n\x1a\n":
        try:
            return read_png(path)
        except PngError as e:
            raise Fail("PNG: %s" % e)
    try:
        from PIL import Image
    except ImportError:
        raise Fail("для JPG и других форматов нужен Pillow (pip install pillow); либо сохрани картинку как PNG")
    im = Image.open(path).convert("RGBA")
    w, h = im.size
    raw = im.tobytes()
    return w, h, [(raw[i], raw[i + 1], raw[i + 2], raw[i + 3]) for i in range(0, len(raw), 4)]


def parse_size(s, what, free=False):
    try:
        a, b = s.lower().split("x")
        w, h = int(a), int(b)
    except Exception:
        raise Fail("%s: ожидается WxH, например 16x16" % what)
    if free:                                                  # размер в точках, не обязательно кратный 8 (кадр потом дополнится до --frame)
        if w < 1 or h < 1 or w > 32 or h > 32:
            raise Fail("%s: размер 1..32 точки (получено %dx%d)" % (what, w, h))
        return w, h
    if w < 8 or h < 8 or w > 32 or h > 32 or w % 8 or h % 8:
        raise Fail("%s: размер должен быть кратен 8 и лежать в 8..32 (получено %dx%d)" % (what, w, h))
    return w, h


def to_rows(w, h, px):
    return [list(px[y * w:(y + 1) * w]) for y in range(h)]


def bg_auto(rows, w, h, tol):
    """Прозрачными делает точки, соединённые с краем и близкие по цвету к цвету углов."""
    corners = [rows[0][0], rows[0][w - 1], rows[h - 1][0], rows[h - 1][w - 1]]
    opaque = [c for c in corners if c[3] >= 128]
    if not opaque:
        return 0
    ref = tuple(sum(c[i] for c in opaque) // len(opaque) for i in range(3))
    def near(c):                                # допуск tol "на канал": расстояние в RGB не больше tol*sqrt(3)
        return c[3] >= 128 and ((c[0] - ref[0]) ** 2 + (c[1] - ref[1]) ** 2 + (c[2] - ref[2]) ** 2) <= 3 * tol * tol
    seen = bytearray(w * h)
    stack = []
    for x in range(w):
        stack += [(x, 0), (x, h - 1)]
    for y in range(h):
        stack += [(0, y), (w - 1, y)]
    n = 0
    while stack:
        x, y = stack.pop()
        if x < 0 or y < 0 or x >= w or y >= h or seen[y * w + x]:
            continue
        seen[y * w + x] = 1
        c = rows[y][x]
        if c[3] < 128:
            rows[y][x] = (c[0], c[1], c[2], 0)
            stack += [(x + 1, y), (x - 1, y), (x, y + 1), (x, y - 1)]
            continue
        if not near(c):
            continue
        rows[y][x] = (c[0], c[1], c[2], 0)
        n += 1
        stack += [(x + 1, y), (x - 1, y), (x, y + 1), (x, y - 1)]
    return n


def lasso(rows, w, h, thr, trim):
    """Фото с ОБВЕДЁННЫМ от руки контуром (тонкая тёмная линия вокруг нужного предмета): всё снаружи линии становится прозрачным.
    Линия ищется как тонкий тёмный гребень (точка темнее своего окружения на thr). Дырки в линии (недорисовал) закрываются:
    по лучам от центра берётся самая дальняя точка линии, выбросы сглаживаются. Нужен Pillow. trim - во сколько раз сжать контур (0.98 убирает саму линию)."""
    import math
    try:
        from PIL import Image, ImageFilter
    except ImportError:
        raise Fail("--lasso требует Pillow (pip install pillow)")
    im = Image.new("L", (w, h))
    im.putdata([(c[0] + c[1] + c[2]) // 3 for r in rows for c in r])
    bl = im.filter(ImageFilter.GaussianBlur(max(3, min(w, h) // 75)))
    ip, bp = im.load(), bl.load()
    mask = [[bp[x, y] - ip[x, y] > thr for x in range(w)] for y in range(h)]
    pts = [(x, y) for y in range(h) for x in range(w) if mask[y][x]]
    if len(pts) < 50:
        raise Fail("--lasso: линия контура не найдена (попробуй меньший --lasso-thr)")
    cx = sum(p[0] for p in pts) / len(pts); cy = sum(p[1] for p in pts) / len(pts)
    N = 720
    maxr = int(math.hypot(w, h))
    R = [0.0] * N
    for i in range(N):
        t = 2 * math.pi * i / N
        ct, st = math.cos(t), math.sin(t)
        best = 0
        for r in range(int(0.15 * min(w, h)), maxr):
            x, y = int(cx + r * ct), int(cy + r * st)
            if x < 0 or y < 0 or x >= w or y >= h:
                break
            if mask[y][x] or (x + 1 < w and mask[y][x + 1]) or (y + 1 < h and mask[y + 1][x]):
                best = r
        R[i] = best
    def med(i):
        v = sorted(R[(i + k) % N] for k in range(-12, 13))
        return v[len(v) // 2]
    md = [med(i) for i in range(N)]
    good = [i for i in range(N) if R[i] > 0 and 0.85 * md[i] <= R[i] <= 1.15 * md[i]]
    if len(good) < N // 4:
        raise Fail("--lasso: контур не замкнут настолько, чтобы его восстановить")
    R2 = list(R)
    for i in range(N):
        if i in set(good):
            continue
        a = max((j for j in good if j <= i), default=good[-1] - N)
        b = min((j for j in good if j >= i), default=good[0] + N)
        Ra, Rb = R[a % N], R[b % N]
        R2[i] = Ra if b == a else Ra + (Rb - Ra) * (i - a) / (b - a)
    R3 = [sum(R2[(i + k) % N] for k in range(-2, 3)) / 5 * trim for i in range(N)]
    poly = [(cx + R3[i] * math.cos(2 * math.pi * i / N), cy + R3[i] * math.sin(2 * math.pi * i / N)) for i in range(N)]
    from PIL import ImageDraw
    m = Image.new("L", (w, h), 0)
    ImageDraw.Draw(m).polygon(poly, fill=255)
    mp = m.load()
    n = 0
    for y in range(h):
        for x in range(w):
            if not mp[x, y]:
                c = rows[y][x]
                rows[y][x] = (c[0], c[1], c[2], 0)
                n += 1
    return n


def crop(rows, w, h, alpha):
    xs = [x for y in range(h) for x in range(w) if rows[y][x][3] >= alpha]
    ys = [y for y in range(h) for x in range(w) if rows[y][x][3] >= alpha]
    if not xs:
        return rows, w, h
    x0, x1, y0, y1 = min(xs), max(xs), min(ys), max(ys)
    return [r[x0:x1 + 1] for r in rows[y0:y1 + 1]], x1 - x0 + 1, y1 - y0 + 1


def resize_area(rows, w, h, nw, nh):
    """Уменьшение усреднением по площади (с учётом прозрачности); увеличение - ближайшая точка (рисунки не размываем)."""
    if nw == w and nh == h:
        return rows
    out = []
    for oy in range(nh):
        y0, y1 = oy * h / nh, (oy + 1) * h / nh
        row = []
        for ox in range(nw):
            x0, x1 = ox * w / nw, (ox + 1) * w / nw
            if nw >= w and nh >= h:                           # увеличиваем: ближайшая
                row.append(rows[min(h - 1, int((y0 + y1) / 2))][min(w - 1, int((x0 + x1) / 2))])
                continue
            sr = sg = sb = sa = wt = 0.0
            iy = int(y0)
            while iy < y1 and iy < h:
                wy = min(y1, iy + 1) - max(y0, iy)
                ix = int(x0)
                while ix < x1 and ix < w:
                    wx = min(x1, ix + 1) - max(x0, ix)
                    a = rows[iy][ix][3] / 255.0
                    k = wx * wy
                    sr += rows[iy][ix][0] * a * k; sg += rows[iy][ix][1] * a * k; sb += rows[iy][ix][2] * a * k
                    sa += a * k; wt += k
                    ix += 1
                iy += 1
            if wt <= 0 or sa <= 0:
                row.append((0, 0, 0, 0))
            else:
                row.append((int(sr / sa + 0.5), int(sg / sa + 0.5), int(sb / sa + 0.5), int(255 * sa / wt + 0.5)))
        out.append(row)
    return out


def fit(rows, w, h, bw, bh):
    """Вписать w x h в рамку bw x bh с сохранением пропорций, по центру; остальное прозрачное."""
    sc = min(bw / w, bh / h)
    nw, nh = max(1, min(bw, int(round(w * sc)))), max(1, min(bh, int(round(h * sc))))
    r = resize_area(rows, w, h, nw, nh)
    out = [[(0, 0, 0, 0)] * bw for _ in range(bh)]
    ox, oy = (bw - nw) // 2, (bh - nh) // 2
    for y in range(nh):
        for x in range(nw):
            out[oy + y][ox + x] = r[y][x]
    return out, nw, nh


def place_frame(rows, w, h, fw, fh, a):
    """Положить картинку w x h БЕЗ изменения масштаба в кадр fw x fh (--frame): по --at X,Y (точки) или по --halign / --valign. Остальное прозрачное."""
    if w > fw or h > fh:
        raise Fail("картинка %dx%d не помещается в кадр %dx%d (увеличь --frame, или уменьши картинку: --fit)" % (w, h, fw, fh))
    if a.at:
        try:
            x, y = [int(v) for v in a.at.split(",")]
        except ValueError:
            raise Fail("--at X,Y: смещение в точках внутри кадра, например --at 2,8")
        if x < 0 or y < 0 or x + w > fw or y + h > fh:
            raise Fail("--at %d,%d: картинка %dx%d выходит за кадр %dx%d" % (x, y, w, h, fw, fh))
    else:
        x = {"left": 0, "center": (fw - w) // 2, "right": fw - w}[a.halign]
        y = {"top": 0, "middle": (fh - h) // 2, "bottom": fh - h}[a.valign]
    out = [[(0, 0, 0, 0)] * fw for _ in range(fh)]
    for yy in range(h):
        for xx in range(w):
            out[y + yy][x + xx] = rows[yy][xx]
    return out


def adjust(c, sat, con, hue=0.0):
    if sat == 1.0 and con == 1.0 and hue == 0.0:
        return c
    r, g, b = c[0], c[1], c[2]
    if hue != 0.0:
        import colorsys
        hh, ss, vv = colorsys.rgb_to_hsv(r / 255.0, g / 255.0, b / 255.0)
        r, g, b = (v * 255.0 for v in colorsys.hsv_to_rgb((hh + hue / 360.0) % 1.0, ss, vv))
    if sat != 1.0:
        l = 0.299 * r + 0.587 * g + 0.114 * b
        r, g, b = l + (r - l) * sat, l + (g - l) * sat, l + (b - l) * sat
    if con != 1.0:
        r, g, b = (r - 128) * con + 128, (g - 128) * con + 128, (b - 128) * con + 128
    cl = lambda v: 0 if v < 0 else 255 if v > 255 else int(v + 0.5)
    return (cl(r), cl(g), cl(b))


def quantize(rows, w, h, pal, mode, black_bg, keys, alpha, sat, con, hue=0.0):
    """-> grid[y][x] индексов 0..15 (0 = прозрачно)."""
    cache = {}
    def nearest(rgb):
        i = cache.get(rgb)
        if i is None:
            best, bd = 1, None
            for n in range(16):
                if n == 0 and not black_bg:
                    continue
                d = _dist(rgb, pal[n])
                if bd is None or d < bd:
                    best, bd = n, d
            i = cache[rgb] = best
        return i
    grid = [[0] * w for _ in range(h)]
    # рабочая копия с ошибкой для Floyd-Steinberg
    work = [[None] * w for _ in range(h)]
    for y in range(h):
        for x in range(w):
            c = rows[y][x]
            if c[3] < alpha or (c[0], c[1], c[2]) in keys:
                work[y][x] = None
            else:
                work[y][x] = list(adjust(c, sat, con, hue))
    for y in range(h):
        xs = range(w) if (y % 2 == 0 or mode != "fs") else range(w - 1, -1, -1)
        d = 1 if (y % 2 == 0 or mode != "fs") else -1
        for x in xs:
            c = work[y][x]
            if c is None:
                grid[y][x] = 0
                continue
            if mode == "bayer":
                bias = (BAYER4[y & 3][x & 3] - 7.5) * 6
                v = tuple(max(0, min(255, int(c[i] + bias))) for i in range(3))
            else:
                v = tuple(max(0, min(255, int(c[i]))) for i in range(3))
            i = nearest(v)
            if i == 0 and not black_bg:
                i = 11
            grid[y][x] = i
            if mode == "fs":
                p = pal[i]
                err = [v[k] - p[k] for k in range(3)]
                for (dx, dy, f) in ((d, 0, 7 / 16), (-d, 1, 3 / 16), (0, 1, 5 / 16), (d, 1, 1 / 16)):
                    xx, yy = x + dx, y + dy
                    if 0 <= xx < w and 0 <= yy < h and work[yy][xx] is not None:
                        for k in range(3):
                            work[yy][xx][k] += err[k] * f
    return grid


def tiles_of_frame(grid, fw, fh):
    out = []
    for ty in range(0, fh, 8):
        for tx in range(0, fw, 8):
            out.append(bytes(grid[ty + y][tx + x] for y in range(8) for x in range(8)))
    return out


def main():
    ap = argparse.ArgumentParser(description="картинка -> спрайты Siberian OS v8 (.SPR)", formatter_class=argparse.RawDescriptionHelpFormatter, epilog=__doc__)
    ap.add_argument("image")
    ap.add_argument("name", help="имя результата без расширения (на карте 8.3: до 8 символов)")
    ap.add_argument("--fit"); ap.add_argument("--cell"); ap.add_argument("--crop", action="store_true")
    ap.add_argument("--frame", help="WxH (кратно 8, до 32x32): положить картинку (или каждый кадр листа) без масштабирования в кадр такого размера, пустое прозрачное")
    ap.add_argument("--at", help="X,Y: где в кадре (--frame) левый верхний угол картинки, в точках")
    ap.add_argument("--halign", choices=["left", "center", "right"], default="center", help="по горизонтали в кадре (--frame), если нет --at; по умолчанию center")
    ap.add_argument("--valign", choices=["top", "middle", "bottom"], default="bottom", help="по вертикали в кадре (--frame), если нет --at; по умолчанию bottom (ноги на нижнем крае)")
    ap.add_argument("--bgauto", type=int, default=-1)
    ap.add_argument("--lasso", action="store_true"); ap.add_argument("--lasso-thr", type=int, default=14); ap.add_argument("--lasso-trim", type=float, default=0.985)
    ap.add_argument("--key", action="append", default=[])
    ap.add_argument("--alpha", type=int, default=128)
    ap.add_argument("--palset", type=int, default=0, choices=(0, 1, 2))
    ap.add_argument("--dither", default="none", choices=("none", "fs", "bayer"))
    ap.add_argument("--sat", type=float, default=1.0); ap.add_argument("--contrast", type=float, default=1.0); ap.add_argument("--hue", type=float, default=0.0)
    ap.add_argument("--black", default="dark", choices=("dark", "bg"))
    ap.add_argument("--first", type=int, default=0)
    ap.add_argument("--skip-empty", action="store_true")
    ap.add_argument("--preview"); ap.add_argument("--header", action="store_true"); ap.add_argument("--pal-out", action="store_true")
    a = ap.parse_args()
    try:
        keys = set()
        for k in a.key:
            r, g, b = (int(v) for v in k.split(","))
            keys.add((r, g, b))
        w, h, px = load_image(a.image)
        rows = to_rows(w, h, px)
        if a.bgauto >= 0:
            n = bg_auto(rows, w, h, a.bgauto)
            print("фон убран: %d точек" % n)
        if a.lasso:
            n = lasso(rows, w, h, a.lasso_thr, a.lasso_trim)
            print("контур-лассо: снаружи убрано %d точек" % n)
        frames = []                                           # [(grid, fw, fh)]
        frame = parse_size(a.frame, "--frame") if a.frame else None
        if (a.at or a.halign != "center" or a.valign != "bottom") and not frame:
            raise Fail("--at / --halign / --valign работают вместе с --frame WxH (размер кадра, например --frame 16x32)")
        if a.cell:
            cw, ch = parse_size(a.cell, "--cell", free=bool(frame))
            if a.fit:
                raise Fail("--fit и --cell вместе не нужны: --cell режет лист, --fit вписывает одну картинку")
            for y0 in range(0, h, ch):
                for x0 in range(0, w, cw):
                    cells = [[rows[y][x] if (x < w and y < h) else (0, 0, 0, 0) for x in range(x0, x0 + cw)] for y in range(y0, y0 + ch)]
                    if a.skip_empty and all(c[3] < a.alpha for r in cells for c in r):
                        continue
                    if frame:
                        cc, ccw, cch = (crop(cells, cw, ch, a.alpha) if a.crop else (cells, cw, ch))
                        frames.append((place_frame(cc, ccw, cch, frame[0], frame[1], a), frame[0], frame[1]))
                    else:
                        frames.append((cells, cw, ch))
        else:
            if a.crop:
                rows, w, h = crop(rows, w, h, a.alpha)
            if a.fit:
                bw, bh = parse_size(a.fit, "--fit")
                r2, nw, nh = fit(rows, w, h, bw, bh)
                print("вписано в %dx%d: картинка %dx%d -> %dx%d" % (bw, bh, w, h, nw, nh))
                if frame:
                    r2 = place_frame(r2, bw, bh, frame[0], frame[1], a); bw, bh = frame
                frames.append((r2, bw, bh))
            elif frame:
                frames.append((place_frame(rows, w, h, frame[0], frame[1], a), frame[0], frame[1]))
                print("в кадре %dx%d: картинка %dx%d" % (frame[0], frame[1], w, h))
            else:
                if w > 32 or h > 32:
                    raise Fail("картинка %dx%d больше 32x32: используй --fit WxH (уменьшить) или --cell WxH (лист кадров)" % (w, h))
                pw, ph = -(-w // 8) * 8, -(-h // 8) * 8
                r2 = [[rows[y][x] if (x < w and y < h) else (0, 0, 0, 0) for x in range(pw)] for y in range(ph)]
                frames.append((r2, pw, ph))
        if not frames:
            raise Fail("нет ни одного кадра")
        if len(frames) > 255:
            raise Fail("кадров больше 255")
        pal = PALSETS[a.palset]
        recs, tdata, hist = [], [], [0] * 16
        nt = 0
        for cells, fw, fh in frames:
            grid = quantize(cells, fw, fh, pal, a.dither, a.black == "bg", keys, a.alpha, a.sat, a.contrast, a.hue)
            for row in grid:
                for v in row:
                    hist[v] += 1
            ts = tiles_of_frame(grid, fw, fh)
            recs.append((fw // 8, fh // 8, a.first + nt))
            tdata += ts
            nt += len(ts)
        if a.first < 0 or a.first + nt > 1024:
            raise Fail("тайлы %d..%d не помещаются в банк спрайтов 0..1023" % (a.first, a.first + nt - 1))
        out = bytearray(b"SSP8" + struct.pack("<HHBB", a.first, nt, len(frames), a.palset))
        for (tw, th, t) in recs:
            out += struct.pack("<BBH", tw, th, t)
        for t in tdata:
            out += pack_tile(t)
        fn = a.name.upper() + ".SPR"
        with open(fn, "wb") as f:
            f.write(out)
        print("%s: %d байт, кадров %d, тайлов %d (банк спрайтов %d..%d), набор цветов %d, дизеринг %s" % (fn, len(out), len(frames), nt, a.first, a.first + nt - 1, a.palset, a.dither))
        if a.pal_out:
            names = ["BG/прозр.", "белый", "красный", "бирюзовый", "фиолетовый", "зелёный", "синий", "жёлтый", "оранжевый", "коричневый", "розовый", "тёмно-серый", "серый", "салатовый", "голубой", "светло-серый"]
            print("цвета: " + ", ".join("%d %s=%d" % (i, names[i], hist[i]) for i in range(16) if hist[i]))
        if a.header:
            base = a.name.upper()
            lines = ["/* %s.H - сгенерировано png2spr.py из %s */" % (base, os.path.basename(a.image)),
                     "#define %s_FIRST   %d     /* первый тайл в банке спрайтов */" % (base, a.first),
                     "#define %s_NTILES  %d" % (base, nt), "#define %s_NFRAMES %d" % (base, len(frames))]
            for i, (tw, th, t) in enumerate(recs):
                lines.append("#define %s_F%d_TILE %d\n#define %s_F%d_W %d\n#define %s_F%d_H %d" % (base, i, t, base, i, tw, base, i, th))
            lines.append("/* показать кадр k:  sg8_spr(id, x, y, %s_Fk_TILE, SG8_VISIBLE, %s_Fk_W, %s_Fk_H, 0) */" % (base, base, base))
            with open(base + ".H", "w") as f:
                f.write("\n".join(lines) + "\n")
            print(base + ".H записан")
        if a.preview:
            sc = 4
            gap = 2
            tw_total = sum(fw for _, fw, _ in frames) + gap * (len(frames) + 1)
            th_total = max(fh for _, _, fh in frames) + 2 * gap
            img = [[PREVIEW_BG] * (tw_total * sc) for _ in range(th_total * sc)]
            x = gap
            ti = 0
            for (tw, th, t) in recs:
                for ty in range(th):
                    for tx in range(tw):
                        td = tdata[ti]; ti += 1
                        for yy in range(8):
                            for xx in range(8):
                                v = td[yy * 8 + xx]
                                if v:
                                    c = pal[v]
                                    for sy in range(sc):
                                        for sx in range(sc):
                                            img[((gap + ty * 8 + yy) * sc) + sy][((x + tx * 8 + xx) * sc) + sx] = c
                x += tw * 8 + gap
            write_png(a.preview, tw_total * sc, th_total * sc, img)
            print("предпросмотр: " + a.preview)
    except Fail as e:
        print("ОШИБКА: %s" % e, file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
