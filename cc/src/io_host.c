 


#include "sibc_cc.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define HOST_ARENA_SIZE (16 * 1024 * 1024)

static uint8_t *g_arena = NULL;
static size_t   g_arena_off = 0;

void io_puts(const char *s) {
    fputs(s, stdout);
}

void io_putc(char c) {
    putchar(c);
}

void io_put_int(long v) {
    printf("%ld", v);
}

void io_put_hex(uint64_t v, int digits) {
    printf("%0*llX", digits, (unsigned long long)v);
}

void arena_init(void) {
    if (!g_arena) {
        g_arena = (uint8_t *)malloc(HOST_ARENA_SIZE);
        if (!g_arena) {
            io_puts("ERR 0:0 OUT OF HOST MEMORY\n");
            exit(3);
        }
    }
    g_arena_off = 0;
}

void *arena_alloc(size_t size, size_t align) {
    if (align == 0) align = 1;
    size_t mask = align - 1;
    size_t aligned = (g_arena_off + mask) & ~mask;
    if (aligned + size > HOST_ARENA_SIZE) {
        io_puts("ERR 0:0 ARENA OVERFLOW\n");
        return NULL;
    }
    void *ptr = g_arena + aligned;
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
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz < 0 || sz > 256 * 1024) {
        fclose(f);
        return NULL;
    }
    char *buf = (char *)arena_alloc((size_t)sz + 2, 4);
    if (!buf) {
        fclose(f);
        return NULL;
    }
    size_t n = fread(buf, 1, (size_t)sz, f);
    fclose(f);
    buf[n] = '\n';
    buf[n + 1] = '\0';
    if (out_len) *out_len = n;
    return buf;
}

int io_write_file(const char *path, const void *data, size_t len) {
    FILE *f = fopen(path, "wb");
    if (!f) return -1;
    size_t n = fwrite(data, 1, len, f);
    fclose(f);
    return (n == len) ? 0 : -1;
}
