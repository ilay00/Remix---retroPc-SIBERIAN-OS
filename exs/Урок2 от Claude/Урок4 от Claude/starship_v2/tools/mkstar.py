#!/usr/bin/env python3
"""mkstar.py - собирает листы спрайтов для игры STARSHOT из ТВОИХ картинок (корабль, пламя, камни, пуля, взрыв) и запускает png2spr.py.

    python3 mkstar.py ПАПКА_С_КАРТИНКАМИ [ВЫХОДНАЯ_ПАПКА]

Берёт из ПАПКИ (имена как у тебя):
    collectiA.png   корабль 32x16, нос вправо                     -> STSHIP.SPR   1 кадр 32x16
    frt.png         пламя двигателя, 3 кадра в ряд               -> STFLAME.SPR  3 кадра 32x8   (яркая часть справа, у сопла)
    stn1.png stn2.png wall1.png   камни                            -> STROCK.SPR   12 кадров 32x32 (3 камня x 4 поворота), STROCKS.SPR 12 кадров 16x16
    BulletRev.png   пуля 16x8                                      -> STBUL.SPR    1 кадр 16x8
    filse.png Fast1sS.png   вспышка и взрыв                         -> STBOOM.SPR   4 кадра 32x32
    stn1.png        БОСС: большой камень 64x64 с глазами (рисуется тут) -> STBOSS.SPR   4 кадра 32x32 (углы: верх-лево, верх-право, низ-лево, низ-право)
    (рисуется в скрипте) иконки бонусов: щит, тройной выстрел, жизнь -> STBONUS.SPR  3 кадра 16x16
    moon.png        планета для 2 уровня 64x64                     -> STPLAN.SPR   4 кадра 32x32 (так же, 4 угла)
    (рисуется в скрипте) голубое кольцо щита 32x32                 -> STSHLD.SPR  1 кадр
Каждый файл .SPR получает свой диапазон тайлов (--first), диапазоны не пересекаются; номера тайлов и размеры кадров лежат в NAME.H рядом.
Дальше:   python3 sibsend.py auto STSHIP.SPR STFLAME.SPR STROCK.SPR STROCKS.SPR STBUL.SPR STBOOM.SPR
Нужны Python 3.8+ и pillow; рядом лежат png2spr.py и png2tiles.py.
"""
import os
import subprocess
import sys

try:
    from PIL import Image, ImageEnhance, ImageDraw
except ImportError:
    sys.exit("Нужна библиотека:  pip install pillow")

HERE = os.path.dirname(os.path.abspath(__file__))


def load(folder, name):
    return Image.open(os.path.join(folder, name)).convert("RGBA")


