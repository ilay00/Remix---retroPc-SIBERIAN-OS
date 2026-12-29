/* Siberian OS: минимальный FAT32 - чтение и запись, имена 8.3 (длинные имена при чтении пропускаются). */
#include "fat32.h"

extern int siberian_sd_read_sectors(uint32_t lba, uint32_t count, uint8_t *buf);
extern int siberian_sd_write_sectors(uint32_t lba, uint32_t count, const uint8_t *buf);

static uint32_t part_lba;        /* начало раздела (0 если FAT без MBR) */
static uint32_t fat_lba, data_lba, root_clu, spc, mounted;
static uint32_t nfat, spf, nclu; /* копий FAT, секторов в FAT, всего кластеров данных */
static uint32_t fsinfo_lba;      /* 0 = нет FSInfo */
static uint8_t  buf[512];        /* каталог / хвост файла */
static uint8_t  fbuf[512];       /* кэш сектора FAT */
static uint32_t fbuf_lba = 0xFFFFFFFFu;
static int      fbuf_dirty;
static uint32_t alloc_hint = 2;  /* с какого кластера искать свободные */
static int      fsinfo_done;

#define EOC 0x0FFFFFFFu

static uint32_t rd16(const uint8_t *p) { return p[0] | (p[1] << 8); }
static uint32_t rd32(const uint8_t *p) { return p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t)p[3] << 24); }
static void wr16(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void wr32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }

static int rd(uint32_t lba, uint8_t *b) { return siberian_sd_read_sectors(lba, 1, b) ? -1 : 0; }
static int wr(uint32_t lba, const uint8_t *b) { return siberian_sd_write_sectors(lba, 1, b) ? -1 : 0; }

int siberian_fat_mount(void)
{
    mounted = 0; fbuf_lba = 0xFFFFFFFFu; fbuf_dirty = 0; part_lba = 0; fsinfo_done = 0; alloc_hint = 2;
    if (rd(0, buf)) return -1;
    if (rd16(buf + 510) != 0xAA55) return -2;
    /* Если в секторе 0 нет BPB (нет "bytes/sector = 512") - это MBR: берём 1-й раздел */
    if (rd16(buf + 11) != 512) {
        uint8_t type = buf[446 + 4];
        if (type != 0x0B && type != 0x0C) return -2;
        part_lba = rd32(buf + 446 + 8);
        if (rd(part_lba, buf)) return -1;
        if (rd16(buf + 510) != 0xAA55 || rd16(buf + 11) != 512) return -2;
    }
    spc = buf[13];
    uint32_t rsv = rd16(buf + 14), tot;
    nfat = buf[16]; spf = rd32(buf + 36);
    if (spc == 0 || (spc & (spc - 1)) || spf == 0 || nfat == 0 || rd16(buf + 17) != 0) return -2; /* root_entries != 0 -> FAT12/16 */
    tot = rd16(buf + 19) ? rd16(buf + 19) : rd32(buf + 32);
    root_clu = rd32(buf + 44);
    fat_lba  = part_lba + rsv;
    data_lba = fat_lba + nfat * spf;
    nclu = (tot - (rsv + nfat * spf)) / spc;
    {
        uint32_t fi = rd16(buf + 48);
        fsinfo_lba = (fi && fi != 0xFFFF) ? part_lba + fi : 0;
    }
    mounted = 1;
    return 0;
}

static uint32_t clu_lba(uint32_t c) { return data_lba + (c - 2) * spc; }

/* ---------- FAT: кэш одного сектора, запись в обе копии ---------- */
static int fat_flush(void)
{
    uint32_t i;
    if (!fbuf_dirty) return 0;
    for (i = 0; i < nfat; i++)
        if (wr(fbuf_lba + i * spf, fbuf)) return -1;
    fbuf_dirty = 0;
    return 0;
}

static int fat_sector(uint32_t lba)
{
    if (lba == fbuf_lba) return 0;
    if (fat_flush()) return -1;
    if (rd(lba, fbuf)) { fbuf_lba = 0xFFFFFFFFu; return -1; }
    fbuf_lba = lba;
    return 0;
}

/* запись FAT для кластера c: значение (28 бит) или -1 при ошибке чтения */
static int32_t fat_get(uint32_t c)
{
    if (fat_sector(fat_lba + (c >> 7))) return -1;
    return (int32_t)(rd32(fbuf + (c & 127) * 4) & 0x0FFFFFFFu);
}

