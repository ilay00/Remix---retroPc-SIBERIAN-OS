/* Siberian OS: текстовый редактор EDIT.
 *   EDIT [ИМЯ] [СТРОКА]        например:  EDIT HELLO.C   или   EDIT HELLO.C 57
 *
 * Клавиши (F5..F7 заняты ESP32: фон, шрифт, видеорежим):
 *   F1 справка   F2 сохранить   F3 сохранить + собрать + запустить (.C)   F4 перейти к строке N / найти /ТЕКСТ
 *   ESC выход (спросит про сохранение)   стрелки, HOME, END, PGUP, PGDN, TAB, BACKSPACE, DEL, ENTER (с отступом)
 *   CTRL-K вырезать строку, CTRL-U вставить строку
 *
 * Экран: строка 0 - инверсная строка состояния (цвет 15 = инверсия в скетче ESP32), остальное - текст.
 * Прокрутка вниз идёт через прокрутку консоли ядра (быстро, без перерисовки всего экрана).
 * Файл: до 256 КБ, при загрузке CR отбрасывается, TAB заменяется пробелами. Не-ASCII байты показываются как '?', но сохраняются.
 * Для F3 нужен компилятор CC.BIN (CC ИМЯ.C -> ИМЯ.BIN, код возврата 3 = ошибка компиляции). Редактор записывает команду в SCRATCH
 * и возвращает 2: оболочка выполняет "CC ИМЯ.C&&ИМЯ", ждёт клавишу и снова открывает редактор на той же строке.
 */
#include <stdint.h>
#include "siberian_api.h"

#ifndef EDIT_HOST
#define SCRATCH ((uint8_t *)(uintptr_t)0x41000000u)
#else
extern uint8_t edit_scratch[];
#define SCRATCH edit_scratch
#endif

#define BUFSZ   (256 * 1024)
#define MAXC    80
#define MAXR    60
#define TABW    4
#define HLMAX   400                  /* подсветка только первых 400 знаков строки */

#define C_TEXT 14
#define C_KEY  13
#define C_COM  12
#define C_STR  7
#define C_PRE  8
#define C_REV  15

#define K_ESC   0x1B
#define K_HOME  0x81
#define K_END   0x82
#define K_PGUP  0x83
#define K_PGDN  0x84
#define K_DEL   0x7F

static const siberian_api_t *A;

static char     buf[BUFSZ + 2];
static int      len, cur, top, hs, want;
static int      modified, hl_on;
/* --- скорость прокрутки (подбирается под ESP32) --- */
#define HSTEP        5    /* при выходе курсора за край окна по горизонтали сдвигаем сразу на столько столбцов */
#define VSTEP_UP     5    /* при выходе вверх показываем сразу столько строк над курсором (одна перерисовка на 8 нажатий) */
#define SCROLL_MAX   6     /* до скольких строк вниз листаем быстрым ядерным scroll, иначе перерисовываем окно */
#define MAX_BATCH    64    /* сколько накопившихся клавиш обрабатываем перед одной перерисовкой */
#define IDLE_HL_MS   120   /* через сколько мс без клавиш возвращаем подсветку после быстрой прокрутки */
static int      fast_mode, hl_pending;
static char     fname[40];
static char     clip[260];
static int      cliplen;
static char     lastq[40];
static int      cols, rows, trows;
static int      cursor_vis, cursor_on_screen = 0, csx, csy;
static int      ccy;                                   /* где консоль ядра держит курсор (для прокрутки) */
static char     sh_ch[MAXR][MAXC];                     /* что сейчас на экране в строках текста */
static uint8_t  sh_cl[MAXR][MAXC];
static char     sh_stat[MAXC + 2];
static uint8_t  hlc[HLMAX + 2];
static char     msgbuf[48];
static uint32_t msg_until;

