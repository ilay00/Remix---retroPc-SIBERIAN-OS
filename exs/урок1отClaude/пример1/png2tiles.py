#!/usr/bin/env python3
"""png2tiles.py - конвертер картинок PNG в тайлы и карты Siberian OS (ESP32SUP, режим тайлов API v6/v7).

Работает на любом компьютере с Python 3.8+, ничего устанавливать не нужно (PNG читается встроенным кодом, Pillow не требуется).

Что получается
  BASE.TIL   набор тайлов 8x8, 16 цветов палитры C64 (как у текста), 32 байта на тайл
  BASE.MAP   карта: какой тайл в какой клетке (только в режиме по умолчанию)
Обе файла копируются на карту через sibsend.py, например:  python3 sibsend.py auto LEVEL1.TIL LEVEL1.MAP

Режимы
  по умолчанию    картинка = карта уровня. Режется на клетки 8x8, одинаковые клетки хранятся один раз (до 255 разных), пустые клетки = тайл 0.
                  Пример: картинка 1520x240 = карта 190x30 клеток.
  --sheet         лист тайлов: каждая клетка 8x8 -> отдельный тайл подряд (слева направо, сверху вниз), без склейки одинаковых, карты нет.
  --sprites8x16   лист спрайтов 8x16 (персонаж в 1 тайл шириной и 2 высотой): каждый блок 8x16 -> 2 тайла подряд (верх, низ), как требует gfx_sprite с SIB_SPR_H2.
                  k-й спрайт начинается с тайла FIRST + 2*k. Блоки идут слева направо, сверху вниз.
  --sprites16     лист спрайтов 16x16: каждый блок 16x16 -> 4 тайла подряд (лево-верх, право-верх, лево-низ, право-низ) как требует gfx_sprite с SIB_SPR_W2|H2.
                  Блоки идут слева направо, сверху вниз; k-й спрайт начинается с тайла FIRST + 4*k.

Цвета
  Каждый пиксель заменяется ближайшим цветом палитры C64 (1 белый, 2 красный, 3 бирюзовый, 4 фиолетовый, 5 зелёный, 6 синий, 7 жёлтый,
  8 оранжевый, 9 коричневый, 10 розовый, 11 тёмно-серый, 12 серый, 13 салатовый, 14 голубой, 15 светло-серый). Лучше рисовать сразу этой палитрой
  (смотри --palette): тогда замен нет. Цвет 0 = фон (у спрайта прозрачный); сам фон меняется клавишей F5, поэтому с ним ничего не нарисовано.
  Прозрачные пиксели (альфа < 128) и цвета из --key становятся цветом 0.
  Чёрный (0,0,0): по умолчанию остаётся тёмным контуром (цвет 11); с --black bg чёрный тоже становится фоном (цвет 0).

Формат файлов (все числа little-endian)
  TIL: "STIL", u8 FIRST (номер первого тайла, обычно 1), u8 COUNT, u16 0, затем COUNT тайлов по 32 байта.
       Тайл k из файла = тайл номер FIRST+k в gfx_tile_def. Тайл: 8 строк по 4 байта, в байте два пикселя, старшая половина - левый.
  MAP: "SMAP", u16 W, u16 H (в клетках), затем W*H байт: номер тайла каждой клетки по строкам (0 = пусто).
       Если задан --attr или --auto-solid, дальше идёт блок "ATTR" и ещё W*H байт: свойства каждой клетки (биты):
         1 SOLID твёрдое   2 HAZARD опасное (шипы, вода: игрок возвращается на старт)   4 COIN монета (собирается)
         8 LADDER лестница   16 ONEWAY платформа, на которую можно запрыгнуть снизу   32 START старт игрока (левый-нижний угол героя)
  Программы, которым атрибуты не нужны (TVIEW), блок ATTR просто не читают.

Свойства клеток (уровень для игры)
  --attr ATTR.png  вторая картинка ТОГО ЖЕ размера, в которой цветом помечены свойства (клетка 8x8 берёт самый частый цвет):
        белый 1 = SOLID, красный 2 = HAZARD, жёлтый 7 = COIN, зелёный 5 = LADDER, голубой 14 = ONEWAY, фиолетовый 4 = START. Прозрачное = ничего.
  --auto-solid     все клетки с картинкой, у которых нет свойства, считать твёрдыми (для простых уровней).
"""
ATTR_BY_COLOR = {1: 1, 2: 2, 7: 4, 5: 8, 14: 16, 4: 32}
ATTR_NAMES = [(1, "SOLID"), (2, "HAZARD"), (4, "COIN"), (8, "LADDER"), (16, "ONEWAY"), (32, "START")]

