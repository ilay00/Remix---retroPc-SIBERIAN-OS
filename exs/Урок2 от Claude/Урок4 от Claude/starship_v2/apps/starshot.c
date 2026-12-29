/* STARSHOT v2: звездолёт стреляет по астероидам. Графика - твои рисунки (tools/mkstar.py делает из них спрайты).
 *
 *   STARSHOT
 *
 * Нужны файлы на SD (sibsend.py): STSHIP.SPR STFLAME.SPR STROCK.SPR STROCKS.SPR STBUL.SPR STBOOM.SPR STBOSS.SPR STBONUS.SPR STPLAN.SPR STSHLD.SPR
 * Клавиши: стрелки - лететь; ПРОБЕЛ - огонь (можно держать); ESC - выход; после конца игры ПРОБЕЛ - заново.
 *
 * Новое в v2: БОСС-камень (при счёте 300, потом чаще: каждые +300+150*уровень), полоса его жизни, бонусы из разбитых камней
 * (щит, тройной выстрел, лишняя жизнь), второй уровень: звёзды меняют цвет, появляется планета.
 *
 * Как устроено (смотри рядом с PARLVL - тот же каркас):
 *   - спрайты: 0..3 планета, 4 пламя, 5 корабль, 6 щит, 7..18 пули, 19..30 камни, 31..33 бонусы, 34..37 босс, 38..43 взрывы,
 *     44..53 полоса жизни босса. Больший номер рисуется ПОВЕРХ меньшего;
 *   - звёзды: фон из трёх полос (sg8_band), каждая едет со своей скоростью - так получается глубина (параллакс);
 *   - все координаты движущихся объектов - в 1/16 точки (целые числа, без дробных): скорость 24 = 1,5 точки за кадр;
 *   - на ESP32 шлём только то, что изменилось: set_spr() помнит прежнее состояние спрайта. */
#include "siberian_api.h"
#include "sibgfx8.h"

#ifndef BUF_SPR
#define BUF_SPR ((void *)(uintptr_t)0x41800000u)
#endif
#define BUF_SPR_MAX 0x100000u

/* ---- номера спрайтов ---- */
#define S_PLAN0 0
#define S_FLAME 4
#define S_SHIP  5
#define S_SHLD  6
#define S_BUL0  7
#define N_BUL   12
#define S_ROCK0 19
#define N_ROCK  12
#define ROCK_CAP 12                         /* бюджет обычных камней в "половинках": большой = 2, малый = 1 (итого ~6 больших сразу) */
#define S_BONUS0 31
#define N_BONUS 3
#define S_BOSS0 34
#define S_BOOM0 38
#define N_BOOM  6
#define S_BAR0  44
#define N_BAR   10
#define T_BAR   482                 /* тайл банка спрайтов для полосы жизни (после файлов .SPR, они занимают 0..481) */

/* ---- настройки игры: крути и смотри, что получится ---- */
#define SHIP_SPEED_X 3              /* точек за кадр */
#define SHIP_SPEED_Y 2
#define FIRE_PERIOD  8              /* кадров между выстрелами при зажатом пробеле */
#define BUL_SPEED    6              /* точек за кадр */
#define LIVES_START  3
#define LIVES_MAX    5
#define INVUL_FRAMES 100            /* неуязвимость после попадания, кадров (2 с) */
#define PAL_FLASH    1              /* палитра 1 = весь спрайт белый */
#define BIG_HP       3
#define SHIELD_FRAMES 500           /* щит держится 10 с */
#define TRIPLE_FRAMES 750           /* тройной выстрел 15 с */
#define BOSS_SCORE   300            /* счёт, при котором появляется первый босс */
#define BOSS_HP      30             /* жизни босса 1 уровня; на каждом следующем +12 */
#define DROP_BIG     30             /* шанс бонуса из большого камня, % */
#define DROP_SMALL   12             /* из малого */

#define FIX 16                      /* единица координат = 1/16 точки */

static const siberian_api_t *A;
static int cols_n, rows_n, SW, FTOP, FBOT;     /* ширина экрана, верх и низ игрового поля (точки) */

/* ---- кадры из файлов .SPR ---- */
static sg8_sprfile_t f_ship, f_flame, f_rock, f_rocks, f_bul, f_boom, f_boss, f_bonus, f_plan, f_shld;

static void puts_(const char *s) { A->con_puts(s); }

static void num(char *o, int v)
{
    char t[12]; int n = 0, k = 0;
    if (v < 0) { o[k++] = '-'; v = -v; }
    do { t[n++] = (char)('0' + v % 10); v /= 10; } while (v);
    while (n) o[k++] = t[--n];
    o[k] = 0;
}