/* ---------- мелочи ---------- */
static int slen(const char *s) { int n = 0; while (s[n]) n++; return n; }
static void scopy(char *d, const char *s, int max) { int i = 0; while (s[i] && i < max - 1) { d[i] = s[i]; i++; } d[i] = 0; }
static char upc(char c) { return (c >= 'a' && c <= 'z') ? (char)(c - 32) : c; }

static int put_num(char *d, int v) {
    char t[12]; int n = 0, i = 0;
    if (v < 0) v = 0;
    do { t[n++] = (char)('0' + v % 10); v /= 10; } while (v);
    while (n) d[i++] = t[--n];
    d[i] = 0;
    return i;
}

/* ---------- строки буфера ---------- */
static int ls(int off)  { while (off > 0 && buf[off - 1] != '\n') off--; return off; }
static int le(int off)  { while (off < len && buf[off] != '\n') off++; return off; }
static int curcol(void) { return cur - ls(cur); }

static int ins_at(int pos, const char *s, int n) {
    if (len + n > BUFSZ) return 0;
    for (int i = len - 1; i >= pos; i--) buf[i + n] = buf[i];
    for (int i = 0; i < n; i++) buf[pos + i] = s[i];
    len += n; buf[len] = 0;
    modified = 1;
    return 1;
}
static void del_range(int a, int b) {
    if (a < 0) a = 0;
    if (b > len) b = len;
    if (b <= a) return;
    for (int i = b; i <= len; i++) buf[a + i - b] = buf[i];
    len -= b - a; buf[len] = 0;
    modified = 1;
}

/* ---------- сообщения и строка состояния ---------- */
static void set_msg(const char *s) { scopy(msgbuf, s, sizeof msgbuf); msg_until = A->ticks_ms() + 3000; if (msg_until == 0) msg_until = 1; }

static int line_of(int off) { int n = 1; for (int i = 0; i < off && i < len; i++) if (buf[i] == '\n') n++; return n; }

static void draw_status(int force) {
    char s[MAXC + 2];
    int i = 0, n;
    for (i = 0; i < cols; i++) s[i] = ' ';
    s[cols] = 0;
    if (msg_until) {
        int m = slen(msgbuf);
        for (i = 0; i < m && i < cols - 1; i++) s[1 + i] = msgbuf[i];
    } else {
        char t[16];
        s[1] = 'E'; s[2] = 'D'; s[3] = 'I'; s[4] = 'T'; s[5] = ' ';
        i = 6;
        if (!fname[0]) { const char *nn = "NONAME"; while (*nn && i < cols - 14) s[i++] = *nn++; }
        else for (n = 0; fname[n] && i < cols - 14; n++) s[i++] = fname[n];
        if (modified && i < cols - 12) { s[i++] = ' '; s[i++] = '*'; }
        /* справа: LN 123 C45 */
        n = 0;
        t[n++] = 'L'; t[n++] = 'N'; t[n++] = ' ';
        n += put_num(t + n, line_of(cur));
        t[n++] = ' '; t[n++] = 'C';
        n += put_num(t + n, curcol() + 1);
        if (cols - 1 - n > i) for (int k = 0; k < n; k++) s[cols - 1 - n + k] = t[k];
    }
    {
        int same = 1;
        for (i = 0; i < cols; i++) if (sh_stat[i] != s[i]) { same = 0; break; }
        if (same && !force) return;
    }
    A->con_print_at(0, 0, C_REV, s);
    for (i = 0; i <= cols; i++) sh_stat[i] = s[i];
}

/* ---------- подсветка (только для .C/.H) ---------- */
static const char *const KW[] = { "if", "else", "for", "while", "do", "return", "break", "continue", "switch", "case", "default",
    "struct", "union", "enum", "typedef", "int", "char", "short", "long", "unsigned", "signed", "void", "static", "const",
    "sizeof", "goto", "extern", "volatile", "register", 0 };

static int is_kw(const char *s, int n) {
    for (int k = 0; KW[k]; k++) {
        const char *w = KW[k]; int i = 0;
        while (i < n && w[i] == s[i]) i++;
        if (i == n && w[i] == 0) return 1;
    }
    return 0;
}
static int isid(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || (c >= '0' && c <= '9'); }

