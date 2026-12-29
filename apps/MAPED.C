#include "SIBGFX8C.H"

#define SCRATCH_BUF ((u8 *)(u64)0x41000000ULL)
#define MAP_W 120
#define MAP_H 23
#define VIEW_W 38
#define VIEW_H 23

static u16 map_cells[MAP_H][MAP_W];
static u8  map_attr[MAP_H][MAP_W];

static int cx = 0, cy = 0, cam_x = 0;
static int cur_tile = 1;     /* 1..ntiles */
static int cur_attr = 1;     /* 0=NONE, 1=SOLID, 2=HAZARD, 3=COIN */
static int view_attr = 0;    /* 0=показывать тайлы, 1=показывать карту AT8 */
static int ntiles = 0;
static int til_first = 1;
static int blink = 0;

static char til_name[12] = "TEST";
static char lvl_name[12] = "LEVEL1";

/* Служебные тайлы на странице 3 (индексы 250..254) для курсора и режима AT8 */
static void init_helper_tiles(void) {
    u8 t[32];
    sg8_bg_page(3);
    /* 250: рамка курсора (белая) */
    for (int i = 0; i < 32; i++) t[i] = 0;
    for (int x = 0; x < 4; x++) { t[x] = 0x11; t[28 + x] = 0x11; }
    for (int y = 1; y < 7; y++) { t[y * 4] = 0x10; t[y * 4 + 3] = 0x01; }
    sg8_bg_def(250, t);

    /* 251: SOLID (белый блок), 252: HAZARD (красный), 253: COIN (жёлтый), 254: сетка пустоты */
    for (int i = 0; i < 32; i++) t[i] = 0x11;
    sg8_bg_def(251, t);
    for (int i = 0; i < 32; i++) t[i] = 0x22;
    sg8_bg_def(252, t);
    for (int i = 0; i < 32; i++) t[i] = 0x77;
    sg8_bg_def(253, t);
    for (int i = 0; i < 32; i++) t[i] = 0;
    t[0] = 0xB0;
    sg8_bg_def(254, t);
    sg8_bg_page(0);
}

static u16 ordinal_to_gid(int ord) {
    if (ord < 1 || ord > 1020) return 0;
    int pg = (ord - 1) / 255;
    int idx = ((ord - 1) % 255) + 1;
    return (u16)((pg << 8) | idx);
}

static int gid_to_ordinal(u16 gid) {
    if (gid == 0) return 0;
    int pg = (gid >> 8) & 3;
    int idx = gid & 255;
    if (idx < 1 || idx > 255) return 0;
    return pg * 255 + idx;
}
static void make_path(char *dst, const char *base, const char *ext) {
    int k = 0;
    for (int i = 0; base[i] && base[i] != '.' && k < 8; i++) {
        char c = base[i];
        if (c >= 'a' && c <= 'z') c = (char)(c - 32);
        dst[k++] = c;
    }
    dst[k++] = '.';
    for (int i = 0; ext[i]; i++) dst[k++] = ext[i];
    dst[k] = 0;
}

static void put_num3(char *d, int v) {
    if (v < 0) v = 0; if (v > 999) v = 999;
    d[0] = (char)('0' + v / 100); d[1] = (char)('0' + (v / 10) % 10); d[2] = (char)('0' + v % 10);
}

static void put_num2(char *d, int v) {
    if (v < 0) v = 0; if (v > 99) v = 99;
    d[0] = (char)('0' + v / 10); d[1] = (char)('0' + v % 10);
}

static void draw_hud(const char *msg) {
    char h[40];
    for (int i = 0; i < 38; i++) h[i] = ' ';
    h[38] = 0;
    if (msg) {
        for (int i = 0; msg[i] && i < 38; i++) h[i] = msg[i];
        sg8_a->con_print_at(0, 0, 7, h);
        return;
    }
    int p = 0;
    for (int i = 0; lvl_name[i] && p < 8; i++) h[p++] = lvl_name[i];
    h[9]='X'; h[10]=':'; put_num3(h+11, cx); h[15]='Y'; h[16]=':'; put_num2(h+17, cy); h[20]='T'; h[21]=':'; put_num3(h+22, cur_tile);
    const char *at_str = (cur_attr == 1) ? "SOLID" : (cur_attr == 2) ? "SPIKE" : (cur_attr == 3) ? "COIN " : "AIR  ";
    if (view_attr) {
        h[26]='['; for (int i=0; i<5; i++) h[27+i]=at_str[i]; h[32]=']';
    } else {
        for (int i = 0; i < 5; i++) h[27 + i] = at_str[i];
    }
    sg8_a->con_print_at(0, 0, view_attr ? 10 : 1, h);
}

static void draw_ui_footer(void) {
    sg8_a->con_print_at(0, 24, 3, "TILES:");
    sg8_a->con_print_at(0, 27, 12, "SPC:PUT X:DEL [/]:TILE A:AT8 M:VIEW");
    sg8_a->con_print_at(0, 28, 5,  "T:TL8 N:NAME S:SAVE L:LOAD ESC:EXIT");
}

