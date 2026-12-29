#include "sibc_cc.h"
#include <string.h>

const char SIBC_BUILTIN_HEADER[] =
"#ifndef SIBC_H\n"
"#define SIBC_H\n"
"typedef unsigned char u8;\n"
"typedef unsigned short u16;\n"
"typedef unsigned int u32;\n"
"typedef signed char i8;\n"
"typedef short i16;\n"
"typedef int i32;\n"
"typedef long i64;\n"
"typedef unsigned long u64;\n"
"typedef struct { char name[13]; u32 size; u8 isdir; } dirent_t;\n"
"typedef dirent_t siberian_dirent_t;\n"
"typedef struct {\n"
"    u32 version;\n"
"    void (*draw_text)(u16 x, u16 y, u8 r, u8 g, u8 b, const char *s);\n"
"    void (*clear)(void);\n"
"    int (*getkey)(void);\n"
"    void (*con_open)(int first_row);\n"
"    void (*con_clear)(void);\n"
"    void (*con_putc)(char c);\n"
"    void (*con_puts)(const char *s);\n"
"    void (*con_color)(int idx);\n"
"    i32 (*fat_load)(const char *path, void *dst, u32 max_bytes);\n"
"    int (*con_cols)(void);\n"
"    int (*con_rows)(void);\n"
"    void (*con_print_at)(int col, int row, int color, const char *s);\n"
"    u32 (*ticks_ms)(void);\n"
"    int (*fat_dir)(const char *path, int index, dirent_t *e);\n"
"    i32 (*fat_save)(const char *path, const void *data, u32 len);\n"
"    int (*fat_delete)(const char *path);\n"
"    int (*sd_selftest)(void);\n"
"    void (*gfx_open)(void);\n"
"    void (*gfx_close)(void);\n"
"    void (*gfx_tile_def)(int idx, const u8 *data32);\n"
"    void (*gfx_set)(int col, int row, int tile);\n"
"    void (*gfx_row)(int col, int row, const u8 *tiles, int n);\n"
"    void (*gfx_col)(int col, int row, const u8 *tiles, int n);\n"
"    void (*gfx_fill)(int col, int row, int w, int h, int tile);\n"
"    void (*gfx_scroll)(int dcols, int drows);\n"
"    void (*gfx_sprite)(int id, int x, int y, int tile, int flags);\n"
"    void (*gfx_sprite_move)(int id, int x, int y);\n"
"    void (*gfx_sync)(void);\n"
"    void (*gfx_scroll_px)(int dx, int dy);\n"
"    void (*gfx_split)(int rows);\n"
"    void (*gfx_raw)(const u8 *buf, int n);\n"
"    int (*gfx_wait_ack)(int timeout_ms);\n"
"    void (*link_div)(int divisor);\n"
"    void (*link_reset)(void);\n"
"    void (*delay_ms)(int ms);\n"
"} api_t;\n"
"typedef api_t siberian_api_t;\n"
"#define SIBERIAN_API_VERSION 8\n"
"#define NULL 0\n"
"#define KEY_RIGHT 0x1C\n"
"#define KEY_LEFT 0x1D\n"
"#define KEY_UP 0x1E\n"
"#define KEY_DOWN 0x1F\n"
"#define KEY_ESC 0x1B\n"
"#define SIB_KEY_RIGHT 0x1C\n"
"#define SIB_KEY_LEFT 0x1D\n"
"#define SIB_KEY_UP 0x1E\n"
"#define SIB_KEY_DOWN 0x1F\n"
"#define SIB_KEY_DEL 0x7F\n"
"#define SIB_KEY_HOME 0x81\n"
"#define SIB_KEY_END 0x82\n"
"#define SIB_KEY_PGUP 0x83\n"
"#define SIB_KEY_PGDN 0x84\n"
"#define SIB_KEY_F1 0x11\n"
"#define SIB_KEY_F2 0x12\n"
"#define SIB_KEY_F3 0x13\n"
"#define SIB_KEY_F4 0x14\n"
"#define SIB_KEY_RELEASE 0x80\n"
"#define SIB_SPR_VISIBLE 0x01\n"
"#define SIB_SPR_HFLIP 0x02\n"
"#define SIB_SPR_VFLIP 0x04\n"
"#define SIB_SPR_W2 0x10\n"
"#define SIB_SPR_H2 0x20\n"
"#endif\n";