import argparse
import os
import struct
import sys
import zlib

PALETTE = [
    (0, 0, 0), (255, 255, 255), (136, 0, 0), (170, 255, 238), (204, 68, 204), (0, 204, 85), (0, 0, 170), (238, 238, 119),
    (221, 136, 85), (102, 68, 0), (255, 119, 119), (51, 51, 51), (119, 119, 119), (170, 255, 102), (0, 136, 255), (187, 187, 187),
]
PAL_NAMES = ["BACKGROUND", "WHITE", "RED", "CYAN", "PURPLE", "GREEN", "BLUE", "YELLOW",
             "ORANGE", "BROWN", "PINK", "DARK GRAY", "GRAY", "LIGHT GREEN", "LIGHT BLUE", "LIGHT GRAY"]
PREVIEW_BG = (0, 90, 90)          # фон по умолчанию на плате (F5: бирюзовый, синий C64, чёрный)


class PngError(Exception):
    pass


# --------------------------------------------------------------------------- чтение PNG
def _paeth(a, b, c):
    p = a + b - c
    pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
    if pa <= pb and pa <= pc:
        return a
    return b if pb <= pc else c


def _unfilter(data, pos, rows, rowbytes, bpp):
    """Снять PNG-фильтры; вернуть (список строк bytearray, новая позиция)."""
    out = []
    prev = bytearray(rowbytes)
    for _ in range(rows):
        if pos + 1 + rowbytes > len(data):
            raise PngError("данные картинки обрезаны")
        ft = data[pos]
        line = bytearray(data[pos + 1:pos + 1 + rowbytes])
        pos += 1 + rowbytes
        if ft == 0:
            pass
        elif ft == 1:
            for i in range(bpp, rowbytes):
                line[i] = (line[i] + line[i - bpp]) & 255
        elif ft == 2:
            for i in range(rowbytes):
                line[i] = (line[i] + prev[i]) & 255
        elif ft == 3:
            for i in range(rowbytes):
                left = line[i - bpp] if i >= bpp else 0
                line[i] = (line[i] + ((left + prev[i]) >> 1)) & 255
        elif ft == 4:
            for i in range(rowbytes):
                left = line[i - bpp] if i >= bpp else 0
                ul = prev[i - bpp] if i >= bpp else 0
                line[i] = (line[i] + _paeth(left, prev[i], ul)) & 255
        else:
            raise PngError("неизвестный PNG-фильтр %d" % ft)
        out.append(line)
        prev = line
    return out, pos


