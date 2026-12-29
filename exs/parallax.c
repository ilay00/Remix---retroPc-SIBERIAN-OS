/* PARALLAX: демо полос параллакса движка v9 (нужны ядро API v8 и скетч ESP32 v9).
 *
 * Экран как в Helsing: ночное кладбище, 38x30 клеток. Три слоя фона едут с РАЗНОЙ скоростью:
 *   небо с луной  = полоса 1 (строки 2..11), скорость 1/4;
 *   деревья       = полоса 2 (строки 12..21), скорость 1/2;
 *   земля и трава = основной слой (строки 22..29), скорость 1.
 * Верхние 2 строки (HUD) неподвижны. Герой, надгробия, столбик-препятствие и табличка в конце уровня - спрайты банка v8.
 * Фон собран из ПРОТОТИПОВ: луна, 3 дерева и несколько земляных тайлов рисуются один раз, одинаковые тайлы склеиваются
 * (add_tile), потом картой фон набирается из этих тайлов. Число уникальных тайлов показано в шапке (TILES): это и есть "вес" ассетов.
 *
 * Клавиши: стрелки влево/вправо - идти; стрелка вверх или пробел - прыжок; P - параллакс вкл/выкл (выкл: все слои 1:1);
 *          1..5 - скорость линка D1<->ESP32; ESC - выход.
 * Столбик (x=400) высотой 32 - препятствие: его можно перепрыгнуть и встать сверху. Табличка (x=960) - конец уровня. */
#include "siberian_api.h"
#include "sibgfx8.h"

#define WORLD_W   1024            /* ширина уровня в точках */
#define GROUND_Y  176             /* верх травы (строка 22) */
#define HERO_H    16
#define PIL_X     400
#define PIL_W     16
#define PIL_H     32
#define SIGN_X    960
#define SPLIT_ROWS 2
#define SKY_R0    2
#define SKY_R1    12              /* строки 2..11 */
#define TRE_R0    12
#define TRE_R1    22              /* строки 12..21 */
#define GRD_R0    22              /* строки 22..29: основной слой */
#define GRD_R1    30

#define SKYW  72                  /* ширина карт слоёв в клетках */
#define TREW  104
#define GRDW  130

#define ID_HERO 0
#define ID_TOMB0 1                /* 1..3 */
#define ID_PIL  4
#define ID_SIGN 5
#define S_HERO_A 0
#define S_HERO_B 2
#define S_TOMB   8
#define S_PIL    16
#define S_SIGN   32

static const siberian_api_t *A;

/* ---------- холст для рисования прототипов ---------- */
#define CW 48
#define CH 80
static uint8_t cv[CH][CW];

static void cv_clear(void) { for (int y = 0; y < CH; y++) for (int x = 0; x < CW; x++) cv[y][x] = 0; }
static void cpx(int x, int y, int c) { if (x >= 0 && x < CW && y >= 0 && y < CH) cv[y][x] = (uint8_t)c; }
static void crect(int x0, int y0, int x1, int y1, int c) { for (int y = y0; y <= y1; y++) for (int x = x0; x <= x1; x++) cpx(x, y, c); }
static void cdisc(int cx2, int cy2, int r2, int c)        /* центр и радиус в половинках точки */
{
    for (int y = 0; y < CH; y++) for (int x = 0; x < CW; x++) {
        int dx = 2 * x + 1 - cx2, dy = 2 * y + 1 - cy2;
        if (dx * dx + dy * dy <= r2 * r2) cv[y][x] = (uint8_t)c;
    }
}
static int iabs(int v) { return v < 0 ? -v : v; }
static void cline(int x0, int y0, int x1, int y1, int w, int c)     /* линия толщиной w точек */
{
    int n = iabs(x1 - x0) > iabs(y1 - y0) ? iabs(x1 - x0) : iabs(y1 - y0);
    for (int i = 0; i <= n; i++) {
        int x = n ? x0 + (x1 - x0) * i / n : x0, y = n ? y0 + (y1 - y0) * i / n : y0;
        for (int a = 0; a < w; a++) for (int b = 0; b < w; b++) cpx(x + a - w / 2, y + b - w / 2, c);
    }
}

/* ---------- тайлы фона с отбрасыванием одинаковых ---------- */
static uint8_t tdata[256][32];
static int ntiles;                                  /* занято 1..ntiles; 0 = пустой тайл */