static int fat_put(uint32_t c, uint32_t v)
{
    uint8_t *p;
    if (fat_sector(fat_lba + (c >> 7))) return -1;
    p = fbuf + (c & 127) * 4;
    wr32(p, (rd32(p) & 0xF0000000u) | (v & 0x0FFFFFFFu));
    fbuf_dirty = 1;
    return 0;
}

/* следующий кластер; 0 = конец/ошибка */
static uint32_t next_clu(uint32_t c)
{
    int32_t n = fat_get(c);
    return (n >= 2 && (uint32_t)n < 0x0FFFFFF0u) ? (uint32_t)n : 0;
}

/* ---------- имена ---------- */
/* кусок пути -> 11 символов "NAME    EXT" ; возвращает указатель на остаток после '/' или конец */
static const char *name83(const char *p, uint8_t *o, int *last)
{
    for (int i = 0; i < 11; i++) o[i] = ' ';
    int i = 0, ext = 0;
    for (; *p && *p != '/'; p++) {
        char ch = *p;
        if (ch == '.') { ext = 1; i = 8; continue; }
        if (ch >= 'a' && ch <= 'z') ch -= 32;
        if (i < (ext ? 11 : 8)) o[i++] = (uint8_t)ch;
    }
    *last = (*p == 0);
    return *p == '/' ? p + 1 : p;
}

