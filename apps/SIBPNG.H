#ifndef SIBPNG_H
#define SIBPNG_H

#include <sibc.h>

/* Декодер PNG (1/2/4/8 бит, Gray/RGB/Palette/RGBA) для Siberian OS D1 */
typedef struct {
    int width;
    int height;
    int error;      /* 0 = OK, <0 = код ошибки */
    u8 *rgba;       /* width * height * 4 байт (R, G, B, A) */
} sib_png_t;

typedef struct {
    const u8 *src;
    u32 src_len;
    u32 byte_pos;
    u32 bit_buf;
    int bit_cnt;
} png_bs_t;

static void png_bs_init(png_bs_t *bs, const u8 *src, u32 len) {
    bs->src = src; bs->src_len = len;
    bs->byte_pos = 0; bs->bit_buf = 0; bs->bit_cnt = 0;
}

static u32 png_bs_bits(png_bs_t *bs, int n) {
    while (bs->bit_cnt < n) {
        u8 b = (bs->byte_pos < bs->src_len) ? bs->src[bs->byte_pos++] : 0;
        bs->bit_buf |= ((u32)b << bs->bit_cnt);
        bs->bit_cnt += 8;
    }
    u32 v = bs->bit_buf & ((1U << n) - 1U);
    bs->bit_buf >>= n;
    bs->bit_cnt -= n;
    return v;
}

static void png_bs_align(png_bs_t *bs) {
    int drop = bs->bit_cnt & 7;
    bs->bit_buf >>= drop;
    bs->bit_cnt -= drop;
}
typedef struct {
    u16 count[16];
    u16 symbol[288];
} png_huff_t;

static int png_huff_build(png_huff_t *h, const u8 *lens, int num) {
    u16 offs[16];
    for (int i = 0; i < 16; i++) h->count[i] = 0;
    for (int i = 0; i < num; i++) {
        if (lens[i] > 15) return -1;
        h->count[lens[i]]++;
    }
    h->count[0] = 0;
    u16 sum = 0;
    for (int i = 1; i < 16; i++) {
        offs[i] = sum;
        sum = (u16)(sum + h->count[i]);
    }
    for (int i = 0; i < num; i++) {
        if (lens[i]) h->symbol[offs[lens[i]]++] = (u16)i;
    }
    return 0;
}

static int png_huff_decode(png_bs_t *bs, const png_huff_t *h) {
    int code = 0, first = 0, idx = 0;
    for (int len = 1; len <= 15; len++) {
        code |= (int)png_bs_bits(bs, 1);
        int cnt = h->count[len];
        if (code - cnt < first) return h->symbol[idx + (code - first)];
        idx += cnt;
        first = (first + cnt) << 1;
        code <<= 1;
    }
    return -1;
}

