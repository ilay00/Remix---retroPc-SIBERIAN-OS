#include "SIBGFX8C.H"
#define SCRATCH_BUF ((u8 *)(u64)0x41000000ULL)
#define MAX_FRAMES 8

static int cur_sz = 16;
static int cur_frame = 0;
static int cx = 0, cy = 0, cam_x = 0, cam_y = 0;
static int cur_col = 1, blink = 0;
static char fname[16] = "MY_SPR";
static u8 pix[MAX_FRAMES][32][32];
static u8 pal_tile[32];

static void make_solid_tile(int c) {
    u8 b = (u8)((c << 4) | (c & 15));
    for (int i = 0; i < 32; i++) pal_tile[i] = b;
}
static void make_checker_tile(void) {
    for (int y = 0; y < 8; y++) {
        u8 b = (y & 1) ? 0xB0 : 0x0B;
        for (int x = 0; x < 4; x++) pal_tile[y * 4 + x] = b;
    }
}
static void pack_block_8x8(int fr, int x0, int y0, u8 *out32) {
    for (int y = 0; y < 8; y++) {
        for (int x = 0; x < 4; x++) {
            u8 p0 = pix[fr][y0 + y][x0 + x * 2] & 15;
            u8 p1 = pix[fr][y0 + y][x0 + x * 2 + 1] & 15;
            out32[y * 4 + x] = (u8)((p0 << 4) | p1);
        }
    }
}
static void unpack_block_8x8(int fr, int x0, int y0, const u8 *in32) {
    for (int y = 0; y < 8; y++) {
        for (int x = 0; x < 4; x++) {
            u8 b = in32[y * 4 + x];
            pix[fr][y0 + y][x0 + x * 2]     = (u8)((b >> 4) & 15);
            pix[fr][y0 + y][x0 + x * 2 + 1] = (u8)(b & 15);
        }
    }
}
static void sync_preview_sprite(void) {
    u8 t32[32];
    int tw = cur_sz / 8, idx = 0;
    for (int ty = 0; ty < tw; ty++) {
        for (int tx = 0; tx < tw; tx++) {
            pack_block_8x8(cur_frame, tx * 8, ty * 8, t32);
            sg8_stile(idx++, t32);
        }
    }
    sg8_spr(0, 232, 36, 0, SG8_VISIBLE, tw, tw, 0);
}
static void put_num2(char *dst, int v) {
    if (v < 0) v = 0; if (v > 99) v = 99;
    dst[0] = (char)('0' + (v / 10));
    dst[1] = (char)('0' + (v % 10));
}
static void draw_hud(const char *msg) {
    char hud[40];
    for (int i = 0; i < 38; i++) hud[i] = ' ';
    hud[38] = 0;
    if (msg) {
        for (int i = 0; msg[i] && i < 38; i++) hud[i] = msg[i];
        sg8_a->con_print_at(0, 0, 7, hud);
        return;
    }
    put_num2(hud, cur_sz); hud[2] = 'x'; put_num2(hud + 3, cur_sz);
    hud[6] = 'X'; hud[7] = ':'; put_num2(hud + 8, cx);
    hud[11] = 'Y'; hud[12] = ':'; put_num2(hud + 13, cy);
    hud[16] = 'C'; hud[17] = ':'; put_num2(hud + 18, cur_col);
    hud[21] = 'F'; hud[22] = (char)('1' + cur_frame); hud[23] = '/'; hud[24] = '8';
    int p = 26;
    for (int i = 0; fname[i] && p < 38; i++) hud[p++] = fname[i];
    sg8_a->con_print_at(0, 0, 1, hud);
}
static void draw_ui_static(void) {
    sg8_bg_page(0);
    sg8_fill(0, 1, 38, 29, 0);
    sg8_sync();
    for (int c = 0; c < 16; c++) {
        int col = 27 + (c % 4) * 2, row = 10 + (c / 4) * 2;
        sg8_set(col, row, (c == 0) ? 17 : (c + 1));
    }
    sg8_a->con_print_at(27, 2, 3, "PREVIEW");
    sg8_a->con_print_at(27, 9, 3, "PALETTE");
    sg8_a->con_print_at(26, 18, 12, "SPC:DRAW");
    sg8_a->con_print_at(26, 19, 12, "X:ERASE");
    sg8_a->con_print_at(26, 20, 10, "</>:FRM");
    sg8_a->con_print_at(26, 21, 12, "T:8/16/32");
    sg8_a->con_print_at(26, 22, 12, "H/V:FLIP");
    sg8_a->con_print_at(26, 23, 12, "C:CLR F:FL");
    sg8_a->con_print_at(26, 24, 12, "G:PICK");
    sg8_a->con_print_at(26, 25, 12, "N:NAME");
    sg8_a->con_print_at(26, 26, 5,  "S:SAVE SPR");
    sg8_a->con_print_at(26, 27, 5,  "E:SAVE TL8");
    sg8_a->con_print_at(26, 28, 14, "L:LOAD");
}
static void draw_canvas(void) {
    int sc = (cur_sz == 8) ? 2 : 1, view = (cur_sz == 32) ? 24 : cur_sz;
    if (cx < cam_x) cam_x = cx;
    if (cx >= cam_x + view) cam_x = cx - view + 1;
    if (cy < cam_y) cam_y = cy;
    if (cy >= cam_y + view) cam_y = cy - view + 1;
    if (cam_x < 0) cam_x = 0; if (cam_y < 0) cam_y = 0;
    sg8_bg_page(0);
    for (int vy = 0; vy < view; vy++) {
        for (int vx = 0; vx < view; vx++) {
            int px = cam_x + vx, py = cam_y + vy;
            int c = pix[cur_frame][py][px] & 15;
            int tile = (c == 0) ? 17 : (c + 1);
            if (px == cx && py == cy && (blink & 8)) tile = (c == 1) ? 3 : 2;
            if (sc == 2) sg8_fill(1 + vx * 2, 2 + vy * 2, 2, 2, tile);
            else sg8_set(1 + vx, 2 + vy, tile);
        }
        if ((vy & 3) == 3) sg8_sync();
    }
    int ac = 27 + (cur_col % 4) * 2, ar = 10 + (cur_col / 4) * 2;
    for (int i = 0; i < 16; i++) {
        int col = 27 + (i % 4) * 2, row = 10 + (i / 4) * 2;
        sg8_set(col, row + 1, (col == ac && row == ar) ? 2 : 0);
    }
}
static void make_path(char *dst, const char *base, const char *ext) {
    int k = 0;
    for (int i = 0; base[i] && k < 8; i++) {
        char ch = base[i];
        if (ch >= 'a' && ch <= 'z') ch = (char)(ch - 32);
        dst[k++] = ch;
    }
    dst[k++] = '.';
    for (int i = 0; ext[i]; i++) dst[k++] = ext[i];
    dst[k] = 0;
}
static void prompt_name(void) {
    char buf[12]; int len = 0;
    draw_hud("NAME (ENTER=OK): "); sg8_sync();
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
        char line[40]; const char *pr = "NAME: "; int p = 0;
        while (pr[p]) { line[p] = pr[p]; p++; }
        for (int i = 0; i < len; i++) line[p++] = buf[i];
        line[p] = 0;
        draw_hud(line); sg8_sync();
    }
    if (len > 0) for (int i = 0; i <= len; i++) fname[i] = buf[i];
}
static void save_spr(void) {
    char path[16]; make_path(path, fname, "SPR");
    u8 *p = SCRATCH_BUF; int tw = cur_sz / 8, pad = (cur_sz == 8) ? 1 : 0;
    int tpf = tw * tw + pad, nt = tpf * MAX_FRAMES;
    p[0]='S'; p[1]='S'; p[2]='P'; p[3]='8';
    p[4]=0; p[5]=0; p[6]=(u8)(nt & 255); p[7]=(u8)(nt >> 8); p[8]=MAX_FRAMES; p[9]=0;
    int roff = 10, off = 10 + MAX_FRAMES * 4, cur_t = 0;
    for (int fr = 0; fr < MAX_FRAMES; fr++) {
        p[roff++]=(u8)tw; p[roff++]=(u8)tw;
        p[roff++]=(u8)(cur_t & 255); p[roff++]=(u8)(cur_t >> 8);
        for (int ty = 0; ty < tw; ty++) for (int tx = 0; tx < tw; tx++) {
            pack_block_8x8(fr, tx * 8, ty * 8, p + off); off += 32; cur_t++;
        }
        if (pad) { for (int b = 0; b < 32; b++) p[off++] = 0; cur_t++; }
    }
    draw_hud(sg8_a->fat_save(path, p, (u32)off) == 0 ? "SAVED 8F .SPR OK!" : "ERR SAVE .SPR!");
    sg8_sync();
}
static void save_tl8(void) {
    char path[16]; make_path(path, fname, "TL8");
    u8 *p = SCRATCH_BUF; int tw = cur_sz / 8, nt = tw * tw * MAX_FRAMES;
    p[0]='S'; p[1]='T'; p[2]='L'; p[3]='8';
    p[4]=(u8)(nt & 255); p[5]=(u8)(nt >> 8); p[6]=1; p[7]=0;
    int off = 8;
    for (int fr = 0; fr < MAX_FRAMES; fr++)
        for (int ty = 0; ty < tw; ty++) for (int tx = 0; tx < tw; tx++) {
            pack_block_8x8(fr, tx * 8, ty * 8, p + off); off += 32;
        }
    draw_hud(sg8_a->fat_save(path, p, (u32)off) == 0 ? "SAVED 8F .TL8 OK!" : "ERR SAVE .TL8!");
    sg8_sync();
}
static void load_file(void) {
    char path[16]; u8 *p = SCRATCH_BUF;
    make_path(path, fname, "SPR");
    i32 n = sg8_a->fat_load(path, p, 65536);
    if (n >= 46 && p[0]=='S' && p[1]=='S' && p[2]=='P' && p[3]=='8') {
        int nf = p[8], tw = p[10];
        if (tw != 1 && tw != 2 && tw != 4) tw = 2;
        if (nf > MAX_FRAMES) nf = MAX_FRAMES;
        cur_sz = tw * 8; cur_frame = 0; cx = 0; cy = 0; cam_x = 0; cam_y = 0;
        for (int f = 0; f < MAX_FRAMES; f++) for (int y = 0; y < 32; y++) for (int x = 0; x < 32; x++) pix[f][y][x] = 0;
        int nt_tot = p[6] | (p[7] << 8);
        int step = (p[8] > 0 && nt_tot >= p[8] * tw * tw) ? (nt_tot / p[8]) : (tw * tw);
        int off = 10 + 4 * p[8];
        for (int fr = 0; fr < nf; fr++) {
            int foff = off + fr * step * 32;
            for (int ty = 0; ty < tw; ty++) for (int tx = 0; tx < tw; tx++) {
                if (foff + 32 <= n) unpack_block_8x8(fr, tx * 8, ty * 8, p + foff);
                foff += 32;
            }
        }
        draw_ui_static(); sync_preview_sprite(); draw_hud("LOADED .SPR OK!"); sg8_sync(); return;
    }
    make_path(path, fname, "TL8");
    n = sg8_a->fat_load(path, p, 65536);
    if (n >= 40 && p[0]=='S' && p[1]=='T' && p[2]=='L' && p[3]=='8') {
        int nt = p[4] | (p[5] << 8);
        int tw = (nt >= 32 && (nt % 16) == 0) ? 4 : ((nt >= 16 && (nt % 4) == 0 && nt != 8) ? 2 : 1);
        int nf = nt / (tw * tw); if (nf > MAX_FRAMES) nf = MAX_FRAMES;
        cur_sz = tw * 8; cur_frame = 0; cx = 0; cy = 0; cam_x = 0; cam_y = 0;
        for (int f = 0; f < MAX_FRAMES; f++) for (int y = 0; y < 32; y++) for (int x = 0; x < 32; x++) pix[f][y][x] = 0;
        int off = 8;
        for (int fr = 0; fr < nf; fr++)
            for (int ty = 0; ty < tw; ty++) for (int tx = 0; tx < tw; tx++) {
                if (off + 32 <= n) unpack_block_8x8(fr, tx * 8, ty * 8, p + off);
                off += 32;
            }
        draw_ui_static(); sync_preview_sprite(); draw_hud("LOADED .TL8 OK!"); sg8_sync(); return;
    }
    draw_hud("FILE NOT FOUND!"); sg8_sync();
}
int app_main(api_t *api) {
    if (sg8_init(api) != 0) { api->con_puts("?NEED API V8\n"); return 3; }
    sg8_open(); sg8_split(1); sg8_link(4); sg8_spr_reserve(0, 4, 4);
    sg8_bg_page(0);
    for (int c = 0; c < 16; c++) { make_solid_tile(c); sg8_bg_def(c + 1, pal_tile); }
    make_checker_tile(); sg8_bg_def(17, pal_tile);
    draw_ui_static(); sync_preview_sprite();
    for (;;) {
        int k = api->getkey();
        if (k >= 0 && !(k & SIB_KEY_RELEASE)) {
            if (k == 0x1B) break;
            int up = (k >= 'a' && k <= 'z') ? (k - 32) : k;
            int dirty = 0;
            if (k == SIB_KEY_LEFT || up == 'A') { if (cx > 0) cx--; }
            else if (k == SIB_KEY_RIGHT || up == 'D') { if (cx + 1 < cur_sz) cx++; }
            else if (k == SIB_KEY_UP || up == 'W') { if (cy > 0) cy--; }
            else if (k == SIB_KEY_DOWN) { if (cy + 1 < cur_sz) cy++; }
            else if (k == ' ' || k == '\r' || k == '\n') { pix[cur_frame][cy][cx] = (u8)cur_col; dirty = 1; }
            else if (up == 'X' || k == 0x08 || k == 0x7F) { pix[cur_frame][cy][cx] = 0; dirty = 1; }
            else if (k >= '0' && k <= '9') cur_col = k - '0';
            else if (k == '{' || k == 0x5B) cur_col = (cur_col + 15) & 15;
            else if (k == '}' || k == 0x5D) cur_col = (cur_col + 1) & 15;
            else if (k == ',' || k == '<') { cur_frame = (cur_frame + MAX_FRAMES - 1) % MAX_FRAMES; dirty = 1; }
            else if (k == '.' || k == '>') { cur_frame = (cur_frame + 1) % MAX_FRAMES; dirty = 1; }
            else if (up == 'G') cur_col = pix[cur_frame][cy][cx] & 15;
            else if (up == 'T') {
                cur_sz = (cur_sz == 8) ? 16 : ((cur_sz == 16) ? 32 : 8);
                if (cx >= cur_sz) cx = cur_sz - 1; if (cy >= cur_sz) cy = cur_sz - 1;
                cam_x = 0; cam_y = 0; draw_ui_static(); dirty = 1;
            }
            else if (up == 'H') {
                for (int y = 0; y < cur_sz; y++) for (int x = 0; x < cur_sz / 2; x++) {
                    u8 t = pix[cur_frame][y][x]; pix[cur_frame][y][x] = pix[cur_frame][y][cur_sz - 1 - x]; pix[cur_frame][y][cur_sz - 1 - x] = t;
                } dirty = 1;
            }
            else if (up == 'V') {
                for (int y = 0; y < cur_sz / 2; y++) for (int x = 0; x < cur_sz; x++) {
                    u8 t = pix[cur_frame][y][x]; pix[cur_frame][y][x] = pix[cur_frame][cur_sz - 1 - y][x]; pix[cur_frame][cur_sz - 1 - y][x] = t;
                } dirty = 1;
            }
            else if (up == 'C') { for (int y = 0; y < cur_sz; y++) for (int x = 0; x < cur_sz; x++) pix[cur_frame][y][x] = 0; dirty = 1; }
            else if (up == 'F') { for (int y = 0; y < cur_sz; y++) for (int x = 0; x < cur_sz; x++) pix[cur_frame][y][x] = (u8)cur_col; dirty = 1; }
            else if (up == 'N') { prompt_name(); draw_ui_static(); }
            else if (up == 'S') save_spr();
            else if (up == 'E') save_tl8();
            else if (up == 'L') load_file();
            if (dirty) sync_preview_sprite();
        }
        blink++; if (k >= 0 || (blink & 7) == 0) { draw_canvas(); draw_hud(0); } sg8_sync();
    }
    sg8_set_link(0); sg8_close(); api->con_open(0); return 1;
}
