/* LVLDEMO: заготовка ПЕРВОГО УРОВНЯ из файлов. Нужны на карте: LEVEL.TL8 + LEVEL.MP8 (png2bg.py) и HERO.SPR (png2spr.py).
 * Стрелки влево/вправо - идти, стрелка вверх или пробел - прыжок, ESC - выход. Камера идёт за героем по горизонтали; карта должна быть шире экрана (иначе камера стоит).
 * Герой стоит на линии пола floor_y (в точках). Столкновений с предметами нет (только пол); их добавь сам (см. parallax.c: столбик).
 * Прыжок: скорость по Y в "точках x8" (дробная часть без float): толчок JUMP_V, каждый кадр +GRAV, пока не вернулись на пол.
 * Разбор по шагам - в документе "Урок 1". */
#include "siberian_api.h"
#include "sibgfx8.h"

#ifndef BUF_TIL                                        /* (в хост-тесте подменяются обычными массивами) */
#define BUF_TIL ((void *)(uintptr_t)0x41000000u)     /* SCRATCH: сюда грузятся файлы */
#define BUF_MAP ((void *)(uintptr_t)0x41100000u)
#define BUF_SPR ((void *)(uintptr_t)0x41800000u)
#endif
#define SPLIT   1                                      /* строк шапки: не едут */
#define JUMP_V  (-56)                                  /* начальная скорость прыжка вверх, 1/8 точки за кадр (-56 = 7 точек за кадр) */
#define GRAV    4                                      /* добавка скорости вниз за кадр, 1/8 точки (4 = 0.5 точки за кадр) */
#define GROUND_PX 16                                   /* толщина земли внизу картинки в точках (2 клетки): на ней стоит герой; подбери под свою картинку */

static const siberian_api_t *A;
static const uint16_t *wm;                             /* карта мира: ww x wh значений u16 */
static int ww, wh, cols_n, rows_n;
static int yoff;                                       /* на сколько клеток опустить карту, чтобы её низ лёг на низ экрана */
static int floor_y;                                    /* линия ног героя (точка по Y) */


/* почему файл не загрузился: повторяем чтение и печатаем причину (код возврата fat_load) */
static void why(const char *path, void *buf, uint32_t max)
{
    int32_t n = A->fat_load(path, buf, max);
    char num[12]; int k = 0, neg = n < 0; uint32_t v = neg ? (uint32_t)(-n) : (uint32_t)n;
    char t[11]; int m = 0;
    do { t[m++] = (char)('0' + v % 10); v /= 10; } while (v);
    if (neg) num[k++] = '-';
    while (m) num[k++] = t[--m];
    num[k] = 0;
    A->con_puts("?"); A->con_puts(path); A->con_puts(": ");
    if (n == -3) A->con_puts("NOT FOUND ON SD (SEND IT WITH sibsend.py)");
    else if (n == -4) A->con_puts("FILE TOO BIG FOR BUFFER");
    else if (n == -2 || n == -1) A->con_puts("SD READ ERROR");
    else if (n >= 0) A->con_puts("LOADED, BUT BAD FORMAT (WRONG KIND OF FILE?) SIZE ");
    else A->con_puts("ERROR CODE ");
    A->con_puts(num); A->con_puts("\n");
}

static uint16_t tile_at(int x, int y) { return (x >= 0 && y >= 0 && x < ww && y < wh) ? wm[y * ww + x] : 0; }

/* весь экран с нуля: клетка окна (c, r) показывает клетку мира (cam/8 + c, r - SPLIT) */
static void draw_all(int cam)
{
    uint16_t row[80];
    for (int r = SPLIT; r < rows_n; r++) {
        for (int c = 0; c <= cols_n; c++) row[c] = tile_at((cam >> 3) + c, r - SPLIT - yoff);
        sg8_row16(0, r, row, cols_n + 1);
    }
}

/* после sg8_scroll_px: дорисовать столбец, который открылся при смене клетки */
static void draw_edge(int old_cam, int new_cam)
{
    int oc = old_cam >> 3, nc = new_cam >> 3;
    uint16_t col[64];
    int x, n = rows_n - SPLIT;
    if (oc == nc) return;
    x = nc > oc ? cols_n : 0;                          /* вправо: открылся правый край; влево: левый */
    for (int i = 0; i < n; i++) col[i] = tile_at(nc + x, i - yoff);
    sg8_col16(x, SPLIT, col, n);
}