def _samples(line, width, channels, depth):
    """Строка байтов -> список значений каналов (width*channels штук)."""
    n = width * channels
    if depth == 8:
        return list(line[:n])
    if depth == 16:
        return [(line[2 * i] << 8) | line[2 * i + 1] for i in range(n)]
    per = 8 // depth
    mask = (1 << depth) - 1
    res = []
    for i in range(n):
        byte = line[i // per]
        shift = 8 - depth * (i % per + 1)
        res.append((byte >> shift) & mask)
    return res


def read_png(path):
    """Вернуть (ширина, высота, список пикселей (r,g,b,a) по строкам)."""
    with open(path, "rb") as f:
        raw = f.read()
    if raw[:8] != b"\x89PNG\r\n\x1a\n":
        raise PngError("это не PNG-файл (нет подписи PNG)")
    pos = 8
    ihdr = None
    plte = None
    trns = None
    idat = bytearray()
    while pos + 8 <= len(raw):
        ln, typ = struct.unpack(">I4s", raw[pos:pos + 8])
        body = raw[pos + 8:pos + 8 + ln]
        crc = raw[pos + 8 + ln:pos + 12 + ln]
        if len(body) != ln or len(crc) != 4:
            raise PngError("файл обрезан")
        if zlib.crc32(typ + body) & 0xFFFFFFFF != struct.unpack(">I", crc)[0]:
            raise PngError("повреждён блок %s (не сошлась CRC)" % typ.decode("latin1"))
        pos += 12 + ln
        if typ == b"IHDR":
            ihdr = struct.unpack(">IIBBBBB", body)
        elif typ == b"PLTE":
            plte = [tuple(body[i:i + 3]) for i in range(0, len(body) - 2, 3)]
        elif typ == b"tRNS":
            trns = body
        elif typ == b"IDAT":
            idat += body
        elif typ == b"IEND":
            break
    if ihdr is None:
        raise PngError("нет заголовка IHDR")
    w, h, depth, ctype, comp, filt, inter = ihdr
    if comp != 0 or filt != 0 or inter not in (0, 1):
        raise PngError("неподдерживаемый вариант PNG")
    if w == 0 or h == 0:
        raise PngError("пустая картинка")
    chan = {0: 1, 2: 3, 3: 1, 4: 2, 6: 4}.get(ctype)
    if chan is None or depth not in (1, 2, 4, 8, 16) or (ctype in (2, 4, 6) and depth < 8) or (ctype == 3 and depth == 16):
        raise PngError("неподдерживаемый тип/глубина PNG (тип %d, %d бит)" % (ctype, depth))
    if ctype == 3 and not plte:
        raise PngError("у PNG с палитрой нет блока PLTE")
    try:
        data = zlib.decompress(bytes(idat))
    except zlib.error as e:
        raise PngError("не удалось распаковать данные: %s" % e)

    bits_pp = chan * depth
    bpp = max(1, bits_pp // 8)
    maxv = (1 << depth) - 1
    pixels = [None] * (w * h)

    def convert(samples, k):
        """k-й пиксель из списка значений -> (r,g,b,a)."""
        if ctype == 0:
            v = samples[k]
            a = 255
            if trns is not None and len(trns) >= 2 and v == struct.unpack(">H", trns[:2])[0]:
                a = 0
            g = v * 255 // maxv
            return (g, g, g, a)
        if ctype == 2:
            r, g, b = samples[3 * k], samples[3 * k + 1], samples[3 * k + 2]
            a = 255
            if trns is not None and len(trns) >= 6 and (r, g, b) == struct.unpack(">HHH", trns[:6]):
                a = 0
            if depth == 16:
                r, g, b = r >> 8, g >> 8, b >> 8
            return (r, g, b, a)
        if ctype == 3:
            i = samples[k]
            if i >= len(plte):
                raise PngError("номер цвета больше палитры")
            r, g, b = plte[i]
            a = trns[i] if trns is not None and i < len(trns) else 255
            return (r, g, b, a)
        if ctype == 4:
            v, a = samples[2 * k], samples[2 * k + 1]
            if depth == 16:
                v, a = v >> 8, a >> 8
            return (v, v, v, a)
        r, g, b, a = samples[4 * k:4 * k + 4]
        if depth == 16:
            r, g, b, a = r >> 8, g >> 8, b >> 8, a >> 8
        return (r, g, b, a)

    if inter == 0:
        rowbytes = (w * bits_pp + 7) // 8
        lines, _ = _unfilter(data, 0, h, rowbytes, bpp)
        for y in range(h):
            s = _samples(lines[y], w, chan, depth)
            base = y * w
            for x in range(w):
                pixels[base + x] = convert(s, x)
    else:
        pos = 0
        for (x0, y0, dx, dy) in ((0, 0, 8, 8), (4, 0, 8, 8), (0, 4, 4, 8), (2, 0, 4, 4), (0, 2, 2, 4), (1, 0, 2, 2), (0, 1, 1, 2)):
            pw = (w - x0 + dx - 1) // dx
            ph = (h - y0 + dy - 1) // dy
            if pw <= 0 or ph <= 0:
                continue
            rowbytes = (pw * bits_pp + 7) // 8
            lines, pos = _unfilter(data, pos, ph, rowbytes, bpp)
            for j in range(ph):
                s = _samples(lines[j], pw, chan, depth)
                y = y0 + j * dy
                for i in range(pw):
                    pixels[y * w + x0 + i * dx] = convert(s, i)
    return w, h, pixels


# --------------------------------------------------------------------------- запись PNG (для --preview)
def write_png(path, w, h, rgb_rows):
    def chunk(t, d):
        return struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d) & 0xFFFFFFFF)
    raw = bytearray()
    for row in rgb_rows:
        raw.append(0)
        for (r, g, b) in row:
            raw += bytes((r, g, b))
    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)) +
                chunk(b"IDAT", zlib.compress(bytes(raw), 9)) + chunk(b"IEND", b""))


