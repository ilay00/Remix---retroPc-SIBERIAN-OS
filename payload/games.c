/* SOUP I / II / III для Siberian OS.
 * (c) SOUPEsp32 - DMKS(laic) + Claude/Anthropic + GoogleAI, Cursor, Grok
 * SOUP I и II перенесены из Arduino-версии (FabGL terminal), SOUP III новая. */
#include <stdint.h>
#include "siberian_api.h"
#include "games.h"

#define GW 38                 /* размер игрового поля в клетках */
#define GH 23

/* цвета палитры консоли */
#define C_WHT 1
#define C_RED 2
#define C_CYN 3
#define C_GRN 5
#define C_YEL 7
#define C_PNK 10
#define C_GRY 12
#define C_LBL 14

#define KEY_ESC 0x1B

static const siberian_api_t *A;
static int ox;                /* сдвиг поля по горизонтали (если экран шире 38) */
static uint32_t rng = 1;

static uint32_t rnd(uint32_t n)
{
    rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5;
    return rng % n;
}

/* ---------- вспомогательные: вывод и ввод ---------- */
static void at(int c, int r, int col, const char *s) { A->con_print_at(ox + c, r, col, s); }

static void atpad(int c, int r, int col, const char *s, int w)   /* строка, дополненная пробелами до w */
{
    char b[48]; int i = 0;
    for (; s[i] && i < w && i < 46; i++) b[i] = s[i];
    for (; i < w && i < 46; i++) b[i] = ' ';
    b[i] = 0;
    at(c, r, col, b);
}

static void ch(int c, int r, int col, char x) { char b[2]; b[0] = x; b[1] = 0; at(c, r, col, b); }

static char *cat(char *d, const char *s) { while (*s) *d++ = *s++; *d = 0; return d; }
static char *num(char *d, int v)
{
    char t[12]; int n = 0;
    if (v < 0) { *d++ = '-'; v = -v; }
    do { t[n++] = (char)('0' + v % 10); v /= 10; } while (v);
    while (n) *d++ = t[--n];
    *d = 0; return d;
}

static void box(int x0, int y0, int x1, int y1, int col, const char *title)
{
    char b[48]; int w = x1 - x0 + 1, i;
    if (w > 46) w = 46;
    b[0] = '+'; for (i = 1; i < w - 1; i++) b[i] = '-'; b[w - 1] = '+'; b[w] = 0;
    at(x0, y0, col, b); at(x0, y1, col, b);
    for (i = y0 + 1; i < y1; i++) { ch(x0, i, col, '|'); ch(x1, i, col, '|'); }
    if (title) {
        char t[48]; char *p = t; *p++ = ' '; p = cat(p, title); *p++ = ' '; *p = 0;
        at(x0 + 2, y0, C_WHT, t);
    }
}

static void delay_ms(uint32_t ms)
{
    uint32_t t = A->ticks_ms();
    while (A->ticks_ms() - t < ms) { }
}

static void drain_keys(void) { while (A->getkey() >= 0) { } }

static int waitkey(void)
{
    for (;;) { int k = A->getkey(); if (k >= 0) return k; }
}

/* стрелки или WASD -> 0 вверх, 1 вниз, 2 влево, 3 вправо, иначе -1 */
static int dirkey(int k)
{
    if (k >= 'a' && k <= 'z') k -= 32;
    if (k == SIB_KEY_UP    || k == 'W') return 0;
    if (k == SIB_KEY_DOWN  || k == 'S') return 1;
    if (k == SIB_KEY_LEFT  || k == 'A') return 2;
    if (k == SIB_KEY_RIGHT || k == 'D') return 3;
    return -1;
}
static const int DX[4] = { 0, 0, -1, 1 };
static const int DY[4] = { -1, 1, 0, 0 };

static int setup(const siberian_api_t *api)
{
    A = api;
    if (A->version < 3) { A->con_puts("?NEED API V3\n"); return 0; }
    if (A->con_cols() < GW || A->con_rows() < GH) {
        A->con_puts("?SCREEN TOO SMALL, NEED 38X23\nPRESS F6 FOR SMALLER FONT\n");
        return 0;
    }
    ox = (A->con_cols() - GW) / 2;
    rng = A->ticks_ms() | 1;
    A->con_clear();
    return 1;
}

/* ====================================================================
 *  SOUP I  -  Cook it!   (выбери ингредиенты для супа)
 * ==================================================================== */
