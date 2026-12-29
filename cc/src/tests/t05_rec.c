/* T05: рекурсия, много аргументов (больше 8 - часть на стеке), локальные массивы, глубина стека. Ожидание: "T05 OK". */
#include "sibc.h"
static int fails;
static void check(api_t *api, int n, long got, long want)
{
    if (got != want) { fails++; api->con_puts("T05 FAIL "); api->con_putc('0' + n / 10); api->con_putc('0' + n % 10); api->con_putc('\n'); }
}
static long fib(int n) { return n < 2 ? n : fib(n - 1) + fib(n - 2); }
static int ack(int m, int n) { if (!m) return n + 1; if (!n) return ack(m - 1, 1); return ack(m - 1, ack(m, n - 1)); }
static int sum10(int a, int b, int c, int d, int e, int f, int g, int h, int i, int j) { return a + 2*b + 3*c + 4*d + 5*e + 6*f + 7*g + 8*h + 9*i + 10*j; }
static int depth(int n) { char pad[64]; pad[0] = (char)n; return n == 0 ? 0 : 1 + depth(n - 1) + (pad[0] - pad[0]); }
static int sieve(int n)
{
    char comp[1000]; int i, j, cnt = 0;
    for (i = 0; i <= n; i++) comp[i] = 0;
    for (i = 2; i <= n; i++) if (!comp[i]) { cnt++; for (j = i * 2; j <= n; j += i) comp[j] = 1; }
    return cnt;
}
int app_main(api_t *api, const char *args)
{
    check(api, 1, fib(20), 6765);
    check(api, 2, ack(2, 3), 9);
    check(api, 3, sum10(1,2,3,4,5,6,7,8,9,10), 385);
    check(api, 4, depth(2000), 2000);                 /* ~200 КБ стека */
    check(api, 5, sieve(999), 168);
    if (!fails) api->con_puts("T05 OK\n");
    return fails ? 3 : 0;
}