static int png_inflate_block(png_bs_t *bs, png_huff_t *lt, png_huff_t *dt, u8 *out, u32 max_out, u32 *opos) {
    static const u16 lbase[29] = {3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,67,83,99,115,131,163,195,227,258};
    static const u8  lext[29]  = {0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4,4,4,5,5,5,5,0};
    static const u16 dbase[30] = {1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,1025,1537,2049,3073,4097,6145,8193,12289,16385,24577};
    static const u8  dext[30]  = {0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7,8,8,9,9,10,10,11,11,12,12,13,13};
    for (;;) {
        int sym = png_huff_decode(bs, lt);
        if (sym < 0) return -1;
        if (sym < 256) {
            if (*opos >= max_out) return -2;
            out[(*opos)++] = (u8)sym;
        } else if (sym == 256) {
            return 0;
        } else {
            int li = sym - 257;
            if (li >= 29) return -1;
            u32 len = lbase[li] + png_bs_bits(bs, lext[li]);
            int di = png_huff_decode(bs, dt);
            if (di < 0 || di >= 30) return -1;
            u32 dist = dbase[di] + png_bs_bits(bs, dext[di]);
            if (dist > *opos || *opos + len > max_out) return -2;
            for (u32 k = 0; k < len; k++) {
                out[*opos] = out[*opos - dist];
                (*opos)++;
            }
        }
    }
}
static int png_zlib_inflate(const u8 *zdata, u32 zlen, u8 *out, u32 max_out, u32 *out_len) {
    static const u8 cl_ord[19] = {16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15};
    if (zlen < 6) return -1;
    if ((zdata[0] & 0x0F) != 8) return -1; /* не DEFLATE */
    u32 hdr = 2;
    if (zdata[1] & 0x20) hdr += 4;
    if (hdr >= zlen) return -1;

    png_bs_t bs;
    png_bs_init(&bs, zdata + hdr, zlen - hdr);
    u32 opos = 0;

    for (;;) {
        u32 bfinal = png_bs_bits(&bs, 1);
        u32 btype  = png_bs_bits(&bs, 2);
        if (btype == 0) {
            png_bs_align(&bs);
            if (bs.byte_pos + 4 > bs.src_len) return -1;
            u16 len  = (u16)(bs.src[bs.byte_pos] | (bs.src[bs.byte_pos + 1] << 8));
            u16 nlen = (u16)(bs.src[bs.byte_pos + 2] | (bs.src[bs.byte_pos + 3] << 8));
            bs.byte_pos += 4;
            if ((u16)~len != nlen || bs.byte_pos + len > bs.src_len || opos + len > max_out) return -2;
            for (u16 i = 0; i < len; i++) out[opos++] = bs.src[bs.byte_pos++];
        } else if (btype == 1 || btype == 2) {
            png_huff_t lt, dt;
            if (btype == 1) {
                u8 ll[288], dl[32];
                for (int i = 0; i <= 143; i++) ll[i] = 8;
                for (int i = 144; i <= 255; i++) ll[i] = 9;
                for (int i = 256; i <= 279; i++) ll[i] = 7;
                for (int i = 280; i <= 287; i++) ll[i] = 8;
                for (int i = 0; i < 32; i++) dl[i] = 5;
                png_huff_build(&lt, ll, 288);
                png_huff_build(&dt, dl, 32);
            } else {
                int hlit  = (int)png_bs_bits(&bs, 5) + 257;
                int hdist = (int)png_bs_bits(&bs, 5) + 1;
                int hclen = (int)png_bs_bits(&bs, 4) + 4;
                u8 cl[19];
                for (int i = 0; i < 19; i++) cl[i] = 0;
                for (int i = 0; i < hclen; i++) cl[cl_ord[i]] = (u8)png_bs_bits(&bs, 3);
                png_huff_t ct;
                if (png_huff_build(&ct, cl, 19) != 0) return -1;
                u8 lens[320];
                int idx = 0, total = hlit + hdist;
                while (idx < total) {
                    int s = png_huff_decode(&bs, &ct);
                    if (s < 0) return -1;
                    if (s < 16) { lens[idx++] = (u8)s; }
                    else if (s == 16) {
                        if (idx == 0) return -1;
                        int rep = (int)png_bs_bits(&bs, 2) + 3;
                        u8 prev = lens[idx - 1];
                        while (rep-- > 0 && idx < total) lens[idx++] = prev;
                    } else if (s == 17) {
                        int rep = (int)png_bs_bits(&bs, 3) + 3;
                        while (rep-- > 0 && idx < total) lens[idx++] = 0;
                    } else {
                        int rep = (int)png_bs_bits(&bs, 7) + 11;
                        while (rep-- > 0 && idx < total) lens[idx++] = 0;
                    }
                }
                if (png_huff_build(&lt, lens, hlit) != 0) return -1;
                if (png_huff_build(&dt, lens + hlit, hdist) != 0) return -1;
            }
            if (png_inflate_block(&bs, &lt, &dt, out, max_out, &opos) != 0) return -2;
        } else {
            return -1;
        }
        if (bfinal) break;
    }
    *out_len = opos;
    return 0;
}
static u8 png_paeth(int a, int b, int c) {
    int p = a + b - c;
    int pa = p - a; if (pa < 0) pa = -pa;
    int pb = p - b; if (pb < 0) pb = -pb;
    int pc = p - c; if (pc < 0) pc = -pc;
    if (pa <= pb && pa <= pc) return (u8)a;
    if (pb <= pc) return (u8)b;
    return (u8)c;
}

static u32 png_be32(const u8 *p) {
    return ((u32)p[0] << 24) | ((u32)p[1] << 16) | ((u32)p[2] << 8) | (u32)p[3];
}