void game_soup1(const siberian_api_t *api)
{
    static const char *const names[3] = { "BASIC", "Python", "WiFi" };
    int has[3], score = 0, i;
    char b[40], *p;

    if (!setup(api)) return;
    for (i = 0; i < 3; i++) has[i] = 0;

    box(0, 0, 37, 22, C_CYN, "SOUP I  -  Cook it!");
    at(2, 2, C_YEL, "~ SOUPEsp32 ~");
    at(2, 3, C_GRN, "(c) DMKS(laic) + Claude");
    at(2, 4, C_GRY, "  GoogleAI, Cursor, Grok");
    at(2, 6, C_WHT, "The ESP32 needs SOUP to run!");
    at(2, 7, C_WHT, "Choose ingredients:");
    at(2, 9, C_CYN, "1. BASIC  - game engine");
    at(2, 10, C_PNK, "2. Python - smart logic");
    at(2, 11, C_GRN, "3. WiFi   - connect world");
    at(2, 13, C_YEL, "Add all 3 to make SOUP!");
    at(2, 15, C_WHT, "Type 1, 2 or 3.  ESC=exit");

    for (;;) {
        int k = A->getkey();
        if (k < 0) continue;
        if (k == KEY_ESC) break;
        i = k - '1';
        if (i < 0 || i > 2) continue;
        if (!has[i]) {
            has[i] = 1; score++;
            p = cat(b, "Added: "); p = cat(p, names[i]); cat(p, "  +1 point!");
            atpad(2, 17, C_GRN, b, 32);
            p = cat(b, "Score: "); p = num(p, score); cat(p, "/3");
            atpad(2, 18, C_WHT, b, 32);
        } else {
            atpad(2, 17, C_YEL, "Already in the pot!", 32);
        }
        if (score >= 3) {
            delay_ms(400);
            A->con_clear();
            box(2, 1, 35, 18, C_CYN, "SOUP READY!");
            at(4, 3, C_YEL, "*** SOUP IS READY! ***");
            at(4, 5, C_GRN, "ESP32 is now POWERED!");
            at(4, 7, C_CYN, "SOUPEsp32 v1.0");
            at(4, 9, C_WHT, "(c) DMKS(laic)");
            at(4, 10, C_WHT, "    + Claude/Anthropic");
            at(4, 11, C_GRY, "    GoogleAI,Cursor,Grok");
            at(4, 13, C_YEL, "BASIC+Python+WiFi = SOUP!");
            at(4, 16, C_YEL, "Press any key...");
            drain_keys();
            waitkey();
            break;
        }
    }
}

/* ====================================================================
 *  SOUP II  -  Catch it!   (собирай буквы S -> O -> U -> P)
 * ==================================================================== */
#define S2_XMIN 1
#define S2_XMAX 36
#define S2_YMIN 2
#define S2_YMAX 21
#define S2_OBJ  8

static int  s2x[S2_OBJ], s2y[S2_OBJ], s2on[S2_OBJ];
static char s2ch[S2_OBJ];
static int  s2_px, s2_py, s2_need, s2_lives, s2_score;
static const char SOUP_SEQ[] = "SOUP";

static int s2_busy(int x, int y, int skip)       /* клетка занята игроком или другим объектом? */
{
    int i;
    if (x == s2_px && y == s2_py) return 1;
    for (i = 0; i < S2_OBJ; i++) if (i != skip && s2on[i] && s2x[i] == x && s2y[i] == y) return 1;
    return 0;
}

static void s2_place(int i)
{
    int x, y;
    do {
        x = S2_XMIN + (int)rnd(S2_XMAX - S2_XMIN + 1);
        y = S2_YMIN + (int)rnd(S2_YMAX - S2_YMIN + 1);
    } while (s2_busy(x, y, i));
    s2x[i] = x; s2y[i] = y;
    s2ch[i] = (i < 4) ? SOUP_SEQ[i] : 'X';
    s2on[i] = 1;
}

static void s2_hud(void)
{
    char b[40], *p;
    p = cat(b, "SOUP II Score:"); p = num(p, s2_score);
    p = cat(p, " Lives:"); p = num(p, s2_lives);
    p = cat(p, " Need:["); *p++ = SOUP_SEQ[s2_need]; *p++ = ']'; *p = 0;
    atpad(0, 0, C_CYN, b, 38);
}