static void draw_screen(void) {
    if (cx < cam_x) cam_x = cx;
    if (cx >= cam_x + VIEW_W) cam_x = cx - VIEW_W + 1;
    if (cam_x < 0) cam_x = 0;
    if (cam_x > MAP_W - VIEW_W) cam_x = MAP_W - VIEW_W;

    u16 row_buf[40];
    for (int r = 0; r < VIEW_H; r++) {
        for (int c = 0; c < VIEW_W; c++) {
            int mx = cam_x + c;
            u16 g = 0;
            if (!view_attr) {
                g = map_cells[r][mx];
                if (g == 0) g = (3 << 8) | 254;
            } else {
                u8 a = map_attr[r][mx];
                if (a == 1) g = (3 << 8) | 251;
                else if (a == 2) g = (3 << 8) | 252;
                else if (a == 3) g = (3 << 8) | 253;
                else g = (3 << 8) | 254;
            }
            if (mx == cx && r == cy && (blink & 8)) {
                g = (3 << 8) | 250;
            }
            row_buf[c] = g;
        }
        sg8_row16(0, 1 + r, row_buf, VIEW_W); if ((r & 7) == 7) sg8_sync();
    }

    /* Полоска палитры тайлов в строке 25 */
    int start_t = cur_tile - 10;
    if (start_t < 1) start_t = 1;
    for (int c = 0; c < VIEW_W; c++) {
        int ord = start_t + c;
        row_buf[c] = (ord <= ntiles) ? ordinal_to_gid(til_first + ord - 1) : 0;
    }
    sg8_row16(0, 25, row_buf, VIEW_W);
    for (int c = 0; c < VIEW_W; c++) {
        row_buf[c] = (start_t + c == cur_tile && ntiles > 0) ? ((3 << 8) | 250) : 0;
    }
    sg8_row16(0, 26, row_buf, VIEW_W);
}
static void prompt_str(const char *label, char *target) {
    char buf[12]; int len = 0;
    draw_hud(label);
    for (;;) {
        int k = sg8_a->getkey();
        if (k < 0 || (k & SIB_KEY_RELEASE)) continue;
        if (k == '\r' || k == '\n') break;
        if (k == 0x1B) return;
        if ((k == 0x08 || k == 0x7F) && len > 0) len--;
        else if (((k >= 'A' && k <= 'Z') || (k >= 'a' && k <= 'z') ||
                  (k >= '0' && k <= '9') || k == '_') && len < 8) {
            char ch = (char)k;
            if (ch >= 'a' && ch <= 'z') ch = (char)(ch - 32);
            buf[len++] = ch;
        }
        buf[len] = 0;
        char line[40]; int p = 0;
        while (label[p]) { line[p] = label[p]; p++; }
        for (int i = 0; i < len; i++) line[p++] = buf[i];
        line[p] = 0;
        draw_hud(line); sg8_sync();
    }
    if (len > 0) for (int i = 0; i <= len; i++) target[i] = buf[i];
}

static void load_tileset(void) {
char path[16]; make_path(path, til_name, "TL8");
int first = 1;
int nt = sg8_load_til(path, SCRATCH_BUF, 65536, &first);
if (nt <= 0) {
  make_path(path, til_name, "SPR");
  i32 sz = sg8_a->fat_load(path, SCRATCH_BUF, 65536);
  if (sz >= 14 && SCRATCH_BUF[0]=='S' && SCRATCH_BUF[1]=='S' && SCRATCH_BUF[2]=='P' && SCRATCH_BUF[3]=='8') {
    int cnt = SCRATCH_BUF[6] | (SCRATCH_BUF[7] << 8);
    int nf = SCRATCH_BUF[8];
    int doff = 10 + nf * 4;
    if (cnt > 255) cnt = 255;
    sg8_bg_page(0);
    for (int i = 0; i < cnt; i++) sg8_bg_def(1 + i, SCRATCH_BUF + doff + i * 32);
    nt = cnt; first = 1;
  }
}
    if (nt > 0) {
        ntiles = nt; til_first = first;
        if (cur_tile > ntiles) cur_tile = 1;
        draw_hud("LOADED .TL8 OK!");
    } else {
        draw_hud("ERR: .TL8 NOT FOUND!");
    }
    
}