static int add_tile(const uint8_t *d)
{
    int blank = 1;
    for (int i = 0; i < 32; i++) if (d[i]) { blank = 0; break; }
    if (blank) return 0;
    for (int t = 1; t <= ntiles; t++) {
        int same = 1;
        for (int i = 0; i < 32; i++) if (tdata[t][i] != d[i]) { same = 0; break; }
        if (same) return t;
    }
    if (ntiles >= 255) return 0;                    /* страница 0 полна */
    ntiles++;
    for (int i = 0; i < 32; i++) tdata[ntiles][i] = d[i];
    return ntiles;
}

/* вырезать из холста w x h тайлов (с левого верха) в out[h][w] */
static void cut(int w, int h, uint8_t *out, int stride)
{
    uint8_t d[32];
    for (int ty = 0; ty < h; ty++) for (int tx = 0; tx < w; tx++) {
        for (int y = 0; y < 8; y++) for (int x = 0; x < 4; x++)
            d[y * 4 + x] = (uint8_t)((cv[ty * 8 + y][tx * 8 + x * 2] << 4) | cv[ty * 8 + y][tx * 8 + x * 2 + 1]);
        out[ty * stride + tx] = (uint8_t)add_tile(d);
    }
}

static unsigned rs = 12345u;
static int rnd(int n) { rs = rs * 1103515245u + 12345u; return (int)((rs >> 16) % (unsigned)n); }

/* ---------- карты слоёв ---------- */
static uint8_t skymap[10][SKYW], tremap[10][TREW], grdmap[8][GRDW];

static void put_block(uint8_t *map, int stride, int col, int row, const uint8_t *blk, int w, int h)
{
    for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) map[(row + y) * stride + col + x] = blk[y * w + x];
}

static void make_sky(void)
{
    static uint8_t moon[6][6];
    for (int y = 0; y < 10; y++) for (int x = 0; x < SKYW; x++) skymap[y][x] = 0;
    cv_clear();
    cdisc(48, 48, 44, 15);                                      /* луна: диск радиусом 22 точки */
    cdisc(32, 36, 12, 12); cdisc(62, 56, 16, 12); cdisc(40, 66, 8, 12); cdisc(66, 30, 6, 12);   /* кратеры */
    cut(6, 6, &moon[0][0], 6);
    put_block(&skymap[0][0], SKYW, 24, 1, &moon[0][0], 6, 6);
    /* звёзды: 8 разных тайлов с 1..3 точками, разбросаны по небу (кроме луны) */
    uint8_t st[8];
    for (int k = 0; k < 8; k++) {
        uint8_t d[32];
        for (int i = 0; i < 32; i++) d[i] = 0;
        int n = 1 + (k & 1) + (k >> 2 & 1);
        for (int j = 0; j < n; j++) {
            int x = rnd(8), y = rnd(8), c = (j == 0) ? 1 : 12;
            if (x & 1) d[y * 4 + x / 2] = (uint8_t)((d[y * 4 + x / 2] & 0xF0) | c);
            else d[y * 4 + x / 2] = (uint8_t)((d[y * 4 + x / 2] & 0x0F) | (c << 4));
        }
        st[k] = (uint8_t)add_tile(d);
    }
    for (int i = 0; i < 34; i++) {
        int c = rnd(SKYW), r = rnd(10);
        if (c >= 23 && c <= 31 && r <= 7) continue;             /* там луна */
        if (!skymap[r][c]) skymap[r][c] = st[rnd(8)];
    }
}

