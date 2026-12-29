 
#ifndef TYPE_H
#define TYPE_H

#include <sibc.h>

#define TYPE_BUF_LEN 24
#define IN_LINE_MAX  64

static api_t *G_API;

void type_init(api_t *api) {
    G_API = api;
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
