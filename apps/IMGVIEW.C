#include "SIBGFX8C.H"

#define FILE_BUF ((u8 *)(u64)0x41000000ULL)
#define TIL_BUF  ((u8 *)(u64)0x41100000ULL)
#define MAP_BUF  ((u8 *)(u64)0x41200000ULL)
#define MAX_FILE 262144

static void print_u32(api_t *api, u32 v) {
    char b[16];
    int p = 0;
    if (v == 0) { api->con_puts("0"); return; }
    while (v > 0 && p < 15) {
        b[p++] = (char)('0' + (v % 10));
        v /= 10;
    }
    while (p > 0) {
        char s[2];
        s[0] = b[--p];
        s[1] = 0;
        api->con_puts(s);
    }
}

static void wait_key(api_t *api) {
    for (;;) {
        int k = api->getkey();
        if (k >= 0 && !(k & SIB_KEY_RELEASE)) break;
    }
}

static u32 rd_le32(const u8 *p) {
    return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
}

static u32 rd_be32(const u8 *p) {
    return ((u32)p[0] << 24) | ((u32)p[1] << 16) | ((u32)p[2] << 8) | ((u32)p[3]);
}

static u8 rgb_to_pal16(int r, int g, int b) {
    int lum = (r * 30 + g * 59 + b * 11) / 100;
    if (lum < 28) return 0;
    if (r > 180 && g > 180 && b > 180) return 1;
    if (r > g + 50 && r > b + 50) return (lum > 140) ? 10 : 2;
    if (g > r + 40 && g > b + 40) return (lum > 140) ? 13 : 5;
    if (b > r + 40 && b > g + 40) return (lum > 140) ? 14 : 6;
    if (r > 160 && g > 160 && b < 100) return 7;
    if (r > 160 && b > 160 && g < 110) return 4;
    if (g > 150 && b > 150 && r < 110) return 3;
    if (r > 150 && g > 90 && b < 70) return 8;
    if (lum > 150) return 15;
    if (lum > 95) return 12;
    return 11;
}

static int ask_name(api_t *api, char *out) {
    int len = 0;
    api->con_puts("IMAGE (MP8 / BMP / SPR / PNG): ");
    for (;;) {
        int k = api->getkey();
        if (k < 0 || (k & SIB_KEY_RELEASE)) continue;
        if (k == '\r' || k == '\n') break;
        if (k == 0x1B) return -1;
        if ((k == 0x08 || k == 0x7F) && len > 0) {
            len--;
            api->con_puts("\b \b");
        } else if (k >= 32 && k < 127 && len < 14) {
            char ch = (char)k;
            if (ch >= 'a' && ch <= 'z') ch = (char)(ch - 32);
            out[len++] = ch;
            char s[2];
            s[0] = ch;
            s[1] = 0;
            api->con_puts(s);
        }
    }
    api->con_puts("\n");
    out[len] = 0;
    return len;
}

static void show_png_info(api_t *api, const u8 *p, i32 sz) {
    api->con_puts("=== PNG HEADER INSPECTOR ===\n");
    if (sz < 33 || p[12] != 'I' || p[13] != 'H' || p[14] != 'D' || p[15] != 'R') {
        api->con_puts("INVALID PNG IHDR!\n");
        wait_key(api);
        return;
    }
    u32 w = rd_be32(p + 16);
    u32 h = rd_be32(p + 20);
    api->con_puts("SIZE : ");
    print_u32(api, w);
    api->con_puts(" x ");
    print_u32(api, h);
    api->con_puts(" PX\n");
    api->con_puts("RUN: PNG2SIB FILE.PNG 272X240 -> THEN VIEW FILE.MP8\n");
    wait_key(api);
}

/* Вывод пары .MP8 + .TL8 (сделанных через PNG2SIB или MAPED) на 4 страницы тайлов */
static void render_mp8(api_t *api, const char *mp8_name) {
    char tl8_name[16];
    int i = 0;
    while (mp8_name[i] && mp8_name[i] != '.' && i < 8) {
        tl8_name[i] = mp8_name[i];
        i++;
    }
    tl8_name[i++] = '.';
    tl8_name[i++] = 'T';
    tl8_name[i++] = 'L';
    tl8_name[i++] = '8';
    tl8_name[i] = 0;

    if (sg8_init(api) != 0) return;
    sg8_open();
    sg8_link(4);
    sg8_palset(0);
    sg8_fill(0, 0, 40, 30, 0);

    int first = 1;
    int nt = sg8_load_til(tl8_name, TIL_BUF, 65536, &first);
    if (nt <= 0) {
        sg8_close();
        api->con_puts("?MISSING ");
        api->con_puts(tl8_name);
        api->con_puts("\n");
        return;
    }

    int mw = 0, mh = 0;
    const u16 *mp = sg8_load_map(mp8_name, MAP_BUF, 65536, &mw, &mh);
    if (!mp) {
        sg8_close();
        api->con_puts("?BAD MP8 FILE\n");
        return;
    }

    int show_w = (mw > 40) ? 40 : mw;
    int show_h = (mh > 30) ? 30 : mh;
    int off_x = (40 - show_w) / 2;
    int off_y = (30 - show_h) / 2;

    for (int r = 0; r < show_h; r++) {
        sg8_row16(off_x, off_y + r, mp + r * mw, show_w);
    }
    sg8_sync();
    wait_key(api);
    sg8_close();
}