static void tree_proto(int kind, uint8_t *out)                  /* 6 x 10 тайлов (48 x 80 точек) */
{
    cv_clear();
    if (kind == 2) {                                            /* ёлка */
        for (int t = 0; t < 5; t++) {
            int top = 8 + t * 13, hw = 4 + t * 4;
            for (int y = 0; y < 17; y++) {
                int w = hw * y / 16 + 2;
                crect(24 - w, top + y, 23 + w, top + y, (y & 7) == 0 ? 13 : 5);
            }
        }
        crect(22, 70, 25, 79, 9);
    } else {                                                    /* мёртвое дерево: ствол и ветви */
        for (int y = 18; y < 80; y++) { int hw = 2 + (y - 18) / 18; crect(24 - hw, y, 23 + hw, y, 11); crect(24 - hw, y, 24 - hw, y, 12); }
        if (kind == 0) {
            cline(24, 52, 8, 34, 2, 11); cline(8, 34, 4, 20, 2, 11); cline(8, 34, 14, 22, 2, 11);
            cline(24, 42, 40, 28, 2, 11); cline(40, 28, 44, 12, 2, 11); cline(24, 30, 16, 14, 2, 11); cline(24, 24, 30, 8, 2, 11);
        } else {
            cline(24, 56, 42, 40, 2, 11); cline(42, 40, 45, 26, 2, 11); cline(24, 46, 6, 32, 2, 11); cline(6, 32, 10, 16, 2, 11);
            cline(24, 34, 34, 18, 2, 11); cline(34, 18, 28, 6, 2, 11); cline(24, 28, 12, 20, 2, 11);
        }
    }
    cut(6, 10, out, 6);
}

static void make_trees(void)
{
    static uint8_t proto[3][60];
    for (int k = 0; k < 3; k++) tree_proto(k, proto[k]);
    for (int y = 0; y < 10; y++) for (int x = 0; x < TREW; x++) tremap[y][x] = 0;
    static const uint8_t pos[11] = { 2, 11, 20, 31, 40, 49, 58, 67, 77, 88, 97 };
    static const uint8_t kind[11] = { 0, 2, 1, 0, 2, 2, 1, 0, 2, 1, 0 };
    for (int i = 0; i < 11; i++) put_block(&tremap[0][0], TREW, pos[i], 0, proto[kind[i]], 6, 10);
}

static void make_ground(void)
{
    uint8_t gv[4], dv[2][4];
    for (int v = 0; v < 4; v++) {                               /* трава: низ - земля, верх - острия травинок */
        cv_clear();
        crect(0, 0, 7, 7, 0);
        crect(0, 3, 7, 7, 5);
        for (int x = 0; x < 8; x++) { int h = 1 + rnd(3); for (int y = 3 - h; y < 3; y++) cpx(x, y, (y & 1) ? 13 : 5); }
        for (int i = 0; i < 3; i++) cpx(rnd(8), 4 + rnd(4), 13);
        cut(1, 1, &gv[v], 1);
    }
    for (int d = 0; d < 2; d++) for (int v = 0; v < 4; v++) {   /* земля: светлее наверху, темнее внизу */
        cv_clear();
        crect(0, 0, 7, 7, 9);
        for (int i = 0; i < 6; i++) cpx(rnd(8), rnd(8), d ? 11 : 8);
        if (d) for (int i = 0; i < 4; i++) cpx(rnd(8), rnd(8), 0);
        cut(1, 1, &dv[d][v], 1);
    }
    for (int x = 0; x < GRDW; x++) {
        grdmap[0][x] = gv[(x * 7 + (x >> 2)) & 3];
        for (int r = 1; r < 8; r++) grdmap[r][x] = dv[r >= 3][(x * 5 + r * 3 + (x >> 3)) & 3];
    }
}

static int tile_at(int L, int col, int lr)
{
    if (L == 1) return skymap[lr][col % SKYW];
    if (L == 2) return tremap[lr][col % TREW];
    return grdmap[lr][col < GRDW ? col : 0];
}

/* ---------- спрайты: герой, надгробие, столбик, табличка ---------- */
static void upload(int t0, int wt, int ht)
{
    uint8_t d[32];
    for (int ty = 0; ty < ht; ty++) for (int tx = 0; tx < wt; tx++) {
        for (int y = 0; y < 8; y++) for (int x = 0; x < 4; x++)
            d[y * 4 + x] = (uint8_t)((cv[ty * 8 + y][tx * 8 + x * 2] << 4) | cv[ty * 8 + y][tx * 8 + x * 2 + 1]);
        sg8_stile(t0 + ty * wt + tx, d);
    }
}

static void from_text(int w, int h, const char *const *rows)
{
    for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {
        char ch = rows[y][x]; int c = 0;
        if (ch >= '0' && ch <= '9') c = ch - '0'; else if (ch >= 'A' && ch <= 'F') c = ch - 'A' + 10;
        cpx(x, y, c);
    }
}