int app_main(const siberian_api_t *api, const char *args)
{
    sg8_sprfile_t hero;
    int cam = 0, hx = 40, held_l = 0, held_r = 0, face = 0, key, nt;
    int y8 = 0, vy8 = 0, on_ground = 1;                /* высота героя в 1/8 точки, скорость по Y, стоит ли на полу */
    (void)args;
    A = api;
    if (sg8_init(api) != 0) { api->con_puts("?NEED API V8\n"); return 3; }
    cols_n = api->con_cols(); if (cols_n > 79) cols_n = 79;
    rows_n = api->con_rows(); if (rows_n > 60) rows_n = 60;

    wm = sg8_load_map("EXS1.MP8", BUF_MAP, 0x400000, &ww, &wh);
    if (!wm) { why("EXS1.MP8", BUF_MAP, 0x400000); return 3; }

    yoff = (rows_n - SPLIT) - wh;                      /* карта ниже экрана (по высоте) - прижимаем её к низу, сверху остаётся фон */
    if (yoff < 0) yoff = 0;
    floor_y = rows_n * 8 - GROUND_PX;

    sg8_open();                                        /* 1. режим тайлов */
    sg8_split(SPLIT);                                  /* 2. шапка не едет */
    nt = sg8_load_til("EXS1.TL8", BUF_TIL, 0x100000, 0);      /* 3. тайлы фона на ESP32 */
    if (nt < 0) { sg8_close(); api->con_open(0); why("EXS1.TL8", BUF_TIL, 0x100000); return 3; }
    if (sg8_load_spr("GH16.SPR", BUF_SPR, 0x100000, &hero) < 0) { sg8_close(); api->con_open(0); why("GH16.SPR", BUF_SPR, 0x100000); return 3; }
    sg8_link(4);                                       /* 4. быстрый линк (сам откатится, если не выйдет) */
    draw_all(0);                                       /* 5. первый кадр */
    y8 = (floor_y - hero.f[0].h * 8) * 8;              /* верхний край героя, когда он стоит на полу */
    sg8_spr(0, hx, y8 / 8, hero.f[0].tile, SG8_VISIBLE, hero.f[0].w, hero.f[0].h, 0);
    sg8_sync();

    for (;;) {                                         /* 6. один оборот цикла = один кадр (50 в секунду) */
        int max_cam = ww * 8 - cols_n * 8, nx, flip, jump = 0, fl;
        if (max_cam < 0) max_cam = 0;
        while ((key = api->getkey()) >= 0) {           /* клавиши: нажатие и отпускание (бит 0x80) */
            if (key & SIB_KEY_RELEASE) {
                if ((key & 0x7F) == SIB_KEY_LEFT) held_l = 0;
                if ((key & 0x7F) == SIB_KEY_RIGHT) held_r = 0;
                continue;
            }
            if (key == 0x1B) goto done;
            if (key == SIB_KEY_LEFT) held_l = 1;
            if (key == SIB_KEY_RIGHT) held_r = 1;
            if (key == SIB_KEY_UP || key == ' ') jump = 1;
        }
        if (held_r) { hx += 2; face = 0; }
        if (held_l) { hx -= 2; face = 1; }
        if (hx < 0) hx = 0;
        if (hx > ww * 8 - 8) hx = ww * 8 - 8;
        if (jump && on_ground) { vy8 = JUMP_V; on_ground = 0; }      /* прыжок: толчок вверх, только если стоим */
        vy8 += GRAV;                                   /* тяжесть тянет вниз */
        y8 += vy8;
        fl = (floor_y - hero.f[0].h * 8) * 8;          /* пол: сюда падаем */
        if (y8 >= fl) { y8 = fl; vy8 = 0; on_ground = 1; } else on_ground = 0;
        nx = hx - (cols_n * 8) / 2;                    /* камера держит героя в середине экрана */
        if (nx < 0) nx = 0;
        if (nx > max_cam) nx = max_cam;
        if (nx > cam + 8) nx = cam + 8;                /* не больше 8 точек за кадр: одна смена клетки */
        if (nx < cam - 8) nx = cam - 8;
        if (nx != cam) { sg8_scroll_px(-(nx - cam), 0); draw_edge(cam, nx); cam = nx; }
        flip = face ? SG8_HFLIP : 0;
        sg8_spr(0, hx - cam, y8 / 8, hero.f[0].tile, SG8_VISIBLE | flip, hero.f[0].w, hero.f[0].h, 0);
        sg8_sync();
    }
done:
    sg8_close();
    api->con_open(0);
    return 1;
}