#define MAX_MACROS 512
#define MAX_IF_DEPTH 32

typedef struct {
    char        name[MAX_IDENT_LEN + 1];
    const char *body;
    size_t      body_len;
    int         active;
} macro_t;

typedef struct {
    const char *buf;
    size_t      len;
    size_t      pos;
    int         line;
    int         col;
    int         is_macro;
    int         macro_idx;
} input_src_t;

static macro_t     *macros;
static int          macro_count;

static input_src_t  src_stack[MAX_INCLUDE_DEPTH + 16];
static int          src_sp;

static int          if_stack[MAX_IF_DEPTH];
static int          if_taken[MAX_IF_DEPTH];
static int          if_sp;

static token_t      cur_tok;
static int          at_bol;

static int is_alpha(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
}

static int is_digit(char c) {
    return (c >= '0' && c <= '9');
}

static int is_alnum(char c) {
    return is_alpha(c) || is_digit(c);
}

static int is_space_inline(char c) {
    return c == ' ' || c == '\t' || c == '\r' || c == '\v' || c == '\f';
}

static int macro_find(const char *name) {
    for (int i = macro_count - 1; i >= 0; i--) {
        if (macros[i].active && strcmp(macros[i].name, name) == 0) {
            return i;
        }
    }
    return -1;
}

static void macro_define(const char *name, const char *body, size_t len) {
    int idx = macro_find(name);
    if (idx >= 0) {
        macros[idx].body = body;
        macros[idx].body_len = len;
        return;
    }
    if (macro_count >= MAX_MACROS) {
        cc_error(0, 0, "TOO MANY MACROS");
        return;
    }
    strncpy(macros[macro_count].name, name, MAX_IDENT_LEN);
    macros[macro_count].name[MAX_IDENT_LEN] = '\0';
    macros[macro_count].body = body;
    macros[macro_count].body_len = len;
    macros[macro_count].active = 1;
    macro_count++;
}

static void macro_undef(const char *name) {
    int idx = macro_find(name);
    if (idx >= 0) macros[idx].active = 0;
}

static void push_source(const char *buf, size_t len, int line, int col, int is_macro, int macro_idx) {
    if (src_sp >= MAX_INCLUDE_DEPTH + 15) {
        cc_error(line, col, "INCLUDE OR MACRO NESTING TOO DEEP");
        return;
    }
    src_stack[src_sp].buf = buf;
    src_stack[src_sp].len = len;
    src_stack[src_sp].pos = 0;
    src_stack[src_sp].line = line;
    src_stack[src_sp].col = col;
    src_stack[src_sp].is_macro = is_macro;
    src_stack[src_sp].macro_idx = macro_idx;
    src_sp++;
}

static input_src_t *top_src(void) {
    while (src_sp > 0 && src_stack[src_sp - 1].pos >= src_stack[src_sp - 1].len) {
        src_sp--;
    }
    return (src_sp > 0) ? &src_stack[src_sp - 1] : NULL;
}

static char peek_ch(int ahead) {
    input_src_t *s = top_src();
    if (!s || s->pos + (size_t)ahead >= s->len) return '\0';
    return s->buf[s->pos + (size_t)ahead];
}

static char next_ch(void) {
    input_src_t *s = top_src();
    if (!s) return '\0';
    char c = s->buf[s->pos++];
    if (!s->is_macro) {
        if (c == '\n') {
            s->line++;
            s->col = 1;
            at_bol = 1;
        } else {
            s->col++;
            if (!is_space_inline(c)) at_bol = 0;
        }
    }
    return c;
}

