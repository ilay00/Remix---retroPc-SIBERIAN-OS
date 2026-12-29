#ifndef TYPE_H
#define TYPE_H

#include <sibc.h>

#define TYPE_BUF_LEN 24
#define IN_LINE_MAX  64

static api_t *G_API;
static u32 G_RND_SEED = 123456789u;

void type_init(api_t *api) {
    G_API = api;
    G_RND_SEED ^= (u32)api->ticks_ms() + 0x9E3779B9u;
}

void type(const char *s) {
    G_API->con_puts(s);
}

void type_char(char c) {
    G_API->con_putc(c);
}

void typeln(const char *s) {
    type(s);
    G_API->con_putc('\n');
}

void type_int(long v) {
    char buf[TYPE_BUF_LEN];
    int i = 0;
    unsigned long uv;
    if (v < 0) {
        G_API->con_putc('-');
        uv = (unsigned long)(-(v + 1)) + 1UL;
    } else {
        uv = (unsigned long)v;
    }
    if (uv == 0) {
        G_API->con_putc('0');
        return;
    }
    while (uv > 0) {
        buf[i++] = (char)('0' + (uv % 10));
        uv /= 10;
    }
    while (i > 0) {
        G_API->con_putc(buf[--i]);
    }
}

void type_intln(long v) {
    type_int(v);
    G_API->con_putc('\n');
}

/* Вывод числа с заданной шириной и символом-заполнителем ('0' или ' ') */
void type_int_pad(long v, int width, char pad) {
    char buf[TYPE_BUF_LEN];
    int i = 0, neg = 0;
    unsigned long uv;
    if (v < 0) {
        neg = 1;
        uv = (unsigned long)(-(v + 1)) + 1UL;
    } else {
        uv = (unsigned long)v;
    }
    if (uv == 0) {
        buf[i++] = '0';
    } else {
        while (uv > 0 && i < TYPE_BUF_LEN - 1) {
            buf[i++] = (char)('0' + (uv % 10));
            uv /= 10;
        }
    }
    int total = i + neg;
    if (neg && pad == '0') G_API->con_putc('-');
    while (total < width) {
        G_API->con_putc(pad);
        total++;
    }
    if (neg && pad != '0') G_API->con_putc('-');
    while (i > 0) {
        G_API->con_putc(buf[--i]);
    }
}

void type_hex(unsigned long v, int digits) {
    static const char HEX[] = "0123456789ABCDEF";
    char buf[TYPE_BUF_LEN];
    if (digits < 1) digits = 1;
    if (digits > 16) digits = 16;
    for (int i = digits - 1; i >= 0; i--) {
        buf[i] = HEX[v & 0x0FUL];
        v >>= 4;
    }
    for (int i = 0; i < digits; i++) {
        G_API->con_putc(buf[i]);
    }
}

/* Двоичный вывод байта (8 бит: например, 10100101) */
void type_bin8(u8 v) {
    for (int b = 7; b >= 0; b--) {
        G_API->con_putc(((v >> b) & 1) ? '1' : '0');
    }
}

/* Вывод строки в заданную позицию (col, row) с цветом */
void type_at(int col, int row, int color, const char *s) {
    G_API->con_print_at(col, row, color, s);
}

/* Ожидание нажатия любой клавиши (возвращает код клавиши) */
int type_wait_key(void) {
    for (;;) {
        int k = G_API->getkey();
        if (k >= 0 && !(k & SIB_KEY_RELEASE)) return k;
    }
}

/* Пауза в миллисекундах */
void type_delay(u32 ms) {
    G_API->delay_ms(ms);
}

/* Случайное число от 0 до max - 1 */
int type_rnd(int max) {
    if (max <= 0) return 0;
    G_RND_SEED ^= (u32)G_API->ticks_ms();
    G_RND_SEED ^= G_RND_SEED << 13;
    G_RND_SEED ^= G_RND_SEED >> 17;
    G_RND_SEED ^= G_RND_SEED << 5;
    return (int)(G_RND_SEED % (u32)max);
}

int input_line(char *buf, int max_len) {
    int len = 0;
    if (max_len <= 0) return 0;
    for (;;) {
        int k = G_API->getkey();
        if (k < 0) continue;
        if (k == '\r' || k == '\n') {
            G_API->con_putc('\n');
            break;
        }
        if (k == 0x08 || k == 0x7F) {
            if (len > 0) {
                len--;
                G_API->con_putc('\b');
            }
        } else if (k >= 0x20 && k < 0x7F) {
            if (len + 1 < max_len) {
                buf[len++] = (char)k;
                G_API->con_putc((char)k);
            }
        }
    }
    buf[len] = '\0';
    return len;
}

long input_int(void) {
    char buf[IN_LINE_MAX];
    input_line(buf, IN_LINE_MAX);
    int i = 0;
    int neg = 0;
    long res = 0;
    while (buf[i] == ' ' || buf[i] == '\t') i++;
    if (buf[i] == '-') {
        neg = 1;
        i++;
    } else if (buf[i] == '+') {
        i++;
    }
    while (buf[i] >= '0' && buf[i] <= '9') {
        res = res * 10 + (buf[i] - '0');
        i++;
    }
    return neg ? -res : res;
}

char input_char(void) {
    for (;;) {
        int k = G_API->getkey();
        if (k >= 0x20 && k < 0x7F) {
            G_API->con_putc((char)k);
            return (char)k;
        }
    }
}

long atoi_str(const char *buf) {
    int i = 0, neg = 0;
    long res = 0;
    while (buf[i] == ' ' || buf[i] == '\t') i++;
    if (buf[i] == '-') { neg = 1; i++; }
    else if (buf[i] == '+') { i++; }
    while (buf[i] >= '0' && buf[i] <= '9') {
        res = res * 10 + (buf[i] - '0');
        i++;
    }
    return neg ? -res : res;
}

#endif