/* состояние "внутри блочного комментария" на начало смещения end */
static int blk_at(int end) {
    int blk = 0, i = 0;
    while (i < end) {
        char c = buf[i];
        if (blk) { if (c == '*' && buf[i + 1] == '/') { blk = 0; i += 2; continue; } i++; continue; }
        if (c == '/' && buf[i + 1] == '/') { while (i < end && buf[i] != '\n') i++; continue; }
        if (c == '/' && buf[i + 1] == '*') { blk = 1; i += 2; continue; }
        if (c == '"' || c == '\'') {
            char q = c; i++;
            while (i < end && buf[i] != '\n' && buf[i] != q) { if (buf[i] == '\\') i++; i++; }
            i++; continue;
        }
        i++;
    }
    return blk;
}

static void hl_line(const char *s, int n, int *blk) {
    int i = 0, j;
    if (n > HLMAX) n = HLMAX;
    for (i = 0; i < n; i++) hlc[i] = C_TEXT;
    i = 0;
    if (!*blk) {
        j = 0; while (j < n && s[j] == ' ') j++;
        if (j < n && s[j] == '#') { for (i = j; i < n; i++) hlc[i] = C_PRE; return; }
    }
    while (i < n) {
        char c = s[i];
        if (*blk) {
            hlc[i] = C_COM;
            if (c == '*' && i + 1 < n && s[i + 1] == '/') { hlc[i + 1] = C_COM; i += 2; *blk = 0; continue; }
            i++; continue;
        }
        if (c == '/' && i + 1 < n && s[i + 1] == '/') { for (; i < n; i++) hlc[i] = C_COM; break; }
        if (c == '/' && i + 1 < n && s[i + 1] == '*') { hlc[i] = hlc[i + 1] = C_COM; i += 2; *blk = 1; continue; }
        if (c == '"' || c == '\'') {
            char q = c; hlc[i++] = C_STR;
            while (i < n) {
                hlc[i] = C_STR;
                if (s[i] == '\\' && i + 1 < n) { hlc[i + 1] = C_STR; i += 2; continue; }
                if (s[i] == q) { i++; break; }
                i++;
            }
            continue;
        }
        if (isid(c) && !(c >= '0' && c <= '9')) {
            j = i; while (j < n && isid(s[j])) j++;
            if (is_kw(s + i, j - i)) for (int k = i; k < j; k++) hlc[k] = C_KEY;
            i = j; continue;
        }
        if (c >= '0' && c <= '9') { while (i < n && isid(s[i])) i++; continue; }
        i++;
    }
}

/* ---------- отрисовка текста ---------- */
static void print_run(int col, int row, int color, const char *s, int n) {
    char t[MAXC + 2];
    for (int i = 0; i < n; i++) t[i] = s[i];
    t[n] = 0;
    A->con_print_at(col, row, color, t);
}

static void sh_reset(int blank) {
    for (int r = 0; r < MAXR; r++) for (int c = 0; c < MAXC; c++) { sh_ch[r][c] = blank ? ' ' : (char)0xFF; sh_cl[r][c] = blank ? C_TEXT : 0xFF; }
}

static void erase_cursor(void) {
    if (!cursor_on_screen) return;
    cursor_on_screen = 0;
    if (csy < 0 || csy >= trows || csx < 0 || csx >= cols) return;
    char c = sh_ch[csy][csx];
    if ((uint8_t)c == 0xFF) return;
    print_run(csx, csy + 1, sh_cl[csy][csx], &c, 1);
}