static void why(const char *path)
{
    int32_t n = A->fat_load(path, BUF_SPR, BUF_SPR_MAX);
    char t[14];
    puts_("?"); puts_(path); puts_(": ");
    if (n == -3) puts_("NOT FOUND ON SD (SEND IT WITH sibsend.py)");
    else if (n == -4) puts_("FILE TOO BIG FOR BUFFER");
    else if (n >= 0) puts_("BAD FORMAT (NOT A SPR FILE?) SIZE ");
    else puts_("READ ERROR ");
    num(t, (int)n); puts_(t); puts_("\n");
}

static int load(const char *path, sg8_sprfile_t *f, int need)
{
    int n = sg8_load_spr(path, BUF_SPR, BUF_SPR_MAX, f);
    if (n < need) {
        sg8_close(); A->con_open(0);
        if (n >= 0) { puts_("?"); puts_(path); puts_(": TOO FEW FRAMES (RUN mkstar.py AGAIN)\n"); }
        else why(path);
        return -1;
    }
    return 0;
}

/* ---- случайные числа (xorshift32) ---- */
static uint32_t rng = 2463534242u;
static uint32_t rnd(void) { rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; return rng; }
static int rnd_range(int a, int b) { return a + (int)(rnd() % (uint32_t)(b - a + 1)); }      /* a..b */

/* ---- спрайты: помним, что уже отправили, и шлём только разницу ---- */
typedef struct { int x, y, tile, flags, w, h, pal; } shadow_t;
static shadow_t sh[SG8_NSPR];

static void set_spr(int id, int x, int y, int tile, int w, int h, int flags, int pal)
{
    shadow_t *s = &sh[id];
    if (s->w != w || s->h != h || s->pal != pal || !(s->flags & SG8_VISIBLE)) {      /* размер, палитра или был скрыт: полная команда */
        sg8_spr(id, x, y, tile, flags | SG8_VISIBLE, w, h, pal);
    } else {
        if (s->tile != tile) sg8_spr_tile(id, tile);
        if (s->flags != (flags | SG8_VISIBLE)) sg8_spr_set_flags(id, flags | SG8_VISIBLE);
        if (s->x != x || s->y != y) sg8_spr_move(id, x, y);
    }
    s->x = x; s->y = y; s->tile = tile; s->flags = flags | SG8_VISIBLE; s->w = w; s->h = h; s->pal = pal;
}

static void hide_spr(int id)
{
    if (sh[id].flags & SG8_VISIBLE) { sg8_spr_hide(id); sh[id].flags &= ~SG8_VISIBLE; }
}

/* большая картинка 64x64 из четырёх спрайтов 32x32 (углы: верх-лево, верх-право, низ-лево, низ-право) */
static void put4(int id0, int x, int y, const sg8_sprfile_t *f, int pal)
{
    for (int i = 0; i < 4; i++)
        set_spr(id0 + i, x + (i & 1) * 32, y + (i >> 1) * 32, f->f[i].tile, f->f[i].w, f->f[i].h, 0, pal);
}
static void hide4(int id0) { for (int i = 0; i < 4; i++) hide_spr(id0 + i); }

/* ---- звёзды: три полосы, у каждой своя скорость и свои тайлы ---- */
#define NLAY 3
static int lay_r0[NLAY], lay_r1[NLAY];         /* строки окна, занятые слоем */
static int lay_pos[NLAY];                      /* положение слоя, точки (растёт: звёзды едут влево) */
static int lay_acc[NLAY];                      /* дробная часть скорости: 1/16 точки */
static const int lay_speed[NLAY] = { 5, 12, 28 };      /* 1/16 точки за кадр: 0,3 / 0,75 / 1,75 точки */
/* слой 0 = дальний (полоса 1), 1 = средний (полоса 2), 2 = ближний (основной слой, id 0); набор 0 - 1 уровень, набор 1 - 2 уровень и дальше */
static const uint8_t star_col[2][NLAY][4] = {
    { { 11, 6, 11, 6 }, { 12, 14, 12, 3 }, { 1, 7, 15, 1 } },
    { { 9, 8, 9, 2 }, { 8, 10, 8, 2 }, { 1, 7, 10, 7 } }
};
static int star_set = -1;

static void star_tiles(int set)
{
    star_set = set;
    for (int L = 0; L < NLAY; L++)
        for (int v = 0; v < 4; v++) {
            uint8_t t[32], c = star_col[set][L][v];
            int px = (v * 3 + 1) & 7, py = (v * 5 + 2 + L) & 7;
            for (int i = 0; i < 32; i++) t[i] = 0;
            t[py * 4 + (px >> 1)] = (uint8_t)((px & 1) ? c : (c << 4));
            if (L == 2 && (v & 1)) {                    /* у ближних звёзд из двух точек: покрупнее */
                int px2 = (px + 1) & 7;
                t[py * 4 + (px2 >> 1)] |= (uint8_t)((px2 & 1) ? c : (c << 4));
            }
            sg8_bg_def(1 + L * 4 + v, t);
        }
}

