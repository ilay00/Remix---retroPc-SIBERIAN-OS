/* ANIMDEMO: урок 2 - герой с анимацией, прыжком и вспышкой при ударе. Нужен лист кадров HERO2.SPR (mkhero.py + png2spr.py, 5 кадров 16x24:
 * 0 стоит, 1 шаг A, 2 шаг B, 3 прыжок, 4 шипы). Фон - пол из двух тайлов, нарисованных прямо здесь (карт не надо).
 *
 * Клавиши: стрелки влево/вправо - идти; вверх или пробел - прыжок; H - "ударить героя" (проверка вспышки без шипов); ESC - выход.
 * Шипы (ширина 32 точки, два спрайта рядом) - препятствие: коснулся на земле = удар. Удар даёт: -1 жизнь (HP), белую вспышку героя, отброс назад
 * и 90 кадров неуязвимости с миганием. Когда жизни кончились, герой возвращается в начало с полным HP.
 *
 * Что здесь показано (см. документ "Урок 2"):
 *   1. кадр анимации = номер кадра в листе; меняем его sg8_spr_tile, только когда он изменился (экономит байты линка);
 *   2. скорость анимации: pose = 1 + (tick / PERIOD) % 2, tick - счётчик кадров экрана (50 в секунду);
 *   3. состояния: стоит / идёт / в воздухе - выбор кадра из состояния, зеркало SG8_HFLIP при ходьбе влево;
 *   4. вспышка: палитра спрайта 1 = "всё белым" (sg8_pal_flash), на 8 кадров sg8_spr_pal(id, 1), потом обратно 0;
 *   5. составной спрайт: шипы шириной 32 = два спрайта по 16 рядом. */
#include "siberian_api.h"
#include "sibgfx8.h"

#ifndef BUF_SPR
#define BUF_SPR ((void *)(uintptr_t)0x41800000u)       /* SCRATCH: сюда грузится файл спрайтов */
#endif
#define SPLIT      1                                   /* строка 0 - шапка */
#define F_STAND    0                                   /* номера кадров в HERO2.SPR */
#define F_STEP_A   1
#define F_STEP_B   2
#define F_JUMP     3
#define F_SPIKE    4
#define PERIOD     10                                   /* кадров экрана на один шаг анимации (8 = 160 мс) */
#define WALK_SPEED 2                                   /* точек за кадр */
#define JUMP_V     (-56)                               /* прыжок: скорость вверх, 1/8 точки за кадр */
#define GRAV       4                                   /* тяжесть: добавка скорости за кадр, 1/8 точки */
#define HP_MAX     3
#define FLASH_FRAMES 8                                 /* сколько кадров герой белый */
#define INVUL_FRAMES 90                                /* неуязвимость после удара (1,8 с) */
#define KNOCK_FRAMES 10                                /* отброс: столько кадров по 4 точки */
#define PAL_FLASH  1                                   /* номер палитры спрайта для вспышки */
#define HERO_W     16
#define HERO_H     24
#define SPIKE_X    200
#define SPIKE_W    32                                  /* два спрайта по 16 */
#define SPIKE_H    12                                  /* шипы в кадре занимают нижние 12 точек */
#define ID_HERO    0
#define ID_SPIKE_A 1
#define ID_SPIKE_B 2

/* для хост-теста */
volatile int anim_hx, anim_hy, anim_pose, anim_hp, anim_flash, anim_pal, anim_hits, anim_vis;

static const siberian_api_t *A;
static int cols_n, rows_n;

static void mk_tile(uint8_t *d, int grass)             /* тайл 8x8: земля (коричневая с крапинками), сверху трава */
{
    for (int i = 0; i < 32; i++) d[i] = 0;
    for (int y = 0; y < 8; y++) {
        for (int x = 0; x < 8; x++) {
            int c = 9;
            if ((x * 7 + y * 13) % 11 == 0) c = 8;
            if (grass && y < 2) c = 13;
            d[y * 4 + (x >> 1)] |= (uint8_t)((x & 1) ? c : (c << 4));
        }
    }
}