static void draw_cursor(void) {
    int cs = ls(cur), n = 0, p = top;
    while (p < cs && n < trows) { p = le(p) + 1; n++; }
    csy = n; csx = (cur - cs) - hs;
    if (!cursor_vis || csy >= trows || csx < 0 || csx >= cols) return;
    char c = ' ';
    if (cur < len && buf[cur] != '\n') { c = buf[cur]; if (c < 0x20) c = ' '; else if ((uint8_t)c >= 0x7F) c = '?'; }
    print_run(csx, csy + 1, C_REV, &c, 1);
    cursor_on_screen = 1;
}

/* прокрутить текстовую область вверх на d строк средствами консоли ядра */
static void scroll_up(int d) {
    while (d-- > 0) {
        while (ccy < rows - 1) { A->con_putc('\n'); ccy++; }
        A->con_putc('\n');                                  /* внизу: ядро прокручивает [1..rows) */
        for (int r = 0; r + 1 < trows; r++) for (int c = 0; c < MAXC; c++) { sh_ch[r][c] = sh_ch[r + 1][c]; sh_cl[r][c] = sh_cl[r + 1][c]; }
        for (int c = 0; c < MAXC; c++) { sh_ch[trows - 1][c] = ' '; sh_cl[trows - 1][c] = C_TEXT; }
    }
}

static void paint_rows(void) {
    int hlx = hl_on && !fast_mode;                          /* при быстрой прокрутке рисуем без подсветки: меньше команд */
    int p = top, blk = hlx ? blk_at(top) : 0;
    if (hl_on) hl_pending = fast_mode;
    for (int r = 0; r < trows; r++) {
        char nch[MAXC + 1]; uint8_t ncl[MAXC + 1];
        int e, L, c, first, last;
        if (p > len) { L = 0; e = p; }
        else { e = le(p); L = e - p; }
        if (p <= len && hlx) hl_line(buf + p, L, &blk);
        for (c = 0; c < cols; c++) {
            int idx = hs + c;
            char ch = ' '; uint8_t cl = C_TEXT;
            if (p <= len && idx < L) {
                ch = buf[p + idx];
                if (ch < 0x20) ch = ' '; else if ((uint8_t)ch >= 0x7F) ch = '?';
                if (hlx && idx < HLMAX) cl = hlc[idx];
            }
            nch[c] = ch; ncl[c] = cl;
        }
        first = -1; last = -1;
        for (c = 0; c < cols; c++) if (nch[c] != sh_ch[r][c] || ncl[c] != sh_cl[r][c]) { if (first < 0) first = c; last = c; }
        if (first >= 0) {
            c = first;
            while (c <= last) {
                int c2 = c;
                while (c2 <= last && ncl[c2] == ncl[c]) c2++;
                print_run(c, r + 1, ncl[c], nch + c, c2 - c);
                c = c2;
            }
            for (c = first; c <= last; c++) { sh_ch[r][c] = nch[c]; sh_cl[r][c] = ncl[c]; }
        }
        if (p > len) continue;
        p = (e < len) ? e + 1 : len + 1;                    /* len + 1: дальше строк нет */
    }
}

/* ---------- положение окна ---------- */
static int ensure_visible(void) {            /* возвращает, на сколько строк текст уехал вверх (для быстрой прокрутки), -1 = иначе */
    int cs = ls(cur), moved = 0, oldtop = top;
    int c = cur - cs;
    if (top > len) top = ls(len);
    top = ls(top);
    if (top > cur) {
        top = cs;
        for (int i = 0; i < VSTEP_UP && top > 0; i++) top = ls(top - 1);   /* запас строк над курсором: меньше перерисовок при листании вверх */
    } else {
        int n = 0, p = top;
        while (p < cs) { p = le(p) + 1; n++; }
        while (n >= trows) { top = le(top) + 1; n--; moved++; }
    }
    if (c < hs) { hs = c - (HSTEP - 1); if (hs < 0) hs = 0; }
    if (c >= hs + cols) hs = c - cols + HSTEP;
    if (top < oldtop) return -1;
    return moved;
}