static int star_at(int L, int wc, int r)       /* какая клетка (тайл) лежит на мировом столбце wc и строке r: от них зависит, но не от времени */
{
    uint32_t h = (uint32_t)(wc + 1000) * 2654435761u ^ (uint32_t)(r * 40503 + L * 977) * 2246822519u;
    h ^= h >> 15; h *= 2246822519u; h ^= h >> 13;
    if ((h & 15) >= (uint32_t)(L == 0 ? 2 : (L == 1 ? 2 : 3))) return 0;          /* пусто: звёзды редкие, ближних больше */
    return 1 + L * 4 + (int)((h >> 8) & 3);
}

static void draw_layer(int L)
{
    uint8_t row[80];
    int c0 = lay_pos[L] >> 3;
    for (int r = lay_r0[L]; r < lay_r1[L]; r++) {
        for (int i = 0; i <= cols_n; i++) row[i] = (uint8_t)star_at(L, c0 + i, r);
        sg8_row(0, r, row, cols_n + 1);
    }
}

static void move_layer(int L, int d)           /* слой уезжает влево на d точек (0..8) */
{
    uint8_t col[40];
    int old = lay_pos[L], nw = old + d, id = (L == NLAY - 1) ? 0 : L + 1;
    if (d <= 0) return;
    sg8_bscroll(id, -d);
    lay_pos[L] = nw;
    if ((old >> 3) != (nw >> 3)) {                 /* пересекли границу клетки: справа открылся новый столбец */
        int n = lay_r1[L] - lay_r0[L];
        for (int i = 0; i < n; i++) col[i] = (uint8_t)star_at(L, (nw >> 3) + cols_n, lay_r0[L] + i);
        sg8_col(cols_n, lay_r0[L], col, n);
    }
}

/* ---- объекты ---- */
typedef struct { int on, x, y, dy; } bul_t;                      /* пуля: x,y в точках, dy - наклон (-1, 0, +1 точка за кадр) */
typedef struct { int on, x, y, vx, vy, type, small, rot, rotdir, rotcnt, hp, flash; } rock_t;   /* x,y,vx,vy в 1/16 точки */
typedef struct { int on, x, y, t, len; } boom_t;                 /* взрыв: левый верхний угол кадра 32x32, номер кадра = t / BOOM_T, len - сколько кадров */
typedef struct { int on, x, y, type; } bonus_t;                  /* бонус: x,y в точках; type 0 щит, 1 тройной, 2 жизнь */
typedef struct { int state, x, y, vy, hp, maxhp, flash, atk, dying; } boss_t;   /* state 0 нет, 1 живой, 2 взрывается; x в точках, y,vy в 1/16 */
#define BOOM_T 4
static bul_t bul[N_BUL];
static rock_t rock[N_ROCK];
static boom_t boom[N_BOOM];
static bonus_t bonus[N_BONUS];
static boss_t boss;

static void add_boom(int cx, int cy, int len)                     /* взрыв с центром (cx,cy) в точках; len кадров по BOOM_T (4 - полный взрыв, 2 - искра) */
{
    for (int i = 0; i < N_BOOM; i++)
        if (!boom[i].on) { boom[i].on = 1; boom[i].x = cx - 16; boom[i].y = cy - 16; boom[i].t = 0; boom[i].len = len; return; }
}

static void add_rock(int x, int y, int vx, int vy, int small, int type)
{
    for (int i = 0; i < N_ROCK; i++)
        if (!rock[i].on) {
            rock_t *r = &rock[i];
            r->on = 1; r->x = x * FIX; r->y = y * FIX; r->vx = vx; r->vy = vy; r->small = small; r->type = type;
            r->rot = (int)(rnd() & 3); r->rotdir = (rnd() & 1) ? 1 : -1; r->rotcnt = 0; r->hp = small ? 1 : BIG_HP; r->flash = 0;
            return;
        }
}

static void maybe_drop(int cx, int cy, int small)                 /* из разбитого камня иногда выпадает бонус: 40% щит, 35% тройной, 25% жизнь */
{
    int roll;
    if ((int)(rnd() % 100u) >= (small ? DROP_SMALL : DROP_BIG)) return;
    roll = (int)(rnd() % 100u);
    for (int i = 0; i < N_BONUS; i++)
        if (!bonus[i].on) {
            bonus[i].on = 1; bonus[i].x = cx - 8; bonus[i].y = cy - 8;
            bonus[i].type = roll < 40 ? 0 : (roll < 75 ? 1 : 2);
            return;
        }
}

static void itoa_pad(char *o, int v, int w)
{
    for (int i = w - 1; i >= 0; i--) { o[i] = (char)('0' + v % 10); v /= 10; if (!v) { for (int k = i - 1; k >= 0; k--) o[k] = ' '; break; } }
}