static void itoa_pad(char *o, int v, int w)
{
    for (int i = w - 1; i >= 0; i--) { o[i] = (char)('0' + v % 10); v /= 10; if (!v) { for (int k = i - 1; k >= 0; k--) o[k] = ' '; break; } }
}

static void print_hud(int hp)                          /* шапка: текст на ESP32 дорогой, печатаем только при смене HP */
{
    char s[40];
    int i;
    for (i = 0; i < 39; i++) s[i] = ' ';
    s[0] = 'H'; s[1] = 'P'; itoa_pad(s + 3, hp, 1);
    {
        static const char *const t = "ARROWS  UP=JUMP  H=HIT  ESC";
        for (i = 0; t[i]; i++) s[8 + i] = t[i];
    }
    s[cols_n < 39 ? cols_n : 39] = 0;
    A->con_print_at(0, 0, 1, s);
}

int app_main(const siberian_api_t *api, const char *args)
{
    sg8_sprfile_t spr;
    uint8_t tile[32];
    int hx = 40, y8, vy8 = 0, on_ground = 1, floor_y, hero_top;
    int held_l = 0, held_r = 0, face = 0, key, hp = HP_MAX, flash = 0, invul = 0, knock_t = 0, knock_v = 0;
    int cur_tile = -1, cur_flags = -1, cur_pal = -1;
    uint32_t tick = 0;
    (void)args;
    A = api;
    if (sg8_init(api) != 0) { api->con_puts("?NEED API V8  (UPDATE KERNEL)\n"); return 3; }
    cols_n = api->con_cols(); if (cols_n > 79) cols_n = 79;
    rows_n = api->con_rows(); if (rows_n > 60) rows_n = 60;

    sg8_open();                                        /* режим тайлов */
    sg8_split(SPLIT);                                  /* шапка не едет */
    if (sg8_load_spr("HERO2.SPR", BUF_SPR, 0x100000, &spr) < 0) {
        sg8_close(); api->con_open(0);
        api->con_puts("?CANNOT LOAD HERO2.SPR (SEND IT WITH sibsend.py)\n");
        return 3;
    }
    if (spr.nframes < 5) { sg8_close(); api->con_open(0); api->con_puts("?HERO2.SPR NEEDS 5 FRAMES\n"); return 3; }

    mk_tile(tile, 0); sg8_bg_def(1, tile);             /* пол: тайл 1 - земля, тайл 2 - трава */
    mk_tile(tile, 1); sg8_bg_def(2, tile);
    sg8_fill(0, rows_n - 2, cols_n, 1, 2);
    sg8_fill(0, rows_n - 1, cols_n, 1, 1);
    floor_y = (rows_n - 2) * 8;                        /* линия ног: верх травы */
    hero_top = floor_y - HERO_H;
    y8 = hero_top * 8;

    sg8_pal_flash(PAL_FLASH, 1);                       /* палитра 1: все цвета героя -> белый (цвет 1) */
    sg8_link(4);
    sg8_spr(ID_SPIKE_A, SPIKE_X, floor_y - HERO_H, spr.f[F_SPIKE].tile, SG8_VISIBLE, 2, 3, 0);              /* составной спрайт: два по 16 */
    sg8_spr(ID_SPIKE_B, SPIKE_X + 16, floor_y - HERO_H, spr.f[F_SPIKE].tile, SG8_VISIBLE, 2, 3, 0);
    sg8_spr(ID_HERO, hx, y8 / 8, spr.f[F_STAND].tile, SG8_VISIBLE, 2, 3, 0);
    cur_tile = spr.f[F_STAND].tile; cur_flags = SG8_VISIBLE; cur_pal = 0;
    print_hud(hp);
    sg8_sync();

    for (;;) {
        int jump = 0, hit = 0, pose, tl, fl, pal, vis, hy;
        while ((key = api->getkey()) >= 0) {
            if (key & SIB_KEY_RELEASE) {
                if ((key & 0x7F) == SIB_KEY_LEFT) held_l = 0;
                if ((key & 0x7F) == SIB_KEY_RIGHT) held_r = 0;
                continue;
            }
            if (key == 0x1B) goto done;
            if (key == SIB_KEY_LEFT) held_l = 1;
            if (key == SIB_KEY_RIGHT) held_r = 1;
            if (key == SIB_KEY_UP || key == ' ') jump = 1;
            if (key == 'h' || key == 'H') hit = 1;
        }
        tick++;

        /* движение: во время отброса клавиши не слушаем */
        if (knock_t > 0) { hx += knock_v; knock_t--; }
        else {
            if (held_r) { hx += WALK_SPEED; face = 0; }
            if (held_l) { hx -= WALK_SPEED; face = 1; }
        }
        if (hx < 0) hx = 0;
        if (hx > cols_n * 8 - HERO_W) hx = cols_n * 8 - HERO_W;

        /* прыжок и падение (скорость и высота в 1/8 точки) */
        if (jump && on_ground) { vy8 = JUMP_V; on_ground = 0; }
        vy8 += GRAV;
        y8 += vy8;
        if (y8 >= hero_top * 8) { y8 = hero_top * 8; vy8 = 0; on_ground = 1; } else on_ground = 0;
        hy = y8 / 8;

        /* столкновение с шипами: прямоугольники героя и шипов пересекаются (границы включая левую/верхнюю, не включая правую/нижнюю) */
        if (invul == 0) {
            int ax0 = hx + 3, ax1 = hx + HERO_W - 3, ay0 = hy + 2, ay1 = hy + HERO_H;
            int bx0 = SPIKE_X + 1, bx1 = SPIKE_X + SPIKE_W - 1, by0 = floor_y - SPIKE_H, by1 = floor_y;
            if (ax0 < bx1 && bx0 < ax1 && ay0 < by1 && by0 < ay1) {
                hit = 1;
                knock_v = (hx + HERO_W / 2 < SPIKE_X + SPIKE_W / 2) ? -4 : 4;      /* отбросить от шипов */
                knock_t = KNOCK_FRAMES;
                vy8 = -40; on_ground = 0;                                          /* подскок */
            }
        }
        if (hit && invul == 0) {
            hp--; flash = FLASH_FRAMES; invul = INVUL_FRAMES; anim_hits++;
            if (hp <= 0) { hp = HP_MAX; hx = 40; knock_t = 0; }
            print_hud(hp);
        }
        if (flash > 0) flash--;
        if (invul > 0) invul--;

        /* какой кадр, зеркало, палитра, видимость */
        if (!on_ground) pose = F_JUMP;
        else if ((held_l || held_r) && knock_t == 0) pose = (((tick / PERIOD) & 1) == 0) ? F_STEP_A : F_STEP_B;
        else pose = F_STAND;
        tl = spr.f[pose].tile;
        pal = flash > 0 ? PAL_FLASH : 0;
        vis = !(invul > 0 && flash == 0 && ((invul >> 2) & 1));                    /* мигание после вспышки: 4 кадра виден, 4 нет */
        fl = (vis ? SG8_VISIBLE : 0) | (face ? SG8_HFLIP : 0);

        if (tl != cur_tile) { sg8_spr_tile(ID_HERO, tl); cur_tile = tl; }           /* меняем только то, что изменилось */
        if (fl != cur_flags) { sg8_spr_set_flags(ID_HERO, fl); cur_flags = fl; }
        if (pal != cur_pal) { sg8_spr_pal(ID_HERO, pal); cur_pal = pal; }
        sg8_spr_move(ID_HERO, hx, hy);
        anim_hx = hx; anim_hy = hy; anim_pose = pose; anim_hp = hp; anim_flash = flash; anim_pal = pal; anim_vis = vis;     /* (для хост-теста) */
        sg8_sync();
    }
done:
    sg8_close();
    api->con_open(0);
    return 1;
}
