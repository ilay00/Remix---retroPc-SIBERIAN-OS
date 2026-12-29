#include "SIBPNG.H"

#define RAW_BUF  ((u8 *)(u64)0x41000000ULL)
#define WORK_BUF ((u8 *)(u64)0x41100000ULL)
#define RGBA_BUF ((u8 *)(u64)0x41200000ULL)
#define OUT_BUF  ((u8 *)(u64)0x41500000ULL)

static const u8 PAL_RGB[16][3] = {
    {0,0,0}, {255,255,255}, {136,0,0}, {170,255,238},
    {204,68,204}, {0,204,85}, {0,0,170}, {238,238,119},
    {221,136,85}, {102,68,0}, {255,119,119}, {51,51,51},
    {119,119,119}, {170,255,102}, {0,136,255}, {187,187,187}
};

static u8 nearest_c64(u8 r, u8 g, u8 b, u8 a, int black_bg) {
    if (a < 128) return 0;
    if (black_bg && r < 12 && g < 12 && b < 12) return 0;
    int best = 1;
    int bd = 0x7FFFFFFF;
    for (int i = 1; i < 16; i++) {
        int dr = (int)r - (int)PAL_RGB[i][0];
        int dg = (int)g - (int)PAL_RGB[i][1];
        int db = (int)b - (int)PAL_RGB[i][2];
        int rm = ((int)r + (int)PAL_RGB[i][0]) >> 1;
        int d = (((512 + rm) * dr * dr) >> 8) + 4 * dg * dg + (((767 - rm) * db * db) >> 8);
        if (d < bd) { bd = d; best = i; }
    }
    return (u8)best;
}

static void pack_tile_from_rgba(const u8 *rgba, int w, int h, int x0, int y0, int black_bg, u8 *out32) {
    for (int y = 0; y < 8; y++) {
        for (int x = 0; x < 4; x++) {
            u8 c0 = 0, c1 = 0;
            int py = y0 + y;
            int px0 = x0 + x * 2, px1 = px0 + 1;
            if (py < h && px0 < w) {
                const u8 *p = rgba + ((u32)py * (u32)w + (u32)px0) * 4U;
                c0 = nearest_c64(p[0], p[1], p[2], p[3], black_bg);
            }
            if (py < h && px1 < w) {
                const u8 *p = rgba + ((u32)py * (u32)w + (u32)px1) * 4U;
                c1 = nearest_c64(p[0], p[1], p[2], p[3], black_bg);
            }
            out32[y * 4 + x] = (u8)((c0 << 4) | c1);
        }
    }
}

static void pack_tile_scaled(const u8 *rgba, int src_w, int src_h,
                             int dst_w, int dst_h, int x0, int y0,
                             int black_bg, u8 *out32) {
    for (int y = 0; y < 8; y++) {
        int dy = y0 + y;
        int sy = (dy * src_h) / dst_h;
        if (sy >= src_h) sy = src_h - 1;
        for (int x = 0; x < 4; x++) {
            u8 c0 = 0, c1 = 0;
            int dx0 = x0 + x * 2;
            int dx1 = dx0 + 1;
            if (dy < dst_h && dx0 < dst_w) {
                int sx0 = (dx0 * src_w) / dst_w;
                if (sx0 >= src_w) sx0 = src_w - 1;
                const u8 *p = rgba + ((u32)sy * (u32)src_w + (u32)sx0) * 4U;
                c0 = nearest_c64(p[0], p[1], p[2], p[3], black_bg);
            }
            if (dy < dst_h && dx1 < dst_w) {
                int sx1 = (dx1 * src_w) / dst_w;
                if (sx1 >= src_w) sx1 = src_w - 1;
                const u8 *p = rgba + ((u32)sy * (u32)src_w + (u32)sx1) * 4U;
                c1 = nearest_c64(p[0], p[1], p[2], p[3], black_bg);
            }
            out32[y * 4 + x] = (u8)((c0 << 4) | c1);
        }
    }
}

static int tile_eq(const u8 *a, const u8 *b) {
    for (int i = 0; i < 32; i++) if (a[i] != b[i]) return 0;
    return 1;
}

static int tile_is_blank(const u8 *t) {
    for (int i = 0; i < 32; i++) if (t[i] != 0) return 0;
    return 1;
}

