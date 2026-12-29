/* T03: if/else, for, while, do-while, break, continue, switch, goto. Ожидание: "T03 OK". */
#include "sibc.h"
static int fails;
static void check(api_t *api, int n, long got, long want)
{
    if (got != want) { fails++; api->con_puts("T03 FAIL "); api->con_putc('0' + n / 10); api->con_putc('0' + n % 10); api->con_putc('\n'); }
}
static int sw(int x)
{
    int r = 0;
    switch (x) {
    case 1: r += 1;            /* проваливание */
    case 2: r += 10; break;
    case 3: r = 300; break;
    default: r = -1;
    }
    return r;
}
int app_main(api_t *api, const char *args)
{
    int i, s = 0;
    for (i = 1; i <= 10; i++) s += i;
    check(api, 1, s, 55);
    s = 0; i = 0;
    while (i < 100) { i++; if (i % 2) continue; if (i > 20) break; s += i; }
    check(api, 2, s, 110);                           /* 2+4+...+20 */
    i = 0; do { i += 3; } while (i < 10);
    check(api, 3, i, 12);
    check(api, 4, sw(1), 11);
    check(api, 5, sw(2), 10);
    check(api, 6, sw(3), 300);
    check(api, 7, sw(9), -1);
    s = 0;
    for (i = 0; i < 5; i++) { int j; for (j = 0; j < 5; j++) { if (j == 3) break; s++; } }
    check(api, 8, s, 15);
    i = 0;
loop:
    i++;
    if (i < 7) goto loop;
    check(api, 9, i, 7);
    if (!fails) api->con_puts("T03 OK\n");
    return fails ? 3 : 0;
}