static void make_sprites(void)
{
    static const char *const heroA[16] = {
        "..9999..", ".999999.", ".777777.", ".717717.", ".777777.", "..2222..", ".EEEEEE.", "E.EEEE.E",
        "7.EEEE.7", "..EEEE..", "..6666..", "..6..6..", "..6..6..", "..6..6..", ".99..99.", ".99..99." };
    static const char *const heroB[16] = {
        "..9999..", ".999999.", ".777777.", ".717717.", ".777777.", "..2222..", ".EEEEEE.", "E.EEEE.E",
        "7.EEEE.7", "..EEEE..", "..6666..", ".66..66.", ".6....6.", "6......6", "99....99", "99....99" };
    cv_clear(); from_text(8, 16, heroA); upload(S_HERO_A, 1, 2);
    cv_clear(); from_text(8, 16, heroB); upload(S_HERO_B, 1, 2);

    cv_clear();                                                 /* надгробие 16x16 */
    crect(2, 4, 13, 15, 12); crect(4, 1, 11, 3, 12); crect(3, 2, 12, 3, 12);
    crect(7, 5, 8, 12, 11); crect(5, 7, 10, 8, 11);
    crect(2, 14, 13, 15, 11);
    upload(S_TOMB, 2, 2);

    cv_clear();                                                 /* столбик 16x32 */
    crect(3, 4, 12, 31, 12); crect(1, 0, 14, 4, 15); crect(1, 28, 14, 31, 11);
    for (int y = 10; y < 28; y += 6) crect(3, y, 12, y, 11);
    crect(3, 4, 4, 27, 15);
    upload(S_PIL, 2, 4);

    cv_clear();                                                 /* табличка 24x24: щит со стрелкой на столбе */
    crect(11, 12, 12, 23, 9); crect(1, 0, 22, 13, 1); crect(2, 1, 21, 12, 9);
    crect(5, 6, 15, 7, 1); crect(15, 3, 16, 10, 1); crect(17, 4, 18, 9, 1); crect(19, 5, 20, 8, 1);
    upload(S_SIGN, 3, 3);
}

/* ---------- слои: рисование ---------- */
static int cols_n;
static const int lay_r0[3] = { GRD_R0, SKY_R0, TRE_R0 };       /* индекс = номер слоя 0, 1, 2 */
static const int lay_r1[3] = { GRD_R1, SKY_R1, TRE_R1 };

static void draw_layer(int L, int cam)                          /* весь слой с нуля: cols+1 столбцов */
{
    uint8_t row[80];
    int c0 = cam >> 3;
    for (int r = lay_r0[L]; r < lay_r1[L]; r++) {
        for (int i = 0; i <= cols_n; i++) row[i] = (uint8_t)tile_at(L, c0 + i, r - lay_r0[L]);
        sg8_row(0, r, row, cols_n + 1);
    }
}

static void draw_edge(int L, int ocam, int ncam)                /* после сдвига слоя дорисовать открывшийся столбец */
{
    int oc = ocam >> 3, nc = ncam >> 3;
    if (oc == nc) return;
    uint8_t col[10];
    int n = lay_r1[L] - lay_r0[L], x, wc;
    if (nc > oc) { x = cols_n; wc = nc + cols_n; } else { x = 0; wc = nc; }
    for (int i = 0; i < n; i++) col[i] = (uint8_t)tile_at(L, wc, i);
    sg8_col(x, lay_r0[L], col, n);
}

/* ---------- прочее ---------- */
static void itoa_pad(char *o, int v, int w)
{
    for (int i = w - 1; i >= 0; i--) { o[i] = (char)('0' + v % 10); v /= 10; if (!v) { for (int k = i - 1; k >= 0; k--) o[k] = ' '; break; } }
}

static int floor_y(int hx)                                      /* верхняя точка героя, когда он стоит: на земле 160, на столбике 128 */
{
    return (hx + 7 > PIL_X && hx + 1 < PIL_X + PIL_W) ? GROUND_Y - PIL_H - HERO_H : GROUND_Y - HERO_H;
}

static int layer_cam(int L, int cam, int par)
{
    if (!par) return cam;
    return L == 1 ? cam >> 2 : (L == 2 ? cam >> 1 : cam);
}