static void make_out_path(char *dst, const char *base, const char *ext) {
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

static void put_int(api_t *api, long v) {
    char b[24]; int i = 0;
    if (v < 0) { api->con_putc('-'); v = -v; }
    if (v == 0) { api->con_putc('0'); return; }
    while (v > 0) { b[i++] = (char)('0' + (v % 10)); v /= 10; }
    while (i > 0) api->con_putc(b[--i]);
}

static int parse_res(const char *s, int *out_w, int *out_h) {
    int w = 0, h = 0, i = 0;
    while (s[i] >= '0' && s[i] <= '9') {
        w = w * 10 + (s[i] - '0');
        i++;
    }
    if (w <= 0 || (s[i] != 'x' && s[i] != 'X')) return 0;
    i++;
    while (s[i] >= '0' && s[i] <= '9') {
        h = h * 10 + (s[i] - '0');
        i++;
    }
    if (h <= 0 || s[i] != 0) return 0;
    *out_w = w;
    *out_h = h;
    return 1;
}

static int export_spr(api_t *api, const sib_png_t *png, const char *base_name) {
    int cw = (png->width <= 8) ? 8 : ((png->width <= 16) ? 16 : 32);
    int ch = (png->height <= 8) ? 8 : ((png->height <= 16) ? 16 : 32);
    if (png->width > 32 && png->height <= 32) cw = ch;
    int cols = (png->width + cw - 1) / cw;
    int rows = (png->height + ch - 1) / ch;
    int nf = cols * rows;
    if (nf > 64) nf = 64;

    int tw = cw / 8, th = ch / 8;
    int nt = nf * tw * th;
    if (nt > 1024) { api->con_puts("?TOO MANY SPR TILES\n"); return 3; }

    u8 *out = OUT_BUF;
    out[0]='S'; out[1]='S'; out[2]='P'; out[3]='8';
    out[4]=0; out[5]=0;
    out[6]=(u8)(nt & 255); out[7]=(u8)(nt >> 8);
    out[8]=(u8)nf; out[9]=0;

    int rec_off = 10;
    int dat_off = 10 + nf * 4;
    int cur_tile = 0;
    int f_idx = 0;
    for (int r = 0; r < rows && f_idx < nf; r++) {
        for (int c = 0; c < cols && f_idx < nf; c++) {
            out[rec_off++] = (u8)tw;
            out[rec_off++] = (u8)th;
            out[rec_off++] = (u8)(cur_tile & 255);
            out[rec_off++] = (u8)(cur_tile >> 8);
            for (int ty = 0; ty < th; ty++) {
                for (int tx = 0; tx < tw; tx++) {
                    pack_tile_from_rgba(png->rgba, png->width, png->height,
                                        c * cw + tx * 8, r * ch + ty * 8, 0, out + dat_off);
                    dat_off += 32;
                    cur_tile++;
                }
            }
            f_idx++;
        }
    }
    char path[16]; make_out_path(path, base_name, "SPR");
    if (api->fat_save(path, out, (u32)dat_off) != 0) { api->con_puts("?ERR SAVE SPR\n"); return 3; }
    api->con_puts("OK "); api->con_puts(path); api->con_puts(" FRAMES="); put_int(api, nf);
    api->con_puts(" TILES="); put_int(api, nt); api->con_puts("\n");
    return 0;
}

static int export_bg(api_t *api, const sib_png_t *png, const char *base_name,
                     int make_at8, int target_w, int target_h) {
    int dst_w = (target_w > 0) ? target_w : (int)png->width;
    int dst_h = (target_h > 0) ? target_h : (int)png->height;
    int cols = (dst_w + 7) / 8;
    int rows = (dst_h + 7) / 8;

    u8 *til_buf = OUT_BUF;
    u8 *mp_buf  = OUT_BUF + 65536;
    u8 *at_buf  = OUT_BUF + 196608;

    int n_uniq = 0;
    u8 cur_t[32];
    int mp_off = 8;
    int at_off = 8;

    for (int r = 0; r < rows; r++) {
        for (int c = 0; c < cols; c++) {
            if (dst_w == (int)png->width && dst_h == (int)png->height) {
                pack_tile_from_rgba(png->rgba, (int)png->width, (int)png->height, c * 8, r * 8, 1, cur_t);
            } else {
                pack_tile_scaled(png->rgba, (int)png->width, (int)png->height, dst_w, dst_h, c * 8, r * 8, 1, cur_t);
            }
            u16 gid = 0;
            u8 solid = 0;
            if (!tile_is_blank(cur_t)) {
                solid = 1;
                int found = -1;
                for (int i = 0; i < n_uniq; i++) {
                    if (tile_eq(til_buf + 8 + i * 32, cur_t)) { found = i; break; }
                }
                if (found < 0) {
                    if (n_uniq >= 1020) { api->con_puts("?TOO MANY BG TILES (>1020)\n"); return 3; }
                    found = n_uniq++;
                    for (int b = 0; b < 32; b++) til_buf[8 + found * 32 + b] = cur_t[b];
                }
                int pg = found / 255;
                int idx = (found % 255) + 1;
                gid = (u16)((pg << 8) | idx);
            }
            mp_buf[mp_off++] = (u8)(gid & 255);
            mp_buf[mp_off++] = (u8)(gid >> 8);
            at_buf[at_off++] = solid;
        }
    }

    til_buf[0]='S'; til_buf[1]='T'; til_buf[2]='L'; til_buf[3]='8';
    til_buf[4]=(u8)(n_uniq & 255); til_buf[5]=(u8)(n_uniq >> 8); til_buf[6]=1; til_buf[7]=0;

    mp_buf[0]='S'; mp_buf[1]='M'; mp_buf[2]='P'; mp_buf[3]='8';
    mp_buf[4]=(u8)(cols & 255); mp_buf[5]=(u8)(cols >> 8); mp_buf[6]=(u8)(rows & 255); mp_buf[7]=(u8)(rows >> 8);

    char p_tl8[16], p_mp8[16], p_at8[16];
    make_out_path(p_tl8, base_name, "TL8");
    make_out_path(p_mp8, base_name, "MP8");
    if (api->fat_save(p_tl8, til_buf, (u32)(8 + n_uniq * 32)) != 0) { api->con_puts("?ERR SAVE TL8\n"); return 3; }
    if (api->fat_save(p_mp8, mp_buf, (u32)mp_off) != 0) { api->con_puts("?ERR SAVE MP8\n"); return 3; }

    api->con_puts("OK "); api->con_puts(p_tl8); api->con_puts(" TILES="); put_int(api, n_uniq);
    api->con_puts(" MAP="); put_int(api, cols); api->con_puts("X"); put_int(api, rows); api->con_puts("\n");

    if (make_at8) {
        at_buf[0]='S'; at_buf[1]='A'; at_buf[2]='T'; at_buf[3]='8';
        at_buf[4]=(u8)(cols & 255); at_buf[5]=(u8)(cols >> 8); at_buf[6]=(u8)(rows & 255); at_buf[7]=(u8)(rows >> 8);
        make_out_path(p_at8, base_name, "AT8");
        api->fat_save(p_at8, at_buf, (u32)at_off);
        api->con_puts("OK "); api->con_puts(p_at8); api->con_puts("\n");
    }
    return 0;
}

int app_main(api_t *api, const char *args) {
    char in_path[24], tok[16];
    int i = 0, k = 0, is_bg = 0, make_at8 = 0;
    int target_w = 0, target_h = 0;

    while (args && args[i] == ' ') i++;
    while (args && args[i] && args[i] != ' ' && k < 20) in_path[k++] = args[i++];
    in_path[k] = 0;

    if (k == 0) {
        api->con_puts("USAGE: PNG2SIB FILE.PNG [SPR|BG] [272X240|320X240|640X240] [AT8]\n");
        return 3;
    }

    while (args && args[i]) {
        while (args[i] == ' ') i++;
        if (!args[i]) break;
        int t = 0;
        while (args[i] && args[i] != ' ' && t < 15) tok[t++] = args[i++];
        tok[t] = 0;

        int rw = 0, rh = 0;
        if (parse_res(tok, &rw, &rh)) {
            target_w = rw;
            target_h = rh;
            is_bg = 1;
        } else if ((tok[0] == 'B' || tok[0] == 'b') && (tok[1] == 'G' || tok[1] == 'g')) {
            is_bg = 1;
        } else if (tok[0] == 'A' || tok[0] == 'a') {
            make_at8 = 1;
        }
    }

    i32 raw_len = api->fat_load(in_path, RAW_BUF, 0x100000);
    if (raw_len < 0) { api->con_puts("?PNG NOT FOUND\n"); return 3; }

    sib_png_t png;
    int rc = sib_png_decode(RAW_BUF, (u32)raw_len, WORK_BUF, 0x100000, RGBA_BUF, 0x300000, &png);
    if (rc != 0) {
        api->con_puts("?PNG DECODE ERR "); put_int(api, rc); api->con_puts("\n");
        return 3;
    }
    api->con_puts("PNG "); put_int(api, png.width); api->con_puts("X"); put_int(api, png.height);
    if (target_w > 0) {
        api->con_puts(" -> "); put_int(api, target_w); api->con_puts("X"); put_int(api, target_h);
    }
    api->con_puts("\n");

    if (is_bg) return export_bg(api, &png, in_path, make_at8, target_w, target_h);
    return export_spr(api, &png, in_path);
}