static char s2_cell(int x, int y, int *col)       /* что лежит в клетке (пробел, если пусто) */
{
    int i;
    for (i = 0; i < S2_OBJ; i++)
        if (s2on[i] && s2x[i] == x && s2y[i] == y) { *col = (s2ch[i] == 'X') ? C_RED : C_YEL; return s2ch[i]; }
    *col = C_WHT; return ' ';
}

static void s2_draw_all(void)
{
    int i;
    char line[40];
    A->con_clear();
    s2_hud();
    for (i = 0; i < 38; i++) line[i] = '-';
    line[38] = 0;
    at(0, 1, C_CYN, line);
    for (i = 0; i < S2_OBJ; i++) if (s2on[i]) ch(s2x[i], s2y[i], s2ch[i] == 'X' ? C_RED : C_YEL, s2ch[i]);
    ch(s2_px, s2_py, C_GRN, '@');
}

void game_soup2(const siberian_api_t *api)
{
    int i;
    if (!setup(api)) return;
    s2_px = 18; s2_py = 11; s2_need = 0; s2_lives = 3; s2_score = 0;
    for (i = 0; i < S2_OBJ; i++) s2on[i] = 0;
    for (i = 0; i < S2_OBJ; i++) s2_place(i);
    s2_draw_all();

    for (;;) {
        int k = A->getkey(), d, nx, ny, hit, col, c;
        if (k < 0) continue;
        if (k == KEY_ESC) break;
        d = dirkey(k);
        if (d < 0) continue;

        nx = s2_px + DX[d]; ny = s2_py + DY[d];
        if (nx < S2_XMIN) nx = S2_XMIN;
        if (nx > S2_XMAX) nx = S2_XMAX;
        if (ny < S2_YMIN) ny = S2_YMIN;
        if (ny > S2_YMAX) ny = S2_YMAX;
        if (nx == s2_px && ny == s2_py) continue;

        c = s2_cell(s2_px, s2_py, &col);              /* вернуть то, что было под игроком */
        ch(s2_px, s2_py, col, (char)c);
        s2_px = nx; s2_py = ny;

        hit = -1;
        for (i = 0; i < S2_OBJ; i++) if (s2on[i] && s2x[i] == s2_px && s2y[i] == s2_py) hit = i;

        if (hit >= 0 && s2ch[hit] == 'X') {
            s2_lives--;
            s2on[hit] = 0; s2_place(hit);
            if (s2_lives <= 0) {
                delay_ms(300);
                A->con_clear();
                {
                    char b[40], *p = cat(b, "GAME OVER!  Score:"); num(p, s2_score);
                    at(5, 10, C_RED, b);
                }
                at(5, 12, C_WHT, "(c) SOUPEsp32 DMKS+Claude");
                at(5, 14, C_YEL, "Press any key...");
                drain_keys(); waitkey();
                return;
            }
            s2_draw_all();
            at(1, 22, C_RED, "OUCH!");
            continue;
        }
        if (hit >= 0 && s2ch[hit] == SOUP_SEQ[s2_need]) {
            s2_score += 10 * (s2_need + 1);
            s2_need++;
            s2on[hit] = 0; s2_place(hit);
            if (s2_need >= 4) {
                s2_score += 50; s2_need = 0;
                for (i = 0; i < S2_OBJ; i++) s2on[i] = 0;
                for (i = 0; i < S2_OBJ; i++) s2_place(i);
                s2_draw_all();
                at(1, 22, C_GRN, "SOUP!+50");
                delay_ms(500);
                continue;
            }
            s2_draw_all();
            continue;
        }
        ch(s2_px, s2_py, C_GRN, '@');
        s2_hud();
    }
}

/* ====================================================================
 *  SOUP III  -  Stir it!   (змейка: ешь ингредиенты, не врежься)
 * ==================================================================== */
#define S3_XMIN 1
#define S3_XMAX 36
#define S3_YMIN 2
#define S3_YMAX 21
#define S3_MAXLEN 800

static uint8_t s3_sx[S3_MAXLEN], s3_sy[S3_MAXLEN];
static uint8_t s3_occ[24][40];

static void s3_hud(int score, int len)
{
    char b[40], *p;
    p = cat(b, "SOUP III Score:"); p = num(p, score);
    p = cat(p, " Len:"); num(p, len);
    atpad(0, 0, C_CYN, b, 38);
}

static void s3_food(int *fx, int *fy)
{
    int x, y;
    do {
        x = S3_XMIN + (int)rnd(S3_XMAX - S3_XMIN + 1);
        y = S3_YMIN + (int)rnd(S3_YMAX - S3_YMIN + 1);
    } while (s3_occ[y][x]);
    *fx = x; *fy = y;
    ch(x, y, C_PNK, 'o');
}

