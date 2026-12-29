#include <sibc.h>
const api_t *g_api = NULL;
int app_main(const api_t *api, const char *args) {
    g_api = api;
    if (!g_api) return 10;
    g_api->con_puts("ARGS=[");
    g_api->con_puts(args ? args : "NULL");
    g_api->con_puts("]\n");
    char *p = (char *)0x41F00000ULL;
    *p = 'X';
    if (*p != 'X') return 11;
    g_api->con_puts("PTR OK\n");
    return 0;
}