/* work_buf: временная память >= 512 КБ (например 0x41100000), out_rgba: куда положить W*H*4 байт (например 0x41200000) */
static int sib_png_decode(const u8 *raw, u32 raw_len, u8 *work_buf, u32 work_size, u8 *out_rgba, u32 max_rgba, sib_png_t *info) {
    info->width = 0; info->height = 0; info->error = -1; info->rgba = out_rgba;
    if (raw_len < 33 || raw[0] != 0x89 || raw[1] != 'P' || raw[2] != 'N' || raw[3] != 'G') return -1;

    u32 pos = 8;
    int w = 0, h = 0, depth = 0, ctype = 0, interlace = 0;
    const u8 *plte = 0; u32 plte_len = 0;
    const u8 *trns = 0; u32 trns_len = 0;
    u8 *zcat = work_buf;
    u32 zlen = 0;

    while (pos + 12 <= raw_len) {
        u32 clen = png_be32(raw + pos);
        const u8 *ct = raw + pos + 4;
        const u8 *cd = raw + pos + 8;
        if (pos + 12 + clen > raw_len) return -2;
        if (ct[0]=='I' && ct[1]=='H' && ct[2]=='D' && ct[3]=='R' && clen >= 13) {
            w = (int)png_be32(cd); h = (int)png_be32(cd + 4);
            depth = cd[8]; ctype = cd[9]; interlace = cd[12];
        } else if (ct[0]=='P' && ct[1]=='L' && ct[2]=='T' && ct[3]=='E') {
            plte = cd; plte_len = clen;
        } else if (ct[0]=='t' && ct[1]=='R' && ct[2]=='N' && ct[3]=='S') {
            trns = cd; trns_len = clen;
        } else if (ct[0]=='I' && ct[1]=='D' && ct[2]=='A' && ct[3]=='T') {
            if (zlen + clen > work_size / 2) return -3;
            for (u32 i = 0; i < clen; i++) zcat[zlen++] = cd[i];
        } else if (ct[0]=='I' && ct[1]=='E' && ct[2]=='N' && ct[3]=='D') {
            break;
        }
        pos += 12 + clen;
    }

    if (w <= 0 || h <= 0 || interlace != 0) return -4;
    int chan = (ctype == 0) ? 1 : (ctype == 2) ? 3 : (ctype == 3) ? 1 : (ctype == 4) ? 2 : (ctype == 6) ? 4 : 0;
    if (!chan || (depth != 1 && depth != 2 && depth != 4 && depth != 8)) return -4;
    if ((u32)w * (u32)h * 4U > max_rgba) return -3;

    int bits_pp = chan * depth;
    int bpp = (bits_pp + 7) / 8;
    int rowbytes = (w * bits_pp + 7) / 8;
    u8 *scan = work_buf + (work_size / 2);
    u32 scan_len = 0;
    if (png_zlib_inflate(zcat, zlen, scan, work_size / 2, &scan_len) != 0) return -5;
    if (scan_len < (u32)h * (u32)(rowbytes + 1)) return -5;

    for (int y = 0; y < h; y++) {
        u8 *cur = scan + (u32)y * (u32)(rowbytes + 1) + 1;
        u8 *prv = (y > 0) ? (scan + (u32)(y - 1) * (u32)(rowbytes + 1) + 1) : 0;
        u8 ft = scan[(u32)y * (u32)(rowbytes + 1)];
        for (int i = 0; i < rowbytes; i++) {
            int a = (i >= bpp) ? cur[i - bpp] : 0;
            int b = prv ? prv[i] : 0;
            int c = (prv && i >= bpp) ? prv[i - bpp] : 0;
            if (ft == 1) cur[i] = (u8)(cur[i] + a);
            else if (ft == 2) cur[i] = (u8)(cur[i] + b);
            else if (ft == 3) cur[i] = (u8)(cur[i] + ((a + b) >> 1));
            else if (ft == 4) cur[i] = (u8)(cur[i] + png_paeth(a, b, c));
        }

        u8 *dst = out_rgba + (u32)y * (u32)w * 4U;
        for (int x = 0; x < w; x++) {
            u8 r = 0, g = 0, bl = 0, al = 255;
            if (ctype == 6) {
                r = cur[x*4]; g = cur[x*4+1]; bl = cur[x*4+2]; al = cur[x*4+3];
            } else if (ctype == 2) {
                r = cur[x*3]; g = cur[x*3+1]; bl = cur[x*3+2];
                if (trns && trns_len >= 6 && r == trns[1] && g == trns[3] && bl == trns[5]) al = 0;
            } else if (ctype == 4) {
                r = g = bl = cur[x*2]; al = cur[x*2+1];
            } else {
                int v = 0;
                if (depth == 8) v = cur[x];
                else {
                    int per = 8 / depth, sh = 8 - depth * (x % per + 1);
                    v = (cur[x / per] >> sh) & ((1 << depth) - 1);
                }
                if (ctype == 3 && plte && (u32)(v * 3 + 2) < plte_len) {
                    r = plte[v*3]; g = plte[v*3+1]; bl = plte[v*3+2];
                    if (trns && (u32)v < trns_len) al = trns[v];
                } else {
                    int maxv = (1 << depth) - 1;
                    r = g = bl = (u8)(v * 255 / maxv);
                    if (trns && trns_len >= 2 && v == trns[1]) al = 0;
                }
            }
            dst[x*4] = r; dst[x*4+1] = g; dst[x*4+2] = bl; dst[x*4+3] = al;
        }
    }
    info->width = w; info->height = h; info->error = 0;
    return 0;
}
#endif
