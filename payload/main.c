/* Siberian OS: оболочка в стиле C64 (первая программа в DRAM). */
#include <stdint.h>
#include "siberian_api.h"
#include "games.h"
#include "files.h"

static const siberian_api_t *A;

#define LINE_MAX 76
static char    line[LINE_MAX + 1];
static int     len;

static void puts_(const char *s) { A->con_puts(s); }

static void put_uint(uint32_t v) {
    char t[11]; int n = 0;
    do { t[n++] = (char)('0' + v % 10); v /= 10; } while (v);
    char o[12]; int k = 0;
    while (n) o[k++] = t[--n];
    o[k] = 0;
    puts_(o);
}

static int starts(const char *s, const char *kw) {      /* s начинается с kw (kw в верхнем регистре) */
    for (; *kw; kw++, s++) {
        char c = *s; if (c >= 'a' && c <= 'z') c -= 32;
        if (c != *kw) return 0;
    }
    return *s == 0 || *s == ' ';
}

static const char *args(const char *s) {                /* текст после первого слова */
    while (*s && *s != ' ') s++;
    while (*s == ' ') s++;
    return s;
}

/* палитра консоли (как PAL[] в скетче ESP32) — для подбора ближайшего цвета по RGB */
static const uint8_t PALRGB[16][3] = {
    {0,0,0},{255,255,255},{136,0,0},{170,255,238},{204,68,204},{0,204,85},{0,0,170},{238,238,119},
    {221,136,85},{102,68,0},{255,119,119},{51,51,51},{119,119,119},{170,255,102},{0,136,255},{187,187,187}
};

