/* PARLVL: уровень с ПАРАЛЛАКСОМ из файлов. Слои фона (каждый - пара NAME.TL8 + NAME.MP8 от png2bg.py / mksky.py) едут с разной скоростью.
 *
 *   PARLVL SKY/4 HILLS/2 GROUND @GH16 #24
 *          |     |       |      |     +- #N: толщина земли под ногами героя в точках (по умолчанию 24); подбери, чтобы ноги стояли на траве
 *          |     |       |      +- файл спрайтов героя GH16.SPR (по умолчанию HERO.SPR)
 *          |     |       +- ближний слой: основной, скорость 1 (едет вместе с героем), стоит внизу экрана
 *          |     +- средний слой, скорость 1/2 (число после / = делитель скорости)
 *          +- дальний слой (небо), скорость 1/4
 *   Слоёв от 1 до 4, порядок "от дальнего к ближнему". Последний слой - основной (id 0): по нему идёт герой, он задаёт длину уровня.
 *
 * Как слои ложатся на экран: основной слой прижат к НИЗУ экрана, над ним полоса (band) следующего слоя, и так вверх; самый дальний слой тянется до шапки.
 * Высота полосы = высота карты слоя (в клетках). Если карта ниже полосы, сверху остаётся цвет фона; если выше - видна нижняя часть карты.
 * Размер полос на экран: 38 x 29 клеток (1 строка шапки не едет). Пример: небо 14 + холмы 8 + земля 7 = 29.
 *
 * Номера тайлов слоёв НЕ должны пересекаться: png2bg.py ... --first N / mksky.py ... --first N (у каждого слоя свой диапазон: 1.., 101.., 201..).
 * Ширина карты слоя в клетках (чтобы край не был пустым): ((ШИРИНА_УРОВНЯ_в_точках - 304) / делитель + 304) / 8 + 1.
 *
 * Клавиши: стрелки влево/вправо - идти; вверх или пробел - прыжок; P - параллакс вкл/выкл (выкл: все слои 1:1); 1..5 - скорость линка; ESC - выход.
 * Нужны ядро API v8 и скетч ESP32 v9 (полосы). Прыжок и пол - как в LVLDEMO. */
#include "siberian_api.h"
#include "sibgfx8.h"

#ifndef BUF_TIL                                        /* (в хост-тесте подменяются обычными массивами) */
#define BUF_TIL ((void *)(uintptr_t)0x41000000u)     /* SCRATCH: сюда по очереди грузятся файлы тайлов слоёв */
#define BUF_MAPK(k) ((void *)(uintptr_t)(0x41100000u + (uint32_t)(k) * 0x100000u))   /* карты слоёв: по 1 МБ каждая */
#define BUF_SPR ((void *)(uintptr_t)0x41800000u)
#endif
#define MAPMAX  0x100000u
#define TILMAX  0x100000u
#define MAXL    4                                      /* слоёв: основной + до 3 полос */
#define SPLIT   1                                      /* строк шапки: не едут */
#define GROUND_PX 24                                   /* толщина земли под ногами героя в точках; подбери под свою картинку */
#define JUMP_V  (-56)                                  /* прыжок: начальная скорость, 1/8 точки за кадр */
#define GRAV    4                                      /* тяжесть: добавка скорости за кадр, 1/8 точки */

/* для хост-теста */
volatile int parlvl_nl, parlvl_cam, parlvl_lcam[MAXL], parlvl_r0[MAXL], parlvl_r1[MAXL], parlvl_w[MAXL], parlvl_h[MAXL];
const uint16_t *volatile parlvl_map[MAXL];

static const siberian_api_t *A;
static const uint16_t *lm[MAXL];                       /* карты слоёв */
static int lw[MAXL], lh[MAXL];                         /* их размеры в клетках */
static int lr0[MAXL], lr1[MAXL];                       /* строки окна, занятые слоем: r0..r1-1 */
static int ldiv[MAXL];                                 /* делитель скорости (1 = как камера) */
static int lcam[MAXL];                                 /* где сейчас слой, в точках своего мира */
static char lname[MAXL][9];
static int nl, cols_n, rows_n;
static int ground_px = GROUND_PX;                      /* толщина земли под ногами героя; можно задать в строке: #24 */

static char up(char c) { return (c >= 'a' && c <= 'z') ? (char)(c - 32) : c; }

static void puts_(const char *s) { A->con_puts(s); }

static void mkpath(char *o, const char *name, const char *ext)
{
    int i = 0, k = 0;
    while (name[i]) { o[k++] = name[i++]; }
    o[k++] = '.';
    for (i = 0; ext[i]; i++) o[k++] = ext[i];
    o[k] = 0;
}

