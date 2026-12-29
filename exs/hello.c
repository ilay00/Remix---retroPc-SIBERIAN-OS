/* HELLO: пример программы для RUN. Печатает приветствие и параметры. */
#include "siberian_api.h"

static void puts_(const siberian_api_t *A, const char *s) { A->con_puts(s); }

static void put_uint(const siberian_api_t *A, uint32_t v)
{
    char t[11]; int n = 0, k = 0; char o[12];
    do { t[n++] = (char)('0' + v % 10); v /= 10; } while (v);
    while (n) o[k++] = t[--n];
    o[k] = 0;
    puts_(A, o);
}

int app_main(const siberian_api_t *A, const char *args)
{
    A->con_color(7);                                   /* жёлтый */
    puts_(A, "HELLO FROM A PROGRAM ON SD!\n");
    A->con_color(14);
    puts_(A, "API V"); put_uint(A, A->version);
    puts_(A, "  SCREEN "); put_uint(A, (uint32_t)A->con_cols());
    puts_(A, "X"); put_uint(A, (uint32_t)A->con_rows()); puts_(A, "\n");
    puts_(A, "UPTIME MS: "); put_uint(A, A->ticks_ms()); puts_(A, "\n");
    if (args && *args) { puts_(A, "ARGS: "); puts_(A, args); puts_(A, "\n"); }
    return 0;                                          /* экран оставить как есть */
}
