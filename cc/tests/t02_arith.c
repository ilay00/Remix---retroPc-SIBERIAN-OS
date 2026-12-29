/* T02: арифметика, приоритеты, сдвиги, знаковость, деление и остаток. Ожидание: "T02 OK" (при ошибке "T02 FAIL n"). */
#include "sibc.h"
static int fails;
static void check(api_t *api, int n, long got, long want)
{
    if (got != want) { fails++; api->con_puts("T02 FAIL "); api->con_putc('0' + n / 10); api->con_putc('0' + n % 10); api->con_putc('\n'); }
}
int app_main(api_t *api, const char *args)
{
    int a = 7, b = 3;
    unsigned u = 0xFFFFFFFFu;
    long big = 1L << 40;
    check(api, 1, a + b * 2, 13);
    check(api, 2, (a + b) * 2, 20);
    check(api, 3, a / b, 2);
    check(api, 4, a % b, 1);
    check(api, 5, -a / b, -2);          /* деление к нулю */
    check(api, 6, -a % b, -1);
    check(api, 7, a << 3, 56);
    check(api, 8, -16 >> 2, -4);        /* арифметический сдвиг для знаковых */
    check(api, 9, u >> 28, 15);         /* логический для беззнаковых */
    check(api, 10, u + 1, 0);           /* перенос 32 бит */
    check(api, 11, big >> 38, 4);       /* 64-битный long */
    check(api, 12, (a & b) | (a ^ b), 7);
    check(api, 13, ~a, -8);
    check(api, 14, !a, 0);
    check(api, 15, !0, 1);
    check(api, 16, a > b && b > 1, 1);
    check(api, 17, a < b || b == 3, 1);
    check(api, 18, a > b ? 100 : 200, 100);
    check(api, 19, (char)300, 44);      /* обрезка до 8 бит со знаком: 300 = 0x12C -> 0x2C */
    check(api, 20, (unsigned char)(-1), 255);
    check(api, 21, (short)70000, 4464);
    check(api, 22, sizeof(int) * 100 + sizeof(long) * 10 + sizeof(char), 481);   /* 4*100 + 8*10 + 1 */
    if (!fails) api->con_puts("T02 OK\n");
    return fails ? 3 : 0;
}