/* сдвинуть слой L от камеры old к new; дорисовать край. При большом скачке слой рисуется целиком */
static void move_layer(int L, int old, int nw)
{
    int d = nw - old;
    if (d == 0) return;
    if (d > 60 || d < -60) {
        while (d > 0) { int s = d > 127 ? 127 : d; sg8_bscroll(L, -s); d -= s; }
        while (d < 0) { int s = d < -127 ? -127 : d; sg8_bscroll(L, -s); d -= s; }
        draw_layer(L, nw);
        return;
    }
    sg8_bscroll(L, -d);
    draw_edge(L, old, nw);
}

int app_main(const siberian_api_t *api, const char *args)
{
    (void)args;
    A = api;
    if (sg8_init(api) != 0) {
        api->con_puts("?NEED API V8  (UPDATE KERNEL)\n");
        return 3;
    }
    cols_n = api->con_cols();
    if (cols_n > 79) cols_n = 79;
    int w = cols_n * 8;

    make_sky(); make_trees(); make_ground();

    sg8_open();
    sg8_split(SPLIT_ROWS);
    sg8_band(1, SKY_R0, SKY_R1);
    sg8_band(2, TRE_R0, TRE_R1);
    for (int t = 1; t <= ntiles; t++) sg8_bg_def(t, tdata[t]);
    make_sprites();
    sg8_spr_reserve(ID_HERO, 1, 2);
    for (int i = 0; i < 3; i++) sg8_spr_reserve(ID_TOMB0 + i, 2, 2);
    sg8_spr_reserve(ID_PIL, 2, 4);
    sg8_spr_reserve(ID_SIGN, 3, 3);
    sg8_sync();
    int speed = sg8_link(4);

    int hx = 20, y8 = (GROUND_Y - HERO_H) * 8, vy8 = 0, on_ground = 1, held_l = 0, held_r = 0, hdir = 0;
    int par = 1, cam = 0, key;
    int cams[3] = { 0, 0, 0 };
    uint32_t tick = 0, frames = 0, t_fps, last_fps = 0, hud_t = 0;
    static const int tomb_x[3] = { 150, 520, 760 };
    uint8_t vis[6] = { 1, 0, 0, 0, 0, 0 };
    int last_tile = -1, last_flip = -1;
    char hud[80], msg[48];
    int msg_state = -1;

    for (int L = 0; L < 3; L++) draw_layer(L, 0);
    sg8_spr(ID_HERO, hx, y8 / 8, S_HERO_A, SG8_VISIBLE, 1, 2, 0);
    for (int i = 0; i < 3; i++) sg8_spr(ID_TOMB0 + i, tomb_x[i], GROUND_Y - 16, S_TOMB, 0, 2, 2, 0);
    sg8_spr(ID_PIL, PIL_X, GROUND_Y - PIL_H, S_PIL, 0, 2, 4, 0);
    sg8_spr(ID_SIGN, SIGN_X, GROUND_Y - 24, S_SIGN, 0, 3, 3, 0);
    sg8_sync();

    t_fps = api->ticks_ms();
    for (;;) {
        int jump = 0;
        while ((key = api->getkey()) >= 0) {
            if (key & SIB_KEY_RELEASE) {
                int k = key & 0x7F;
                if (k == SIB_KEY_LEFT) held_l = 0;
                if (k == SIB_KEY_RIGHT) held_r = 0;
                continue;
            }
            if (key == 0x1B) goto done;
            if (key == SIB_KEY_LEFT) held_l = 1;
            if (key == SIB_KEY_RIGHT) held_r = 1;
            if (key == SIB_KEY_UP || key == ' ') jump = 1;
            if (key == 'p' || key == 'P') par = !par;
            if (key >= '1' && key <= '5') speed = sg8_set_link(key - '1');
        }
        tick++;

        /* герой: движение по X (столбик не пускает, если ноги ниже его верха) */
        {
            int nx = hx;
            if (held_l) { nx -= 2; hdir = 1; }
            if (held_r) { nx += 2; hdir = 0; }
            if (nx < 0) nx = 0;
            if (nx > WORLD_W - 8) nx = WORLD_W - 8;
            int feet = y8 / 8 + HERO_H;
            if (nx != hx && feet > GROUND_Y - PIL_H && nx + 7 > PIL_X && nx + 1 < PIL_X + PIL_W) { /* упёрлись в столбик */ }
            else hx = nx;
        }
        /* герой: прыжок и падение (фикс. точка x8) */
        if (jump && on_ground) { vy8 = -56; on_ground = 0; }
        vy8 += 4;
        y8 += vy8;
        {
            int fl = floor_y(hx) * 8;
            if (y8 >= fl) { y8 = fl; vy8 = 0; on_ground = 1; } else on_ground = 0;
        }

        /* камера и слои */
        cam = hx - (w / 2 - 4);
        if (cam < 0) cam = 0;
        if (cam > WORLD_W - w) cam = WORLD_W - w;
        for (int L = 1; L <= 2; L++) { int n = layer_cam(L, cam, par); move_layer(L, cams[L], n); cams[L] = n; }
        { int n = layer_cam(0, cam, par); move_layer(0, cams[0], n); cams[0] = n; }

        /* спрайты */
        {
            int sx = hx - cam, sy = y8 / 8;
            int tile = (!on_ground || ((held_l || held_r) && ((tick >> 2) & 1))) ? S_HERO_B : S_HERO_A;
            int flip = hdir ? SG8_HFLIP : 0;
            if (tile != last_tile || flip != last_flip) { sg8_spr(ID_HERO, sx, sy, tile, SG8_VISIBLE | flip, 1, 2, 0); last_tile = tile; last_flip = flip; }
            else sg8_spr_move(ID_HERO, sx, sy);
        }
        for (int i = 0; i < 5; i++) {
            int id = ID_TOMB0 + i, ox, ow, oy;
            if (i < 3) { ox = tomb_x[i]; ow = 16; oy = GROUND_Y - 16; }
            else if (i == 3) { ox = PIL_X; ow = 16; oy = GROUND_Y - PIL_H; }
            else { ox = SIGN_X; ow = 24; oy = GROUND_Y - 24; }
            int sx = ox - cam, show = (sx + ow > 0 && sx < w);
            if (show) { if (!vis[id]) { sg8_spr_show(id); vis[id] = 1; } sg8_spr_move(id, sx, oy); }
            else if (vis[id]) { sg8_spr_hide(id); vis[id] = 0; }
        }
        sg8_sync();
        frames++;

        {
            uint32_t now = api->ticks_ms();
            if (now - t_fps >= 1000) { last_fps = frames * 1000 / (now - t_fps); frames = 0; t_fps = now; }
            if (now - hud_t >= 1000) {                                /* текст на ESP32 дорогой (кадр встаёт): раз в секунду */
                hud_t = now;
                for (int i = 0; i < 79; i++) hud[i] = ' ';
                hud[0] = 'P'; hud[1] = 'A'; hud[2] = 'R'; hud[3] = ':'; hud[4] = par ? 'O' : '-'; hud[5] = par ? 'N' : '-';
                hud[7] = 'F'; hud[8] = 'P'; hud[9] = 'S'; itoa_pad(hud + 10, (int)last_fps, 3);
                hud[14] = 'T'; hud[15] = 'I'; hud[16] = 'L'; hud[17] = 'E'; hud[18] = 'S'; itoa_pad(hud + 19, ntiles, 3);
                hud[23] = 'X'; itoa_pad(hud + 24, hx, 4);
                {
                    static const char *const nm[5] = { "115K", "250K", "500K", "750K", "1500K" };
                    const char *s = nm[speed]; int k = 29;
                    hud[k++] = 'L'; hud[k++] = ':';
                    while (*s) hud[k++] = *s++;
                }
                hud[cols_n] = 0;
                api->con_print_at(0, 0, 1, hud);
                {
                    int at_end = hx >= SIGN_X - 8;
                    if (at_end != msg_state) {                            /* вторая строка только при смене текста */
                        msg_state = at_end;
                        for (int i = 0; i < 47; i++) msg[i] = ' ';
                        if (at_end) { static const char *m = "END OF LEVEL 1   ESC=EXIT"; for (int i = 0; m[i]; i++) msg[i] = m[i]; }
                        else { static const char *m = "ARROWS=WALK UP=JUMP P=PARALLAX"; for (int i = 0; m[i]; i++) msg[i] = m[i]; }
                        msg[cols_n < 47 ? cols_n : 47] = 0;
                        api->con_print_at(0, 1, 15, msg);
                    }
                }
            }
        }
    }
done:
    sg8_close();
    return 1;
}