static void redraw(int force_status) {
    int moved;
    int oldhs = hs;
    erase_cursor();
    moved = ensure_visible();
    if (moved > 0 && moved <= SCROLL_MAX && oldhs == hs) scroll_up(moved);
    paint_rows();
    draw_status(force_status);
    draw_cursor();
}

static void relayout(void) {
    cols = A->con_cols(); rows = A->con_rows();
    if (cols > MAXC) cols = MAXC;
    if (rows > MAXR) rows = MAXR;
    trows = rows - 1;
    hs = 0;
}

static void full_repaint(void) {
    sh_reset(0);
    sh_stat[0] = 0;
    cursor_on_screen = 0;
    A->con_open(0);
    A->con_open(1);
    ccy = 1;
    sh_reset(1);
    redraw(1);
}

/* ---------- ввод строки в верхней строке (запросы) ---------- */
static int prompt(const char *label, char *out, int max) {
    char s[MAXC + 2];
    int n = 0, i, ll = slen(label);
    out[0] = 0;
    erase_cursor();
    for (;;) {
        for (i = 0; i < cols; i++) s[i] = ' ';
        s[cols] = 0;
        for (i = 0; i < ll && i < cols - 2; i++) s[1 + i] = label[i];
        for (i = 0; i < n && 2 + ll + i < cols; i++) s[2 + ll + i] = out[i];
        if (2 + ll + n < cols) s[2 + ll + n] = '_';
        A->con_print_at(0, 0, C_REV, s);
        {
            int k;
            do { k = A->getkey(); } while (k < 0);
            if (k == K_ESC) { sh_stat[0] = 0; return 0; }
            if (k == '\r' || k == '\n') { sh_stat[0] = 0; return 1; }
            if ((k == 0x08 || k == K_DEL) && n > 0) out[--n] = 0;
            else if (k >= 0x20 && k < 0x7F && n < max - 1) { out[n++] = (char)k; out[n] = 0; }
        }
    }
}

/* ---------- файл ---------- */
static int ends_with(const char *s, const char *ext) {
    int a = slen(s), b = slen(ext);
    if (a < b) return 0;
    for (int i = 0; i < b; i++) if (upc(s[a - b + i]) != ext[i]) return 0;
    return 1;
}

static int load_file(const char *name) {
    int32_t n = A->fat_load(name, SCRATCH, BUFSZ);
    int i, o = 0, col = 0;
    if (n == -3) return 0;                                 /* нового файла ещё нет: пустой буфер */
    if (n == -4) return -4;
    if (n < 0) return (int)n;
    for (i = 0; i < n; i++) {
        uint8_t c = SCRATCH[i];
        if (c == '\r') continue;
        if (c == '\t') { do { if (o >= BUFSZ) return -4; buf[o++] = ' '; col++; } while (col % TABW); continue; }
        if (o >= BUFSZ) return -4;
        buf[o++] = (char)c;
        col = (c == '\n') ? 0 : col + 1;
    }
    len = o; buf[len] = 0;
    return 1;
}

static int save_file(void) {
    if (!fname[0]) {
        char nm[40]; int i;
        if (!prompt("SAVE AS:", nm, 14)) return 0;
        for (i = 0; nm[i]; i++) nm[i] = upc(nm[i]);
        if (!nm[0]) return 0;
        scopy(fname, nm, sizeof fname);
        hl_on = ends_with(fname, ".C") || ends_with(fname, ".H");
    }
    int32_t r = A->fat_save(fname, buf, (uint32_t)len);
    if (r < 0) {
        char m[40]; int k = 0;
        const char *t = "SAVE FAILED, CODE -";
        while (*t) m[k++] = *t++;
        k += put_num(m + k, (int)-r);
        set_msg(m);
        return 0;
    }
    modified = 0;
    {
        char m[48]; int k = 0; const char *t = "SAVED ";
        while (*t) m[k++] = *t++;
        k += put_num(m + k, len);
        t = " BYTES";
        while (*t) m[k++] = *t++;
        m[k] = 0;
        set_msg(m);
    }
    return 1;
}