def fit(im, w, h, resample=Image.LANCZOS):
    """вписать в w x h без искажений, по центру"""
    s = min(w / im.width, h / im.height)
    nw, nh = max(1, round(im.width * s)), max(1, round(im.height * s))
    r = im.resize((nw, nh), resample)
    out = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    out.alpha_composite(r, ((w - nw) // 2, (h - nh) // 2))
    return out


def drop_light_bg(im, lum=225):
    """убрать светлый фон, связанный с краем картинки (у некоторых рисунков вместо прозрачности белый фон)"""
    im = im.copy(); px = im.load(); w, h = im.size
    def light(x, y):
        r, g, b, a = px[x, y]
        return a > 0 and (r + g + b) / 3 >= lum
    stack = [(x, y) for x in range(w) for y in (0, h - 1)] + [(x, y) for y in range(h) for x in (0, w - 1)]
    seen = set()
    while stack:
        x, y = stack.pop()
        if (x, y) in seen or not (0 <= x < w and 0 <= y < h) or not light(x, y):
            continue
        seen.add((x, y)); px[x, y] = (0, 0, 0, 0)
        stack += [(x + 1, y), (x - 1, y), (x, y + 1), (x, y - 1)]
    return im


def contrast(im, k):
    r = ImageEnhance.Contrast(im.convert("RGB")).enhance(k).convert("RGBA")
    r.putalpha(im.getchannel("A"))
    return r


def crop_alpha(im, thr=40):
    a = im.getchannel("A").point(lambda v: 255 if v >= thr else 0)
    box = a.getbbox()
    return im.crop(box) if box else im


def blobs_x(im, thr=128, gap=6):
    """границы кадров в ряду: колонки с непрозрачными точками, разделённые пустым промежутком >= gap"""
    a = im.getchannel("A")
    cols = [sum(1 for y in range(im.height) if a.getpixel((x, y)) >= thr) >= 2 for x in range(im.width)]
    res, start, last = [], None, None
    for x, on in enumerate(cols):
        if on:
            if start is None:
                start = x
            last = x
        elif start is not None and x - last >= gap:
            res.append((start, last + 1)); start = None
    if start is not None:
        res.append((start, last + 1))
    return res


def sheet(frames, cw, ch):
    sh = Image.new("RGBA", (cw * len(frames), ch), (0, 0, 0, 0))
    for i, f in enumerate(frames):
        sh.alpha_composite(f, (i * cw, 0))
    return sh


def run_png2spr(png, name, cw, ch, first, out, extra=()):
    cmd = [sys.executable, os.path.join(HERE, "png2spr.py"), os.path.abspath(png), name, "--cell", "%dx%d" % (cw, ch),
           "--first", str(first), "--header", "--preview", name + "_prev.png", "--dither", "none"] + list(extra)
    print(" ".join(cmd))
    subprocess.check_call(cmd, cwd=out)      # png2spr кладёт NAME.SPR / NAME.H в текущий каталог


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    src = sys.argv[1]
    out = os.path.abspath(sys.argv[2]) if len(sys.argv) > 2 else os.path.join(src, "star_out")
    os.makedirs(out, exist_ok=True)
    tmp = os.path.join(out, "sheets"); os.makedirs(tmp, exist_ok=True)
    first = 0
    # 1. корабль 32x16 как есть
    ship = fit(load(src, "collectiA.png"), 32, 16, Image.NEAREST)
    p = os.path.join(tmp, "STSHIP.png"); sheet([ship], 32, 16).save(p)
    run_png2spr(p, "STSHIP", 32, 16, first, out); first += 8
    # 2. пламя: 3 кадра из frt.png, один масштаб на все, яркий конец у правого края
    fr = load(src, "frt.png")
    boxes = blobs_x(fr)
    if len(boxes) != 3:
        sys.exit("frt.png: ожидал 3 кадра пламени, нашёл %d: %s" % (len(boxes), boxes))
    parts = [crop_alpha(fr.crop((a, 0, b, fr.height))) for a, b in boxes]
    s = 32.0 / max(p_.width for p_ in parts)
    flames = []
    for im in parts:
        r = im.resize((max(1, round(im.width * s)), max(1, round(im.height * s))), Image.LANCZOS)
        cell = Image.new("RGBA", (32, 8), (0, 0, 0, 0))
        cell.alpha_composite(r, (32 - r.width, (8 - r.height) // 2))
        flames.append(cell)
    p = os.path.join(tmp, "STFLAME.png"); sheet(flames, 32, 8).save(p)
    run_png2spr(p, "STFLAME", 32, 8, first, out); first += 12
    # 3. камни: 3 вида x 4 поворота (0, 90, 180, 270)
    rocks_src = [crop_alpha(contrast(load(src, n), k)) for n, k in (("stn1.png", 1.4), ("stn2.png", 1.4), ("wall1.png", 2.2))]
    for size, name in ((32, "STROCK"), (16, "STROCKS")):
        frames = []
        for im in rocks_src:
            base = fit(im, size, size)
            for ang in (0, 90, 180, 270):
                frames.append(base.rotate(ang))
        p = os.path.join(tmp, name + ".png"); sheet(frames, size, size).save(p)
        run_png2spr(p, name, size, size, first, out)
        first += len(frames) * (size // 8) ** 2
    # 4. пуля 16x8
    bul = fit(load(src, "BulletRev.png"), 16, 8, Image.NEAREST)
    p = os.path.join(tmp, "STBUL.png"); sheet([bul], 16, 8).save(p)
    run_png2spr(p, "STBUL", 16, 8, first, out); first += 2
    # 5. взрыв: 4 кадра 32x32
    f1 = fit(crop_alpha(load(src, "filse.png")), 16, 16)
    big = crop_alpha(drop_light_bg(load(src, "Fast1sS.png")))
    f2 = fit(big, 24, 24); f3 = fit(big, 32, 32)
    f4 = f3.copy()
    px = f4.load()
    for y in range(32):
        for x in range(32):
            if (x + y) % 2 == 0:
                px[x, y] = (0, 0, 0, 0)
    frames = []
    for f in (f1, f2, f3, f4):
        c = Image.new("RGBA", (32, 32), (0, 0, 0, 0)); c.alpha_composite(f, ((32 - f.width) // 2, (32 - f.height) // 2)); frames.append(c)
    p = os.path.join(tmp, "STBOOM.png"); sheet(frames, 32, 32).save(p)
    run_png2spr(p, "STBOOM", 32, 32, first, out); first += 64
    # 6. босс: камень stn1 в 64x64, глаза и зубы дорисованы; режем на четыре угла 32x32
    boss = fit(crop_alpha(contrast(load(src, "stn1.png"), 1.4)), 64, 64)
    d = ImageDraw.Draw(boss)
    for ex in (17, 37):                                        # глаза: красный овал, жёлтый зрачок
        d.ellipse((ex, 22, ex + 11, 31), fill=(230, 20, 20, 255), outline=(255, 255, 255, 255))
        d.rectangle((ex + 4, 25, ex + 7, 28), fill=(255, 230, 0, 255))
    for i in range(7):                                         # зубы: зубчатая белая полоса
        x0 = 14 + i * 5
        d.polygon([(x0, 42), (x0 + 5, 42), (x0 + 2, 49)], fill=(255, 255, 255, 255))
    cells = [boss.crop((cx, cy, cx + 32, cy + 32)) for cy in (0, 32) for cx in (0, 32)]
    p = os.path.join(tmp, "STBOSS.png"); sheet(cells, 32, 32).save(p)
    run_png2spr(p, "STBOSS", 32, 32, first, out); first += 64
    # 7. иконки бонусов 16x16: щит, тройной выстрел, жизнь (синий диск и белое кольцо, чтобы читались на звёздах)
    icons = []
    for kind in ("shield", "triple", "life"):
        ic = Image.new("RGBA", (16, 16), (0, 0, 0, 0)); g = ImageDraw.Draw(ic)
        g.ellipse((0, 0, 15, 15), fill=(0, 0, 150, 255), outline=(255, 255, 255, 255))
        if kind == "shield":
            g.polygon([(4, 3), (11, 3), (11, 9), (8, 13), (4, 9)], fill=(0, 220, 255, 255), outline=(255, 255, 255, 255))
            g.line([(7, 5), (7, 10)], fill=(255, 255, 255, 255))
        elif kind == "triple":
            for yy in (4, 7, 10):
                g.rectangle((3, yy, 11, yy + 1), fill=(255, 230, 0, 255))
                g.point((12, yy), fill=(255, 255, 255, 255)); g.point((12, yy + 1), fill=(255, 255, 255, 255))
        else:
            for (hx, hy) in ((4, 4), (5, 4), (9, 4), (10, 4), (3, 5), (4, 5), (5, 5), (6, 5), (8, 5), (9, 5), (10, 5), (11, 5),
                             (3, 6), (4, 6), (5, 6), (6, 6), (7, 6), (8, 6), (9, 6), (10, 6), (11, 6),
                             (4, 7), (5, 7), (6, 7), (7, 7), (8, 7), (9, 7), (10, 7), (5, 8), (6, 8), (7, 8), (8, 8), (9, 8),
                             (6, 9), (7, 9), (8, 9), (7, 10)):
                g.point((hx, hy), fill=(255, 40, 40, 255))
        icons.append(ic)
    p = os.path.join(tmp, "STBONUS.png"); sheet(icons, 16, 16).save(p)
    run_png2spr(p, "STBONUS", 16, 16, first, out); first += 12
    # 8. планета для второго уровня из твоей moon.png: круг, 64x64, четыре угла
    moon = load(src, "moon.png")
    mw = moon.width
    mask = Image.new("L", moon.size, 0); ImageDraw.Draw(mask).ellipse((int(mw * 0.04), int(mw * 0.04), int(mw * 0.96), int(mw * 0.96)), fill=255)
    moon.putalpha(mask)
    pl = fit(crop_alpha(moon), 64, 64)
    cells = [pl.crop((cx, cy, cx + 32, cy + 32)) for cy in (0, 32) for cx in (0, 32)]
    p = os.path.join(tmp, "STPLAN.png"); sheet(cells, 32, 32).save(p)
    run_png2spr(p, "STPLAN", 32, 32, first, out); first += 64
    # 9. щит: голубое кольцо 32x32 вокруг корабля (рисуется тут)
    ring = Image.new("RGBA", (32, 32), (0, 0, 0, 0)); g = ImageDraw.Draw(ring)
    g.ellipse((0, 4, 31, 27), outline=(0, 230, 255, 255), width=2)
    g.arc((4, 7, 27, 24), 200, 260, fill=(255, 255, 255, 255), width=1)
    p = os.path.join(tmp, "STSHLD.png"); sheet([ring], 32, 32).save(p)
    run_png2spr(p, "STSHLD", 32, 32, first, out); first += 16
    print("\nвсего тайлов:", first, "из 1024")


if __name__ == "__main__":
    main()
