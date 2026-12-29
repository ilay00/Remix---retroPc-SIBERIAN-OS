/* HEX - просмотрщик файлов и hex-дамп для Siberian OS.
 *
 * Запуск:  HEX            список файлов текущей карты, Enter открывает файл
 *          HEX NAME.EXT   сразу открыть файл в hex-режиме
 *
 * Список:  стрелки вверх/вниз - выбор, PgUp/PgDn - страница, Enter - открыть файл или каталог,
 *          Backspace - в корень, ESC - выход
 * Просмотр: стрелки - курсор по байтам, PgUp/PgDn - страница, Home/End - начало/конец файла,
 *          G - перейти по hex-смещению, / - искать текст, N - искать дальше, ESC - назад
 *
 * Сборка двумя способами (исходник один и тот же):
 *   1) на D1 нашим компилятором:   CC HEX.C HEX.BIN
 *   2) на ПК через Makefile (gcc): добавить hex.bin в PROGS (рядом должен лежать твой sibc.h с типом api_t)
 *
 * Язык: только то, что точно умеет SibC. Массивы одномерные (двумерных нет: shadow[r * 40 + c]),
 * структур и макросов с аргументами нет, тип записи каталога читаем как массив слов.
 */
#include "sibc.h"          /* на D1 это встроенный в SibC заголовок, при сборке gcc - твой файл sibc.h рядом с исходниками */

#define BUFSZ  524288          /* максимум читаемого файла: 512 КБ */
#define MAXF   120             /* максимум записей в списке каталога */
#define SHW    40              /* ширина строки в теневом буфере */
#define SHR    32              /* строк в теневом буфере */
#define VSTEP  5               /* курсор вышел за край окна: сдвигаем сразу на столько строк (меньше перерисовок) */
#define BATCH  32              /* сколько накопившихся клавиш обрабатываем перед одной перерисовкой */

#define K_RIGHT 0x1C
#define K_LEFT  0x1D
#define K_UP    0x1E
#define K_DOWN  0x1F
#define K_DEL   0x7F
#define K_HOME  0x81
#define K_END   0x82
#define K_PGUP  0x83
#define K_PGDN  0x84

#define C_WHITE  1
#define C_RED    2
#define C_CYAN   3
#define C_GREEN  13
#define C_YELLOW 7
#define C_BLUE   14
#define C_GREY   15

api_t *A;
int cols, rows;

unsigned char buf[BUFSZ];      /* содержимое открытого файла */
int  n;                        /* сколько байт загружено */
int  total;                    /* размер по каталогу (для пометки "обрезано") */

char fname[MAXF * 13];         /* имена: запись i начинается с fname[i * 13] */
unsigned int fsize[MAXF];
char fdir[MAXF];
int  nf, sel, ltop;            /* список: число записей, выбранная, первая видимая */
char cwd[16];                  /* текущий каталог ("" = корень) */
char curname[16];              /* имя открытого файла */

char shadow[SHR * SHW];        /* что уже выведено на экран (одномерный массив: строка r - со смещения r * SHW) */
unsigned char shcol[SHR];
char msg[40];

/* ---------- мелкие помощники (libc нет, всё своё) ---------- */
int slen(const char *s) { int i = 0; while (s[i]) i++; return i; }

void scopy(char *d, const char *s) { int i = 0; while (s[i]) { d[i] = s[i]; i++; } d[i] = 0; }

int hexdig(int v) { v = v & 15; if (v < 10) return '0' + v; return 'A' + v - 10; }

void hexn(char *o, unsigned int v, int digits) {
    int i = digits - 1;
    while (i >= 0) { o[i] = (char)hexdig((int)(v & 15)); v = v >> 4; i--; }
}