def write_png_rgba(path, w, h, rows):
    def chunk(t, d):
        return struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d) & 0xFFFFFFFF)
    raw = bytearray()
    for row in rows:
        raw.append(0)
        for px in row:
            raw += bytes(px)
    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0)) +
                chunk(b"IDAT", zlib.compress(bytes(raw), 9)) + chunk(b"IEND", b""))


# --------------------------------------------------------------------------- цвета
def _dist(c, p):
    rm = (c[0] + p[0]) // 2
    dr, dg, db = c[0] - p[0], c[1] - p[1], c[2] - p[2]
    return (((512 + rm) * dr * dr) >> 8) + 4 * dg * dg + (((767 - rm) * db * db) >> 8)


class Quantizer:
    def __init__(self, black_bg, keys, cutoff):
        self.black_bg = black_bg
        self.keys = set(keys)
        self.cutoff = cutoff
        self.cache = {}
        self.exact = 0
        self.snapped = 0
        self.transparent = 0
        self.black_to_dark = 0
        self.hist = [0] * 16
        self.worst = 0

    def index(self, px):
        r, g, b, a = px
        if a < self.cutoff:
            self.transparent += 1
            self.hist[0] += 1
            return 0
        key = (r, g, b)
        if key in self.keys:
            self.hist[0] += 1
            return 0
        i = self.cache.get(key)
        if i is None:
            best, bd = 0, None
            for n in range(16):
                if n == 0 and not self.black_bg:
                    continue
                d = _dist(key, PALETTE[n])
                if bd is None or d < bd:
                    best, bd = n, d
            i = best
            self.cache[key] = i
        if PALETTE[i] == key:
            self.exact += 1
        else:
            self.snapped += 1
            if key == (0, 0, 0) and i == 11:
                self.black_to_dark += 1
            self.worst = max(self.worst, _dist(key, PALETTE[i]))
        self.hist[i] += 1
        return i


