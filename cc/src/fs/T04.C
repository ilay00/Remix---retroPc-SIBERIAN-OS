/* T04: массивы, указатели, строки, структуры, глобальные данные с инициализаторами, функции-указатели. Ожидание: "T04 OK". */
#include "sibc.h"
struct pt { int x; int y; };
typedef struct { char tag[4]; struct pt p[3]; u8 flag; long total; } rec_t;

static int fails;
static int table[5] = { 10, 20, 30 };               /* остаток = 0 */
static const char *names[] = { "ONE", "TWO", "THREE" };
static char buf[16];
static struct pt origin = { 5, 6 };
static rec_t rec;

static void check(api_t *api, int n, long got, long want)
{
    if (got != want) { fails++; api->con_puts("T04 FAIL "); api->con_putc('0' + n / 10); api->con_putc('0' + n % 10); api->con_putc('\n'); }
}
static int slen(const char *s) { int n = 0; while (*s++) n++; return n; }
static void scpy(char *d, const char *s) { while ((*d++ = *s++)) ; }
static int add(int a, int b) { return a + b; }
static int mul(int a, int b) { return a * b; }
static int apply(int (*f)(int, int), int a, int b) { return f(a, b); }
static void swap(int *a, int *b) { int t = *a; *a = *b; *b = t; }

int app_main(api_t *api, const char *args)
{
    int i, a = 1, b = 2;
    int *p;
    check(api, 1, table[0] + table[1] + table[2] + table[3] + table[4], 60);
    check(api, 2, slen(names[2]), 5);
    scpy(buf, "HELLO");
    check(api, 3, buf[4], 'O');
    check(api, 4, buf[5], 0);
    check(api, 5, origin.x * 10 + origin.y, 56);
    rec.p[2].y = 77; rec.flag = 255; rec.total = 1L << 33; rec.tag[0] = 'A';
    check(api, 6, rec.p[2].y, 77);
    check(api, 7, rec.flag, 255);
    check(api, 8, rec.total >> 32, 2);
    check(api, 9, sizeof(struct pt), 8);
    check(api, 10, sizeof(rec_t), 40);               /* LP64: tag 0..4, p[3] 4..28, flag 28, выравнивание до 32, total 32..40 */
    p = &table[1];
    check(api, 11, *p, 20);
    check(api, 12, *(p + 1), 30);
    check(api, 13, p[-1], 10);
    check(api, 14, (long)(&table[4] - &table[0]), 4);   /* разность указателей в элементах */
    swap(&a, &b);
    check(api, 15, a * 10 + b, 21);
    check(api, 16, apply(add, 3, 4), 7);
    check(api, 17, apply(mul, 3, 4), 12);
    for (i = 0; i < 5; i++) table[i] = i * i;
    check(api, 18, table[4], 16);
    if (!fails) api->con_puts("T04 OK\n");
    return fails ? 3 : 0;
}
