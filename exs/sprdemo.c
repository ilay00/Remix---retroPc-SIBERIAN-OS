/* SPRDEMO: показ возможностей движка v8 (нужно ядро API v8 и скетч ESP32 v8).
 *   - до 52 призраков 16x16 летают по экрану, каждый четвёртый ЗА колоннами (приоритет "за фоном"), остальные перед ними;
 *   - 4 палитры спрайтов: один рисунок призрака разными цветами; вспышка попадания;
 *   - большой босс 32x32, герой 8x16 (два тайла сверху и снизу), снаряды 8x8;
 *   - цифры 1..5: скорость линка D1<->ESP32 (115200 / 250000 / 500000 / 750000 / 1500000): смотрите счётчик кадров;
 *   - + и -: больше или меньше призраков; P: пауза; C: набор цветов (яркий / Pepto / Colodore); пробел: выстрел; стрелки: герой; ESC: выход.
 * Верхняя строка - счётчики: SPR число спрайтов, скорость линка, FPS (кадров в секунду), B/F байт на кадр. */
#include "siberian_api.h"
#include "sibgfx8.h"

#define NGH_MAX 52
#define ID_BOSS 0
#define ID_GH0  1                 /* 1..52 призраки */
#define ID_SHOT0 56               /* 56..59 снаряды */
#define ID_HERO 60

/* банк спрайтов: 0..1 герой кадр A, 2..3 кадр B, 8..11 призрак A, 12..15 призрак B, 16..31 босс, 40 снаряд */
#define S_HERO_A 0
#define S_HERO_B 2
#define S_GH_A   8
#define S_GH_B   12
#define S_BOSS   16
#define S_SHOT   40

static const siberian_api_t *A;

static void *mymemset(void *d, int v, unsigned n) { volatile uint8_t *p = d; while (n--) *p++ = (uint8_t)v; return d; }

static uint8_t img[32][32];
static void img_clear(void) { for (int y = 0; y < 32; y++) for (int x = 0; x < 32; x++) img[y][x] = 0; }
static void px(int x, int y, int c) { if (x >= 0 && x < 32 && y >= 0 && y < 32) img[y][x] = (uint8_t)c; }
static void disc(int cx2, int cy2, int r2, int c)         /* координаты и радиус в половинках точки: центр между точками */
{
    for (int y = 0; y < 32; y++) for (int x = 0; x < 32; x++) {
        int dx = 2 * x + 1 - cx2, dy = 2 * y + 1 - cy2;
        if (dx * dx + dy * dy <= r2 * r2) img[y][x] = (uint8_t)c;
    }
}
static void rect(int x0, int y0, int x1, int y1, int c) { for (int y = y0; y <= y1; y++) for (int x = x0; x <= x1; x++) px(x, y, c); }

/* картинка из текста: '.' = 0, 0..9 A..F = цвета 0..15 */
static void from_text(int ox, int oy, int w, int h, const char *const *rows)
{
    for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {
        char ch = rows[y][x]; int c = 0;
        if (ch >= '0' && ch <= '9') c = ch - '0'; else if (ch >= 'A' && ch <= 'F') c = ch - 'A' + 10;
        px(ox + x, oy + y, c);
    }
}

/* img (w x h тайлов) -> банк спрайтов начиная с тайла t0, тайлы по строкам */
static void upload(int t0, int wt, int ht)
{
    uint8_t d[32];
    for (int ty = 0; ty < ht; ty++) for (int tx = 0; tx < wt; tx++) {
        for (int y = 0; y < 8; y++) for (int x = 0; x < 4; x++)
            d[y * 4 + x] = (uint8_t)((img[ty * 8 + y][tx * 8 + x * 2] << 4) | img[ty * 8 + y][tx * 8 + x * 2 + 1]);
        sg8_stile(t0 + ty * wt + tx, d);
    }
}