static void put_text(char *hud, int at, const char *t) { for (int i = 0; t[i]; i++) hud[at + i] = t[i]; }

/* msg: 0 обычная шапка, 1 предупреждение о боссе, 2 новый уровень */
static void hud_text(char *hud, int score, int best, int lives, int level, int over, int msg)
{
    int p;
    for (p = 0; p < 79; p++) hud[p] = ' ';
    if (over) put_text(hud, 0, "GAME OVER  SPACE=AGAIN  ESC=EXIT");
    else if (msg == 1) put_text(hud, 0, "WARNING!  BOSS ROCK INCOMING");
    else if (msg == 2) { put_text(hud, 0, "LEVEL"); itoa_pad(hud + 6, level, 1); put_text(hud, 9, "GET READY!"); }
    else {
        put_text(hud, 0, "SC"); itoa_pad(hud + 3, score, 5);
        put_text(hud, 9, "LIVES");
        for (p = 0; p < lives && p < LIVES_MAX; p++) hud[15 + p] = '*';
        hud[21] = 'L'; itoa_pad(hud + 22, level, 1);
        put_text(hud, 24, "BEST"); itoa_pad(hud + 29, best, 5);
    }
    hud[cols_n] = 0;
}

int app_main(const siberian_api_t *api, const char *args)
{
    int k, key, speed;
    int held_l = 0, held_r = 0, held_u = 0, held_d = 0, held_fire = 0;
    int over_tick = 0, sx, sy, lives, score = 0, best = 0, invul, fire_cd, over, tick = 0, spawn_cd, hud_dirty = 1, hurt_flash;
    int level, next_boss, shield_t, triple_t, msg, msg_t, plan_on, plan_x, plan_y, hurt;
    uint32_t t_fps, frames = 0, last_fps = 0, hud_t = 0, now;
    char hud[80];
    (void)args;
    A = api;
    if (sg8_init(api) != 0) { puts_("?NEED API V8  (UPDATE KERNEL)\n"); return 3; }
    cols_n = api->con_cols(); if (cols_n > 79) cols_n = 79;
    rows_n = api->con_rows(); if (rows_n > 60) rows_n = 60;
    SW = cols_n * 8; FTOP = 8; FBOT = rows_n * 8;
    rng ^= api->ticks_ms() * 2654435761u; if (!rng) rng = 1;

    /* 1. режим тайлов; шапка 1 строка не едет; три полосы звёзд (дальняя сверху) */
    sg8_open();
    sg8_split(1);
    {
        int field = rows_n - 1, h0 = field / 3, h1 = field / 3;
        lay_r0[0] = 1;            lay_r1[0] = 1 + h0;
        lay_r0[1] = lay_r1[0];    lay_r1[1] = lay_r0[1] + h1;
        lay_r0[2] = lay_r1[1];    lay_r1[2] = rows_n;
        sg8_band(1, lay_r0[0], lay_r1[0]);
        sg8_band(2, lay_r0[1], lay_r1[1]);
    }

    /* 2. файлы спрайтов: номера тайлов у каждого свои (mkstar.py) */
    if (load("STSHIP.SPR", &f_ship, 1) || load("STFLAME.SPR", &f_flame, 3) || load("STROCK.SPR", &f_rock, 12) ||
        load("STROCKS.SPR", &f_rocks, 12) || load("STBUL.SPR", &f_bul, 1) || load("STBOOM.SPR", &f_boom, 4) ||
        load("STBOSS.SPR", &f_boss, 4) || load("STBONUS.SPR", &f_bonus, 3) || load("STPLAN.SPR", &f_plan, 4) ||
        load("STSHLD.SPR", &f_shld, 1)) return 3;

    speed = sg8_link(4);
    star_tiles(0);
    sg8_pal_flash(PAL_FLASH, 1);
    {
        static const uint8_t bar[32] = {                         /* тайл полосы жизни: красный квадрат 7x8 с зазором справа (цвет 10 = светло-красный) */
            0xAA,0xAA,0xAA,0xA0, 0xAA,0xAA,0xAA,0xA0, 0xAA,0xAA,0xAA,0xA0, 0xAA,0xAA,0xAA,0xA0,
            0xAA,0xAA,0xAA,0xA0, 0xAA,0xAA,0xAA,0xA0, 0xAA,0xAA,0xAA,0xA0, 0xAA,0xAA,0xAA,0xA0 };
        sg8_stile(T_BAR, bar);
    }
    for (k = 0; k < NLAY; k++) { lay_pos[k] = 0; lay_acc[k] = 0; draw_layer(k); }

    /* 3. зарезервировать самые большие размеры заранее (размер спрайта потом только растёт) */
    for (k = 0; k < SG8_NSPR; k++) { sh[k].x = sh[k].y = -999; sh[k].tile = -1; sh[k].flags = 0; sh[k].w = sh[k].h = 0; sh[k].pal = 0; }
    for (k = 0; k < 4; k++) sg8_spr_reserve(S_PLAN0 + k, 4, 4);
    sg8_spr_reserve(S_FLAME, 4, 1);
    sg8_spr_reserve(S_SHIP, 4, 2);
    sg8_spr_reserve(S_SHLD, 4, 4);
    for (k = 0; k < N_BUL; k++)  sg8_spr_reserve(S_BUL0 + k, 2, 1);
    for (k = 0; k < N_ROCK; k++) sg8_spr_reserve(S_ROCK0 + k, 4, 4);
    for (k = 0; k < N_BONUS; k++) sg8_spr_reserve(S_BONUS0 + k, 2, 2);
    for (k = 0; k < 4; k++) sg8_spr_reserve(S_BOSS0 + k, 4, 4);
    for (k = 0; k < N_BOOM; k++) sg8_spr_reserve(S_BOOM0 + k, 4, 4);
    for (k = 0; k < N_BAR; k++) sg8_spr_reserve(S_BAR0 + k, 1, 1);
    sg8_sync();

    t_fps = api->ticks_ms();

restart:
    for (k = 0; k < N_BUL; k++) bul[k].on = 0;
    for (k = 0; k < N_ROCK; k++) rock[k].on = 0;
    for (k = 0; k < N_BOOM; k++) boom[k].on = 0;
    for (k = 0; k < N_BONUS; k++) bonus[k].on = 0;
    boss.state = 0;
    hide4(S_PLAN0);
    if (star_set != 0) star_tiles(0);
    sx = 24; sy = (FTOP + FBOT) / 2 - 8;
    lives = LIVES_START; score = 0; invul = 0; fire_cd = 0; over = 0; spawn_cd = 30; hurt_flash = 0;
#ifdef SS_START_SCORE
    score = SS_START_SCORE;                                     /* (только для хост-теста) */
#endif
    level = 1; next_boss = BOSS_SCORE; shield_t = 0; triple_t = 0; msg = 0; msg_t = 0; plan_on = 0; plan_x = 0; plan_y = 0;
    hud_dirty = 1;

    for (;;) {
        /* ---- клавиши ---- */
        while ((key = api->getkey()) >= 0) {
            if (key & SIB_KEY_RELEASE) {
                int c = key & 0x7F;
                if (c == SIB_KEY_LEFT) held_l = 0;
                if (c == SIB_KEY_RIGHT) held_r = 0;
                if (c == SIB_KEY_UP) held_u = 0;
                if (c == SIB_KEY_DOWN) held_d = 0;
                if (c == ' ') held_fire = 0;
                continue;
            }
            if (key == 0x1B) goto done;
            if (key == SIB_KEY_LEFT) held_l = 1;
            if (key == SIB_KEY_RIGHT) held_r = 1;
            if (key == SIB_KEY_UP) held_u = 1;
            if (key == SIB_KEY_DOWN) held_d = 1;
            if (key == ' ') { held_fire = 1; if (over && tick - over_tick > 50) goto restart; }
        }
        tick++;

        /* ---- корабль и стрельба ---- */
        if (!over) {
            if (held_r) sx += SHIP_SPEED_X;
            if (held_l) sx -= SHIP_SPEED_X;
            if (held_u) sy -= SHIP_SPEED_Y;
            if (held_d) sy += SHIP_SPEED_Y;
            if (sx < 0) sx = 0;
            if (sx > SW - 32) sx = SW - 32;
            if (sy < FTOP) sy = FTOP;
            if (sy > FBOT - 16) sy = FBOT - 16;
            if (fire_cd > 0) fire_cd--;
            if (held_fire && fire_cd == 0) {
                int need = triple_t > 0 ? 3 : 1, got = 0, slot[3];
                for (k = 0; k < N_BUL && got < need; k++) if (!bul[k].on) slot[got++] = k;
                if (got == need) {                                       /* пуль в запасе хватает на весь залп: стреляем */
                    for (k = 0; k < need; k++) {
                        bul[slot[k]].on = 1; bul[slot[k]].x = sx + 28; bul[slot[k]].y = sy + 4;
                        bul[slot[k]].dy = need == 3 ? k - 1 : 0;         /* тройной: вверх, прямо, вниз */
                    }
                    fire_cd = FIRE_PERIOD;
                }
            }
            if (invul > 0) invul--;
            if (hurt_flash > 0) hurt_flash--;
            if (shield_t > 0) shield_t--;
            if (triple_t > 0) triple_t--;
#ifdef SS_TEST_GOD
            invul = 0; lives = 3; shield_t = tick < 400 ? SHIELD_FRAMES : 0; triple_t = TRIPLE_FRAMES;   /* (только для хост-теста) */
#endif
        }
        if (msg_t > 0 && --msg_t == 0) { msg = 0; hud_dirty = 1; }

        /* ---- пули ---- */
        for (k = 0; k < N_BUL; k++) {
            if (!bul[k].on) continue;
            bul[k].x += BUL_SPEED; bul[k].y += bul[k].dy;
            if (bul[k].x > SW || bul[k].y < FTOP - 8 || bul[k].y > FBOT) bul[k].on = 0;
        }

        /* ---- босс: появление, полёт, стрельба камнями ---- */
        if (!over && boss.state == 0 && score >= next_boss) {
            boss.state = 1; boss.x = SW; boss.y = ((FTOP + FBOT) / 2 - 32) * FIX; boss.vy = 24;
            boss.maxhp = BOSS_HP + 12 * (level - 1); boss.hp = boss.maxhp; boss.flash = 0; boss.atk = 90; boss.dying = 0;
            msg = 1; msg_t = 150; hud_dirty = 1;
        }
        if (boss.state == 1) {
            int phase2 = boss.hp * 2 <= boss.maxhp, spd = phase2 ? 40 : 24;
            if (boss.x > SW - 76) boss.x--;                               /* выезжает справа и встаёт */
            boss.vy = boss.vy < 0 ? -spd : spd;
            boss.y += boss.vy;
            if (boss.y < (FTOP + 12) * FIX) { boss.y = (FTOP + 12) * FIX; boss.vy = spd; }
            if (boss.y > (FBOT - 64) * FIX) { boss.y = (FBOT - 64) * FIX; boss.vy = -spd; }
            if (boss.flash > 0) boss.flash--;
            if (boss.x <= SW - 76 && --boss.atk <= 0) {                   /* бросает малые камни изо рта */
                int by = boss.y / FIX + 28;
                add_rock(boss.x - 12, by, -rnd_range(36, 56), rnd_range(-10, 10), 1, rnd_range(0, 2));
                if (phase2) {                                             /* во второй половине жизни ещё два веером */
                    add_rock(boss.x - 12, by, -rnd_range(36, 56), -24, 1, rnd_range(0, 2));
                    add_rock(boss.x - 12, by, -rnd_range(36, 56), 24, 1, rnd_range(0, 2));
                }
                boss.atk = phase2 ? 45 : 75;
            }
        } else if (boss.state == 2) {                                     /* агония: серия взрывов по всему боссу */
            if (boss.dying % 8 == 0) add_boom(boss.x + rnd_range(8, 56), boss.y / FIX + rnd_range(8, 56), 4);
            if (--boss.dying <= 0) {
                add_boom(boss.x + 32, boss.y / FIX + 32, 4);
                boss.state = 0; score += 200; next_boss = score + 300 + 150 * level; level++;
                msg = 2; msg_t = 180; hud_dirty = 1;
                for (k = 0; k < N_ROCK; k++) rock[k].on = 0;                      /* поле чистое, 2 секунды передышки после босса */
                spawn_cd = 100;
                for (k = 0; k < N_BONUS; k++) if (!bonus[k].on) { bonus[k].on = 1; bonus[k].x = boss.x + 24; bonus[k].y = boss.y / FIX + 24; bonus[k].type = 2; break; }
                star_tiles(1);                                            /* звёзды стали тёплыми: на ходу заменили картинки тайлов */
                plan_on = 1; plan_x = SW * FIX; plan_y = rnd_range(FTOP + 8, FBOT - 70);
            }
        }

        /* ---- камни: появление справа, лёт, отскок от верха и низа ---- */
        if (!over && --spawn_cd <= 0) {
            int sp = 74 - score / 16 - 4 * level; if (sp < 36) sp = 36;     /* чем больше очков и уровень, тем чаще, но не чаще раза в 0,35-0,7 с */
            int vmax = 34 + score / 60 + 3 * level; if (vmax > 52) vmax = 52;
            int vx = -rnd_range(14, vmax);
            int weight = 0;
            for (k = 0; k < N_ROCK; k++) if (rock[k].on) weight += rock[k].small ? 1 : 2;
            if (boss.state != 2 && weight < ROCK_CAP) add_rock(SW, rnd_range(FTOP, FBOT - 32), vx, rnd_range(-6, 6), 0, rnd_range(0, 2));
            spawn_cd = rnd_range(sp / 2, sp) * (boss.state == 1 ? 3 : 1);   /* пока босс жив, обычных камней втрое меньше; в агонии новых нет */
        }
        for (k = 0; k < N_ROCK; k++) {
            rock_t *r = &rock[k];
            int sz;
            if (!r->on) continue;
            sz = r->small ? 16 : 32;
            r->x += r->vx; r->y += r->vy;
            if (r->y < FTOP * FIX) { r->y = FTOP * FIX; r->vy = -r->vy; }
            if (r->y > (FBOT - sz) * FIX) { r->y = (FBOT - sz) * FIX; r->vy = -r->vy; }
            if (r->x < -sz * FIX) r->on = 0;
            if (++r->rotcnt >= (r->small ? 10 : 16)) { r->rotcnt = 0; r->rot = (r->rot + r->rotdir) & 3; }
            if (r->flash > 0) r->flash--;
        }

        /* ---- попадания пуль: AABB sg8_hit; у камня и босса коробка чуть меньше картинки ---- */
        for (int b = 0; b < N_BUL; b++) {
            if (!bul[b].on) continue;
            if (boss.state == 1 && boss.x < SW - 8 &&
                sg8_hit(bul[b].x, bul[b].y, 16, 8, boss.x + 6, boss.y / FIX + 6, 52, 52)) {
                bul[b].on = 0; boss.hp--; boss.flash = 3;
                add_boom(bul[b].x + 14, bul[b].y + 4, 2);                  /* искра в точке попадания */
                score += 2; hud_dirty = 1;
                if (boss.hp <= 0) { boss.state = 2; boss.dying = 96; for (k = 0; k < N_ROCK; k++) rock[k].on = 0; }
                continue;
            }
            for (k = 0; k < N_ROCK; k++) {
                rock_t *r = &rock[k];
                int rx, ry, m, sz;
                if (!r->on) continue;
                sz = r->small ? 16 : 32; m = r->small ? 2 : 4;
                rx = r->x / FIX; ry = r->y / FIX;
                if (!sg8_hit(bul[b].x, bul[b].y, 16, 8, rx + m, ry + m, sz - 2 * m, sz - 2 * m)) continue;
                bul[b].on = 0;
                if (--r->hp > 0) { r->flash = 3; r->vx += 2; add_boom(bul[b].x + 14, bul[b].y + 4, 2); break; }   /* большой выдержал: мигнул белым */
                add_boom(rx + sz / 2, ry + sz / 2, 4);
                maybe_drop(rx + sz / 2, ry + sz / 2, r->small);
                score += r->small ? 10 : 25; hud_dirty = 1;
                if (!r->small) {                                                         /* большой распался на два малых */
                    add_rock(rx + 8, ry - 4, r->vx - 4, -rnd_range(10, 24), 1, r->type);
                    add_rock(rx + 8, ry + 20, r->vx - 4, rnd_range(10, 24), 1, r->type);
                }
                r->on = 0;
                break;
            }
        }

        /* ---- удары по кораблю: камень или тело босса; щит гасит удар ---- */
        hurt = 0;
        if (!over && invul == 0) {
            for (k = 0; k < N_ROCK; k++) {
                rock_t *r = &rock[k];
                int rx, ry, m, sz;
                if (!r->on) continue;
                sz = r->small ? 16 : 32; m = r->small ? 2 : 4;
                rx = r->x / FIX; ry = r->y / FIX;
                if (!sg8_hit(sx + 3, sy + 3, 26, 10, rx + m, ry + m, sz - 2 * m, sz - 2 * m)) continue;
                add_boom(rx + sz / 2, ry + sz / 2, 4);
                r->on = 0;
                if (shield_t == 0) hurt = 1;
                break;
            }
            if (!hurt && boss.state == 1 && sg8_hit(sx + 3, sy + 3, 26, 10, boss.x + 8, boss.y / FIX + 8, 48, 48)) {
                if (shield_t > 0) { shield_t = 0; invul = 60; } else hurt = 1;      /* щит об босса ломается */
            }
        }
        if (hurt) {
            lives--; hud_dirty = 1; invul = INVUL_FRAMES; hurt_flash = 8;
            add_boom(sx + 16, sy + 8, 4);
            if (lives <= 0) {
                over = 1; over_tick = tick; if (score > best) best = score;
                add_boom(sx + 8, sy + 8, 4); add_boom(sx + 24, sy + 8, 4);
            }
        }

        /* ---- бонусы: плывут влево, подбираются касанием ---- */
        for (k = 0; k < N_BONUS; k++) {
            bonus_t *b = &bonus[k];
            if (!b->on) continue;
            if (!over && (tick & 1)) b->x -= 1;
            if (b->x < -16) { b->on = 0; continue; }
            if (!over && sg8_hit(sx, sy, 32, 16, b->x, b->y, 16, 16)) {
                if (b->type == 0) shield_t = SHIELD_FRAMES;
                else if (b->type == 1) triple_t = TRIPLE_FRAMES;
                else if (lives < LIVES_MAX) lives++;
                score += 5; hud_dirty = 1; b->on = 0;
                add_boom(b->x + 8, b->y + 8, 2);
            }
        }

        /* ---- взрывы ---- */
        for (k = 0; k < N_BOOM; k++) if (boom[k].on && ++boom[k].t >= boom[k].len * BOOM_T) boom[k].on = 0;

        /* ---- звёзды: у каждого слоя своя скорость в 1/16 точки, целые точки отдаём в move_layer ---- */
        for (k = 0; k < NLAY; k++) {
            int d;
            lay_acc[k] += lay_speed[k];
            d = lay_acc[k] / FIX; lay_acc[k] -= d * FIX;
            move_layer(k, d);
        }
        if (plan_on) {                                                   /* планета: медленно проплывает слева направо (0,19 точки за кадр) */
            plan_x -= 3;
            if (plan_x < -64 * FIX) plan_on = 0;
        }

        /* ---- спрайты на ESP32 ---- */
        if (plan_on) put4(S_PLAN0, plan_x / FIX, plan_y, &f_plan, 0); else hide4(S_PLAN0);
        {
            int show_ship = !over && !(invul > 0 && hurt_flash == 0 && ((invul >> 2) & 1));
            if (show_ship) {
                int fr = (tick / (held_r ? 2 : 3)) % 3;
                set_spr(S_FLAME, sx - 26, sy + 5, f_flame.f[fr].tile, f_flame.f[fr].w, f_flame.f[fr].h, 0, 0);
                set_spr(S_SHIP, sx, sy, f_ship.f[0].tile, f_ship.f[0].w, f_ship.f[0].h, 0, hurt_flash > 0 ? PAL_FLASH : 0);
            } else { hide_spr(S_FLAME); hide_spr(S_SHIP); }
            if (!over && shield_t > 0 && (shield_t > 90 || ((shield_t >> 3) & 1)))          /* кольцо щита: в последние 1,8 с мигает */
                set_spr(S_SHLD, sx, sy - 8, f_shld.f[0].tile, f_shld.f[0].w, f_shld.f[0].h, 0, 0);
            else hide_spr(S_SHLD);
        }
        for (k = 0; k < N_BUL; k++) {
            if (bul[k].on) set_spr(S_BUL0 + k, bul[k].x, bul[k].y, f_bul.f[0].tile, f_bul.f[0].w, f_bul.f[0].h, 0, 0);
            else hide_spr(S_BUL0 + k);
        }
        for (k = 0; k < N_ROCK; k++) {
            rock_t *r = &rock[k];
            if (!r->on) { hide_spr(S_ROCK0 + k); continue; }
            {
                const sg8_frame_t *f = r->small ? &f_rocks.f[r->type * 4 + r->rot] : &f_rock.f[r->type * 4 + r->rot];
                set_spr(S_ROCK0 + k, r->x / FIX, r->y / FIX, f->tile, f->w, f->h, 0, r->flash > 0 ? PAL_FLASH : 0);
            }
        }
        for (k = 0; k < N_BONUS; k++) {
            if (bonus[k].on) set_spr(S_BONUS0 + k, bonus[k].x, bonus[k].y, f_bonus.f[bonus[k].type].tile, f_bonus.f[bonus[k].type].w, f_bonus.f[bonus[k].type].h, 0, 0);
            else hide_spr(S_BONUS0 + k);
        }
        if (boss.state != 0) put4(S_BOSS0, boss.x, boss.y / FIX, &f_boss, (boss.flash > 0 || (boss.state == 2 && ((boss.dying >> 1) & 1))) ? PAL_FLASH : 0);
        else hide4(S_BOSS0);
        for (k = 0; k < N_BAR; k++) {                                     /* полоса жизни босса: 10 красных кубиков, гаснут справа налево */
            if (boss.state == 1 && boss.x < SW - 8 && boss.hp * N_BAR > k * boss.maxhp)
                set_spr(S_BAR0 + k, SW / 2 - 40 + k * 8, FTOP + 1, T_BAR, 1, 1, 0, 0);
            else hide_spr(S_BAR0 + k);
        }
        for (k = 0; k < N_BOOM; k++) {
            if (boom[k].on) {
                int fr = boom[k].t / BOOM_T;
                set_spr(S_BOOM0 + k, boom[k].x, boom[k].y, f_boom.f[fr].tile, f_boom.f[fr].w, f_boom.f[fr].h, 0, 0);
            } else hide_spr(S_BOOM0 + k);
        }
        sg8_sync();
        frames++;
        now = api->ticks_ms();
        if (now - t_fps >= 1000) { last_fps = frames * 1000 / (now - t_fps); frames = 0; t_fps = now; }
        (void)last_fps;
        if (hud_dirty && now - hud_t >= 250) {                    /* текст на ESP32 дорогой: не чаще 4 раз в секунду */
            hud_dirty = 0; hud_t = now;
            hud_text(hud, score, best, lives, level, over, msg);
            api->con_print_at(0, 0, 1, hud);
        }
    }
done:
    (void)speed;
    sg8_close();
    api->con_open(0);
    return 1;
}
