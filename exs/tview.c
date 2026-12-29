/* TVIEW ИМЯ: просмотр уровня, сделанного конвертером png2tiles.py (файлы ИМЯ.TIL и ИМЯ.MAP на карте).
 * Стрелки двигают окно по карте на 1 клетку (при удержании - с повтором), ESC - выход.
 * Формат файлов описан в tools/png2tiles.py:  TIL = "STIL", u8 first, u8 count, u16 0, count*32 байта;  MAP = "SMAP", u16 w, u16 h, w*h байт. */
#include "siberian_api.h"

#define TIL_ADDR 0x41000000u            /* SCRATCH: сюда грузятся файлы (16 МБ свободны) */
#define MAP_ADDR 0x41010000u
#define MAP_MAX  0x400000u
#define ROWS     30
#define COLS_MAX 80

static const siberian_api_t *A;

static void puts_(const char *s) { A->con_puts(s); }

static void put_uint(uint32_t v)
{
    char t[11], o[12]; int n = 0, k = 0;
    do { t[n++] = (char)('0' + v % 10); v /= 10; } while (v);
    while (n) o[k++] = t[--n];
    o[k] = 0;
    puts_(o);
}

static int load_named(const char *name, int nlen, const char *ext, void *dst, uint32_t max)
{
    char path[16]; int i;
    for (i = 0; i < nlen; i++) path[i] = name[i];
    path[i++] = '.';
    while (*ext) path[i++] = *ext++;
    path[i] = 0;
    {
        int32_t n = A->fat_load(path, dst, max);
        if (n < 0) { puts_("?CANNOT LOAD "); puts_(path); puts_(n == -3 ? " (NOT FOUND)\n" : "\n"); return -1; }
        return (int)n;
    }
}

static uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }

int app_main(const siberian_api_t *api, const char *args)
{
    const uint8_t *til = (const uint8_t *)(uintptr_t)TIL_ADDR;
    const uint8_t *map = (const uint8_t *)(uintptr_t)MAP_ADDR;
    int nlen = 0, tn, mn, first, count, mw, mh, cols, i, ox = 0, oy = 0, redraw = 1, quit = 0;
    A = api;
    if (A->version < 7) { puts_("?NEED API V7\n"); return 3; }
    while (args && *args == ' ') args++;
    while (args && args[nlen] && args[nlen] != ' ' && args[nlen] != '.' && nlen < 8) nlen++;
    if (!nlen) { puts_("USAGE: TVIEW NAME   (E.G. TVIEW DEMO)\nNEEDS NAME.TIL AND NAME.MAP ON SD\n"); return 3; }
    tn = load_named(args, nlen, "TIL", (void *)(uintptr_t)TIL_ADDR, MAP_ADDR - TIL_ADDR);
    if (tn < 0) return 3;
    mn = load_named(args, nlen, "MAP", (void *)(uintptr_t)MAP_ADDR, MAP_MAX);
    if (mn < 0) return 3;
    if (tn < 8 || til[0] != 'S' || til[1] != 'T' || til[2] != 'I' || til[3] != 'L') { puts_("?BAD TIL FILE\n"); return 3; }
    first = til[4]; count = til[5];
    if (first < 1 || tn < 8 + 32 * count || first + count > 256) { puts_("?BAD TIL FILE\n"); return 3; }
    if (mn < 8 || map[0] != 'S' || map[1] != 'M' || map[2] != 'A' || map[3] != 'P') { puts_("?BAD MAP FILE\n"); return 3; }
    mw = rd16(map + 4); mh = rd16(map + 6);
    if (mw < 1 || mh < 1 || mn < 8 + mw * mh) { puts_("?BAD MAP FILE\n"); return 3; }
    puts_("TILES "); put_uint((uint32_t)count); puts_("  MAP "); put_uint((uint32_t)mw); puts_("X"); put_uint((uint32_t)mh); puts_("\n");

    cols = A->con_cols();
    if (cols > COLS_MAX) cols = COLS_MAX;
    A->gfx_open();
    for (i = 0; i < count; i++) A->gfx_tile_def(first + i, til + 8 + 32 * i);

    while (!quit) {
        int k;
        if (redraw) {
            int r, c;
            uint8_t row[COLS_MAX];
            for (r = 0; r < ROWS; r++) {
                for (c = 0; c < cols; c++) {
                    int x = ox + c, y = oy + r;
                    row[c] = (x < mw && y < mh) ? map[8 + y * mw + x] : 0;
                }
                A->gfx_row(0, r, row, cols);
            }
            A->gfx_sync();
            redraw = 0;
        }
        k = A->getkey();
        if (k < 0 || k >= 0x80) continue;                           /* отпускания клавиш не нужны */
        if (k == 0x1B) quit = 1;
        else if (k == SIB_KEY_RIGHT && ox < mw - cols) { ox++; redraw = 1; }
        else if (k == SIB_KEY_LEFT && ox > 0) { ox--; redraw = 1; }
        else if (k == SIB_KEY_DOWN && oy < mh - ROWS) { oy++; redraw = 1; }
        else if (k == SIB_KEY_UP && oy > 0) { oy--; redraw = 1; }
    }
    A->gfx_close();
    A->con_open(0);
    return 1;
}