/* Вывод 24-битного BMP во весь экран 272x240 (34x30 = 1020 тайлов) через sg8_row16 */
static void render_bmp(api_t *api, const u8 *p, i32 sz) {
    if (sz < 54) return;
    u32 off = rd_le32(p + 10);
    int w = (int)rd_le32(p + 18);
    int h = (int)rd_le32(p + 22);
    int bpp = (int)(p[28] | (p[29] << 8));
    u32 comp = rd_le32(p + 30);
    int top_down = 0;
    if (h < 0) { h = -h; top_down = 1; }

    if (comp != 0 || bpp != 24) {
        api->con_puts("NEED UNCOMPRESSED 24-BIT BMP!\n");
        wait_key(api);
        return;
    }
    int stride = (w * 3 + 3) & ~3;
    if ((i32)(off + (u32)(stride * h)) > sz) return;
    if (sg8_init(api) != 0) return;

    sg8_open();
    sg8_link(4);
    sg8_palset(0);
    sg8_fill(0, 0, 40, 30, 0);

    int cols = 34;
    int rows = 30;
    int tidx = 1;
    int cur_pg = -1;
    u8 tile[32];
    u16 row_ids[34];

    for (int ty = 0; ty < rows; ty++) {
        for (int tx = 0; tx < cols; tx++) {
            int page = (tidx - 1) / 255;
            int idx_in_pg = (tidx - 1) % 255 + 1;
            if (page != cur_pg) {
                sg8_bg_page(page);
                cur_pg = page;
            }
            for (int py = 0; py < 8; py++) {
                int sy = ((ty * 8 + py) * h) / (rows * 8);
                int bmp_y = top_down ? sy : (h - 1 - sy);
                const u8 *row_ptr = p + off + bmp_y * stride;
                for (int px = 0; px < 4; px++) {
                    int sx0 = ((tx * 8 + px * 2) * w) / (cols * 8);
                    int sx1 = ((tx * 8 + px * 2 + 1) * w) / (cols * 8);
                    const u8 *c0 = row_ptr + sx0 * 3;
                    const u8 *c1 = row_ptr + sx1 * 3;
                    u8 p0 = rgb_to_pal16(c0[2], c0[1], c0[0]);
                    u8 p1 = rgb_to_pal16(c1[2], c1[1], c1[0]);
                    tile[py * 4 + px] = (u8)((p0 << 4) | (p1 & 0x0F));
                }
            }
            sg8_bg_def(idx_in_pg, tile);
            row_ids[tx] = (u16)((page << 8) | idx_in_pg);
            tidx++;
        }
        sg8_row16(3, ty, row_ids, cols);
        sg8_sync();
    }
    wait_key(api);
    sg8_close();
}

int app_main(api_t *api) {
    char name[16];
    if (ask_name(api, name) <= 0) return 0;

    i32 sz = api->fat_load(name, FILE_BUF, MAX_FILE);
    if (sz <= 0) {
        api->con_puts("?FILE NOT FOUND OR EMPTY\n");
        return 1;
    }

    if (sz >= 8 && FILE_BUF[0] == 'S' && FILE_BUF[1] == 'M' && FILE_BUF[2] == 'P' && FILE_BUF[3] == '8') {
        render_mp8(api, name);
        return 0;
    }

    if (sz >= 8 && FILE_BUF[0] == 0x89 && FILE_BUF[1] == 'P' && FILE_BUF[2] == 'N' && FILE_BUF[3] == 'G') {
        show_png_info(api, FILE_BUF, sz);
        return 0;
    }

    if (sz >= 54 && FILE_BUF[0] == 'B' && FILE_BUF[1] == 'M') {
        render_bmp(api, FILE_BUF, sz);
        return 0;
    }

    if (sz >= 10 && FILE_BUF[0] == 'S' && FILE_BUF[1] == 'S' && FILE_BUF[2] == 'P' && FILE_BUF[3] == '8') {
        if (sg8_init(api) != 0) return 1;
        sg8_sprfile_t spr;
        sg8_open();
        sg8_link(4);
        sg8_fill(0, 0, 40, 30, 0);
        int nf = sg8_load_spr(name, FILE_BUF, MAX_FILE, &spr);
        if (nf > 0) {
            sg8_palset(spr.palset);
            sg8_spr(0, 144, 104, spr.f[0].tile, SG8_VISIBLE, spr.f[0].w, spr.f[0].h, 0);
            sg8_sync();
            wait_key(api);
        }
        sg8_close();
        return 0;
    }

    api->con_puts("UNKNOWN FORMAT (USE MP8, BMP, SPR OR PNG)\n");
    return 0;
}