static void make_art(void)
{
    static const char *const heroA[16] = {
        "..9999..", ".999999.", ".777777.", ".717717.", ".777777.", "..2222..", ".EEEEEE.", "E.EEEE.E",
        "7.EEEE.7", "..EEEE..", "..6666..", "..6..6..", "..6..6..", "..6..6..", ".99..99.", ".99..99." };
    static const char *const heroB[16] = {
        "..9999..", ".999999.", ".777777.", ".717717.", ".777777.", "..2222..", ".EEEEEE.", "E.EEEE.E",
        "7.EEEE.7", "..EEEE..", "..6666..", ".66..66.", ".6....6.", "6......6", "99....99", "99....99" };
    img_clear(); from_text(0, 0, 8, 16, heroA); upload(S_HERO_A, 1, 2);
    img_clear(); from_text(0, 0, 8, 16, heroB); upload(S_HERO_B, 1, 2);

    /* призрак 16x16: тело цвета F (светло-серый), блик 1, глаза B; кадр B - другой подол */
    for (int f = 0; f < 2; f++) {
        img_clear();
        disc(16, 14, 14, 15);                                  /* круглая голова и верх тела */
        rect(2, 8, 13, 13, 15);
        for (int x = 2; x <= 13; x++) {                        /* волнистый подол */
            int on = ((x + f * 2) / 2) & 1;
            px(x, 14, 15); px(x, 15, on ? 15 : 0);
        }
        rect(5, 5, 6, 7, 1); rect(10, 5, 11, 7, 1);            /* глаза: белок */
        px(6, 6, 11); px(6, 7, 11); px(11, 6, 11); px(11, 7, 11);
        px(4, 2, 1); px(5, 1, 1); px(6, 1, 1);                 /* блик */
        px(7, 10, 11); px(8, 10, 11); px(7, 11, 11); px(8, 11, 11);   /* рот */
        upload(f ? S_GH_B : S_GH_A, 2, 2);
    }

    /* босс 32x32: фиолетовый череп с жёлтыми глазами и зубами */
    img_clear();
    disc(32, 30, 30, 4);
    disc(32, 30, 26, 14);
    rect(6, 20, 25, 29, 4);
    disc(20, 26, 8, 7); disc(44, 26, 8, 7);
    disc(20, 28, 4, 0); disc(44, 28, 4, 0);
    px(15, 17, 11); px(16, 17, 11);
    rect(10, 22, 21, 23, 0);
    for (int x = 8; x <= 24; x += 4) { rect(x, 24, x + 1, 30, 1); }
    rect(8, 24, 24, 24, 1);
    upload(S_BOSS, 4, 4);

    /* снаряд-питайя 8x8: розовый, зелёные чешуйки, блик */
    img_clear();
    disc(8, 8, 7, 10);
    px(1, 3, 5); px(2, 1, 5); px(5, 1, 5); px(6, 3, 5); px(0, 5, 5); px(7, 5, 5); px(3, 7, 5); px(5, 6, 5);
    px(2, 2, 1); px(3, 2, 1); px(2, 3, 1);
    upload(S_SHOT, 1, 1);
}

/* фон (страница 0): 1 трава, 2 кирпич, 3/4 колонна (слева/справа), 5/6 колонна с окошком (цвет 0 в окошке: призраки "за фоном" видны) */
static void bg_tile(int idx, const char *const *rows)
{
    uint8_t d[32];
    for (int y = 0; y < 8; y++) for (int x = 0; x < 4; x++) {
        char a = rows[y][x * 2], b = rows[y][x * 2 + 1];
        int ca = a == '.' ? 0 : (a <= '9' ? a - '0' : a - 'A' + 10), cb = b == '.' ? 0 : (b <= '9' ? b - '0' : b - 'A' + 10);
        d[y * 4 + x] = (uint8_t)((ca << 4) | cb);
    }
    sg8_bg_def(idx, d);
}
static void make_bg(void)
{
    static const char *const grass[8] = { "55D55D55", "D555555D", "99899989", "99999999", "89999899", "99999999", "99989999", "99999899" };
    static const char *const brick[8] = { "88888889", "88888889", "99999999", "88898888", "88898888", "99999999", "88888889", "88888889" };
    static const char *const pl[8]    = { "FCCCCCCC", "FCCCCCCC", "FCCCBCCC", "FCCCCCCB", "FCCCCCCC", "FCCBCCCC", "FCCCCCCC", "FCCCCCBC" };
    static const char *const pr[8]    = { "CCCCCCCB", "CCCCCCCB", "CBCCCCCB", "CCCCCBCB", "CCCCCCCB", "CCCBCCCB", "CCCCCCCB", "CCCCBCCB" };
    static const char *const wl[8]    = { "FCCCCCCC", "FCCC....", "FCCC....", "FCCC....", "FCCC....", "FCCC....", "FCCCCCCC", "FCCCCCCC" };
    static const char *const wr[8]    = { "CCCCCCCB", "....CCCB", "....CCCB", "....CCCB", "....CCCB", "....CCCB", "CCCCCCCB", "CCCCCCCB" };
    bg_tile(1, grass); bg_tile(2, brick); bg_tile(3, pl); bg_tile(4, pr); bg_tile(5, wl); bg_tile(6, wr);
}