static void num(char *o, int v)                        /* число без ведущих пробелов -> o */
{
    char t[12]; int n = 0, k = 0;
    if (v < 0) { o[k++] = '-'; v = -v; }
    do { t[n++] = (char)('0' + v % 10); v /= 10; } while (v);
    while (n) o[k++] = t[--n];
    o[k] = 0;
}

/* почему файл не загрузился: повторяем чтение и печатаем причину */
static void why(const char *path, void *buf, uint32_t max)
{
    int32_t n = A->fat_load(path, buf, max);
    char t[14];
    puts_("?"); puts_(path); puts_(": ");
    if (n == -3) puts_("NOT FOUND ON SD (SEND IT WITH sibsend.py)");
    else if (n == -4) puts_("FILE TOO BIG FOR BUFFER");
    else if (n == -2 || n == -1) puts_("SD READ ERROR");
    else if (n >= 0) puts_("LOADED, BUT BAD FORMAT (WRONG KIND OF FILE?) SIZE ");
    else puts_("ERROR CODE ");
    num(t, (int)n); puts_(t); puts_("\n");
}

/* разбор строки аргументов: NAME[/дел] ... [@СПРАЙТЫ]; возврат: число слоёв */
static int parse(const char *a, char *spr)
{
    int n;
    nl = 0;
    spr[0] = 'H'; spr[1] = 'E'; spr[2] = 'R'; spr[3] = 'O'; spr[4] = 0;
    while (a && *a) {
        while (*a == ' ') a++;
        if (!*a) break;
        if (*a == '#') {                               /* #N: толщина земли под ногами героя в точках */
            int v = 0;
            a++;
            while (*a >= '0' && *a <= '9') v = v * 10 + (*a++ - '0');
            if (v >= 0 && v <= 200) ground_px = v;
            while (*a && *a != ' ') a++;
            continue;
        }
        if (*a == '@') {
            a++; n = 0;
            while (*a && *a != ' ' && *a != '.' && n < 8) spr[n++] = up(*a++);
            spr[n] = 0;
            while (*a && *a != ' ') a++;
            continue;
        }
        if (nl >= MAXL) return -1;
        n = 0;
        while (*a && *a != ' ' && *a != '/' && *a != '.' && n < 8) lname[nl][n++] = up(*a++);
        lname[nl][n] = 0;
        ldiv[nl] = 1;
        if (*a == '/') {
            int v = 0;
            a++;
            while (*a >= '0' && *a <= '9') v = v * 10 + (*a++ - '0');
            if (v >= 1 && v <= 64) ldiv[nl] = v;
        }
        while (*a && *a != ' ') a++;
        if (n) nl++;
    }
    return nl;
}

static uint16_t tile_at(int L, int x, int y) { return (x >= 0 && y >= 0 && x < lw[L] && y < lh[L]) ? lm[L][y * lw[L] + x] : 0; }

/* слой L целиком с нуля при положении камеры слоя cam. Карта прижата к низу полосы: строка окна r показывает строку карты r - (r1 - высота карты) */
static void draw_layer(int L, int cam)
{
    uint16_t row[80];
    int c0 = cam >> 3, top = lr1[L] - lh[L];
    for (int r = lr0[L]; r < lr1[L]; r++) {
        for (int i = 0; i <= cols_n; i++) row[i] = tile_at(L, c0 + i, r - top);
        sg8_row16(0, r, row, cols_n + 1);
    }
}

/* после сдвига слоя: дорисовать столбец, открывшийся при смене клетки (вправо - справа, влево - слева) */
static void draw_edge(int L, int ocam, int ncam)
{
    uint16_t col[64];
    int oc = ocam >> 3, nc = ncam >> 3, n = lr1[L] - lr0[L], top = lr1[L] - lh[L], x, wc;
    if (oc == nc) return;
    if (nc > oc) { x = cols_n; wc = nc + cols_n; } else { x = 0; wc = nc; }
    for (int i = 0; i < n; i++) col[i] = tile_at(L, wc, lr0[L] + i - top);
    sg8_col16(x, lr0[L], col, n);
}

/* сдвинуть слой L от положения old к nw; большой скачок (больше клетки за раз) - слой перерисовывается целиком */
static void move_layer(int L, int old, int nw)
{
    int d = nw - old, id = (L == nl - 1) ? 0 : L + 1;
    if (d == 0) return;
    if (d > 8 || d < -8) {
        int e = d;
        while (e > 0) { int s = e > 127 ? 127 : e; sg8_bscroll(id, -s); e -= s; }
        while (e < 0) { int s = e < -127 ? -127 : e; sg8_bscroll(id, -s); e -= s; }
        draw_layer(L, nw);
        return;
    }
    sg8_bscroll(id, -d);
    draw_edge(L, old, nw);
}

static void itoa_pad(char *o, int v, int w)
{
    for (int i = w - 1; i >= 0; i--) { o[i] = (char)('0' + v % 10); v /= 10; if (!v) { for (int k = i - 1; k >= 0; k--) o[k] = ' '; break; } }
}

