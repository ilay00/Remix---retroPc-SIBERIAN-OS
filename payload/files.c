/* Siberian OS: файловые команды оболочки (DIR, TYPE, RUN, WRITE, DEL, COPY, SDTEST). */
#include <stdint.h>
#include <stddef.h>
#include "siberian_api.h"
#include "files.h"

#define APP_BASE     0x40100000u      /* сюда грузятся программы для RUN */
#define APP_MAX      0x00600000u      /* до 6 МБ (0x40100000 .. 0x40700000) */
#define SCRATCH_BASE 0x41000000u      /* временная область (TYPE и др.), 16 МБ */
#define TYPE_MAX     0x10000u         /* TYPE показывает не больше 64 КБ */
#define COPY_MAX     0x01000000u      /* COPY: файлы до 16 МБ (размер буфера SCRATCH) */
#define APP_MAGIC    0x30424953u      /* "SIB0" */

static void puts_(const siberian_api_t *A, const char *s) { A->con_puts(s); }

static void put_uint(const siberian_api_t *A, uint32_t v)
{
    char t[11]; int n = 0, k = 0; char o[12];
    do { t[n++] = (char)('0' + v % 10); v /= 10; } while (v);
    while (n) o[k++] = t[--n];
    o[k] = 0;
    puts_(A, o);
}

static void put_int(const siberian_api_t *A, int v)
{
    if (v < 0) { puts_(A, "-"); v = -v; }
    put_uint(A, (uint32_t)v);
}

/* текст ошибки по коду файловых функций */
static void ferr(const siberian_api_t *A, int e)
{
    switch (e) {
    case -1: puts_(A, "?DEVICE  ERROR\n"); break;
    case -2: puts_(A, "?NOT FAT32  ERROR\n"); break;
    case -3: puts_(A, "?FILE NOT FOUND  ERROR\n"); break;
    case -4: puts_(A, "?FILE TOO BIG  ERROR\n"); break;
    case -5: puts_(A, "?BAD PATH  ERROR\n"); break;
    case -6: puts_(A, "?BAD CHAIN  ERROR\n"); break;
    case -7: puts_(A, "?WRITE NOT AVAILABLE  ERROR\n"); break;
    default: puts_(A, "?I/O ERROR "); put_int(A, e); puts_(A, "\n"); break;
    }
}

/* постраничный вывод: после заполнения экрана ждём клавишу (ESC = прервать). 1 = продолжать */
static int more(const siberian_api_t *A, int *lines)
{
    if (++*lines < A->con_rows() - 3) return 1;
    *lines = 0;
    puts_(A, "-MORE- SPACE=NEXT ESC=STOP");
    int k;
    do { k = A->getkey(); } while (k < 0);
    puts_(A, "\r                          \r");
    return k != 0x1B;
}

void cmd_dir(const siberian_api_t *A, const char *path)
{
    siberian_dirent_t e;
    int i, r, lines = 0, files = 0, dirs = 0;
    uint32_t total = 0;
    if (A->version < 4) { puts_(A, "?NEED API V4\n"); return; }
    for (i = 0;; i++) {
        r = A->fat_dir(path, i, &e);
        if (r == 1) break;
        if (r < 0) { ferr(A, r); return; }
        {
            int n = 0;
            while (e.name[n]) n++;
            puts_(A, e.name);
            for (; n < 13; n++) puts_(A, " ");
            if (e.isdir) { puts_(A, "<DIR>\n"); dirs++; }
            else {
                char b[12]; int k = 0, z; uint32_t v = e.size;
                char t[11]; int m = 0;
                do { t[m++] = (char)('0' + v % 10); v /= 10; } while (v);
                for (z = m; z < 9; z++) b[k++] = ' ';
                while (m) b[k++] = t[--m];
                b[k] = 0;
                puts_(A, b); puts_(A, "\n");
                files++; total += e.size;
            }
        }
        if (!more(A, &lines)) return;
    }
    put_uint(A, (uint32_t)files); puts_(A, " FILES  ");
    put_uint(A, (uint32_t)dirs);  puts_(A, " DIRS  ");
    put_uint(A, total);           puts_(A, " BYTES\n");
}