static int file_exists(const char *name) {
    siberian_dirent_t e;
    for (int i = 0; i < 2000; i++) {
        int r = A->fat_dir("", i, &e);
        if (r != 0) return 0;
        int j = 0;
        while (name[j] && upc(e.name[j]) == name[j]) j++;
        if (!name[j] && !e.name[j]) return 1;
    }
    return 0;
}

/* ---------- команды клавиш ---------- */
static void move_up(void) {
    int s = ls(cur);
    if (s == 0) { cur = 0; return; }
    int p = ls(s - 1), L = s - 1 - p;
    cur = p + (want < L ? want : L);
}
static void move_down(void) {
    int e = le(cur);
    if (e >= len) { cur = len; return; }
    int n = e + 1, L = le(n) - n;
    cur = n + (want < L ? want : L);
}

static void goto_line(int ln) {
    int i = 0, n = 1;
    if (ln < 1) ln = 1;
    while (i < len && n < ln) { if (buf[i] == '\n') n++; i++; }
    cur = i;
    top = ls(cur);
    for (int k = 0; k < 8 && top > 0; k++) top = ls(top - 1);       /* показать немного выше */
    hs = 0;
    want = 0;
}

static void find_text(const char *q) {
    int ql = slen(q), i, k;
    if (!ql) return;
    for (k = 0; k < 2; k++) {
        int from = k == 0 ? cur + 1 : 0, to = k == 0 ? len : cur + ql;
        for (i = from; i + ql <= len && i < to; i++) {
            int j = 0;
            while (j < ql && buf[i + j] == q[j]) j++;
            if (j == ql) { cur = i; want = curcol(); set_msg(k ? "SEARCH WRAPPED" : "FOUND"); return; }
        }
    }
    set_msg("NOT FOUND");
}

static void do_help(void) {
    static const char *const H[] = {
        "EDIT KEYS", "",
        "F1  THIS HELP", "F2  SAVE", "F3  SAVE + BUILD + RUN (.C)", "F4  GO TO LINE N, OR FIND /TEXT",
        "    (EMPTY ENTER = FIND NEXT)", "ESC EXIT (ASKS TO SAVE)", "ARROWS HOME END PGUP PGDN",
        "TAB BACKSPACE DEL ENTER", "CTRL-K CUT LINE  CTRL-U PASTE", "",
        "F5 BG  F6 FONT  F7 VIDEO MODE", "", "PRESS ANY KEY", 0 };
    int r, k;
    erase_cursor();
    A->con_open(0);
    for (r = 0; H[r] && r < rows; r++) A->con_print_at(1, r, r == 0 ? C_STR : C_TEXT, H[r]);
    do { k = A->getkey(); } while (k < 0);
    full_repaint();
}

static int ask_save_and_exit(void) {                       /* 1 = выходим */
    int k;
    if (!modified) return 1;
    erase_cursor();
    {
        char s[MAXC + 2]; const char *t = " SAVE CHANGES? Y/N  (ESC = BACK)"; int i;
        for (i = 0; i < cols; i++) s[i] = ' ';
        s[cols] = 0;
        for (i = 0; t[i] && i < cols; i++) s[i] = t[i];
        A->con_print_at(0, 0, C_REV, s);
    }
    for (;;) {
        do { k = A->getkey(); } while (k < 0);
        if (k == 'y' || k == 'Y') { sh_stat[0] = 0; return save_file() ? 1 : 0; }
        if (k == 'n' || k == 'N') return 1;
        if (k == K_ESC) { sh_stat[0] = 0; return 0; }
    }
}

static int is_run_ok(void) {                                /* F3: условия для сборки; 0 - сообщение уже показано */
    if (!ends_with(fname, ".C")) { set_msg("F3 WORKS ON .C FILES"); return 0; }
    if (!file_exists("CC.BIN")) { set_msg("NO CC.BIN YET (COMPILER MISSING)"); return 0; }
    return 1;
}

