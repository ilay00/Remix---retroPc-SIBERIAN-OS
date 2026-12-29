/* BGVIEW ИМЯ: просмотр фона v8, сделанного конвертером png2bg.py (файлы ИМЯ.TL8 и ИМЯ.MP8 на карте).
 * До 1020 тайлов (4 страницы), карта любого размера, плавная прокрутка по обеим осям (стрелки), шапка в первой строке неподвижна.
 * Нужны ядро API v8 и скетч ESP32 v7 или новее (полосы параллакса не используются).
 *
 * Клавиши: стрелки - двигать камеру (при удержании плавно);  F - скорость 2 / 8 точек за кадр;  1..5 - скорость линка D1<->ESP32;  ESC - выход.
 * Шапка (строка 0) обновляется раз в секунду и при остановке: текст на ESP32 дорогой, лишний кадр ему не нужен.
 *
 * Как это устроено (годится как заготовка для игры):
 *   камера (cam_x, cam_y) в точках мира; окно ESP32 = столбцы 0..cols, строки SPLIT..rows (на один столбец и одну строку шире экрана, это кромка прокрутки);
 *   клетка окна (c, r) показывает клетку мира (cam_x/8 + c, cam_y/8 + r - SPLIT); sg8_scroll_px(-dx, -dy) двигает картинку, при смене клетки
 *   освободившиеся столбец и строка (справа/слева, снизу/сверху) дорисовываются из карты одним вызовом sg8_col16 / sg8_row16.
 *   За кадр камера сдвигается не больше чем на 8 точек по каждой оси - не больше одной смены клетки на ось. */
#include "siberian_api.h"
#include "sibgfx8.h"

#ifndef BGV_TIL_BUF
#define BGV_TIL_BUF ((void *)(uintptr_t)0x41000000u)       /* SCRATCH: сюда грузятся файлы (16 МБ свободны) */
#endif
#ifndef BGV_MAP_BUF
#define BGV_MAP_BUF ((void *)(uintptr_t)0x41100000u)
#endif
#define TIL_MAX 0x100000u
#define MAP_MAX 0x800000u
#define SPLIT   1                                           /* строк шапки */

/* для хост-теста */
volatile int bgview_cam_x, bgview_cam_y;
volatile int bgview_world_w, bgview_world_h;
const uint16_t *volatile bgview_map;

static const siberian_api_t *A;
static const uint16_t *wm;
static int ww, wh, cols_n, rows_n;

static void puts_(const char *s) { A->con_puts(s); }
static uint16_t tile_at(int x, int y) { return (x >= 0 && y >= 0 && x < ww && y < wh) ? wm[y * ww + x] : 0; }

static void get_row(uint16_t *dst, int wx, int wy, int n) { for (int i = 0; i < n; i++) dst[i] = tile_at(wx + i, wy); }
static void get_col(uint16_t *dst, int wx, int wy, int n) { for (int i = 0; i < n; i++) dst[i] = tile_at(wx, wy + i); }

static void draw_all(int cx, int cy)                        /* окно целиком с нуля */
{
    uint16_t row[80];
    for (int r = SPLIT; r <= rows_n; r++) {
        get_row(row, cx >> 3, (cy >> 3) + r - SPLIT, cols_n + 1);
        sg8_row16(0, r, row, cols_n + 1);
    }
}

static void draw_edges(int ocx, int ocy, int ncx, int ncy)  /* после sg8_scroll_px: дорисовать открывшиеся столбец и строку */
{
    uint16_t buf[80];
    int oc = ocx >> 3, nc = ncx >> 3, orr = ocy >> 3, nr = ncy >> 3;
    if (nc != oc) {
        int x = nc > oc ? cols_n : 0;
        get_col(buf, nc + x, nr, rows_n - SPLIT + 1);
        sg8_col16(x, SPLIT, buf, rows_n - SPLIT + 1);
    }
    if (nr != orr) {
        int y = nr > orr ? rows_n : SPLIT;
        get_row(buf, nc, nr + y - SPLIT, cols_n + 1);
        sg8_row16(0, y, buf, cols_n + 1);
    }
}

static void itoa_pad(char *o, int v, int w)
{
    for (int i = w - 1; i >= 0; i--) { o[i] = (char)('0' + v % 10); v /= 10; if (!v) { for (int k = i - 1; k >= 0; k--) o[k] = ' '; break; } }
}

