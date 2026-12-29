#include "sibc_cc.h"
#include "siberian_api.h"

#define SIB_ARENA_BASE ((uint8_t *)0x41000000ULL)
#define SIB_ARENA_SIZE (16U * 1024U * 1024U)

const siberian_api_t *g_sib_api = NULL;
static size_t g_arena_off = 0;

// Минимальные функции памяти и строк для bare-metal (-nostdlib)
void *memset(void *dst, int c, size_t n) {
    uint8_t *p = (uint8_t *)dst;
    while (n--) *p++ = (uint8_t)c;
    return dst;
}

void *memcpy(void *dst, const void *src, size_t n) {
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    while (n--) *d++ = *s++;
    return dst;
}

size_t strlen(const char *s) {
    size_t n = 0;
    while (s[n]) n++;
    return n;
}

int strcmp(const char *a, const char *b) {
    while (*a && (*a == *b)) { a++; b++; }
    return (unsigned char)*a - (unsigned char)*b;
}

char *strncpy(char *dst, const char *src, size_t n) {
    size_t i = 0;
    for (; i < n && src[i]; i++) dst[i] = src[i];
    for (; i < n; i++) dst[i] = '\0';
    return dst;
}

void io_puts(const char *s) {
    if (g_sib_api && g_sib_api->con_puts) {
        g_sib_api->con_puts(s);
    }
}

void io_putc(char c) {
    if (g_sib_api && g_sib_api->con_putc) {
        g_sib_api->con_putc(c);
    }
}

void io_put_int(long v) {
    char *buf = (char *)arena_alloc(32, 1);
    char local[32];
    char *p = buf ? buf : local;
    int i = 0;
    unsigned long uv;
    if (v < 0) {
        io_putc('-');
        uv = (unsigned long)(-(v + 1)) + 1UL;
    } else {
        uv = (unsigned long)v;
    }
    if (uv == 0) {
        io_putc('0');
        return;
    }
    while (uv > 0) {
        p[i++] = (char)('0' + (uv % 10));
        uv /= 10;
    }
    while (i > 0) {
        io_putc(p[--i]);
    }
}

void io_put_hex(uint64_t v, int digits) {
    static const char hex[] = "0123456789ABCDEF";
    for (int i = digits - 1; i >= 0; i--) {
        io_putc(hex[(v >> (i * 4)) & 0xF]);
    }
}

void arena_init(void) {
    g_arena_off = 0;
}

void *arena_alloc(size_t size, size_t align) {
    if (align == 0) align = 1;
    size_t mask = align - 1;
    size_t aligned = (g_arena_off + mask) & ~mask;
    if (aligned + size > SIB_ARENA_SIZE) {
        io_puts("ERR 0:0 ARENA OVERFLOW\n");
        return NULL;
    }
    void *ptr = SIB_ARENA_BASE + aligned;
    memset(ptr, 0, size);
    g_arena_off = aligned + size;
    return ptr;
}

void arena_reset(void) {
    g_arena_off = 0;
}

size_t arena_used(void) {
    return g_arena_off;
}

char *io_read_file(const char *path, size_t *out_len) {
    if (!g_sib_api || !g_sib_api->fat_load) return NULL;
    char *buf = (char *)arena_alloc(256 * 1024 + 4, 4);
    if (!buf) return NULL;
    int32_t res = g_sib_api->fat_load(path, buf, 256 * 1024);
    if (res < 0) return NULL;
    buf[res] = '\n';
    buf[res + 1] = '\0';
    if (out_len) *out_len = (size_t)res;
    return buf;
}

int io_write_file(const char *path, const void *data, size_t len) {
    if (!g_sib_api || !g_sib_api->fat_save) return -1;
    int32_t res = g_sib_api->fat_save(path, data, (uint32_t)len);
    return (res == 0) ? 0 : -1;
}