static int request_run(void) {                              /* 1 = выйти и вернуть 2 */
    char *o = (char *)SCRATCH;
    int k = 0, i, base;
    if (!save_file()) return 0;
    if (!is_run_ok()) return 0;
    base = slen(fname) - 2;                                 /* без ".C" */
    o[k++] = 'C'; o[k++] = 'C'; o[k++] = ' ';
    for (i = 0; fname[i]; i++) o[k++] = fname[i];
    o[k++] = '&'; o[k++] = '&';
    for (i = 0; i < base; i++) o[k++] = fname[i];
    o[k++] = 0;
    { const char *t = "EDIT "; while (*t) o[k++] = *t++; }
    for (i = 0; fname[i]; i++) o[k++] = fname[i];
    o[k++] = ' ';
    k += put_num(o + k, line_of(cur));
    o[k++] = 0;
    return 1;
}

static int do_key(int k, int *quit) {
    int s, e;
    switch (k) {
    case K_ESC: if (ask_save_and_exit()) *quit = 1; return 1;
    case SIB_KEY_F1: do_help(); return 1;
    case SIB_KEY_F2: save_file(); return 1;
    case SIB_KEY_F3: if (request_run()) *quit = 2; return 1;
    case SIB_KEY_F4: {
        char q[40];
        if (prompt("GOTO LN OR /TEXT:", q, 30)) {
            if (q[0] >= '0' && q[0] <= '9') { int v = 0, i; for (i = 0; q[i] >= '0' && q[i] <= '9'; i++) v = v * 10 + (q[i] - '0'); goto_line(v); }
            else if (q[0] == '/') { if (q[1]) { scopy(lastq, q + 1, sizeof lastq); } find_text(lastq); }
            else if (!q[0]) find_text(lastq);
        }
        return 1;
    }
    case SIB_KEY_RIGHT: if (cur < len) cur++; want = curcol(); return 1;
    case SIB_KEY_LEFT:  if (cur > 0) cur--; want = curcol(); return 1;
    case SIB_KEY_UP:    move_up(); return 1;
    case SIB_KEY_DOWN:  move_down(); return 1;
    case K_HOME: cur = ls(cur); want = 0; return 1;
    case K_END:  cur = le(cur); want = curcol(); return 1;
    case K_PGUP: for (int i = 0; i < trows - 1; i++) move_up(); return 1;
    case K_PGDN: for (int i = 0; i < trows - 1; i++) move_down(); return 1;
    case 0x08: if (cur > 0) { del_range(cur - 1, cur); cur--; want = curcol(); } return 1;
    case K_DEL: if (cur < len) del_range(cur, cur + 1); return 1;
    case '\r': case '\n': {
        char t[MAXC + 8]; int n = 0, i;
        s = ls(cur);
        t[n++] = '\n';
        for (i = s; i < cur && buf[i] == ' ' && n < 60; i++) t[n++] = ' ';
        if (cur > 0 && buf[cur - 1] == '{') for (i = 0; i < TABW; i++) t[n++] = ' ';
        if (ins_at(cur, t, n)) { cur += n; want = curcol(); } else set_msg("BUFFER FULL");
        return 1;
    }
    case 0x09: {
        char t[TABW]; int n = TABW - (curcol() % TABW), i;
        for (i = 0; i < n; i++) t[i] = ' ';
        if (ins_at(cur, t, n)) { cur += n; want = curcol(); } else set_msg("BUFFER FULL");
        return 1;
    }
    case 0x0B:                                              /* CTRL-K: вырезать строку */
        s = ls(cur); e = le(cur);
        if (e < len) e++;
        if (e > s) {
            cliplen = e - s; if (cliplen > 255) cliplen = 255;
            for (int i = 0; i < cliplen; i++) clip[i] = buf[s + i];
            del_range(s, e);
            cur = s > len ? len : s;
            want = curcol();
        }
        return 1;
    case 0x15:                                              /* CTRL-U: вставить строку перед текущей */
        if (cliplen) {
            char t[262]; int n = cliplen, i;
            for (i = 0; i < n; i++) t[i] = clip[i];
            if (t[n - 1] != '\n') t[n++] = '\n';
            s = ls(cur);
            if (ins_at(s, t, n)) { cur = s + n; want = curcol(); }
        }
        return 1;
    default:
        if (k >= 0x20 && k < 0x7F) {
            char c = (char)k;
            if (c == '}') {                                 /* закрывающая скобка в пустой строке: сдвиг на 4 влево */
                s = ls(cur);
                int allsp = 1, i;
                for (i = s; i < cur; i++) if (buf[i] != ' ') { allsp = 0; break; }
                if (allsp && cur - s >= TABW) { del_range(cur - TABW, cur); cur -= TABW; }
            }
            if (ins_at(cur, &c, 1)) { cur++; want = curcol(); } else set_msg("BUFFER FULL");
        }
        return 1;
    }
}