int app_main(const siberian_api_t *api, const char *args)
{
    char tpath[16], mpath[16];
    int nlen = 0, nt, first = 1, i;
    A = api;
    if (sg8_init(api) != 0) { puts_("?NEED API V8  (UPDATE KERNEL)\n"); return 3; }
    while (args && *args == ' ') args++;
    while (args && args[nlen] && args[nlen] != ' ' && args[nlen] != '.' && nlen < 8) nlen++;
    if (!nlen) { puts_("USAGE: BGVIEW NAME   (E.G. BGVIEW NIGHT)\nNEEDS NAME.TL8 AND NAME.MP8 ON SD (MADE BY png2bg.py)\n"); return 3; }
    for (i = 0; i < nlen; i++) {
        char ch = args[i];
        if (ch >= 'a' && ch <= 'z') ch = (char)(ch - 32);
        tpath[i] = mpath[i] = ch;
    }
    tpath[nlen] = '.'; tpath[nlen + 1] = 'T'; tpath[nlen + 2] = 'L'; tpath[nlen + 3] = '8'; tpath[nlen + 4] = 0;
    mpath[nlen] = '.'; mpath[nlen + 1] = 'M'; mpath[nlen + 2] = 'P'; mpath[nlen + 3] = '8'; mpath[nlen + 4] = 0;

    cols_n = api->con_cols();
    if (cols_n > 79) cols_n = 79;
    rows_n = api->con_rows();
    if (rows_n > 60) rows_n = 60;

    wm = sg8_load_map(mpath, BGV_MAP_BUF, MAP_MAX, &ww, &wh);
    if (!wm) { puts_("?CANNOT LOAD OR BAD "); puts_(mpath); puts_("\n"); return 3; }
    bgview_map = wm; bgview_world_w = ww; bgview_world_h = wh;

    sg8_open();
    sg8_split(SPLIT);
    nt = sg8_load_til(tpath, BGV_TIL_BUF, TIL_MAX, &first);
    if (nt < 0) {
        sg8_close();
        api->con_open(0);
        puts_("?CANNOT LOAD OR BAD "); puts_(tpath); puts_("\n");
        return 3;
    }
    {
        int speed = sg8_link(4);
        int max_x = ww * 8 - cols_n * 8, max_y = wh * 8 - (rows_n - SPLIT) * 8;
        int cam_x = 0, cam_y = 0, step = 2, held_l = 0, held_r = 0, held_u = 0, held_d = 0, key;
        uint32_t t_fps = api->ticks_ms(), frames = 0, last_fps = 0, hud_t = 0;
        int hud_dirty = 1;
        char hud[80];
        if (max_x < 0) max_x = 0;
        if (max_y < 0) max_y = 0;

        draw_all(0, 0);
        sg8_sync();
        for (;;) {
            int dx = 0, dy = 0, nx, ny;
            while ((key = api->getkey()) >= 0) {
                if (key & SIB_KEY_RELEASE) {
                    int k = key & 0x7F;
                    if (k == SIB_KEY_LEFT) held_l = 0;
                    if (k == SIB_KEY_RIGHT) held_r = 0;
                    if (k == SIB_KEY_UP) held_u = 0;
                    if (k == SIB_KEY_DOWN) held_d = 0;
                    continue;
                }
                if (key == 0x1B) goto done;
                if (key == SIB_KEY_LEFT) held_l = 1;
                if (key == SIB_KEY_RIGHT) held_r = 1;
                if (key == SIB_KEY_UP) held_u = 1;
                if (key == SIB_KEY_DOWN) held_d = 1;
                if (key == 'f' || key == 'F') { step = step == 2 ? 8 : 2; hud_dirty = 1; }
                if (key >= '1' && key <= '5') { speed = sg8_set_link(key - '1'); hud_dirty = 1; }
            }
            if (held_r) dx += step;
            if (held_l) dx -= step;
            if (held_d) dy += step;
            if (held_u) dy -= step;
            nx = cam_x + dx; ny = cam_y + dy;
            if (nx < 0) nx = 0;
            if (nx > max_x) nx = max_x;
            if (ny < 0) ny = 0;
            if (ny > max_y) ny = max_y;
            if (nx != cam_x || ny != cam_y) {
                sg8_scroll_px(-(nx - cam_x), -(ny - cam_y));
                draw_edges(cam_x, cam_y, nx, ny);
                cam_x = nx; cam_y = ny;
                bgview_cam_x = nx; bgview_cam_y = ny;
                hud_dirty = 1;
            }
            sg8_sync();
            frames++;
            {
                uint32_t now = api->ticks_ms();
                if (now - t_fps >= 1000) { last_fps = frames * 1000 / (now - t_fps); frames = 0; t_fps = now; }
                if (hud_dirty && now - hud_t >= (uint32_t)((held_l | held_r | held_u | held_d) ? 1000 : 300)) {   /* текст на ESP32 дорогой: при движении раз в секунду, в покое быстрее */
                    static const char *const nm[5] = { "115K", "250K", "500K", "750K", "1500K" };
                    const char *s = nm[speed];
                    int k;
                    hud_dirty = 0; hud_t = now;
                    for (k = 0; k < 79; k++) hud[k] = ' ';
                    hud[0] = 'X'; itoa_pad(hud + 1, cam_x, 5);
                    hud[7] = 'Y'; itoa_pad(hud + 8, cam_y, 5);
                    hud[14] = 'T'; hud[15] = 'I'; hud[16] = 'L'; hud[17] = 'E'; hud[18] = 'S'; itoa_pad(hud + 19, nt, 4);
                    hud[24] = 'F'; hud[25] = 'P'; hud[26] = 'S'; itoa_pad(hud + 27, (int)last_fps, 3);
                    k = 31; hud[k++] = 'L'; hud[k++] = ':';
                    while (*s && k < 38) hud[k++] = *s++;
                    hud[cols_n] = 0;
                    api->con_print_at(0, 0, 1, hud);
                }
            }
        }
    }
done:
    sg8_close();
    api->con_open(0);
    return 1;
}
