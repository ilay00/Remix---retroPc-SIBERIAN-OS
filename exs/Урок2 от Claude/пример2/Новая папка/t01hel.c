/* T01: минимальная программа. Ожидание: печатает "T01 OK" и возвращает 0. */
#include "sibc.h"
int app_main(api_t *api, const char *args)
{
    api->con_puts("T01 OK\n");
    return 0;
}
