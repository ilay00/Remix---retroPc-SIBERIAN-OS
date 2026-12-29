/* T07: настоящая программа: читает файл README.TXT (создайте его вручную) и печатает число строк; затем ждёт клавишу ESC; возвращает 1 (экран перерисовать).
 * Проверяет вызовы через api: fat_load, con_puts, getkey, ticks_ms, массив на 256 КБ в .bss. Ожидание: "LINES n", затем выход по ESC. */
#include "sibc.h"
static char data[262144];
static void put_num(api_t *api, long v)
{
    char t[24]; int n = 0, i;
    if (v < 0) { api->con_putc('-'); v = -v; }
    do { t[n++] = (char)('0' + v % 10); v /= 10; } while (v);
    for (i = n - 1; i >= 0; i--) api->con_putc(t[i]);
}
int app_main(api_t *api, const char *args)
{
    i32 n = api->fat_load("README.TXT", data, sizeof data);
    int lines = 0, i;
    u32 t0 = api->ticks_ms();
    if (n < 0) { api->con_puts("NO README.TXT\n"); return 3; }
    for (i = 0; i < n; i++) if (data[i] == '\n') lines++;
    api->con_puts("LINES "); put_num(api, lines); api->con_putc('\n');
    api->con_puts("PRESS ESC\n");
    for (;;) {
        int k = api->getkey();
        if (k == KEY_ESC) break;
        if ((u32)(api->ticks_ms() - t0) > 60000u) break;
    }
    return 1;
}