int app_main(const siberian_api_t *api, const char *args)
{
    int quit = 0, k, startline = 0;
    uint32_t last_blink, last_key_t;
    A = api;
    if (A->version < 4) { A->con_puts("?NEED API V4\n"); return 0; }
    len = 0; cur = 0; top = 0; hs = 0; want = 0; modified = 0; cliplen = 0; lastq[0] = 0; fname[0] = 0; buf[0] = 0; msgbuf[0] = 0; msg_until = 0;
    while (args && *args == ' ') args++;
    if (args && *args) {
        int i = 0;
        while (*args && *args != ' ' && i < 13) fname[i++] = upc(*args++);
        fname[i] = 0;
        while (*args == ' ') args++;
        while (*args >= '0' && *args <= '9') { startline = startline * 10 + (*args - '0'); args++; }
    }
    hl_on = ends_with(fname, ".C") || ends_with(fname, ".H");
    relayout();
    if (fname[0]) {
        int r = load_file(fname);
        if (r < 0) {
            A->con_open(0);
            A->con_puts(r == -4 ? "?FILE TOO BIG FOR EDIT (MAX 256K)\n" : "?CANNOT READ FILE\n");
            return 0;
        }
    }
    if (startline > 1) goto_line(startline);
    cursor_vis = 1;
    full_repaint();
    if (!fname[0]) set_msg("NEW FILE: F2 TO SAVE, F1 HELP");
    last_blink = A->ticks_ms();
    last_key_t = last_blink;

    while (!quit) {
        k = A->getkey();
        if (k >= 0) {
            int cnt = 0;
            for (;;) {                                      /* накопившиеся клавиши (удержание) применяем разом, рисуем один раз */
                do_key(k, &quit);
                if (quit) break;
                cnt++;
                if (cnt >= MAX_BATCH) break;
                k = A->getkey();
                if (k < 0) break;
            }
            if (quit) break;
            cursor_vis = 1; last_blink = A->ticks_ms();
            if (A->con_cols() != cols || A->con_rows() != rows) { relayout(); full_repaint(); continue; }
            fast_mode = (cnt >= 2);
            redraw(0);
            fast_mode = 0;
            last_key_t = A->ticks_ms();
            continue;
        }
        {
            uint32_t now = A->ticks_ms();
            if (A->con_cols() != cols || A->con_rows() != rows) { relayout(); full_repaint(); continue; }
            if (hl_pending && (uint32_t)(now - last_key_t) >= IDLE_HL_MS) {   /* пауза в клавишах: вернуть подсветку */
                erase_cursor(); paint_rows(); draw_cursor();
            }
            if (msg_until && (int32_t)(now - msg_until) >= 0) { msg_until = 0; draw_status(1); }
            if ((uint32_t)(now - last_blink) >= 500) {
                last_blink = now;
                cursor_vis ^= 1;
                erase_cursor();
                draw_cursor();
            }
        }
    }
    return quit == 2 ? 2 : 1;
}