static void draw_scene(int cols)
{
    uint8_t row[80];
    for (int i = 0; i < 80; i++) row[i] = 1;
    sg8_row(0, 26, row, cols);
    for (int i = 0; i < 80; i++) row[i] = 2;
    sg8_row(0, 27, row, cols); sg8_row(0, 28, row, cols); sg8_row(0, 29, row, cols);
    for (int c = 5; c + 1 < cols; c += 9) {
        for (int r = 10; r < 26; r++) {
            int win = (r >= 14 && r <= 18);
            sg8_set(c, r, win ? 5 : 3); sg8_set(c + 1, r, win ? 6 : 4);
        }
    }
}

static unsigned rnd_state = 77u;
static int rnd(int n) { rnd_state = rnd_state * 1103515245u + 12345u; return (int)((rnd_state >> 16) % (unsigned)n); }

typedef struct { int x, y, vx, vy; } mob_t;
static mob_t gh[NGH_MAX], boss;
static int shot_x[4], shot_y[4], shot_on[4];

static void itoa_pad(char *o, int v, int w)
{
    for (int i = w - 1; i >= 0; i--) { o[i] = (char)('0' + v % 10); v /= 10; if (!v) { for (int k = i - 1; k >= 0; k--) o[k] = ' '; break; } }
}