void cmd_type(const siberian_api_t *A, const char *name)
{
    uint8_t *buf = (uint8_t *)(uintptr_t)SCRATCH_BASE;
    int32_t n, i;
    int lines = 0;
    if (!*name) { puts_(A, "?MISSING FILE NAME  ERROR\n"); return; }
    n = A->fat_load(name, buf, TYPE_MAX);
    if (n == -4) { puts_(A, "?FILE TOO BIG FOR TYPE (MAX 64K)\n"); return; }
    if (n < 0) { ferr(A, n); return; }
    for (i = 0; i < n; i++) {
        uint8_t c = buf[i];
        if (c == '\n') {
            A->con_putc('\n');
            if (!more(A, &lines)) return;
        } else if (c == '\r') {
            /* пропускаем */
        } else if (c == '\t') {
            A->con_putc(' ');
        } else if (c >= 0x20 && c < 0x7F) {
            A->con_putc((char)c);
        } else {
            A->con_putc('.');
        }
    }
    A->con_putc('\n');
}

/* собрать имя файла: берём слово из line, если в нём нет точки - добавляем ".BIN" */
static int build_name(const char *line, char *out, int max, const char **args)
{
    int i = 0, dot = 0;
    while (*line == ' ') line++;
    while (*line && *line != ' ') {
        if (i >= max - 5) return -1;
        if (*line == '.') dot = 1;
        out[i++] = *line++;
    }
    if (!dot) { out[i++] = '.'; out[i++] = 'B'; out[i++] = 'I'; out[i++] = 'N'; }
    out[i] = 0;
    while (*line == ' ') line++;
    *args = line;
    return i;
}

int cmd_run(const siberian_api_t *A, const char *line, int quiet)
{
    char name[40];
    const char *args;
    int32_t n;
    uint32_t img, i;
    int ret;

    if (A->version < 4) { if (!quiet) puts_(A, "?NEED API V4\n"); return -1; }
    if (build_name(line, name, sizeof name, &args) <= 0) {
        if (!quiet) puts_(A, "?BAD NAME  ERROR\n");
        return -1;
    }
    n = A->fat_load(name, (void *)(uintptr_t)APP_BASE, APP_MAX);
    if (n == -3 && quiet) return -1;                    /* неизвестная команда и такого файла нет */
    if (n < 0) { ferr(A, n); return -1; }
    if (n < 16 || *(volatile uint32_t *)((uintptr_t)APP_BASE + 4) != APP_MAGIC) {
        puts_(A, "?NOT A PROGRAM  ERROR\n");
        return -1;
    }
    img = *(volatile uint32_t *)((uintptr_t)APP_BASE + 8);         /* размер образа с .bss */
    if (img > (uint32_t)n && img <= APP_MAX)
        for (i = (uint32_t)n; i < img; i++) *(volatile uint8_t *)((uintptr_t)APP_BASE + i) = 0;

    /* код записан процессором: сбросить I-кэш (T-Head icache.iall + fence.i) */
    __asm__ volatile(".long 0x0100000b" ::: "memory");
    __asm__ volatile("fence rw, rw\n fence.i" ::: "memory");

    ret = ((int (*)(const siberian_api_t *, const char *))(uintptr_t)APP_BASE)(A, args);
    if (A->version >= 8) A->link_reset();                  /* программа могла уйти с быстрым линком (v8) и не закрыть режим тайлов */
    return (ret >= 1 && ret <= 3) ? ret : 0;               /* 1 перерисовать, 2 команды в SCRATCH, 3 ошибка */
}

/* ---- запись на карту (API v4+: fat_save/fat_delete; SDTEST - API v5) ---- */

