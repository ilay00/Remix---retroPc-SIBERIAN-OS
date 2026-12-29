/* SPRVIEW: просмотр файла спрайтов .SPR (делает tools/png2spr.py).   SPRVIEW имя     (имя без .SPR)
 *   - все кадры файла в ряд (как будут выглядеть на экране в натуральную величину), под ними выбранный кадр на клетчатом фоне (видна прозрачность);
 *   - стрелки Влево/Вправо: выбрать кадр; Пробел: зеркало по горизонтали; A: анимация (все кадры подряд); B: спрайт ЗА фоном (виден только на цвете 0);
 *   - 1..4: палитра спрайта (1 как есть, 2 красный<->зелёный, 3 вспышка (всё белое), 4 синий вместо светло-серого); F8 (на клавиатуре ESP32): набор цветов; ESC: выход.
 * Скорость линка не меняется (115200): так просмотрщик работает и на плохих проводах. */
#include "siberian_api.h"
#include "sibgfx8.h"

#ifndef SPRVIEW_BUF
#define SPRVIEW_BUF ((void *)(uintptr_t)0x41000000u)      /* SCRATCH */
#endif
#define SCRATCH_MAX  (256u * 1024u)
#define ID_ROW  0                 /* 0..31: кадры в ряд */
#define ID_SEL  40                /* выбранный кадр на фоне */
#define MAXROW  32

static sg8_sprfile_t sf;
static char path[32];

static void put2(char *o, int v, int w)
{
    for (int i = w - 1; i >= 0; i--) { o[i] = (char)('0' + v % 10); v /= 10; if (!v) { for (int k = i - 1; k >= 0; k--) o[k] = ' '; break; } }
}

int app_main(const siberian_api_t *api, const char *args)
{
    int nlen = 0, n, sel = 0, hflip = 0, behind = 0, anim = 0, pal = 0, key, tick = 0, i;
    char hud[48];
    uint8_t chk[32];
    if (sg8_init(api) != 0) { api->con_puts("?NEED API V8  (UPDATE KERNEL)\n"); return 3; }
    while (args && *args == ' ') args++;
    while (args && args[nlen] && args[nlen] != ' ' && args[nlen] != '.' && nlen < 8) nlen++;
    if (!nlen) { api->con_puts("SPRVIEW NAME   (shows NAME.SPR made by png2spr.py)\n"); return 3; }
    for (i = 0; i < nlen; i++) { char c = args[i]; path[i] = (c >= 'a' && c <= 'z') ? (char)(c - 32) : c; }
    path[nlen] = '.'; path[nlen + 1] = 'S'; path[nlen + 2] = 'P'; path[nlen + 3] = 'R'; path[nlen + 4] = 0;

    sg8_open();
    sg8_split(1);
    n = sg8_load_spr(path, SPRVIEW_BUF, SCRATCH_MAX, &sf);
    if (n < 0) {
        sg8_close();
        api->con_open(0);
        api->con_puts(n == -1 ? "?FILE NOT FOUND\n" : n == -3 ? "?FILE TOO BIG\n" : "?NOT A SPR FILE\n");
        return 3;
    }
    if (n > SG8_MAXFRAMES) n = SG8_MAXFRAMES;

    /* клетчатый фон под выбранным кадром: тайл 1 = шахматка цветов 11 и 12 (на цвете 0 фона виден фон экрана - его меняет F5) */
    for (i = 0; i < 32; i++) chk[i] = (uint8_t)((((i >> 2) & 1) ? 0xBC : 0xCB));
    sg8_bg_def(1, chk);
    sg8_fill(8, 11, 22, 10, 1);
    sg8_pal_swap1(1, 12, 2); sg8_pal_swap1(2, 15, 14);          /* палитры: 1 серый->красный, 2 светло-серый->голубой */
    sg8_pal_flash(3, 1);
    {
        uint8_t m[16];
        for (i = 0; i < 16; i++) m[i] = (uint8_t)i;
        m[2] = 5; m[5] = 2;                                       /* палитра 4: красный <-> зелёный */
        sg8_pal_def(4, m);
    }
    for (i = 0; i < n && i < MAXROW; i++) sg8_spr_reserve(ID_ROW + i, sf.f[i].w, sf.f[i].h);
    sg8_spr_reserve(ID_SEL, 4, 4);
    sg8_sync();

    for (;;) {
        int x = 8, y = 20, rowh = 0;
        while ((key = api->getkey()) >= 0) {
            if (key & SIB_KEY_RELEASE) continue;
            if (key == 0x1B) goto done;
            if (key == SIB_KEY_RIGHT) { sel = (sel + 1) % n; anim = 0; }
            if (key == SIB_KEY_LEFT) { sel = (sel + n - 1) % n; anim = 0; }
            if (key == ' ') hflip = !hflip;
            if (key == 'a' || key == 'A') anim = !anim;
            if (key == 'b' || key == 'B') behind = !behind;
            if (key >= '1' && key <= '4') pal = key == '1' ? 0 : key == '2' ? 1 : key == '3' ? 3 : 4;
        }
        tick++;
        if (anim && (tick % 12) == 0) sel = (sel + 1) % n;
        /* ряд всех кадров: переносим на следующую строку, если не помещается */
        for (i = 0; i < n && i < MAXROW; i++) {
            int w = sf.f[i].w * 8, h = sf.f[i].h * 8;
            if (x + w > 300) { x = 8; y += rowh + 4; rowh = 0; }
            sg8_spr(ID_ROW + i, x, y, sf.f[i].tile, SG8_VISIBLE | (i == sel ? 0 : 0), sf.f[i].w, sf.f[i].h, pal);
            x += w + 4; if (h > rowh) rowh = h;
        }
        sg8_spr(ID_SEL, 152 - sf.f[sel].w * 4, 128 - sf.f[sel].h * 4, sf.f[sel].tile,
                SG8_VISIBLE | (hflip ? SG8_HFLIP : 0) | (behind ? SG8_BEHIND : 0), sf.f[sel].w, sf.f[sel].h, pal);
        for (i = 0; i < 48; i++) hud[i] = ' ';
        hud[0] = 'F'; hud[1] = 'R'; hud[2] = 'A'; hud[3] = 'M'; hud[4] = 'E';
        put2(hud + 6, sel + 1, 2); hud[8] = '/'; put2(hud + 9, n, 2);
        put2(hud + 12, sf.f[sel].w * 8, 2); hud[14] = 'X'; put2(hud + 15, sf.f[sel].h * 8, 2);
        hud[18] = 'T'; hud[19] = 'I'; hud[20] = 'L'; hud[21] = 'E'; put2(hud + 22, sf.f[sel].tile, 4);
        hud[28] = 'P'; hud[29] = 'A'; hud[30] = 'L'; hud[31] = (char)('1' + (pal == 0 ? 0 : pal == 1 ? 1 : pal == 3 ? 2 : 3));
        hud[33] = 0;
        api->con_print_at(0, 0, 1, hud);
        sg8_sync();
    }
done:
    sg8_close();
    return 1;
}