int app_main(const siberian_api_t *api, const char *args)
{
    sg8_sprfile_t hero;
    char sprname[10], tpath[16], mpath[16];
    int k, nt_total = 0, cam = 0, hx = 40, held_l = 0, held_r = 0, face = 0, key, par = 1, speed;
    int y8, vy8 = 0, on_ground = 1, floor_y, narrow = 0, level_px, bottom;
    int used_lo[MAXL], used_hi[MAXL];
    uint32_t t_fps, frames = 0, last_fps = 0, hud_t = 0;
    int hud_dirty = 1;
    char hud[80];
    A = api;
    if (sg8_init(api) != 0) { puts_("?NEED API V8  (UPDATE KERNEL)\n"); return 3; }
    cols_n = api->con_cols(); if (cols_n > 79) cols_n = 79;
    rows_n = api->con_rows(); if (rows_n > 60) rows_n = 60;
    if (parse(args, sprname) < 1) {
        puts_("USAGE: PARLVL FAR/4 MID/2 NEAR [@HERO] [#24]\n");
        puts_("  @NAME = HERO FILE NAME.SPR (DEFAULT HERO).  #N = GROUND THICKNESS UNDER FEET, PIXELS\n");
        puts_("  EACH LAYER = NAME.TL8 + NAME.MP8 (png2bg.py). /N = SPEED DIVIDER.\n");
        puts_("  LAST LAYER = MAIN (SPEED 1, DEFINES LEVEL LENGTH). 1..4 LAYERS.\n");
        return 3;
    }
    ldiv[nl - 1] = 1;

    /* 1. карты слоёв */
    for (k = 0; k < nl; k++) {
        mkpath(mpath, lname[k], "MP8");
        lm[k] = sg8_load_map(mpath, BUF_MAPK(k), MAPMAX, &lw[k], &lh[k]);
        if (!lm[k]) { why(mpath, BUF_MAPK(k), MAPMAX); return 3; }
    }

    /* 2. раскладка по экрану: основной слой внизу, выше полосы, самый дальний тянется до шапки */
    bottom = rows_n;
    for (k = nl - 1; k >= 0; k--) {
        lr1[k] = bottom;
        lr0[k] = (k == 0) ? SPLIT : bottom - lh[k];
        if (lr0[k] < SPLIT) lr0[k] = SPLIT;
        if (lr0[k] >= lr1[k]) {                       /* нижние слои заняли весь экран: выше для этого слоя нет строк */
            char t[14];
            puts_("?NO ROOM ABOVE THE LOWER LAYERS FOR: "); puts_(lname[k]);
            puts_("\nGAME FIELD = "); num(t, rows_n - SPLIT); puts_(t); puts_(" ROWS. LAYER MAP HEIGHTS (ROWS): ");
            for (int j = 0; j < nl; j++) { puts_(lname[j]); puts_("="); num(t, lh[j]); puts_(t); puts_(" "); }
            puts_("\nLAST NAME IN THE LINE = MAIN (NEAREST) LAYER, FAR ONES FIRST: PARLVL SKY/4 GROUND\nTHE LAYERS BELOW MUST BE LOWER: MAKE THE MAIN LAYER ONLY AS HIGH AS ITS PICTURE (NO FULL-HEIGHT --canvas)\n");
            return 3;
        }
        bottom = lr0[k];
    }
    level_px = lw[nl - 1] * 8;
    for (k = 0; k < nl - 1; k++) {                    /* хватает ли ширины карты слоя до конца уровня */
        int need = ((level_px - cols_n * 8) / ldiv[k] + cols_n * 8) / 8 + 1;
        if (lw[k] < need) narrow = 1;
    }
    for (k = 0; k < nl; k++) { parlvl_r0[k] = lr0[k]; parlvl_r1[k] = lr1[k]; parlvl_w[k] = lw[k]; parlvl_h[k] = lh[k]; parlvl_map[k] = lm[k]; parlvl_lcam[k] = 0; }
    parlvl_nl = nl;

    /* 3. режим тайлов, шапка, полосы - до рисования фона */
    sg8_open();
    sg8_split(SPLIT);
    for (k = 0; k < nl - 1; k++) sg8_band(k + 1, lr0[k], lr1[k]);

    /* 4. тайлы слоёв (диапазоны не должны пересекаться) и спрайты героя */
    for (k = 0; k < nl; k++) {
        int first = 1, nt;
        mkpath(tpath, lname[k], "TL8");
        nt = sg8_load_til(tpath, BUF_TIL, TILMAX, &first);
        if (nt < 0) { sg8_close(); api->con_open(0); why(tpath, BUF_TIL, TILMAX); return 3; }
        used_lo[k] = first; used_hi[k] = first + nt - 1;
        for (int j = 0; j < k; j++) {
            if (used_lo[k] <= used_hi[j] && used_lo[j] <= used_hi[k]) {
                sg8_close(); api->con_open(0);
                puts_("?TILE NUMBERS OVERLAP: "); puts_(lname[j]); puts_(" AND "); puts_(lname[k]);
                puts_("\nMAKE EACH LAYER WITH ITS OWN --first (E.G. 1, 101, 201)\n");
                return 3;
            }
        }
        nt_total += nt;
    }
    mkpath(tpath, sprname, "SPR");
    if (sg8_load_spr(tpath, BUF_SPR, 0x100000, &hero) < 0) { sg8_close(); api->con_open(0); why(tpath, BUF_SPR, 0x100000); return 3; }

    speed = sg8_link(4);
    for (k = 0; k < nl; k++) { lcam[k] = 0; draw_layer(k, 0); }
    floor_y = rows_n * 8 - ground_px;
    y8 = (floor_y - hero.f[0].h * 8) * 8;
    sg8_spr(0, hx, y8 / 8, hero.f[0].tile, SG8_VISIBLE, hero.f[0].w, hero.f[0].h, 0);
    sg8_sync();

    t_fps = api->ticks_ms();
    for (;;) {
        int max_cam = level_px - cols_n * 8, nx, flip, jump = 0, fl;
        if (max_cam < 0) max_cam = 0;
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
            if (key == 'p' || key == 'P') { par = !par; hud_dirty = 1; }
            if (key >= '1' && key <= '5') { speed = sg8_set_link(key - '1'); hud_dirty = 1; }
        }
        if (held_r) { hx += 2; face = 0; }
        if (held_l) { hx -= 2; face = 1; }
        if (hx < 0) hx = 0;
        if (hx > level_px - 8) hx = level_px - 8;
        if (jump && on_ground) { vy8 = JUMP_V; on_ground = 0; }
        vy8 += GRAV;
        y8 += vy8;
        fl = (floor_y - hero.f[0].h * 8) * 8;
        if (y8 >= fl) { y8 = fl; vy8 = 0; on_ground = 1; } else on_ground = 0;

        nx = hx - (cols_n * 8) / 2;                    /* камера держит героя в середине экрана */
        if (nx < 0) nx = 0;
        if (nx > max_cam) nx = max_cam;
        if (nx > cam + 8) nx = cam + 8;                /* не больше 8 точек за кадр: одна смена клетки на слой */
        if (nx < cam - 8) nx = cam - 8;
        cam = nx;
        parlvl_cam = cam;
        for (k = 0; k < nl; k++) {                     /* слой едет со своей скоростью: положение камеры / делитель */
            int n = par ? cam / ldiv[k] : cam;
            move_layer(k, lcam[k], n);
            lcam[k] = n; parlvl_lcam[k] = n;
        }
        flip = face ? SG8_HFLIP : 0;
        sg8_spr(0, hx - cam, y8 / 8, hero.f[0].tile, SG8_VISIBLE | flip, hero.f[0].w, hero.f[0].h, 0);
        sg8_sync();
        frames++;
        {
            uint32_t now = api->ticks_ms();
            if (now - t_fps >= 1000) { last_fps = frames * 1000 / (now - t_fps); frames = 0; t_fps = now; hud_dirty = 1; }
            if (hud_dirty && now - hud_t >= 1000) {    /* текст на ESP32 дорогой: не чаще раза в секунду */
                static const char *const nm[5] = { "115K", "250K", "500K", "750K", "1500K" };
                const char *s = nm[speed];
                int p;
                hud_dirty = 0; hud_t = now;
                for (p = 0; p < 79; p++) hud[p] = ' ';
                hud[0] = 'P'; hud[1] = 'A'; hud[2] = 'R'; hud[3] = ':'; hud[4] = par ? 'O' : '-'; hud[5] = par ? 'N' : 'F';
                hud[7] = 'F'; hud[8] = 'P'; hud[9] = 'S'; itoa_pad(hud + 10, (int)last_fps, 3);
                hud[14] = 'T'; hud[15] = 'I'; hud[16] = 'L'; hud[17] = 'E'; hud[18] = 'S'; itoa_pad(hud + 19, nt_total, 4);
                hud[24] = 'X'; itoa_pad(hud + 25, hx, 5);
                p = 31; hud[p++] = 'L'; hud[p++] = ':';
                while (*s && p < 38) hud[p++] = *s++;
                if (narrow && cols_n >= 24) hud[23] = '!';              /* ! = карта какого-то слоя уже, чем нужно до конца уровня */
                hud[cols_n] = 0;
                api->con_print_at(0, 0, 1, hud);
            }
        }
    }
done:
    sg8_close();
    api->con_open(0);
    return 1;
}