# --------------------------------------------------------------------------- тайлы
def cut_tiles(grid, w, h, mode):
    """grid[y][x] -> (tw, th, список тайлов (bytes из 64 индексов)) в нужном порядке; картинку дополняет цветом 0 до целого числа клеток."""
    bw, bh = {"sprites16": (16, 16), "sprites8x16": (8, 16)}.get(mode, (8, 8))
    pw, ph = -(-w // bw) * bw, -(-h // bh) * bh
    pad_note = (pw != w or ph != h)
    get = lambda x, y: grid[y][x] if x < w and y < h else 0

    def tile_at(x0, y0):
        return bytes(get(x0 + x, y0 + y) for y in range(8) for x in range(8))

    tiles = []
    if mode in ("sprites16", "sprites8x16"):
        for by in range(0, ph, bh):
            for bx in range(0, pw, bw):
                for oy in range(0, bh, 8):                 # внутри блока тайлы по строкам: t, t+1 / t+2, t+3
                    for ox in range(0, bw, 8):
                        tiles.append(tile_at(bx + ox, by + oy))
    else:
        for ty in range(0, ph, 8):
            for tx in range(0, pw, 8):
                tiles.append(tile_at(tx, ty))
    return pw // 8, ph // 8, tiles, pad_note


def pack_tile(t):
    out = bytearray()
    for y in range(8):
        for x in range(0, 8, 2):
            out.append((t[y * 8 + x] << 4) | t[y * 8 + x + 1])
    return bytes(out)


def unpack_tile(d):
    t = bytearray()
    for b in d:
        t.append(b >> 4)
        t.append(b & 15)
    return bytes(t)


_MASK = sum(1 << (4 * i) for i in range(64))


def _tile_int(t):
    v = 0
    for c in t:
        v = (v << 4) | c
    return v


def _tdist(a, b):
    x = a ^ b
    x = (x | (x >> 1) | (x >> 2) | (x >> 3)) & _MASK
    return bin(x).count("1")


def merge_down(uniq, counts, limit):
    """Объединять самые редкие тайлы с ближайшими по картинке, пока не останется limit штук.
    uniq: список bytes, counts: сколько раз встречается. Возвращает (remap, потери по пикселям): remap[i] = новый индекс в сжатом списке."""
    n = len(uniq)
    alive = list(range(n))
    ints = [_tile_int(t) for t in uniq]
    cnt = list(counts)
    target = list(range(n))
    lost = 0
    while len(alive) > limit:
        victim = min(alive, key=lambda i: (cnt[i], i))
        alive.remove(victim)
        best, bd = None, None
        for j in alive:
            d = _tdist(ints[victim], ints[j])
            if bd is None or d < bd or (d == bd and cnt[j] > cnt[best]):
                best, bd = j, d
        cnt[best] += cnt[victim]
        lost += bd * cnt[victim]
        for i in range(n):
            if target[i] == victim:
                target[i] = best
    newidx = {old: k for k, old in enumerate(alive)}
    return [newidx[target[i]] for i in range(n)], [uniq[i] for i in alive], lost


def render_preview(tiles_data, first, mapw, maph, cells, scale, bg):
    """Собрать картинку из ПРОЧИТАННЫХ обратно TIL/MAP (проверка, что файлы верны)."""
    pic = [[bg] * (mapw * 8) for _ in range(maph * 8)]
    for cy in range(maph):
        for cx in range(mapw):
            k = cells[cy * mapw + cx]
            if k == 0 or not (first <= k < first + len(tiles_data)):
                continue
            t = unpack_tile(tiles_data[k - first])
            for y in range(8):
                for x in range(8):
                    c = t[y * 8 + x]
                    if c:
                        pic[cy * 8 + y][cx * 8 + x] = PALETTE[c]
    if scale > 1:
        pic = [[px for px in row for _ in range(scale)] for row in pic for _ in range(scale)]
    return pic


def main():
    ap = argparse.ArgumentParser(description="PNG -> тайлы и карта для Siberian OS (описание режимов и формата файлов - ниже)",
                                 formatter_class=argparse.RawDescriptionHelpFormatter, epilog=__doc__)
    ap.add_argument("png", nargs="?", help="исходная картинка PNG")
    ap.add_argument("base", nargs="?", help="имя результата без расширения (по умолчанию - по имени PNG, до 8 букв/цифр: формат 8.3)")
    g = ap.add_mutually_exclusive_group()
    g.add_argument("--sheet", action="store_true", help="лист тайлов: каждая клетка 8x8 - отдельный тайл, без склейки, без карты")
    g.add_argument("--sprites8x16", action="store_true", help="лист спрайтов 8x16: по 2 тайла на блок (верх, низ; для gfx_sprite с H2), без карты")
    g.add_argument("--sprites16", action="store_true", help="лист спрайтов 16x16: по 4 тайла на блок (для gfx_sprite с W2|H2), без карты")
    ap.add_argument("--first", type=int, default=1, help="номер первого тайла (1..255, по умолчанию 1)")
    ap.add_argument("--merge", action="store_true", help="если разных тайлов больше, чем влезает: слить самые редкие с похожими (с потерей точности)")
    ap.add_argument("--black", choices=("dark", "bg"), default="dark", help="чёрный: dark = тёмно-серый контур (по умолчанию), bg = фон (цвет 0)")
    ap.add_argument("--key", action="append", default=[], metavar="RRGGBB", help="этот цвет = фон (цвет 0); можно несколько раз")
    ap.add_argument("--alpha", type=int, default=128, help="пиксели с прозрачностью ниже этого значения = фон (по умолчанию 128)")
    ap.add_argument("--attr", metavar="PNG", help="картинка свойств клеток того же размера (цвет = свойство, см. ниже)")
    ap.add_argument("--preview-attr", action="store_true", help="в предпросмотре обвести клетки со свойствами цветной рамкой")
    ap.add_argument("--attr-template", metavar="PNG", help="записать заготовку для --attr: картинка того же размера, где все нарисованные клетки белые (твёрдые); её удобно докрасить в редакторе")
    ap.add_argument("--auto-solid", action="store_true", help="клетки с картинкой без свойства считать твёрдыми")
    ap.add_argument("--out-dir", default=".", help="куда записать результат")
    ap.add_argument("--preview", metavar="PNG", help="сохранить картинку из получившихся файлов (проверить глазами)")
    ap.add_argument("--scale", type=int, default=2, help="увеличение предпросмотра (по умолчанию 2)")
    ap.add_argument("--preview-bg", default="005A5A", metavar="RRGGBB", help="цвет фона в предпросмотре (по умолчанию бирюзовый, как на плате)")
    ap.add_argument("--palette", metavar="PNG", help="не конвертировать, а записать PNG с палитрой платы (16 цветов с номерами) для рисования")
    args = ap.parse_args()

    if args.palette:
        sw = 32
        rows = []
        for i in range(16):
            for _ in range(sw):
                rows.append([PALETTE[i]] * sw if i else [PREVIEW_BG] * sw)
        # палитра столбиком 32x(16*32)
        write_png(args.palette, sw, 16 * sw, rows)
        print("Палитра платы записана в", args.palette, "(сверху вниз: цвета 0..15; цвет 0 - фон, показан бирюзовым)")
        for i, n in enumerate(PAL_NAMES):
            print("  %2d  #%02X%02X%02X  %s" % (i, PALETTE[i][0], PALETTE[i][1], PALETTE[i][2], n))
        return 0

    if not args.png:
        print("ОШИБКА: укажи PNG-файл (python3 png2tiles.py level.png LEVEL1)")
        return 2
    if not (1 <= args.first <= 255):
        print("ОШИБКА: --first должен быть от 1 до 255")
        return 2
    keys = []
    for k in args.key:
        try:
            v = int(k.lstrip("#"), 16)
            keys.append(((v >> 16) & 255, (v >> 8) & 255, v & 255))
        except ValueError:
            print("ОШИБКА: цвет %r не похож на RRGGBB" % k)
            return 2
    try:
        pbg = int(args.preview_bg.lstrip("#"), 16)
        pbg = ((pbg >> 16) & 255, (pbg >> 8) & 255, pbg & 255)
    except ValueError:
        print("ОШИБКА: --preview-bg должен быть RRGGBB")
        return 2

    try:
        w, h, px = read_png(args.png)
    except (OSError, PngError) as e:
        print("ОШИБКА чтения %s: %s" % (args.png, e))
        return 2

    base = args.base or os.path.splitext(os.path.basename(args.png))[0]
    clean = "".join(c for c in base.upper() if c.isalnum() and c.isascii() or c == "_")[:8] or "OUT"
    if clean != base:
        print("Имя результата: %s (формат 8.3: только латинские буквы/цифры, до 8 знаков)" % clean)
    base = clean

    q = Quantizer(args.black == "bg", keys, args.alpha)
    grid = [[q.index(px[y * w + x]) for x in range(w)] for y in range(h)]

    mode = "sprites16" if args.sprites16 else ("sprites8x16" if args.sprites8x16 else ("sheet" if args.sheet else "map"))
    tw, th, tiles, padded = cut_tiles(grid, w, h, mode)
    print("Картинка %dx%d -> %dx%d клеток%s" % (w, h, tw, th, " (края дополнены фоном до целых клеток)" if padded else ""))
    total = q.exact + q.snapped
    if total:
        print("Цвета: точно из палитры %d%%, подогнано к ближайшему %d%%, прозрачных/фон %d пикс." %
              (100 * q.exact // total, 100 * q.snapped // total, q.hist[0]))
    if q.snapped and q.snapped * 10 > total:
        print("  Подсказка: много цветов не из палитры платы. Нарисуй палитрой платы (--palette pal.png) или проверь --preview.")
    if q.black_to_dark:
        print("  %d пикс. чистого чёрного стали тёмно-серым (цвет 11). Если это фон, запусти с --black bg." % q.black_to_dark)

    outdir = args.out_dir
    os.makedirs(outdir, exist_ok=True)
    first = args.first
    til_path = os.path.join(outdir, base + ".TIL")
    map_path = os.path.join(outdir, base + ".MAP")
    lost = 0

    if mode == "map":
        order = []
        uniq = []
        counts = []
        seen = {}
        cells = []
        blank = bytes(64)
        for t in tiles:
            if t == blank:
                cells.append(-1)
                continue
            i = seen.get(t)
            if i is None:
                i = len(uniq)
                seen[t] = i
                uniq.append(t)
                counts.append(0)
            counts[i] += 1
            cells.append(i)
        limit = 256 - first
        print("Разных тайлов: %d (пустые клетки не считаются), помещается: %d" % (len(uniq), limit))
        if len(uniq) > limit:
            if not args.merge:
                print("ОШИБКА: разных тайлов больше, чем влезает (%d > %d)." % (len(uniq), limit))
                print("  Что делать: упростить картинку (повторять клетки, меньше шума), или запустить с --merge (похожие тайлы склеятся), или")
                print("  разбить уровень на части (отдельный набор тайлов на каждую часть, --first сдвигает нумерацию).")
                return 1
            remap, uniq, lost = merge_down(uniq, counts, limit)
            cells = [(-1 if c < 0 else remap[c]) for c in cells]
            print("  --merge: тайлов стало %d, изменено примерно %d пикселей" % (len(uniq), lost))
        mapcells = bytes(0 if c < 0 else first + c for c in cells)
        if args.attr_template:
            tpl = [[(255, 255, 255, 255) if mapcells[cy * tw + cx] else (0, 0, 0, 0) for cx in range(tw) for _ in range(8)]
                   for cy in range(th) for _ in range(8)]
            write_png_rgba(args.attr_template, tw * 8, th * 8, tpl)
            print("Заготовка свойств записана: %s (белое = твёрдое; докрась: красное = опасное, жёлтое = монета, зелёное = лестница, голубое = платформа снизу вверх, фиолетовое = старт)" % args.attr_template)
        attr_block = b""
        if args.attr or args.auto_solid:
            attr = [0] * (tw * th)
            if args.attr:
                try:
                    aw, ah, apx = read_png(args.attr)
                except (OSError, PngError) as e:
                    print("ОШИБКА чтения %s: %s" % (args.attr, e))
                    return 2
                if (aw, ah) != (w, h):
                    print("ОШИБКА: картинка свойств %dx%d, а уровня %dx%d - размеры должны совпадать" % (aw, ah, w, h))
                    return 2
                aq = Quantizer(False, [], args.alpha)
                unknown = 0
                for cy in range(th):
                    for cx in range(tw):
                        cnt = {}
                        for y in range(cy * 8, min(cy * 8 + 8, h)):
                            for x in range(cx * 8, min(cx * 8 + 8, w)):
                                if apx[y * w + x][3] >= args.alpha:
                                    ci = aq.index(apx[y * w + x])
                                    cnt[ci] = cnt.get(ci, 0) + 1
                        cnt.pop(0, None)
                        if cnt:
                            ci = max(cnt, key=lambda k: (cnt[k], -k))
                            if ci in ATTR_BY_COLOR:
                                attr[cy * tw + cx] = ATTR_BY_COLOR[ci]
                            else:
                                unknown += 1
                if unknown:
                    print("  Внимание: в %d клетках картинки свойств цвет не из списка (белый, красный, жёлтый, зелёный, голубой, фиолетовый) - клетки без свойства" % unknown)
            if args.auto_solid:
                for i in range(tw * th):
                    if attr[i] == 0 and mapcells[i] != 0:
                        attr[i] = 1
            attr_block = b"ATTR" + bytes(attr)
            print("Свойства клеток: " + ", ".join("%s %d" % (n, sum(1 for a in attr if a & b)) for b, n in ATTR_NAMES))
            if sum(1 for a in attr if a & 32) > 1:
                print("  Внимание: клеток START больше одной - игра возьмёт первую (слева сверху)")
        til_body = b"".join(pack_tile(t) for t in uniq)
        with open(til_path, "wb") as f:
            f.write(b"STIL" + struct.pack("<BBH", first, len(uniq), 0) + til_body)
        with open(map_path, "wb") as f:
            f.write(b"SMAP" + struct.pack("<HH", tw, th) + mapcells + attr_block)
        print("Записано: %s (%d тайлов, номера %d..%d), %s (%dx%d клеток, %d байт)" %
              (til_path, len(uniq), first, first + len(uniq) - 1 if uniq else first, map_path, tw, th, len(mapcells) + len(attr_block)))
    else:
        if len(tiles) > 256 - first:
            print("ОШИБКА: тайлов %d, а влезает %d (при --first %d). Сделай картинку меньше или набор из нескольких файлов." %
                  (len(tiles), 256 - first, first))
            return 1
        with open(til_path, "wb") as f:
            f.write(b"STIL" + struct.pack("<BBH", first, len(tiles), 0) + b"".join(pack_tile(t) for t in tiles))
        print("Записано: %s (%d тайлов, номера %d..%d)" % (til_path, len(tiles), first, first + len(tiles) - 1))
        if mode == "sprites8x16":
            print("  Спрайтов 8x16: %d. Спрайт k: gfx_sprite(id, x, y, %d + 2*k, SIB_SPR_VISIBLE|SIB_SPR_H2)" % (len(tiles) // 2, first))
        if mode == "sprites16":
            print("  Спрайтов 16x16: %d. Спрайт k: gfx_sprite(id, x, y, %d + 4*k, SIB_SPR_VISIBLE|SIB_SPR_W2|SIB_SPR_H2)" % (len(tiles) // 4, first))
        cells = None

    if args.preview:
        with open(til_path, "rb") as f:
            blob = f.read()
        fm, first_r, cnt, _ = struct.unpack("<4sBBH", blob[:8])
        data = [blob[8 + 32 * i:8 + 32 * (i + 1)] for i in range(cnt)]
        if mode == "map":
            with open(map_path, "rb") as f:
                mb = f.read()
            mw, mh = struct.unpack("<HH", mb[4:8])
            cl = list(mb[8:8 + mw * mh])
            pic = render_preview(data, first_r, mw, mh, cl, max(1, args.scale), pbg)
            if args.preview_attr and mb[8 + mw * mh:12 + mw * mh] == b"ATTR":
                at = mb[12 + mw * mh:12 + 2 * mw * mh]
                sc = max(1, args.scale)
                col = {1: (255, 255, 255), 2: (255, 0, 0), 4: (255, 255, 0), 8: (0, 255, 0), 16: (0, 160, 255), 32: (255, 0, 255)}
                for i, a in enumerate(at):
                    for bit, c in col.items():
                        if a & bit:
                            x0, y0 = (i % mw) * 8 * sc, (i // mw) * 8 * sc
                            for k in range(8 * sc):                      # рамка клетки цветом свойства
                                for (xx, yy) in ((x0 + k, y0), (x0 + k, y0 + 8 * sc - 1), (x0, y0 + k), (x0 + 8 * sc - 1, y0 + k)):
                                    pic[yy][xx] = c
        elif mode in ("sprites16", "sprites8x16"):
            bwt, bht = (2, 2) if mode == "sprites16" else (1, 2)
            nsp = len(data) // (bwt * bht)
            per_line = max(1, min(16 // bwt, nsp))
            lines = -(-nsp // per_line)
            cl = [0] * (per_line * bwt * lines * bht)
            for k in range(nsp):
                bx, by = (k % per_line) * bwt, (k // per_line) * bht
                for q in range(bwt * bht):
                    cl[(by + q // bwt) * per_line * bwt + bx + q % bwt] = first_r + bwt * bht * k + q
            pic = render_preview(data, first_r, per_line * bwt, lines * bht, cl, max(1, args.scale), pbg)
        else:
            per_row = max(1, min(16, len(data)))
            rows_n = -(-len(data) // per_row)
            cl = [first_r + k if k < len(data) else 0 for k in range(per_row * rows_n)]
            pic = render_preview(data, first_r, per_row, rows_n, cl, max(1, args.scale), pbg)
        write_png(args.preview, len(pic[0]), len(pic), pic)
        print("Предпросмотр: %s" % args.preview)
    return 0


if __name__ == "__main__":
    sys.exit(main())