int app_main(const siberian_api_t *api, const char *args)
{
    (void)args;
    A = api;
    if (sg8_init(api) != 0) {
        api->con_puts("?NEED API V8  (UPDATE KERNEL)\n");
        return 3;
    }
    int cols = api->con_cols();
    if (cols > 79) cols = 79;
    int w = cols * 8, ground = 26 * 8;
    int nsp = 24, paused = 0, pset = 0, speed;
    int key, held_l = 0, held_r = 0, hx = 120, hdir = 0, hanim = 0;
    uint32_t t_fps = 0, frames = 0, last_fps = 0, bytes_at = 0, last_bpf = 0, tick = 0;
    char hud[64];

    sg8_open();
    sg8_split(1);
    make_bg();
    draw_scene(cols);
    make_art();
    /* палитры спрайтов: 0 как нарисовано, 1 призрак красный, 2 зелёный, 3 синий, 4 вспышка (всё белое) */
    sg8_pal_swap1(1, 15, 2);
    sg8_pal_swap1(2, 15, 5);
    sg8_pal_swap1(3, 15, 14);
    sg8_pal_flash(4, 1);
    /* слоты: сначала самый большой размер, чтобы в игре не было пауз на повторную привязку */
    sg8_spr_reserve(ID_BOSS, 4, 4);
    for (int i = 0; i < NGH_MAX; i++) sg8_spr_reserve(ID_GH0 + i, 2, 2);
    for (int i = 0; i < 4; i++) sg8_spr_reserve(ID_SHOT0 + i, 1, 1);
    sg8_spr_reserve(ID_HERO, 1, 2);
    sg8_sync();

    speed = sg8_link(4);                                     /* самая быстрая скорость, какую выдержит линк */

    for (int i = 0; i < NGH_MAX; i++) {
        gh[i].x = 16 + rnd(w - 48); gh[i].y = 16 + rnd(ground - 48);
        gh[i].vx = (rnd(2) ? 1 : -1) * (1 + rnd(3)); gh[i].vy = (rnd(2) ? 1 : -1) * (1 + rnd(2));
    }
    boss.x = 40; boss.y = 60; boss.vx = 1; boss.vy = 1;
    for (int i = 0; i < 4; i++) shot_on[i] = 0;
    sg8_spr(ID_BOSS, boss.x, boss.y, S_BOSS, SG8_VISIBLE, 4, 4, 0);
    for (int i = 0; i < nsp; i++) sg8_spr(ID_GH0 + i, gh[i].x, gh[i].y, S_GH_A, SG8_VISIBLE | ((i & 3) == 3 ? SG8_BEHIND : 0), 2, 2, i & 3);
    sg8_spr(ID_HERO, hx, ground - 16, S_HERO_A, SG8_VISIBLE, 1, 2, 0);
    sg8_sync();

    t_fps = api->ticks_ms();
    for (;;) {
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
            if (key == 'p' || key == 'P') paused = !paused;
            if (key == '+' || key == '=') { if (nsp < NGH_MAX) { int i = nsp++; sg8_spr(ID_GH0 + i, gh[i].x, gh[i].y, S_GH_A, SG8_VISIBLE | ((i & 3) == 3 ? SG8_BEHIND : 0), 2, 2, i & 3); } }
            if (key == '-' || key == '_') { if (nsp > 0) { nsp--; sg8_spr_hide(ID_GH0 + nsp); } }
            if (key == 'c' || key == 'C') { pset = (pset + 1) % 3; sg8_palset(pset); }
            if (key >= '1' && key <= '5') { speed = sg8_set_link(key - '1'); }
            if (key == ' ') {
                for (int i = 0; i < 4; i++) if (!shot_on[i]) { shot_on[i] = 1; shot_x[i] = hx + 8; shot_y[i] = ground - 12; sg8_spr(ID_SHOT0 + i, shot_x[i], shot_y[i], S_SHOT, SG8_VISIBLE, 1, 1, 0); break; }
            }
        }
        if (!paused) {
            tick++;
            for (int i = 0; i < nsp; i++) {
                mob_t *m = &gh[i];
                m->x += m->vx; m->y += m->vy;
                if (m->x < 0) { m->x = 0; m->vx = -m->vx; }
                if (m->x > w - 16) { m->x = w - 16; m->vx = -m->vx; }
                if (m->y < 8) { m->y = 8; m->vy = -m->vy; }
                if (m->y > ground - 16) { m->y = ground - 16; m->vy = -m->vy; }
                sg8_spr_move(ID_GH0 + i, m->x, m->y);
                if (((tick >> 3) + i) % 2 == 0 && (tick & 7) == (uint32_t)(i & 7)) sg8_spr_tile(ID_GH0 + i, ((tick >> 3) & 1) ? S_GH_B : S_GH_A);
            }
            boss.x += boss.vx; boss.y += boss.vy;
            if (boss.x < 0 || boss.x > w - 32) boss.vx = -boss.vx;
            if (boss.y < 8 || boss.y > ground - 32) boss.vy = -boss.vy;
            sg8_spr_move(ID_BOSS, boss.x, boss.y);
            if (held_l) { hx -= 2; hdir = 1; }
            if (held_r) { hx += 2; hdir = 0; }
            if (hx < 0) hx = 0;
            if (hx > w - 8) hx = w - 8;
            if (held_l || held_r) { hanim = (int)((tick >> 2) & 1); sg8_spr(ID_HERO, hx, ground - 16, hanim ? S_HERO_B : S_HERO_A, SG8_VISIBLE | (hdir ? SG8_HFLIP : 0), 1, 2, 0); }
            else sg8_spr_move(ID_HERO, hx, ground - 16);
            for (int i = 0; i < 4; i++) if (shot_on[i]) {
                shot_x[i] += 5;
                if (shot_x[i] > w) { shot_on[i] = 0; sg8_spr_hide(ID_SHOT0 + i); continue; }
                sg8_spr_move(ID_SHOT0 + i, shot_x[i], shot_y[i]);
                for (int g = 0; g < nsp; g++)                         /* попадание: призрак вспыхивает (палитра 4) и улетает в другую сторону */
                    if (sg8_hit(shot_x[i], shot_y[i], 8, 8, gh[g].x, gh[g].y, 16, 16)) {
                        sg8_spr_pal(ID_GH0 + g, 4); gh[g].vx = -gh[g].vx; gh[g].x += gh[g].vx * 4;
                        shot_on[i] = 0; sg8_spr_hide(ID_SHOT0 + i); break;
                    }
            }
            if ((tick & 15) == 0) for (int g = 0; g < nsp; g++) if (((sg8_ssize[ID_GH0 + g] >> 4) & 7) != (g & 3)) sg8_spr_pal(ID_GH0 + g, g & 3);   /* вернуть цвет после вспышки */
        }
        sg8_sync();
        frames++;
        {
            uint32_t now = api->ticks_ms();
            if (now - t_fps >= 1000) {
                last_fps = frames * 1000 / (now - t_fps);
                last_bpf = frames ? (sg8_total - bytes_at) / frames : 0;
                frames = 0; bytes_at = sg8_total; t_fps = now;
                mymemset(hud, ' ', sizeof hud);
                hud[0] = 'S'; hud[1] = 'P'; hud[2] = 'R'; itoa_pad(hud + 3, nsp + 2, 3);
                {
                    static const char *const nm[5] = { "115K", "250K", "500K", "750K", "1500K" };
                    const char *s = nm[speed]; int k = 7;
                    hud[k++] = 'L'; hud[k++] = ':';
                    while (*s) hud[k++] = *s++;
                    k++;
                    hud[k++] = 'F'; hud[k++] = 'P'; hud[k++] = 'S'; itoa_pad(hud + k, (int)last_fps, 3); k += 4;
                    hud[k++] = 'B'; hud[k++] = '/'; hud[k++] = 'F'; itoa_pad(hud + k, (int)last_bpf, 4); k += 4;
                    hud[k] = 0;
                }
                api->con_print_at(0, 0, 1, hud);
            }
        }
    }
done:
    sg8_close();
    return 1;                                                 /* оболочка перерисует шапку */
}