static void cur_loc(int *line, int *col) {
    for (int i = src_sp - 1; i >= 0; i--) {
        if (!src_stack[i].is_macro) {
            *line = src_stack[i].line;
            *col  = src_stack[i].col;
            return;
        }
    }
    *line = 1;
    *col  = 1;
}

static int pp_is_active(void) {
    for (int i = 0; i < if_sp; i++) {
        if (!if_stack[i]) return 0;
    }
    return 1;
}

static void skip_to_eol(void) {
    while (1) {
        char c = peek_ch(0);
        if (c == '\0' || c == '\n') break;
        next_ch();
    }
}

static long pp_eval_line(const char *p, size_t len, size_t *idx);

static void pp_skip_ws(const char *p, size_t len, size_t *idx) {
    while (*idx < len && (p[*idx] == ' ' || p[*idx] == '\t' || p[*idx] == '\r')) (*idx)++;
}

static long pp_primary(const char *p, size_t len, size_t *idx) {
    pp_skip_ws(p, len, idx);
    if (*idx >= len) return 0;
    if (p[*idx] == '(') {
        (*idx)++;
        long v = pp_eval_line(p, len, idx);
        pp_skip_ws(p, len, idx);
        if (*idx < len && p[*idx] == ')') (*idx)++;
        return v;
    }
    if (p[*idx] == '!') { (*idx)++; return !pp_primary(p, len, idx); }
    if (p[*idx] == '~') { (*idx)++; return ~pp_primary(p, len, idx); }
    if (p[*idx] == '-') { (*idx)++; return -pp_primary(p, len, idx); }
    if (p[*idx] == '+') { (*idx)++; return pp_primary(p, len, idx); }

    if (is_digit(p[*idx])) {
        long val = 0;
        if (p[*idx] == '0' && *idx + 1 < len && (p[*idx + 1] == 'x' || p[*idx + 1] == 'X')) {
            *idx += 2;
            while (*idx < len) {
                char c = p[*idx];
                if (c >= '0' && c <= '9') val = val * 16 + (c - '0');
                else if (c >= 'a' && c <= 'f') val = val * 16 + (c - 'a' + 10);
                else if (c >= 'A' && c <= 'F') val = val * 16 + (c - 'A' + 10);
                else break;
                (*idx)++;
            }
        } else {
            while (*idx < len && is_digit(p[*idx])) {
                val = val * 10 + (p[*idx] - '0');
                (*idx)++;
            }
        }
        while (*idx < len && (p[*idx] == 'u' || p[*idx] == 'U' || p[*idx] == 'l' || p[*idx] == 'L')) (*idx)++;
        return val;
    }

    if (is_alpha(p[*idx])) {
        char id[MAX_IDENT_LEN + 1];
        int k = 0;
        while (*idx < len && is_alnum(p[*idx])) {
            if (k < MAX_IDENT_LEN) id[k++] = p[*idx];
            (*idx)++;
        }
        id[k] = '\0';
        if (strcmp(id, "defined") == 0) {
            pp_skip_ws(p, len, idx);
            int paren = 0;
            if (*idx < len && p[*idx] == '(') { paren = 1; (*idx)++; pp_skip_ws(p, len, idx); }
            k = 0;
            while (*idx < len && is_alnum(p[*idx])) {
                if (k < MAX_IDENT_LEN) id[k++] = p[*idx];
                (*idx)++;
            }
            id[k] = '\0';
            if (paren) { pp_skip_ws(p, len, idx); if (*idx < len && p[*idx] == ')') (*idx)++; }
            return macro_find(id) >= 0 ? 1 : 0;
        }
        int m = macro_find(id);
        if (m >= 0) {
            size_t sub = 0;
            return pp_eval_line(macros[m].body, macros[m].body_len, &sub);
        }
        return 0;
    }
    return 0;
}