static int has_dot(const char *s) { for (; *s && *s != ' '; s++) if (*s == '.') return 1; return 0; }

/* взять слово из line в out (до пробела), вернуть указатель на остаток после пробелов; 0 если слово пустое/слишком длинное */
static const char *word(const char *line, char *out, int max)
{
    int i = 0;
    while (*line == ' ') line++;
    while (*line && *line != ' ') { if (i >= max - 1) return 0; out[i++] = *line++; }
    out[i] = 0;
    while (*line == ' ') line++;
    return i ? line : 0;
}

/* WRITE имя текст  -> файл с этим текстом и переводом строки; без точки в имени добавляется ".TXT" */
void cmd_write(const siberian_api_t *A, const char *line)
{
    char name[40];
    uint8_t *buf = (uint8_t *)(uintptr_t)SCRATCH_BASE;
    const char *text;
    uint32_t n = 0;
    int32_t r;
    if (A->version < 4) { puts_(A, "?NEED API V4\n"); return; }
    text = word(line, name, sizeof name - 4);
    if (!text) { puts_(A, "?MISSING FILE NAME  ERROR\n"); return; }
    if (!has_dot(name)) { int i = 0; while (name[i]) i++; name[i++] = '.'; name[i++] = 'T'; name[i++] = 'X'; name[i++] = 'T'; name[i] = 0; }
    while (*text && n < 200) buf[n++] = (uint8_t)*text++;
    buf[n++] = '\n';
    r = A->fat_save(name, buf, n);
    if (r < 0) { ferr(A, (int)r); return; }
    puts_(A, "SAVED "); puts_(A, name); puts_(A, "  "); put_uint(A, n); puts_(A, " BYTES\n");
}

/* DEL имя */
void cmd_del(const siberian_api_t *A, const char *line)
{
    char name[40];
    int r, i;
    if (A->version < 4) { puts_(A, "?NEED API V4\n"); return; }
    if (!word(line, name, sizeof name) && !name[0]) { puts_(A, "?MISSING FILE NAME  ERROR\n"); return; }
    for (i = 0; name[i]; i++) if (name[i] == '*' || name[i] == '?') { puts_(A, "?NO WILDCARDS  ERROR\n"); return; }
    r = A->fat_delete(name);
    if (r < 0) { ferr(A, r); return; }
    puts_(A, "DELETED "); puts_(A, name); puts_(A, "\n");
}

/* COPY из в  (файлы целиком, до 16 МБ; существующий файл-приёмник перезаписывается) */
void cmd_copy(const siberian_api_t *A, const char *line)
{
    char src[40], dst[40];
    uint8_t *buf = (uint8_t *)(uintptr_t)SCRATCH_BASE;
    const char *rest;
    int32_t n, r;
    if (A->version < 4) { puts_(A, "?NEED API V4\n"); return; }
    rest = word(line, src, sizeof src);
    if (!rest || !word(rest, dst, sizeof dst)) { puts_(A, "?USAGE: COPY FROM TO\n"); return; }
    n = A->fat_load(src, buf, COPY_MAX);
    if (n < 0) { ferr(A, n); return; }
    r = A->fat_save(dst, buf, (uint32_t)n);
    if (r < 0) { ferr(A, (int)r); return; }
    put_uint(A, (uint32_t)n); puts_(A, " BYTES COPIED\n");
}

/* SDTEST: запись и чтение секторов в служебной области (сектор 1000, вне файловой системы). */
void cmd_sdtest(const siberian_api_t *A)
{
    int r;
    if (A->version < 5) { puts_(A, "?NEED API V5\n"); return; }
    puts_(A, "SD WRITE TEST (SECTOR 1000)...\n");
    r = A->sd_selftest();
    if (r == 0) puts_(A, "OK\n");
    else { puts_(A, "FAILED, CODE "); put_int(A, r); puts_(A, "\n"); }
}