static void save_level(void) {
    char p_mp[16], p_at[16];
    make_out: ;
    make_path(p_mp, lvl_name, "MP8");
    make_path(p_at, lvl_name, "AT8");

    u8 *mp = SCRATCH_BUF;
    mp[0]='S'; mp[1]='M'; mp[2]='P'; mp[3]='8';
    mp[4]=(u8)(MAP_W & 255); mp[5]=(u8)(MAP_W >> 8);
    mp[6]=(u8)(MAP_H & 255); mp[7]=(u8)(MAP_H >> 8);
    int off = 8;
    for (int r = 0; r < MAP_H; r++) {
        for (int c = 0; c < MAP_W; c++) {
            u16 v = map_cells[r][c];
            mp[off++] = (u8)(v & 255);
            mp[off++] = (u8)(v >> 8);
        }
    }
    int rc1 = sg8_a->fat_save(p_mp, mp, (u32)off);

    u8 *at = ((u8 *)(u64)0x41020000ULL);
    at[0]='S'; at[1]='A'; at[2]='T'; at[3]='8';
    at[4]=(u8)(MAP_W & 255); at[5]=(u8)(MAP_W >> 8);
    at[6]=(u8)(MAP_H & 255); at[7]=(u8)(MAP_H >> 8);
    int aoff = 8;
    for (int r = 0; r < MAP_H; r++)
        for (int c = 0; c < MAP_W; c++)
            at[aoff++] = map_attr[r][c];
    int rc2 = sg8_a->fat_save(p_at, at, (u32)aoff);

    draw_hud((rc1 == 0 && rc2 == 0) ? "SAVED .MP8 + .AT8 OK!" : "ERR SAVING LEVEL!");
    
}

static void load_level(void) {
    char p_mp[16], p_at[16];
    make_path(p_mp, lvl_name, "MP8");
    make_path(p_at, lvl_name, "AT8");
    int w = 0, h = 0;
    const u16 *m = sg8_load_map(p_mp, SCRATCH_BUF, 65536, &w, &h);
    if (!m) { draw_hud("ERR: .MP8 NOT FOUND!");  return; }

    for (int r = 0; r < MAP_H; r++) for (int c = 0; c < MAP_W; c++) { map_cells[r][c] = 0; map_attr[r][c] = 0; }
    int mw = (w < MAP_W) ? w : MAP_W;
    int mh = (h < MAP_H) ? h : MAP_H;
    for (int r = 0; r < mh; r++) for (int c = 0; c < mw; c++) map_cells[r][c] = m[r * w + c];

    u8 *ap = ((u8 *)(u64)0x41020000ULL);
    i32 an = sg8_a->fat_load(p_at, ap, 65536);
    if (an >= 8 + w * h && ap[0]=='S' && ap[1]=='A' && ap[2]=='T' && ap[3]=='8') {
        for (int r = 0; r < mh; r++) for (int c = 0; c < mw; c++) map_attr[r][c] = ap[8 + r * w + c];
    }
    cx = 0; cy = 0; cam_x = 0;
    draw_hud("LOADED LEVEL OK!"); 
}

int app_main(api_t *api) {
    if (sg8_init(api) != 0) { api->con_puts("?NEED API V8\n"); return 3; }
    sg8_open(); sg8_split(1); sg8_link(4);
    init_helper_tiles();
    sg8_fill(0, 1, 38, 29, 0); sg8_sync();
    draw_ui_footer();
    load_tileset();

    for (;;) {
        int k = api->getkey();
        if (k >= 0 && !(k & SIB_KEY_RELEASE)) {
            if (k == 0x1B) break;
            int up = (k >= 'a' && k <= 'z') ? (k - 32) : k;
            if (k == SIB_KEY_LEFT) { if (cx > 0) cx--; }
            else if (k == SIB_KEY_RIGHT) { if (cx + 1 < MAP_W) cx++; }
            else if (k == SIB_KEY_UP) { if (cy > 0) cy--; }
            else if (k == SIB_KEY_DOWN) { if (cy + 1 < MAP_H) cy++; }
            else if (k == ' ' || k == '\r' || k == '\n') {
                if (!view_attr && ntiles > 0) map_cells[cy][cx] = ordinal_to_gid(til_first + cur_tile - 1);
                map_attr[cy][cx] = (u8)cur_attr;
            }
            else if (up == 'X' || k == 0x08 || k == 0x7F) {
                if (!view_attr) map_cells[cy][cx] = 0;
                map_attr[cy][cx] = 0;
            }
            else if (k == '{' || k == 0x5B) { if (cur_tile > 1) cur_tile--; }
            else if (k == '}' || k == 0x5D) { if (cur_tile < ntiles) cur_tile++; }
            else if (up == 'A') cur_attr = (cur_attr + 1) & 3;
            else if (up == 'M') view_attr = !view_attr;
            else if (up == 'G') {
                int ord = gid_to_ordinal(map_cells[cy][cx]) - til_first + 1;
                if (ord >= 1 && ord <= ntiles) cur_tile = ord;
                cur_attr = map_attr[cy][cx] & 3;
            }
            else if (up == 'T') { prompt_str("TL8 NAME: ", til_name); draw_ui_footer(); load_tileset(); }
            else if (up == 'N') { prompt_str("LVL NAME: ", lvl_name); draw_ui_footer(); }
            else if (up == 'S') save_level();
            else if (up == 'L') load_level();
        }
        blink++;
        if (k >= 0 || (blink & 7) == 0) { draw_screen(); draw_hud(0); }
        sg8_sync();
    }
    sg8_set_link(0); sg8_close(); api->con_open(0);
    return 1;
}