int dec(char *o, unsigned int v) {                  /* число в строку, возвращает длину */
    char t[12];
    int k = 0, i = 0;
    if (v == 0) { o[0] = '0'; o[1] = 0; return 1; }
    while (v > 0 && k < 11) { t[k++] = (char)('0' + v % 10); v = v / 10; }
    while (k > 0) o[i++] = t[--k];
    o[i] = 0;
    return i;
}

int hexval(int c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

/* ---------- вывод строки экрана без лишней отправки на ESP32 ---------- */
void sh_reset(void) {
    int i;
    for (i = 0; i < SHR * SHW; i++) shadow[i] = 0;
    for (i = 0; i < SHR; i++) shcol[i] = 0;
}

/* вывести строку r целиком (дополнив пробелами до ширины экрана); одинаковую с прошлой не шлём */
void put_row(int r, int color, const char *s, int force) {
    char line[SHW + 2];
    int i = 0, same = 1;
    if (r < 0 || r >= SHR || r >= rows) return;
    while (s[i] && i < cols && i < SHW - 1) { line[i] = s[i]; i++; }
    while (i < cols && i < SHW - 1) { line[i] = ' '; i++; }
    line[i] = 0;
    for (i = 0; line[i] || shadow[r * SHW + i]; i++) if (line[i] != shadow[r * SHW + i]) { same = 0; break; }
    if (same && shcol[r] == (unsigned char)color && !force) return;
    A->con_print_at(0, r, color, line);
    for (i = 0; line[i]; i++) shadow[r * SHW + i] = line[i];
    shadow[r * SHW + i] = 0;
    shcol[r] = (unsigned char)color;
}

void screen_new(void) {
    A->con_open(0);
    A->con_clear();
    sh_reset();
}

/* ---------- каталог ---------- */
unsigned int de[8];            /* запись каталога: слова 0..3 имя, слово 4 размер, слово 5 (младший байт) признак каталога */

int read_dir(void) {
    int i = 0, k, r, ok = 0;
    char *nm;
    const char *path;
    nf = 0; sel = 0; ltop = 0;
    path = cwd[0] ? cwd : "/";
    if (!cwd[0]) {                                           /* корень: пробуем "/", при ошибке "" (какой путь понимает ядро) */
        r = A->fat_dir("/", 0, (void *)de);
        if (r < 0) path = "";
    }
    for (;;) {
        if (nf >= MAXF) break;
        r = A->fat_dir(path, i, (void *)de);
        if (r != 0) break;
        ok = 1;
        nm = (char *)de;
        for (k = 0; k < 12 && nm[k]; k++) fname[nf * 13 + k] = nm[k];
        fname[nf * 13 + k] = 0;
        fsize[nf] = de[4];
        fdir[nf] = (char)(de[5] & 255);
        nf++;
        i++;
    }
    return ok || nf > 0;
}

void mkpath(char *out, const char *name) {
    int i = 0, k = 0;
    if (cwd[0]) { while (cwd[k]) out[i++] = cwd[k++]; out[i++] = '/'; }
    k = 0;
    while (name[k]) out[i++] = name[k++];
    out[i] = 0;
}

void draw_list(void) {
    char line[48], num[12];
    int r, idx, vr, i, k, L;
    vr = rows - 3;
    put_row(0, C_CYAN, "HEX: FILES", 0);
    for (r = 0; r < vr; r++) {
        idx = ltop + r;
        if (idx >= nf) { put_row(1 + r, C_WHITE, "", 0); continue; }
        for (i = 0; i < 46; i++) line[i] = ' ';
        line[0] = (idx == sel) ? '>' : ' ';
        k = 0;
        while (fname[idx * 13 + k] && k < 13) { line[2 + k] = fname[idx * 13 + k]; k++; }
        if (fdir[idx]) {
            line[18] = '<'; line[19] = 'D'; line[20] = 'I'; line[21] = 'R'; line[22] = '>';
        } else {
            L = dec(num, fsize[idx]);
            for (i = 0; i < L; i++) line[17 + 8 - L + i] = num[i];
        }
        line[40] = 0;
        put_row(1 + r, (idx == sel) ? C_YELLOW : C_WHITE, line, 0);
    }
    for (i = 0; i < 46; i++) line[i] = 0;
    scopy(line, "DIR ");
    if (cwd[0]) scopy(line + 4, cwd); else scopy(line + 4, "/");
    put_row(rows - 2, C_GREY, line, 0);
    put_row(rows - 1, C_GREEN, "UP/DN SEL ENTER OPEN BKSP ROOT ESC", 0);
}

/* ---------- просмотр файла ---------- */
int bpr;                       /* байт в строке */
int vcur, vtop;                /* курсор и первая видимая строка (смещения в файле) */
int lastrow;                   /* строка экрана, где курсор был в прошлый раз (её надо перерисовать) */

int load_file(const char *name, unsigned int size) {
    char path[40];
    int r;
    mkpath(path, name);
    r = A->fat_load(path, (void *)buf, BUFSZ);
    scopy(curname, name);
    if (r < 0) { n = 0; total = 0; return r; }
    n = r;
    total = (int)size;
    return 0;
}

void build_row(char *line, int o) {
    int i, pos = 6, b;
    for (i = 0; i < 48; i++) line[i] = ' ';
    hexn(line, (unsigned int)o, 5);
    for (i = 0; i < bpr; i++) {
        if (o + i < n) {
            b = buf[o + i];
            line[pos] = (char)hexdig(b >> 4);
            line[pos + 1] = (char)hexdig(b);
        }
        pos += 3;
    }
    for (i = 0; i < bpr; i++) {
        if (o + i < n) {
            b = buf[o + i];
            line[6 + 3 * bpr + i] = (b >= 32 && b < 127) ? (char)b : '.';
        }
    }
    line[6 + 4 * bpr] = 0;
}

void draw_view(void) {
    char line[52], hdr[48], st[48], num[12], two[4], one[2];
    int vr, r, o, cr, bi, L, p, b;
    vr = rows - 3;
    /* заголовок */
    for (r = 0; r < 48; r++) hdr[r] = 0;
    scopy(hdr, "HEX ");
    scopy(hdr + 4, curname);
    p = 4 + slen(curname);
    hdr[p++] = ' ';
    L = dec(num, (unsigned int)total);
    for (r = 0; r < L; r++) hdr[p + r] = num[r];
    p += L;
    scopy(hdr + p, " B");
    p += 2;
    if (n > 0 && total > n) { scopy(hdr + p, " PART"); }
    put_row(0, C_CYAN, hdr, 0);
    /* данные */
    cr = -1;
    for (r = 0; r < vr; r++) {
        o = vtop + r * bpr;
        if (o >= n && n > 0) { put_row(1 + r, C_WHITE, "", 0); continue; }
        if (n == 0) { put_row(1 + r, C_WHITE, r == 0 ? "(EMPTY OR NOT LOADED)" : "", 0); continue; }
        build_row(line, o);
        if (vcur >= o && vcur < o + bpr) cr = r;
        put_row(1 + r, C_WHITE, line, (r == cr || r == lastrow));
        if (r == cr) {                                   /* курсор: байт подсвечен жёлтым в hex и в тексте */
            bi = vcur - o;
            two[0] = line[6 + 3 * bi]; two[1] = line[6 + 3 * bi + 1]; two[2] = 0;
            one[0] = line[6 + 3 * bpr + bi]; one[1] = 0;
            A->con_print_at(6 + 3 * bi, 1 + r, C_YELLOW, two);
            A->con_print_at(6 + 3 * bpr + bi, 1 + r, C_YELLOW, one);
        }
    }
    lastrow = cr;
    /* строка сведений о байте под курсором или сообщение */
    for (r = 0; r < 48; r++) st[r] = 0;
    if (msg[0]) {
        scopy(st, msg);
    } else if (n > 0) {
        b = buf[vcur];
        scopy(st, "OFS ");
        hexn(st + 4, (unsigned int)vcur, 5);
        scopy(st + 9, " HEX ");
        hexn(st + 14, (unsigned int)b, 2);
        scopy(st + 16, " DEC ");
        L = dec(num, (unsigned int)b);
        for (r = 0; r < L; r++) st[21 + r] = num[r];
        p = 21 + L;
        scopy(st + p, " BIN ");
        p += 5;
        for (r = 0; r < 8; r++) st[p + r] = ((b >> (7 - r)) & 1) ? '1' : '0';
        st[p + 8] = 0;
    }
    put_row(rows - 2, C_GREY, st, 0);
    put_row(rows - 1, C_GREEN, "ARROWS PG HOME END G GOTO / FIND ESC", 0);
}

void view_fix(void) {
    int vr = rows - 3;
    if (n > 0) {
        if (vcur < 0) vcur = 0;
        if (vcur >= n) vcur = n - 1;
    } else vcur = 0;
    if (vcur < vtop) vtop = vcur - vcur % bpr - (VSTEP - 1) * bpr;                 /* вверх: показываем запас строк над курсором */
    if (vcur >= vtop + vr * bpr) vtop = vcur - vcur % bpr - (vr - VSTEP) * bpr;    /* вниз: запас строк под курсором */
    if (vtop < 0) vtop = 0;
}

/* строка запроса внизу экрана; возвращает длину или -1 при ESC */
int prompt(const char *label, char *out, int max) {
    char line[48];
    int len = 0, k, i, L;
    for (;;) {
        for (i = 0; i < 48; i++) line[i] = 0;
        scopy(line, label);
        L = slen(label);
        for (i = 0; i < len; i++) line[L + i] = out[i];
        line[L + len] = '_';
        put_row(rows - 1, C_YELLOW, line, 0);
        do { k = A->getkey(); } while (k < 0);
        if (k == 0x1B) return -1;
        if (k == '\r' || k == '\n') { out[len] = 0; return len; }
        if ((k == 0x7F || k == 8) && len > 0) len--;
        else if (k >= 32 && k < 127 && len < max - 1) out[len++] = (char)k;
    }
}

int find_text(const char *pat, int from) {
    int pl = slen(pat), i, j, ok;
    if (pl == 0 || n == 0) return -1;
    for (i = from; i + pl <= n; i++) {
        ok = 1;
        for (j = 0; j < pl; j++) if (buf[i + j] != (unsigned char)pat[j]) { ok = 0; break; }
        if (ok) return i;
    }
    return -1;
}

char lastpat[20];

/* одна клавиша просмотра; возвращает 1, если надо выйти */
int view_key(int k) {
    char in[20];
    int vr, r, v, i, ok, f;
    vr = rows - 3;
    if (k == 0x1B) return 1;
    else if (k == K_RIGHT) vcur++;
    else if (k == K_LEFT) vcur--;
    else if (k == K_DOWN) vcur += bpr;
    else if (k == K_UP) vcur -= bpr;
    else if (k == K_PGDN) vcur += vr * bpr;
    else if (k == K_PGUP) vcur -= vr * bpr;
    else if (k == K_HOME) vcur = 0;
    else if (k == K_END) vcur = n - 1;
    else if (k == 'g' || k == 'G') {
        r = prompt("GOTO HEX: ", in, 9);
        if (r > 0) {
            v = 0; ok = 1;
            for (i = 0; i < r; i++) { f = hexval(in[i]); if (f < 0) { ok = 0; break; } v = v * 16 + f; }
            if (ok) vcur = v; else scopy(msg, "BAD HEX NUMBER");
        }
        lastrow = -1;
    } else if (k == '/') {
        r = prompt("FIND: ", lastpat, 18);
        if (r > 0) {
            v = find_text(lastpat, vcur + 1);
            if (v < 0) v = find_text(lastpat, 0);
            if (v >= 0) { vcur = v; scopy(msg, "FOUND"); } else scopy(msg, "NOT FOUND");
        }
        lastrow = -1;
    } else if (k == 'n' || k == 'N') {
        if (lastpat[0]) {
            v = find_text(lastpat, vcur + 1);
            if (v < 0) v = find_text(lastpat, 0);
            if (v >= 0) { vcur = v; scopy(msg, "FOUND"); } else scopy(msg, "NOT FOUND");
        }
    }
    return 0;
}

void view_file(void) {
    int k, cnt;
    bpr = (cols - 6) / 4;
    if (bpr < 4) bpr = 4;
    if (bpr > 16) bpr = 16;
    vcur = 0; vtop = 0; lastrow = -1; msg[0] = 0;
    screen_new();
    for (;;) {
        view_fix();
        draw_view();
        msg[0] = 0;
        do { k = A->getkey(); } while (k < 0);
        cnt = 0;
        for (;;) {                                           /* удержание клавиши: применяем накопившиеся нажатия, рисуем один раз */
            if (view_key(k)) return;
            cnt++;
            if (cnt >= BATCH) break;
            k = A->getkey();
            if (k < 0) break;
        }
    }
}

/* ---------- главная программа ---------- */
int app_main(api_t *api, const char *args) {
    int k, i, vr, startfile = 0;
    char name[16];
    A = api;
    cols = A->con_cols();
    rows = A->con_rows();
    if (cols > SHW - 1) cols = SHW - 1;
    if (rows > SHR) rows = SHR;
    cwd[0] = 0; lastpat[0] = 0; msg[0] = 0;

    if (args && args[0]) {                                   /* HEX NAME.EXT: сразу в просмотр */
        for (i = 0; args[i] && args[i] != ' ' && i < 14; i++) name[i] = args[i];
        name[i] = 0;
        startfile = 1;
        if (load_file(name, 0) == 0) { view_file(); }
        else { A->con_open(0); A->con_clear(); A->con_puts("HEX: CANNOT READ FILE\n"); }
        return 1;
    }

    read_dir();
    vr = rows - 3;
    screen_new();
    for (;;) {
        if (sel < ltop) ltop = sel;
        if (sel >= ltop + vr) ltop = sel - vr + 1;
        draw_list();
        do { k = A->getkey(); } while (k < 0);
        if (k == 0x1B) {
            if (cwd[0]) { cwd[0] = 0; read_dir(); screen_new(); continue; }   /* из подкаталога: на уровень вверх, из корня: выход */
            break;
        }
        else if (k == K_DOWN) { if (sel + 1 < nf) sel++; }
        else if (k == K_UP) { if (sel > 0) sel--; }
        else if (k == K_PGDN) { sel += vr; if (sel >= nf) sel = nf - 1; if (sel < 0) sel = 0; }
        else if (k == K_PGUP) { sel -= vr; if (sel < 0) sel = 0; }
        else if (k == K_HOME) sel = 0;
        else if (k == K_END) { sel = nf - 1; if (sel < 0) sel = 0; }
        else if (k == '\r' || k == '\n') {
            if (nf == 0) continue;
            if (fdir[sel]) {
                scopy(cwd, fname + sel * 13);
                read_dir();
                screen_new();
            } else {
                scopy(name, fname + sel * 13);
                if (load_file(name, fsize[sel]) == 0) view_file();
                else {
                    screen_new();
                    put_row(2, C_RED, "CANNOT READ FILE. ANY KEY", 0);
                    do { k = A->getkey(); } while (k < 0);
                }
                screen_new();
            }
        } else if (k == K_DEL || k == 8) {
            if (cwd[0]) { cwd[0] = 0; read_dir(); screen_new(); }
        }
    }
    (void)startfile;
    return 1;                                                /* оболочка перерисует экран */
}
