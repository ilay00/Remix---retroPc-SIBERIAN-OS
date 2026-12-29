#include "SIBGFX8C.H"

#define BUF_TMP   ((u8 *)(u64)0x41000000ULL)
#define BUF_AT8   ((u8 *)(u64)0x41020000ULL)
#define LAPS_MAX  5
#define MAP_W     120
#define MAP_H     23

static u16 g_map[MAP_H][MAP_W];
static u8  g_at[MAP_H][MAP_W];
static int map_w = 38, map_h = 23;
static int car_sz = 8;
static int fin_x = 30, fin_y = 15;

typedef struct {
    int x, y, vx, vy, dir, lap, half_ok, finished;
    u32 fin_ms;
} car_t;

static car_t pl, bot;
static u32 start_ms = 0, best_ms = 0;

static void load_best(api_t *api) {
    u32 v = 0;
    if (api->fat_load("RACEBEST.DAT", &v, 4) == 4) best_ms = v;
}
static void save_best(api_t *api, u32 ms) {
    if (best_ms == 0 || ms < best_ms) { best_ms = ms; api->fat_save("RACEBEST.DAT", &best_ms, 4); }
}
static int load_assets(api_t *api) {
    int first = 1;
    if (sg8_load_til("TRACK.TL8", BUF_TMP, 65536, &first) <= 0) {
        i32 sz = api->fat_load("TRACK.SPR", BUF_TMP, 65536);
        if (sz >= 14 && BUF_TMP[0]=='S' && BUF_TMP[1]=='S' && BUF_TMP[2]=='P' && BUF_TMP[3]=='8') {
            int cnt = BUF_TMP[6] | (BUF_TMP[7] << 8);
            int doff = 10 + BUF_TMP[8] * 4;
            if (cnt > 255) cnt = 255;
            sg8_bg_page(0);
            for (int i = 0; i < cnt; i++) sg8_bg_def(1 + i, BUF_TMP + doff + i * 32);
        }
    }
    i32 csz = api->fat_load("CAR.SPR", BUF_TMP, 65536);
    if (csz < 14 || BUF_TMP[0]!='S' || BUF_TMP[1]!='S' || BUF_TMP[2]!='P' || BUF_TMP[3]!='8') {
        api->con_puts("?CAR.SPR NOT FOUND\n"); return -1;
    }
    int nf = BUF_TMP[8];
    int nt_tot = BUF_TMP[6] | (BUF_TMP[7] << 8);
    int step = (nf > 0 && nt_tot >= nf) ? (nt_tot / nf) : 1;
    int doff = 10 + nf * 4;
    u8 bot_t[32], zero_t[32];
    for (int b = 0; b < 32; b++) zero_t[b] = 0;
    for (int i = 0; i < 32; i++) sg8_stile(i, zero_t);
    for (int d = 0; d < 4; d++) {
        const u8 *src = BUF_TMP + doff + (d * step) * 32;
        sg8_stile(d * 4, src);
        for (int b = 0; b < 32; b++) {
            u8 hi = (src[b] >> 4) & 15, lo = src[b] & 15;
            if (hi == 2) hi = 14; else if (hi == 10) hi = 3;
            if (lo == 2) lo = 14; else if (lo == 10) lo = 3;
            bot_t[b] = (u8)((hi << 4) | lo);
        }
        sg8_stile(16 + d * 4, bot_t);
    }
    int w = 0, h = 0;
    const u16 *m = sg8_load_map("TRACKS.MP8", BUF_TMP, 65536, &w, &h);
    if (!m) { api->con_puts("?TRACKS.MP8 NOT FOUND\n"); return -1; }
    map_w = (w < MAP_W) ? w : MAP_W;
    map_h = (h < MAP_H) ? h : MAP_H;
    for (int r = 0; r < map_h; r++)
        for (int c = 0; c < map_w; c++) { g_map[r][c] = m[r * w + c]; g_at[r][c] = 0; }
    i32 an = api->fat_load("TRACKS.AT8", BUF_AT8, 65536);
    if (an >= 8 + w * h && BUF_AT8[0]=='S' && BUF_AT8[1]=='A' && BUF_AT8[2]=='T' && BUF_AT8[3]=='8') {
        for (int r = 0; r < map_h; r++)
            for (int c = 0; c < map_w; c++) {
                g_at[r][c] = BUF_AT8[8 + r * w + c];
                if (g_at[r][c] == 3) { fin_x = c; fin_y = r; }
            }
    }
    return 0;
}
static u8 attr_at_px(int px, int py) {
    int cx = (px + car_sz / 2) >> 3;
    int cy = (py + car_sz / 2) >> 3;
    if (cx < 0 || cx >= map_w || cy < 0 || cy >= map_h) return 1;
    return g_at[cy][cx];
}
static int hit_wall(int px, int py) {
    int pad = (car_sz == 8) ? 1 : 2;
    int x0 = px + pad, y0 = py + pad;
    int x1 = px + car_sz - 1 - pad, y1 = py + car_sz - 1 - pad;
    int cx0 = x0 >> 3, cy0 = y0 >> 3, cx1 = x1 >> 3, cy1 = y1 >> 3;
    if (cx0 < 0 || cx1 >= map_w || cy0 < 0 || cy1 >= map_h) return 1;
    if (g_at[cy0][cx0] == 1 || g_at[cy0][cx1] == 1 || g_at[cy1][cx0] == 1 || g_at[cy1][cx1] == 1) return 1;
    return 0;
}
static void update_lap(car_t *c, u32 now_ms) {
    int tx = ((c->x >> 8) + car_sz / 2) >> 3;
    int ty = ((c->y >> 8) + car_sz / 2) >> 3;
    if (c->half_ok == 0 && ty >= map_h - 6) c->half_ok = 1;
    else if (c->half_ok == 1 && tx < 8) c->half_ok = 2;
    else if (c->half_ok == 2 && ty < 6) c->half_ok = 3;
    if (c->half_ok == 3 && c->dir == 1 && tx >= 0 && tx < map_w && ty >= 0 && ty < map_h && g_at[ty][tx] == 3) {
        c->half_ok = 0;
        c->lap++;
        if (c->lap > LAPS_MAX && !c->finished) {
            c->finished = 1;
            c->fin_ms = now_ms - start_ms;
        }
    }
}
static void step_car_physics(car_t *c, int ax, int ay, int max_spd) {
    u8 a = attr_at_px(c->x >> 8, c->y >> 8);
    if (a == 2) max_spd = (max_spd * 3) / 5; /* на траве замедление */
    c->vx += ax; c->vy += ay;
    c->vx = (c->vx * 235) >> 8; /* инерция / трение */
    c->vy = (c->vy * 235) >> 8;
    if (c->vx > max_spd) c->vx = max_spd;
    if (c->vx < -max_spd) c->vx = -max_spd;
    if (c->vy > max_spd) c->vy = max_spd;
    if (c->vy < -max_spd) c->vy = -max_spd;

    int nx = c->x + c->vx;
    if (!hit_wall(nx >> 8, c->y >> 8)) c->x = nx;
    else c->vx = -(c->vx >> 1);

    int ny = c->y + c->vy;
    if (!hit_wall(c->x >> 8, ny >> 8)) c->y = ny;
    else c->vy = -(c->vy >> 1);
}
static int ray_clear(int px, int py, int dir) {
    static const int dx[4] = {0, 0, -1, 1};
    static const int dy[4] = {-1, 1, 0, 0};
    int score = 0;
    for (int step = 4; step <= 24; step += 4) {
        if (hit_wall(px + dx[dir] * step, py + dy[dir] * step)) break;
        score += 4;
    }
    return score;
}
static void step_bot(void) {
    static const int dx[4] = {0, 0, -1, 1};
    static const int dy[4] = {-1, 1, 0, 0};
    int px = bot.x >> 8, py = bot.y >> 8;
    int cw_d  = (bot.dir == 1) ? 2 : (bot.dir == 2) ? 0 : (bot.dir == 0) ? 3 : 1;
    int ccw_d = cw_d ^ 1;
    int sf = ray_clear(px, py, bot.dir);
    int scw = ray_clear(px, py, cw_d);
    int sccw = ray_clear(px, py, ccw_d);
    if (sf < 14) {
        if (scw >= 8) bot.dir = cw_d;
        else if (sccw >= 8) bot.dir = ccw_d;
    }
    step_car_physics(&bot, dx[bot.dir] * 28, dy[bot.dir] * 28, 370);
}
static void put_u2(char *d, int v) {
    if (v < 0) v = 0; if (v > 99) v = 99;
    d[0] = (char)('0' + v / 10); d[1] = (char)('0' + v % 10);
}
static void draw_hud(u32 now_ms) {
    char h[40];
    for (int i = 0; i < 38; i++) h[i] = ' ';
    h[38] = 0;
    int lap_show = pl.lap > LAPS_MAX ? LAPS_MAX : pl.lap;
    h[0]='L'; h[1]='A'; h[2]='P'; h[3]=':'; h[4]=(char)('0' + lap_show); h[5]='/'; h[6]=(char)('0' + LAPS_MAX);
    int b_lap = bot.lap > LAPS_MAX ? LAPS_MAX : bot.lap;
    h[8]='B'; h[9]='O'; h[10]='T'; h[11]=':'; h[12]=(char)('0' + b_lap);
    u32 el = (pl.finished ? pl.fin_ms : (now_ms - start_ms)) / 100; /* десятые секунды */
    int sec = (int)(el / 10), dec = (int)(el % 10);
    h[15]='T'; h[16]=':'; put_u2(h + 17, sec / 60); h[19]=':'; put_u2(h + 20, sec % 60);
    h[22]='.'; h[23]=(char)('0' + dec);
    if (best_ms > 0) {
        u32 bs = best_ms / 1000;
        h[26]='B'; h[27]='E'; h[28]='S'; h[29]='T'; h[30]=':';
        put_u2(h + 31, (int)(bs / 60)); h[33]=':'; put_u2(h + 34, (int)(bs % 60));
    }
    sg8_a->con_print_at(0, 0, pl.finished ? 5 : 1, h);
}
static void draw_track_view(int cam_tx, int cam_ty) {
    u16 row[40];
    for (int r = 0; r < 23; r++) {
        for (int c = 0; c < 38; c++) {
            int mx = cam_tx + c, my = cam_ty + r;
            row[c] = (mx >= 0 && mx < map_w && my >= 0 && my < map_h) ? g_map[my][mx] : 0;
        }
        sg8_row16(0, 1 + r, row, 38);
        if ((r & 7) == 7) sg8_sync();
    }
}
int app_main(api_t *api) {
    if (sg8_init(api) != 0) { api->con_puts("?NEED API V8\n"); return 3; }
    sg8_open(); sg8_split(1); sg8_link(4); sg8_spr_reserve(0, 32, 1);
    if (load_assets(api) != 0) { sg8_set_link(0); sg8_close(); api->con_open(0); return 3; }
    load_best(api);

    /* Старт перед финишной чертой */
    int sx = (fin_x > 3 ? fin_x - 1 : 28) * 8;
    int sy = (fin_y > 3 ? fin_y - 3 : 8) * 8;
    pl.x = sx << 8; pl.y = sy << 8; pl.vx = 0; pl.vy = 0;
    pl.dir = 1; pl.lap = 1; pl.half_ok = 0; pl.finished = 0;
    bot.x = (sx + 8) << 8; bot.y = sy << 8; bot.vx = 0; bot.vy = 0;
    bot.dir = 1; bot.lap = 1; bot.half_ok = 0; bot.finished = 0;

    int prev_cx = -1, prev_cy = -1, tw = 1, tpf = 1;
    int key_u = 0, key_d = 0, key_l = 0, key_r = 0;
    start_ms = api->ticks_ms();

    for (;;) {
        int k;
        while ((k = api->getkey()) >= 0) {
            int rel = (k & SIB_KEY_RELEASE) ? 1 : 0;
            int kc = k & ~SIB_KEY_RELEASE;
            int up = (kc >= 'a' && kc <= 'z') ? (kc - 32) : kc;
            if (!rel && kc == 0x1B) goto exit_race;
            if (kc == SIB_KEY_UP || up == 'W') key_u = !rel;
            else if (kc == SIB_KEY_DOWN || up == 'S') key_d = !rel;
            else if (kc == SIB_KEY_LEFT || up == 'A') key_l = !rel;
            else if (kc == SIB_KEY_RIGHT || up == 'D') key_r = !rel;
            else if (!rel && up == 'R') {
                pl.x = sx << 8; pl.y = sy << 8; pl.vx = 0; pl.vy = 0; pl.dir = 1; pl.lap = 1; pl.half_ok = 0; pl.finished = 0;
                bot.x = (sx + 8) << 8; bot.y = sy << 8; bot.vx = 0; bot.vy = 0; bot.dir = 1; bot.lap = 1; bot.half_ok = 0; bot.finished = 0;
                start_ms = api->ticks_ms();
            }
        }
        u32 now = api->ticks_ms();
        if (!pl.finished) {
            int ax = 0, ay = 0;
            if (key_u) { ay -= 32; pl.dir = 0; }
            if (key_d) { ay += 32; pl.dir = 1; }
            if (key_l) { ax -= 32; pl.dir = 2; }
            if (key_r) { ax += 32; pl.dir = 3; }
            step_car_physics(&pl, ax, ay, 420);
            update_lap(&pl, now);
            if (pl.finished) save_best(api, pl.fin_ms);
        }
        if (!bot.finished) {
            step_bot();
            update_lap(&bot, now);
        }

        int cam_tx = ((pl.x >> 11) - 19);
        int cam_ty = ((pl.y >> 11) - 11);
        if (cam_tx < 0) cam_tx = 0;
        if (cam_tx > map_w - 38) cam_tx = (map_w > 38) ? (map_w - 38) : 0;
        if (cam_ty < 0) cam_ty = 0;
        if (cam_ty > map_h - 23) cam_ty = (map_h > 23) ? (map_h - 23) : 0;
        if (cam_tx != prev_cx || cam_ty != prev_cy) {
            draw_track_view(cam_tx, cam_ty);
            prev_cx = cam_tx; prev_cy = cam_ty;
        }

        int px_scr = (pl.x >> 8) - cam_tx * 8;
        int py_scr = 8 + (pl.y >> 8) - cam_ty * 8;
        int bx_scr = (bot.x >> 8) - cam_tx * 8;
        int by_scr = 8 + (bot.y >> 8) - cam_ty * 8;
        sg8_spr(0, px_scr, py_scr, pl.dir * 4, SG8_VISIBLE, 1, 1, 0);
        sg8_spr(1, bx_scr, by_scr, 16 + bot.dir * 4, SG8_VISIBLE, 1, 1, 0);
        draw_hud(now);
        sg8_sync();
        api->delay_ms(16);
    }
exit_race:
    sg8_set_link(0); sg8_close(); api->con_open(0);
    return 1;
}