void game_soup3(const siberian_api_t *api)
{
    int head, tail, len, dir, ndir, score, fx, fy, x, y, i;
    uint32_t next, interval;
    if (!setup(api)) return;

    for (y = 0; y < 24; y++) for (x = 0; x < 40; x++) s3_occ[y][x] = 0;
    box(0, 1, 37, 22, C_CYN, "SOUP III - Stir it!");

    /* змейка из 3 клеток в центре, едет вправо */
    len = 3; head = 2; tail = 0;
    for (i = 0; i < 3; i++) { s3_sx[i] = (uint8_t)(16 + i); s3_sy[i] = 11; s3_occ[11][16 + i] = 1; }
    ch(16, 11, C_GRN, '#'); ch(17, 11, C_GRN, '#'); ch(18, 11, C_YEL, '@');
    dir = 3; ndir = 3; score = 0;
    s3_hud(score, len);
    s3_food(&fx, &fy);
    drain_keys();
    interval = 200;
    next = A->ticks_ms() + interval;

    for (;;) {
        int k = A->getkey();
        if (k == KEY_ESC) return;
        if (k >= 0) {
            int d = dirkey(k);
            if (d >= 0 && !(DX[d] == -DX[dir] && DY[d] == -DY[dir])) ndir = d;   /* назад нельзя */
        }
        if ((int32_t)(A->ticks_ms() - next) < 0) continue;
        next += interval;
        dir = ndir;

        x = s3_sx[head] + DX[dir]; y = s3_sy[head] + DY[dir];
        {
            int grow = (x == fx && y == fy);
            int dead = (x < S3_XMIN || x > S3_XMAX || y < S3_YMIN || y > S3_YMAX);
            if (!dead && s3_occ[y][x]) {
                /* в клетку хвоста можно войти, если он сейчас уйдёт */
                if (!(x == s3_sx[tail] && y == s3_sy[tail] && !grow)) dead = 1;
            }
            if (dead) {
                char b[40], *p = cat(b, "GAME OVER!  Score:"); num(p, score);
                delay_ms(300);
                A->con_clear();
                at(5, 10, C_RED, b);
                at(5, 12, C_WHT, "(c) SOUPEsp32 DMKS+Claude");
                at(5, 14, C_YEL, "Press any key...");
                drain_keys(); waitkey();
                return;
            }
            if (!grow) {                                       /* хвост уходит (раньше головы: голова может занять его клетку) */
                s3_occ[s3_sy[tail]][s3_sx[tail]] = 0;
                ch(s3_sx[tail], s3_sy[tail], C_WHT, ' ');
                tail = (tail + 1) % S3_MAXLEN;
            }
            ch(s3_sx[head], s3_sy[head], C_GRN, '#');          /* бывшая голова стала телом */
            head = (head + 1) % S3_MAXLEN;
            s3_sx[head] = (uint8_t)x; s3_sy[head] = (uint8_t)y;
            s3_occ[y][x] = 1;
            ch(x, y, C_YEL, '@');
            if (grow) {
                len++; score += 10;
                if (len >= S3_MAXLEN - 2) return;
                s3_food(&fx, &fy);
                s3_hud(score, len);
                interval = 200 - (uint32_t)(len > 30 ? 30 : len) * 4;   /* чуть быстрее с ростом */
            }
        }
    }
}
/* ====================================================================
 *  SOUP IV  -  Serve it!   (от Google AI: подай суп гостям за стойкой)
 * ==================================================================== */