static long pp_cmp(const char *p, size_t len, size_t *idx) {
    long lhs = pp_primary(p, len, idx);
    while (1) {
        pp_skip_ws(p, len, idx);
        if (*idx + 1 < len && p[*idx] == '=' && p[*idx + 1] == '=') { *idx += 2; lhs = (lhs == pp_primary(p, len, idx)); }
        else if (*idx + 1 < len && p[*idx] == '!' && p[*idx + 1] == '=') { *idx += 2; lhs = (lhs != pp_primary(p, len, idx)); }
        else if (*idx + 1 < len && p[*idx] == '<' && p[*idx + 1] == '=') { *idx += 2; lhs = (lhs <= pp_primary(p, len, idx)); }
        else if (*idx + 1 < len && p[*idx] == '>' && p[*idx + 1] == '=') { *idx += 2; lhs = (lhs >= pp_primary(p, len, idx)); }
        else if (*idx < len && p[*idx] == '<') { (*idx)++; lhs = (lhs < pp_primary(p, len, idx)); }
        else if (*idx < len && p[*idx] == '>') { (*idx)++; lhs = (lhs > pp_primary(p, len, idx)); }
        else break;
    }
    return lhs;
}

static long pp_eval_line(const char *p, size_t len, size_t *idx) {
    long lhs = pp_cmp(p, len, idx);
    while (1) {
        pp_skip_ws(p, len, idx);
        if (*idx + 1 < len && p[*idx] == '&' && p[*idx + 1] == '&') {
            *idx += 2;
            long rhs = pp_cmp(p, len, idx);
            lhs = (lhs && rhs);
        } else if (*idx + 1 < len && p[*idx] == '|' && p[*idx + 1] == '|') {
            *idx += 2;
            long rhs = pp_cmp(p, len, idx);
            lhs = (lhs || rhs);
        } else {
            break;
        }
    }
    return lhs;
}
static void handle_directive(int dline, int dcol) {
while (is_space_inline(peek_ch(0))) next_ch();
char dir[MAX_IDENT_LEN + 1];
int k = 0;
while (is_alpha(peek_ch(0))) {
char c = next_ch();
if (k < MAX_IDENT_LEN) dir[k++] = c;
}
dir[k] = '\0';
if (dir[0] == '\0') {
skip_to_eol();
return;
}
while (is_space_inline(peek_ch(0))) next_ch();
if (strcmp(dir, "ifdef") == 0 || strcmp(dir, "ifndef") == 0) {
char name[MAX_IDENT_LEN + 1];
int n = 0;
while (is_alnum(peek_ch(0))) {
char c = next_ch();
if (n < MAX_IDENT_LEN) name[n++] = c;
}
name[n] = '\0';
skip_to_eol();
if (if_sp >= MAX_IF_DEPTH) {
cc_error(dline, dcol, "#IF NESTING TOO DEEP");
return;
}
int cond = (macro_find(name) >= 0);
if (dir[2] == 'n') cond = !cond;
if_stack[if_sp] = cond;
if_taken[if_sp] = cond;
if_sp++;
return;
}
if (strcmp(dir, "if") == 0) {
char line_buf[512];
size_t l = 0;
while (peek_ch(0) != '\0' && peek_ch(0) != '\n') {
char c = next_ch();
if (l + 1 < sizeof(line_buf)) line_buf[l++] = c;
}
line_buf[l] = '\0';
size_t idx = 0;
int cond = (pp_eval_line(line_buf, l, &idx) != 0);
if (if_sp >= MAX_IF_DEPTH) {
cc_error(dline, dcol, "#IF NESTING TOO DEEP");
return;
}
if_stack[if_sp] = cond;
if_taken[if_sp] = cond;
if_sp++;
return;
}
if (strcmp(dir, "else") == 0) {
skip_to_eol();
if (if_sp <= 0) {
cc_error(dline, dcol, "UNMATCHED #ELSE");
return;
}
if_stack[if_sp - 1] = !if_taken[if_sp - 1];
if_taken[if_sp - 1] = 1;
return;
}
if (strcmp(dir, "endif") == 0) {
skip_to_eol();
if (if_sp <= 0) {
cc_error(dline, dcol, "UNMATCHED #ENDIF");
return;
}
if_sp--;
return;
}
if (!pp_is_active()) {
skip_to_eol();
return;
}
if (strcmp(dir, "define") == 0) {
char name[MAX_IDENT_LEN + 1];
int n = 0;
while (is_alnum(peek_ch(0))) {
char c = next_ch();
if (n < MAX_IDENT_LEN) name[n++] = c;
}
name[n] = '\0';
if (n == 0) {
cc_error(dline, dcol, "EXPECTED MACRO NAME");
skip_to_eol();
return;
}
while (is_space_inline(peek_ch(0))) next_ch();
char tmp[1024];
size_t blen = 0;
while (peek_ch(0) != '\0' && peek_ch(0) != '\n') {
if (peek_ch(0) == '/' && peek_ch(1) == '/') {
skip_to_eol();
break;
}
char c = next_ch();
if (blen + 1 < sizeof(tmp)) tmp[blen++] = c;
}
while (blen > 0 && is_space_inline(tmp[blen - 1])) blen--;
char *body = (char *)arena_alloc(blen + 2, 1);
if (body) {
memcpy(body, tmp, blen);
body[blen] = ' ';
body[blen + 1] = '\0';
macro_define(name, body, blen + 1);
}
return;
}
if (strcmp(dir, "undef") == 0) {
char name[MAX_IDENT_LEN + 1];
int n = 0;
while (is_alnum(peek_ch(0))) {
char c = next_ch();
if (n < MAX_IDENT_LEN) name[n++] = c;
}
name[n] = '\0';
macro_undef(name);
skip_to_eol();
return;
}
if (strcmp(dir, "include") == 0) {
char end_ch = 0;
char c = next_ch();
if (c == 0x22) end_ch = 0x22;
else if (c == 0x3C) end_ch = 0x3E;
else {
cc_error(dline, dcol, "EXPECTED INCLUDE FILE");
skip_to_eol();
return;
}
char fname[128];
int fn = 0;
while (peek_ch(0) != '\0' && peek_ch(0) != '\n' && peek_ch(0) != end_ch) {
char ch = next_ch();
if (fn + 1 < (int)sizeof(fname)) fname[fn++] = ch;
}
fname[fn] = '\0';
if (peek_ch(0) == end_ch) next_ch();
skip_to_eol();
if (strcmp(fname, "sibc.h") == 0) {
push_source(SIBC_BUILTIN_HEADER, strlen(SIBC_BUILTIN_HEADER), 1, 1, 0, -1);
at_bol = 1;
} else {
size_t flen = 0;
char *fbuf = io_read_file(fname, &flen);
if (!fbuf) {
cc_error(dline, dcol, "CANNOT OPEN INCLUDE: %s", fname);
return;
}
push_source(fbuf, flen, 1, 1, 0, -1);
at_bol = 1;
}
return;
}
if (strcmp(dir, "error") == 0) {
cc_error(dline, dcol, "#ERROR DIRECTIVE");
skip_to_eol();
return;
}
skip_to_eol();
}
static int parse_escape(void) {
char c = next_ch();
switch (c) {
case 'n':  return 0x0A;
case 'r':  return 0x0D;
case 't':  return 0x09;
case 0x5C: return 0x5C;
case 0x27: return 0x27;
case 0x22: return 0x22;
case 'a':  return 0x07;
case 'b':  return 0x08;
case 'f':  return 0x0C;
case 'v':  return 0x0B;
case 'x': {
int val = 0;
for (int i = 0; i < 2; i++) {
char h = peek_ch(0);
if (h >= '0' && h <= '9') { val = val * 16 + (h - '0'); next_ch(); }
else if (h >= 'a' && h <= 'f') { val = val * 16 + (h - 'a' + 10); next_ch(); }
else if (h >= 'A' && h <= 'F') { val = val * 16 + (h - 'A' + 10); next_ch(); }
else break;
}
return val & 0xFF;
}
default:
if (c >= '0' && c <= '7') {
int val = c - '0';
for (int i = 0; i < 2; i++) {
char o = peek_ch(0);
if (o >= '0' && o <= '7') { val = val * 8 + (o - '0'); next_ch(); }
else break;
}
return val & 0xFF;
}
return (unsigned char)c;
}
}
static int lookup_keyword(const char *s) {
if (strcmp(s, "void") == 0)     return TOK_VOID;
if (strcmp(s, "char") == 0)     return TOK_CHAR_KW;
if (strcmp(s, "short") == 0)    return TOK_SHORT;
if (strcmp(s, "int") == 0)      return TOK_INT;
if (strcmp(s, "long") == 0)     return TOK_LONG;
if (strcmp(s, "signed") == 0)   return TOK_SIGNED;
if (strcmp(s, "unsigned") == 0) return TOK_UNSIGNED;
if (strcmp(s, "const") == 0)    return TOK_CONST;
if (strcmp(s, "volatile") == 0) return TOK_VOLATILE;
if (strcmp(s, "static") == 0)   return TOK_STATIC;
if (strcmp(s, "extern") == 0)   return TOK_EXTERN;
if (strcmp(s, "struct") == 0)   return TOK_STRUCT;
if (strcmp(s, "union") == 0)    return TOK_UNION;
if (strcmp(s, "enum") == 0)     return TOK_ENUM;
if (strcmp(s, "typedef") == 0)  return TOK_TYPEDEF;
if (strcmp(s, "sizeof") == 0)   return TOK_SIZEOF;
if (strcmp(s, "if") == 0)       return TOK_IF;
if (strcmp(s, "else") == 0)     return TOK_ELSE;
if (strcmp(s, "while") == 0)    return TOK_WHILE;
if (strcmp(s, "do") == 0)       return TOK_DO;
if (strcmp(s, "for") == 0)      return TOK_FOR;
if (strcmp(s, "switch") == 0)   return TOK_SWITCH;
if (strcmp(s, "case") == 0)     return TOK_CASE;
if (strcmp(s, "default") == 0)  return TOK_DEFAULT;
if (strcmp(s, "break") == 0)    return TOK_BREAK;
if (strcmp(s, "continue") == 0) return TOK_CONTINUE;
if (strcmp(s, "return") == 0)   return TOK_RETURN;
if (strcmp(s, "goto") == 0)     return TOK_GOTO;
return TOK_IDENT;
}
void lex_init(const char *src, size_t len, const char *filename) {
(void)filename;
macros      = (macro_t *)arena_alloc(MAX_MACROS * sizeof(macro_t), 8);
macro_count = 0;
src_sp      = 0;
if_sp       = 0;
at_bol      = 1;
macro_define("SIBC", "1 ", 2);
macro_define("__riscv", "1 ", 2);
push_source(src, len, 1, 1, 0, -1);
lex_next();
}
void lex_next(void) {
while (1) {
input_src_t *s = top_src();
if (!s) {
cur_loc(&cur_tok.line, &cur_tok.col);
cur_tok.kind = TOK_EOF;
return;
}
char c = peek_ch(0);
if (c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\v' || c == '\f') {
next_ch();
continue;
}
if (c == '/' && peek_ch(1) == '/') {
skip_to_eol();
continue;
}
if (c == '/' && peek_ch(1) == 0x2A) {
int cline, ccol;
cur_loc(&cline, &ccol);
next_ch(); next_ch();
int closed = 0;
while (top_src() != NULL) {
char ch = next_ch();
if (ch == 0x2A && peek_ch(0) == '/') {
next_ch();
closed = 1;
break;
}
}
if (!closed) cc_error(cline, ccol, "UNTERMINATED COMMENT");
continue;
}
if (c == '#' && at_bol && !s->is_macro) {
int dline, dcol;
cur_loc(&dline, &dcol);
next_ch();
handle_directive(dline, dcol);
continue;
}
if (!pp_is_active()) {
if (c == 0x22 || c == 0x27) {
char q = next_ch();
while (peek_ch(0) != '\0' && peek_ch(0) != '\n' && peek_ch(0) != q) {
if (next_ch() == 0x5C && peek_ch(0) != '\0') next_ch();
}
if (peek_ch(0) == q) next_ch();
} else {
next_ch();
}
continue;
}
cur_loc(&cur_tok.line, &cur_tok.col);
if (is_alpha(c)) {
int k = 0;
while (is_alnum(peek_ch(0))) {
char ch = next_ch();
if (k < MAX_IDENT_LEN) cur_tok.ident[k++] = ch;
}
cur_tok.ident[k] = '\0';
int m = macro_find(cur_tok.ident);
if (m >= 0) {
int already_expanding = 0;
for (int i = 0; i < src_sp; i++) {
if (src_stack[i].is_macro && src_stack[i].macro_idx == m) {
already_expanding = 1;
break;
}
}
if (!already_expanding) {
push_source(macros[m].body, macros[m].body_len, cur_tok.line, cur_tok.col, 1, m);
continue;
}
}
cur_tok.kind = lookup_keyword(cur_tok.ident);
return;
}
if (is_digit(c)) {
uint64_t val = 0;
int base = 10;
if (c == '0') {
next_ch();
char p = peek_ch(0);
if (p == 'x' || p == 'X') { base = 16; next_ch(); }
else if (p == 'b' || p == 'B') { base = 2; next_ch(); }
else if (p >= '0' && p <= '7') { base = 8; }
}
while (1) {
char d = peek_ch(0);
int digit = -1;
if (d >= '0' && d <= '9') digit = d - '0';
else if (d >= 'a' && d <= 'f') digit = d - 'a' + 10;
else if (d >= 'A' && d <= 'F') digit = d - 'A' + 10;
if (digit < 0 || digit >= base) break;
val = val * (uint64_t)base + (uint64_t)digit;
next_ch();
}
cur_tok.is_unsigned = 0;
cur_tok.is_long = 0;
while (1) {
char suf = peek_ch(0);
if (suf == 'u' || suf == 'U') { cur_tok.is_unsigned = 1; next_ch(); }
else if (suf == 'l' || suf == 'L') { cur_tok.is_long = 1; next_ch(); }
else break;
}
if (val > 0x7FFFFFFFULL && !cur_tok.is_unsigned) {
cur_tok.is_long = 1;
}
cur_tok.ival = val;
cur_tok.kind = TOK_NUM;
return;
}
if (c == 0x27) {
next_ch();
int ch = 0;
if (peek_ch(0) == 0x5C) {
next_ch();
ch = parse_escape();
} else {
ch = (unsigned char)next_ch();
}
if (peek_ch(0) == 0x27) next_ch();
else cc_error(cur_tok.line, cur_tok.col, "EXPECTED SINGLE QUOTE");
cur_tok.ival = (uint64_t)(int64_t)(signed char)ch;
cur_tok.is_unsigned = 0;
cur_tok.is_long = 0;
cur_tok.kind = TOK_CHAR;
return;
}
if (c == 0x22) {
char tmp[4096];
size_t slen = 0;
while (1) {
next_ch();
while (peek_ch(0) != '\0' && peek_ch(0) != 0x22) {
if (peek_ch(0) == '\n') {
cc_error(cur_tok.line, cur_tok.col, "UNTERMINATED STRING");
break;
}
int ch;
if (peek_ch(0) == 0x5C) {
next_ch();
ch = parse_escape();
} else {
ch = (unsigned char)next_ch();
}
if (slen + 1 < sizeof(tmp)) tmp[slen++] = (char)ch;
}
if (peek_ch(0) == 0x22) next_ch();
while (1) {
char w = peek_ch(0);
if (w == ' ' || w == '\t' || w == '\r' || w == '\n') next_ch();
else if (w == '/' && peek_ch(1) == '/') skip_to_eol();
else break;
}
if (peek_ch(0) != 0x22) break;
}
tmp[slen] = '\0';
char *stored = (char *)arena_alloc(slen + 1, 1);
if (stored) memcpy(stored, tmp, slen + 1);
cur_tok.str_val = stored;
cur_tok.str_len = slen + 1;
cur_tok.kind = TOK_STR;
return;
}
next_ch();
char c2 = peek_ch(0);
char c3 = peek_ch(1);
if (c == '-' && c2 == '>') { next_ch(); cur_tok.kind = TOK_ARROW; return; }
if (c == '+' && c2 == '+') { next_ch(); cur_tok.kind = TOK_INC; return; }
if (c == '-' && c2 == '-') { next_ch(); cur_tok.kind = TOK_DEC; return; }
if (c == '+' && c2 == '=') { next_ch(); cur_tok.kind = TOK_ADD_ASSIGN; return; }
if (c == '-' && c2 == '=') { next_ch(); cur_tok.kind = TOK_SUB_ASSIGN; return; }
if (c == '*' && c2 == '=') { next_ch(); cur_tok.kind = TOK_MUL_ASSIGN; return; }
if (c == '/' && c2 == '=') { next_ch(); cur_tok.kind = TOK_DIV_ASSIGN; return; }
if (c == '%' && c2 == '=') { next_ch(); cur_tok.kind = TOK_MOD_ASSIGN; return; }
if (c == '&' && c2 == '=') { next_ch(); cur_tok.kind = TOK_AND_ASSIGN; return; }
if (c == '|' && c2 == '=') { next_ch(); cur_tok.kind = TOK_OR_ASSIGN; return; }
if (c == '^' && c2 == '=') { next_ch(); cur_tok.kind = TOK_XOR_ASSIGN; return; }
if (c == '&' && c2 == '&') { next_ch(); cur_tok.kind = TOK_AND_AND; return; }
if (c == '|' && c2 == '|') { next_ch(); cur_tok.kind = TOK_OR_OR; return; }
if (c == '=' && c2 == '=') { next_ch(); cur_tok.kind = TOK_EQ; return; }
if (c == '!' && c2 == '=') { next_ch(); cur_tok.kind = TOK_NE; return; }
if (c == '<' && c2 == '<' && c3 == '=') { next_ch(); next_ch(); cur_tok.kind = TOK_SHL_ASSIGN; return; }
if (c == '>' && c2 == '>' && c3 == '=') { next_ch(); next_ch(); cur_tok.kind = TOK_SHR_ASSIGN; return; }
if (c == '<' && c2 == '<') { next_ch(); cur_tok.kind = TOK_SHL; return; }
if (c == '>' && c2 == '>') { next_ch(); cur_tok.kind = TOK_SHR; return; }
if (c == '<' && c2 == '=') { next_ch(); cur_tok.kind = TOK_LE; return; }
if (c == '>' && c2 == '=') { next_ch(); cur_tok.kind = TOK_GE; return; }
if (c == '.' && c2 == '.' && c3 == '.') { next_ch(); next_ch(); cur_tok.kind = TOK_ELLIPSIS; return; }
cur_tok.kind = (unsigned char)c;
return;
}
}
const token_t *lex_peek(void) {
return &cur_tok;
}
int lex_accept(int kind) {
if (cur_tok.kind == kind) {
lex_next();
return 1;
}
return 0;
}
int lex_expect(int kind, const char *msg) {
if (cur_tok.kind == kind) {
lex_next();
return 1;
}
cc_error(cur_tok.line, cur_tok.col, "%s", msg);
return 0;
}