static int hexv(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

/* COLOR N (0..15) | COLOR RRGGBB (hex, подбирается ближайший из 16) | COLOR или COLOR LIST (список) */
static void do_color(const char *a) {
    int l = 0;
    while (*a == '=' || *a == ' ') a++;                  /* "COLOR = LIST" и "COLOR LIST" тоже: пропускаем '=' и пробелы */
    while (a[l] && a[l] != ' ') l++;
    if (l == 4 && starts(a, "LIST")) l = 0;              /* слово LIST = список, как без аргумента */
    if (l == 0) {
        puts_("COLOR 0-15 OR RRGGBB(HEX)\n 0 BLK  1 WHT  2 RED  3 CYN\n 4 PUR  5 GRN  6 BLU  7 YEL\n"
              " 8 ORG  9 BRN 10 PNK 11 DGR\n12 GRY 13 LGR 14 LBL 15 LGY\n");
        return;
    }
    int n = -1;
    if (l == 6) {
        int v[6], ok = 1;
        for (int i = 0; i < 6; i++) { v[i] = hexv(a[i]); if (v[i] < 0) ok = 0; }
        if (ok) {
            int r = v[0] * 16 + v[1], g = v[2] * 16 + v[3], b = v[4] * 16 + v[5];
            long best = 1L << 30;
            for (int i = 0; i < 16; i++) {
                int dr = r - PALRGB[i][0], dg = g - PALRGB[i][1], db = b - PALRGB[i][2];
                long d = (long)dr * dr + (long)dg * dg + (long)db * db;
                if (d < best) { best = d; n = i; }
            }
        }
    } else if (l <= 2) {
        n = 0;
        for (int i = 0; i < l; i++) { if (a[i] < '0' || a[i] > '9') { n = -1; break; } n = n * 10 + (a[i] - '0'); }
        if (n > 15) n = -1;
    }
    if (n >= 0) A->con_color(n); else puts_("?ILLEGAL QUANTITY  ERROR\n");
}

static void banner(void) {              /* шапка оболочки */
    A->con_color(14);
    puts_("\n    **** SIBERIAN OS V0.3 ****\n\n");
    puts_(" 512 MB RAM SYSTEM  HELP:F1  INFO:F2\n");
}

static void after_game(void) {          /* вернуть консоль после игры: чистый экран с шапкой, READY напечатает оболочка */
    A->con_open(0);
    banner();
    puts_("\n");
}

#define SCRATCH_BASE 0x41000000u        /* программа может оставить здесь команды для оболочки (см. service_requests) */

/* Код возврата программы: 0 ок, 1 ок + перерисовать шапку, 2 выполнить команды из SCRATCH, 3 ошибка (не продолжать цепочку) */
static int status_of(int r) { return r == 2 ? 2 : (r == 3 ? 3 : 0); }

static void show_info(void) {
    A->con_color(7);
    puts_("SIBERIAN OS V0.3  API V"); put_uint(A->version); puts_("\n");
    A->con_color(14);
    puts_("CPU : ALLWINNER D1 RISC-V (C906)\n");
    puts_("RAM : 512 MB\n");
    puts_("VIDEO: ESP32SUP 8-BIT (FABGL, CVBS)\n");
    puts_("SCREEN "); put_uint((uint32_t)A->con_cols()); puts_("X"); put_uint((uint32_t)A->con_rows()); puts_("\n");
    puts_("LANGUAGE: C (FOR NOW)\n");
    puts_("PC DEV: APPS CAN BE WRITTEN ON PC\n");
    puts_("COMPILER: RISCV64-UNKNOWN-ELF-GCC\n");
    puts_("SEND FILES: SIBSEND.PY (USB CABLE)\n");
    puts_("AUTHORS: 3V CLAUDE, LAIC(DMKS),\n         GOOGLE AI\n");
    puts_("NOT COMMERCIAL. FREE TO SHARE.\n");
}

static int run_command(const char *p) {
    int st = 0;
    while (*p == ' ') p++;
    if (!*p) return 0;

    if (starts(p, "HELP")) {
        puts_("COMMANDS:\n HELP  CLS  VER  EDIT NAME  ECHO TEXT\n DIR [PATH]  TYPE NAME  FILE NAME\n WRITE NAME TEXT  DEL NAME\n COPY FROM TO  SDTEST\n RUN NAME [ARGS]  (OR JUST NAME)\n COLOR N OR RRGGBB  (COLOR LIST)\nGAMES  SOUP1 SOUP2 SOUP3 SOUP4\n F1 HELP  F2 INFO  F5 BG  F6 FONT\n F7 MODE  (IN EDIT: F2 SAVE F3 RUN)\n");
    } else if (starts(p, "CLS")) {
        A->con_clear();
    } else if (starts(p, "VER")) {
        puts_("SIBERIAN OS V0.3\n");
    } else if (starts(p, "INFO")) {                      /* скрытый псевдоним: основной способ - клавиша F2 */
        show_info();
    } else if (starts(p, "COLOR")) {
        do_color(args(p));
    } else if (starts(p, "SOUP1")) {
        game_soup1(A); after_game();
    } else if (starts(p, "SOUP2")) {
        game_soup2(A); after_game();
    } else if (starts(p, "SOUP3")) {
        game_soup3(A); after_game();
    } else if (starts(p, "SOUP4")) {
        game_soup4(A); after_game();
    } else if (starts(p, "DIR")) {
        cmd_dir(A, args(p));
    } else if (starts(p, "TYPE")) {
        cmd_type(A, args(p));
    } else if (starts(p, "WRITE")) {
        cmd_write(A, args(p));
    } else if (starts(p, "DEL")) {
        cmd_del(A, args(p));
    } else if (starts(p, "COPY")) {
        cmd_copy(A, args(p));
    } else if (starts(p, "SDTEST")) {
        cmd_sdtest(A);
    } else if (starts(p, "RUN")) {
        int r = cmd_run(A, args(p), 0);
        if (r == 1) after_game();
        st = r < 0 ? 3 : status_of(r);
    } else if (starts(p, "GAMES")) {
        puts_("SOUP1  COOK IT   (CHOOSE 1,2,3)\nSOUP2  CATCH IT  (ARROWS/WASD)\nSOUP3  STIR IT   (SNAKE, ARROWS)\nSOUP4  SERVE IT  (GOOGLE AI GAME)\nESC = EXIT GAME\n");
    } else if (starts(p, "ECHO")) {
        puts_(args(p)); puts_("\n");
    } else if (starts(p, "FILE")) {
        static uint8_t buf[512];
        int32_t n = A->fat_load(args(p), buf, sizeof buf);
        if (n == -4) puts_("?FILE TOO BIG  ERROR\n");
        else if (n < 0) puts_("?FILE NOT FOUND  ERROR\n");
        else { put_uint((uint32_t)n); puts_(" BYTES\n"); }
    } else {
        int r = cmd_run(A, p, 1);                       /* неизвестная команда: может, это программа NAME.BIN */
        if (r == 1) after_game();
        else if (r < 0) puts_("?SYNTAX  ERROR\n");
        st = r < 0 ? 3 : status_of(r);
    }
    return st;
}

/* Программа вернула 2 (редактор по F3): в SCRATCH лежат две строки - команды (через "&&": следующая выполняется,
 * только если предыдущая не вернула 3) и команда возврата. После команд ждём клавишу (ESC - остаться в оболочке) и выполняем вторую. */
static void service_requests(int st) {
    while (st == 2) {
        char c1[96], c2[96];
        const char *s = (const char *)(uintptr_t)SCRATCH_BASE;
        int i = 0, k = 0;
        while (*s && i < 95) c1[i++] = *s++;
        c1[i] = 0;
        while (*s) s++;
        s++;
        while (*s && k < 95) c2[k++] = *s++;
        c2[k] = 0;
        /* цепочка */
        {
            char seg[96];
            const char *q = c1;
            st = 0;
            for (;;) {
                int n = 0;
                while (*q && !(q[0] == '&' && q[1] == '&') && n < 95) seg[n++] = *q++;
                seg[n] = 0;
                if (n) { st = run_command(seg); if (st == 3) break; if (st == 2) st = 0; }
                if (!*q) break;
                q += 2;
            }
        }


if (!c2[0]) break;
puts_("\nPRESS ANY KEY\n");
{
    int key;
    do { key = A->getkey(); } while (key < 0);
    (void)key;                                   /* любая клавиша, включая ESC, возвращает в редактор */
}
st = run_command(c2);                           /* обычно EDIT: вернёт 1 или снова 2 */ /* обычно EDIT: вернёт 1 или снова 2 */
    }
}

static void shell_key(int k) {
    if (k == '\r' || k == '\n') {
        A->con_putc('\n');
        line[len] = 0;
        service_requests(run_command(line));
        puts_("READY.\n");
        len = 0;
    } else if (k == SIB_KEY_F1) {                       /* F1 = HELP */
        while (len > 0) { len--; A->con_putc('\b'); }
        puts_("HELP\n");
        line[0] = 'H'; line[1] = 'E'; line[2] = 'L'; line[3] = 'P'; line[4] = 0;
        run_command(line);
        puts_("READY.\n");
        len = 0;
    } else if (k == SIB_KEY_F2) {                       /* F2 = INFO */
        while (len > 0) { len--; A->con_putc('\b'); }
        puts_("INFO\n");
        show_info();
        puts_("READY.\n");
        len = 0;
    } else if (k == 0x08 || k == 0x7F) {
        if (len > 0) { len--; A->con_putc('\b'); }
    } else if (k >= 0x20 && k < 0x7F) {
        if (len < LINE_MAX) { line[len++] = (char)k; A->con_putc((char)k); }
    }
}

static void shell_init(void) {
    len = 0;
    A->clear();                 /* убрать экран загрузки */
    A->con_open(0);             /* консоль на весь экран */
    A->con_color(14);
    banner();
    puts_("\nREADY.\n");
}

#ifndef SHELL_HOST_TEST
void payload_main(const siberian_api_t *api) {
    A = api;
    shell_init();
    for (;;) {
        int k = A->getkey();
        if (k >= 0) shell_key(k);
    }
}
#endif