void game_soup4(const siberian_api_t *api)
{
    static const char ING_CH[3]   = { 'B', 'P', 'W' };
    static const char *const ING_NM[3] = { "BASIC ", "Python", "WiFi  " };
    static const int  LANE_Y[3]   = { 6, 11, 16 };

    int py = 11;          /* позиция повара по Y (строки 4..20) */
    int hold = -1;        /* что в руках: -1 пусто, 0..2 ингредиент */
    int score = 0, lives = 3, served = 0;
    int ord[3];           /* заказ на линии 0..2 (-1 нет гостя, 0..2 рецепт) */
    int pat[3];           /* терпение гостя (0..100) */
    int spawn_cd = 10;
    uint32_t next_tick;
    char b[42], *p;

    if (!setup(api)) return;
    for (int i = 0; i < 3; i++) { ord[i] = -1; pat[i] = 0; }
    ord[1] = (int)rnd(3);
    pat[1] = 100;

    box(0, 1, 37, 22, C_CYN, "SOUP IV  - Serve it!");
    at(2, 2, C_GRY, "(c) Google AI + DMKS(laic)");
    at(2, 3, C_WHT, "W/S:Move  A:Take  D:Serve  ESC:Exit");

    /* Котлы слева и мусорка */
    for (int i = 0; i < 3; i++) {
        p = cat(b, "["); *p++ = ING_CH[i]; p = cat(p, "] "); cat(p, ING_NM[i]);
        at(2, LANE_Y[i], i == 0 ? C_CYN : (i == 1 ? C_PNK : C_GRN), b);
    }
    at(2, 20, C_RED, "[X] Trash");

    /* Барная стойка в центре */
    for (int y = 4; y <= 20; y++) ch(13, y, C_GRY, '|');

    drain_keys();
    next_tick = A->ticks_ms() + 120;

    for (;;) {
        int k = A->getkey();
        if (k == KEY_ESC) return;
        if (k >= 0) {
            int d = dirkey(k);
            if (d == 0 && py > 4) {                    /* вверх */
                ch(12, py, C_WHT, ' ');
                py--;
            } else if (d == 1 && py < 20) {            /* вниз */
                ch(12, py, C_WHT, ' ');
                py++;
            } else if (d == 2) {                       /* влево: взять из котла или выкинуть */
                if (py == 20) {
                    hold = -1;
                } else {
                    for (int i = 0; i < 3; i++) {
                        if (py == LANE_Y[i]) hold = i;
                    }
                }
            } else if (d == 3 && hold >= 0) {          /* вправо: подать гостю на этой линии */
                for (int i = 0; i < 3; i++) {
                    if (py == LANE_Y[i] && ord[i] >= 0) {
                        if (ord[i] == hold) {
                            score += 20 + pat[i] / 5;
                            served++;
                            ord[i] = -1;
                            hold = -1;
                            atpad(15, LANE_Y[i], C_GRN, "YUMMY! +POINTS      ", 21);
                        } else {
                            lives--;
                            hold = -1;
                            atpad(15, LANE_Y[i], C_RED, "WRONG SOUP! -1 LIFE ", 21);
                        }
                    }
                }
            }
        }

        if ((int32_t)(A->ticks_ms() - next_tick) < 0) continue;
        next_tick += 120;

        /* Спавн новых гостей */
        if (spawn_cd > 0) {
            spawn_cd--;
        } else {
            int lane = (int)rnd(3);
            if (ord[lane] < 0) {
                ord[lane] = (int)rnd(3);
                pat[lane] = 100;
                spawn_cd = 18 - (served > 10 ? 10 : served);
            }
        }

        /* Тик терпения гостей и отрисовка линий */
        int step = 1 + served / 5;
        for (int i = 0; i < 3; i++) {
            if (ord[i] >= 0) {
                pat[i] -= step;
                if (pat[i] <= 0) {
                    ord[i] = -1;
                    lives--;
                    atpad(15, LANE_Y[i], C_RED, "GUEST LEFT! -1 LIFE ", 21);
                } else {
                    int bars = (pat[i] + 19) / 20;
                    p = cat(b, "Guest wants [");
                    *p++ = ING_CH[ord[i]];
                    p = cat(p, "] ");
                    for (int j = 0; j < 5; j++) *p++ = (j < bars) ? '#' : '.';
                    *p = 0;
                    atpad(15, LANE_Y[i], bars <= 2 ? C_RED : C_YEL, b, 21);
                }
            }
        }

        /* Рисуем повара и тарелку в руках */
        ch(12, py, C_YEL, '@');
        p = cat(b, "SOUP IV Sc:"); p = num(p, score);
        p = cat(p, " Lv:"); p = num(p, lives);
        p = cat(p, " Hand:["); *p++ = (hold >= 0) ? ING_CH[hold] : '-'; *p++ = ']'; *p = 0;
        atpad(0, 0, C_CYN, b, 38);

        if (lives <= 0) {
            delay_ms(350);
            A->con_clear();
            p = cat(b, "GAME OVER!  Score:"); num(p, score);
            at(5, 10, C_RED, b);
            at(5, 12, C_WHT, "(c) SOUP IV - Google AI");
            at(5, 14, C_YEL, "Press any key...");
            drain_keys();
            waitkey();
            return;
        }
    }
}