/* строгое имя для создания файла: "NAME.EXT", ровно 8.3, без пробелов и спецсимволов. 0 = ок */
static int name83_strict(const char *p, uint8_t *o)
{
    int i, nlen = 0, elen = 0, ext = 0;
    for (i = 0; i < 11; i++) o[i] = ' ';
    for (; *p; p++) {
        char ch = *p;
        if (ch == '.') { if (ext || nlen == 0) return -1; ext = 1; continue; }
        if (ch >= 'a' && ch <= 'z') ch -= 32;
        {
            int ok = (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == '_' || ch == '-' || ch == '$' ||
                     ch == '~' || ch == '!' || ch == '#' || ch == '%' || ch == '&' || ch == '@' || ch == '^' || ch == '(' || ch == ')';
            if (!ok) return -1;
        }
        if (ext) { if (elen >= 3) return -1; o[8 + elen++] = (uint8_t)ch; }
        else     { if (nlen >= 8) return -1; o[nlen++] = (uint8_t)ch; }
    }
    return nlen ? 0 : -1;
}

/* ---------- поиск в каталоге ---------- */
/* ищем имя в каталоге (цепочка кластеров). 0 = найдено. loc_lba/loc_off (можно NULL) = где лежит запись */
static int find_ex(uint32_t dir, const uint8_t *nm, uint32_t *clu, uint32_t *size, int *isdir,
                   uint32_t *loc_lba, uint32_t *loc_off)
{
    for (uint32_t c = dir; c; c = next_clu(c)) {
        for (uint32_t s = 0; s < spc; s++) {
            uint32_t lba = clu_lba(c) + s;
            if (rd(lba, buf)) return -1;
            for (int e = 0; e < 512; e += 32) {
                const uint8_t *d = buf + e;
                if (d[0] == 0) return -3;                 /* конец каталога */
                if (d[0] == 0xE5 || d[11] == 0x0F || (d[11] & 0x08)) continue;  /* удалён / LFN / метка тома */
                int same = 1;
                for (int k = 0; k < 11; k++) if (d[k] != nm[k]) { same = 0; break; }
                if (!same) continue;
                *clu = (rd16(d + 20) << 16) | rd16(d + 26);
                *size = rd32(d + 28);
                *isdir = (d[11] & 0x10) != 0;
                if (loc_lba) *loc_lba = lba;
                if (loc_off) *loc_off = (uint32_t)e;
                return 0;
            }
        }
    }
    return -3;
}

static int find(uint32_t dir, const uint8_t *nm, uint32_t *clu, uint32_t *size, int *isdir)
{
    return find_ex(dir, nm, clu, size, isdir, 0, 0);
}

/* путь -> кластер/размер/признак каталога. Пустой путь или "/" = корень. 0 = ок, <0 = ошибка */
static int resolve(const char *path, uint32_t *clu, uint32_t *size, int *isdir)
{
    uint32_t cur = root_clu, sz = 0; int dir = 1, last = 0;
    uint8_t nm[11];
    while (*path == '/') path++;
    while (*path && !last) {
        path = name83(path, nm, &last);
        if (!dir) return -5;
        if (nm[0] == ' ') return -5;
        int r = find(cur, nm, &cur, &sz, &dir);
        if (r) return r;
        if (cur == 0 && dir) cur = root_clu;              /* ".." на корень и т.п. */
    }
    *clu = cur; *size = sz; *isdir = dir;
    return 0;
}

int32_t siberian_fat_load(const char *path, void *dst, uint32_t max_bytes)
{
    if (!mounted && siberian_fat_mount()) return -2;
    uint32_t cur = 0, size = 0; int isdir = 1;
    int r0 = resolve(path, &cur, &size, &isdir);
    if (r0) return r0;
    if (isdir) return -5;
    if (size > max_bytes) return -4;

    uint8_t *out = (uint8_t *)dst;
    uint32_t left = size, c = cur;
    while (left) {
        if (c < 2) return -6;
        for (uint32_t s = 0; s < spc && left; s++) {
            uint32_t lba = clu_lba(c) + s;
            if (left >= 512) {
                if (siberian_sd_read_sectors(lba, 1, out)) return -1;
                out += 512; left -= 512;
            } else {
                if (rd(lba, buf)) return -1;
                for (uint32_t i = 0; i < left; i++) out[i] = buf[i];
                left = 0;
            }
        }
        if (left) { c = next_clu(c); if (!c) return -6; }
    }
    return (int32_t)size;
}

/* Листинг каталога: index-й видимый элемент (без ".", ".." , меток тома, удалённых и LFN).
 * 0 = ок, 1 = элементов больше нет, <0 = ошибка. */
int siberian_fat_dir(const char *path, int index, siberian_dirent_t *out)
{
    if (!mounted && siberian_fat_mount()) return -2;
    uint32_t dir = 0, size = 0; int isdir = 0;
    int r0 = resolve(path, &dir, &size, &isdir);
    if (r0) return r0;
    if (!isdir) return -5;
    int n = 0;
    for (uint32_t c = dir; c; c = next_clu(c)) {
        for (uint32_t s = 0; s < spc; s++) {
            if (rd(clu_lba(c) + s, buf)) return -1;
            for (int e = 0; e < 512; e += 32) {
                const uint8_t *d = buf + e;
                if (d[0] == 0) return 1;                                   /* конец каталога */
                if (d[0] == 0xE5 || d[11] == 0x0F || (d[11] & 0x08)) continue;
                if (d[0] == '.') continue;                                 /* "." и ".." */
                if (n++ != index) continue;
                int k = 0;
                for (int i = 0; i < 8 && d[i] != ' '; i++) out->name[k++] = (char)d[i];
                if (d[8] != ' ') {
                    out->name[k++] = '.';
                    for (int i = 8; i < 11 && d[i] != ' '; i++) out->name[k++] = (char)d[i];
                }
                out->name[k] = 0;
                out->size = rd32(d + 28);
                out->isdir = (d[11] & 0x10) != 0;
                return 0;
            }
        }
    }
    return 1;
}

/* ====================================================================
 *  ЗАПИСЬ
 * ==================================================================== */
#define FAT_DATE 0x5D5B     /* 2026-10-27: часов на плате нет, ставим постоянную дату */
#define FAT_TIME 0x6000     /* 12:00:00 */

/* FSInfo: счётчик свободных кластеров/подсказка становятся неверными - помечаем "неизвестно" (0xFFFFFFFF) */
static void fsinfo_invalidate(void)
{
    static uint8_t fi[512];
    if (fsinfo_done || !fsinfo_lba) return;
    fsinfo_done = 1;
    if (rd(fsinfo_lba, fi)) return;
    if (rd32(fi) != 0x41615252u || rd32(fi + 484) != 0x61417272u) return;
    wr32(fi + 488, 0xFFFFFFFFu);
    wr32(fi + 492, 0xFFFFFFFFu);
    wr(fsinfo_lba, fi);
}

/* найти и занять свободный кластер (в FAT = конец цепочки). >0 = номер, 0 = нет места, <0 = ошибка ввода-вывода */
static int32_t alloc_one(void)
{
    for (uint32_t n = 0; n < nclu; n++) {
        uint32_t c = 2 + (alloc_hint - 2 + n) % nclu;
        int32_t v = fat_get(c);
        if (v < 0) return -1;
        if (v == 0) {
            if (fat_put(c, EOC)) return -1;
            alloc_hint = c + 1;
            return (int32_t)c;
        }
    }
    return 0;
}

static void free_chain(uint32_t c)
{
    uint32_t guard = 0;
    while (c >= 2 && c < nclu + 2 && guard++ < nclu) {
        int32_t v = fat_get(c);
        if (v < 0) return;
        fat_put(c, 0);
        if (v < 2 || (uint32_t)v >= 0x0FFFFFF8u) break;
        c = (uint32_t)v;
    }
}

/* записать len байт из data в новую цепочку кластеров. 0 = ок (first = первый кластер), <0 = код ошибки */
static int write_chain(const uint8_t *data, uint32_t len, uint32_t *first)
{
    static uint8_t tail[512];
    uint32_t prev = 0, left = len;
    *first = 0;
    while (left) {
        int32_t c = alloc_one();
        if (c <= 0) { free_chain(*first); *first = 0; return c == 0 ? -4 : -1; }
        if (prev) { if (fat_put(prev, (uint32_t)c)) { free_chain(*first); *first = 0; return -1; } }
        else *first = (uint32_t)c;
        prev = (uint32_t)c;
        for (uint32_t s = 0; s < spc && left; s++) {
            uint32_t lba = clu_lba((uint32_t)c) + s;
            int rc;
            if (left >= 512) { rc = wr(lba, data); data += 512; left -= 512; }
            else {
                uint32_t i;
                for (i = 0; i < left; i++) tail[i] = data[i];
                for (; i < 512; i++) tail[i] = 0;
                rc = wr(lba, tail); left = 0;
            }
            if (rc) { free_chain(*first); *first = 0; return -1; }
        }
    }
    return 0;
}

/* разбить путь на каталог (dirbuf) и имя файла (name83 строго). 0 = ок */
static int split_path(const char *path, char *dirbuf, int max, uint8_t *nm)
{
    const char *slash = 0, *p;
    int n = 0;
    for (p = path; *p; p++) if (*p == '/') slash = p;
    if (slash) {
        for (p = path; p < slash; p++) { if (n >= max - 1) return -5; dirbuf[n++] = *p; }
        dirbuf[n] = 0;
        p = slash + 1;
    } else { dirbuf[0] = 0; p = path; }
    return name83_strict(p, nm) ? -5 : 0;
}

/* свободное место для записи каталога: lba/off. Расширяет каталог новым кластером, если надо. 0 = ок */
static int dir_alloc_entry(uint32_t dir, uint32_t *lba_out, uint32_t *off_out)
{
    static uint8_t zero[512];
    uint32_t c = dir, prev = dir;
    for (; c; c = next_clu(c)) {
        prev = c;
        for (uint32_t s = 0; s < spc; s++) {
            uint32_t lba = clu_lba(c) + s;
            if (rd(lba, buf)) return -1;
            for (uint32_t e = 0; e < 512; e += 32)
                if (buf[e] == 0 || buf[e] == 0xE5) { *lba_out = lba; *off_out = e; return 0; }
        }
    }
    /* каталог полон: новый кластер, обнулить, прицепить к цепочке */
    {
        int32_t n = alloc_one();
        uint32_t s;
        if (n <= 0) return n == 0 ? -4 : -1;
        for (s = 0; s < spc; s++) if (wr(clu_lba((uint32_t)n) + s, zero)) { fat_put((uint32_t)n, 0); return -1; }
        if (fat_put(prev, (uint32_t)n)) return -1;
        *lba_out = clu_lba((uint32_t)n); *off_out = 0;
        return 0;
    }
}

/* Создать или перезаписать файл. 0 = ок; -1 ввод-вывод, -2 не FAT32, -3 каталог не найден, -4 нет места,
 * -5 плохое имя/путь или это каталог, -6 битая цепочка */
int32_t siberian_fat_save(const char *path, const void *data, uint32_t len)
{
    char dirp[64];
    uint8_t nm[11];
    uint32_t dirc, sz, oclu = 0, osize = 0, elba = 0, eoff = 0, first = 0;
    int isdir, existing = 0, r;

    if (!mounted && siberian_fat_mount()) return -2;
    r = split_path(path, dirp, sizeof dirp, nm);
    if (r) return r;
    r = resolve(dirp, &dirc, &sz, &isdir);
    if (r) return r == -3 ? -3 : r;
    if (!isdir) return -5;

    r = find_ex(dirc, nm, &oclu, &osize, &isdir, &elba, &eoff);
    if (r == 0) { if (isdir) return -5; existing = 1; }
    else if (r != -3) return r;

    if (len) {
        r = write_chain((const uint8_t *)data, len, &first);
        if (r) { fat_flush(); return r; }
    }

    if (!existing) {
        r = dir_alloc_entry(dirc, &elba, &eoff);
        if (r) { free_chain(first); fat_flush(); return r; }
    }
    if (rd(elba, buf)) { free_chain(first); fat_flush(); return -1; }
    {
        uint8_t *d = buf + eoff;
        if (!existing) {
            uint32_t i;
            for (i = 0; i < 32; i++) d[i] = 0;
            for (i = 0; i < 11; i++) d[i] = nm[i];
            d[11] = 0x20;                                   /* архивный */
            wr16(d + 14, FAT_TIME); wr16(d + 16, FAT_DATE); wr16(d + 18, FAT_DATE);
        }
        wr16(d + 20, first >> 16); wr16(d + 26, first & 0xFFFF);
        wr16(d + 22, FAT_TIME); wr16(d + 24, FAT_DATE);
        wr32(d + 28, len);
    }
    if (wr(elba, buf)) { free_chain(first); fat_flush(); return -1; }
    if (existing && oclu >= 2) free_chain(oclu);            /* старое содержимое освобождаем в конце */
    if (fat_flush()) return -1;
    fsinfo_invalidate();
    return 0;
}

/* пометить запись удалённой (RMW сектора) */
static int mark_deleted(uint32_t lba, uint32_t off)
{
    static uint8_t sec[512];
    if (rd(lba, sec)) return -1;
    sec[off] = 0xE5;
    return wr(lba, sec);
}

/* Удалить файл (каталоги нельзя). 0 = ок, -3 не найден, -5 это каталог/плохой путь */
int siberian_fat_delete(const char *path)
{
    char dirp[64];
    uint8_t nm[11];
    uint32_t dirc, sz;
    int isdir, r;
    uint32_t llba[22], loff[22]; int ln = 0;

    if (!mounted && siberian_fat_mount()) return -2;
    r = split_path(path, dirp, sizeof dirp, nm);
    if (r) return r;
    r = resolve(dirp, &dirc, &sz, &isdir);
    if (r) return r;
    if (!isdir) return -5;

    for (uint32_t c = dirc; c; c = next_clu(c)) {
        for (uint32_t s = 0; s < spc; s++) {
            uint32_t lba = clu_lba(c) + s;
            if (rd(lba, buf)) return -1;
            for (uint32_t e = 0; e < 512; e += 32) {
                const uint8_t *d = buf + e;
                int same = 1, k;
                if (d[0] == 0) return -3;
                if (d[0] == 0xE5) { ln = 0; continue; }
                if (d[11] == 0x0F) {                          /* кусок длинного имени: запоминаем */
                    if (ln < 21) { llba[ln] = lba; loff[ln] = e; ln++; }
                    continue;
                }
                if (d[11] & 0x08) { ln = 0; continue; }
                for (k = 0; k < 11; k++) if (d[k] != nm[k]) { same = 0; break; }
                if (!same) { ln = 0; continue; }
                if (d[11] & 0x10) return -5;                  /* каталог */
                {
                    uint32_t fc = (rd16(d + 20) << 16) | rd16(d + 26);
                    int i;
                    if (fc >= 2) free_chain(fc);
                    if (fat_flush()) return -1;
                    if (rd(lba, buf)) return -1;               /* fat_* не трогают buf, но на всякий случай */
                    buf[e] = 0xE5;
                    if (wr(lba, buf)) return -1;
                    for (i = 0; i < ln; i++) if (mark_deleted(llba[i], loff[i])) return -1;
                    fsinfo_invalidate();
                    return 0;
                }
            }
        }
    }
    return -3;
}
