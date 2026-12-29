#include <sibc.h>

void put_int(api_t *api, long v) {
    char buf[24];
    int i = 0;
    unsigned long uv;
    if (v < 0) {
        api->con_putc('-');
        uv = (unsigned long)(-(v + 1)) + 1UL;
    } else {
        uv = (unsigned long)v;
    }
    if (uv == 0) {
        api->con_putc('0');
        return;
    }
    while (uv > 0) {
        buf[i++] = (char)('0' + (uv % 10));
        uv /= 10;
    }
    while (i > 0) {
        api->con_putc(buf[--i]);
    }
}

int app_main(api_t *api) {
    int a = 3;
    int b = -42;
    int z = 0;

    api->con_puts("VER=");
    put_int(api, api->version);
    api->con_puts(" A=");
    put_int(api, a);
    api->con_puts(" B=");
    put_int(api, b);
    api->con_puts(" Z=");
    put_int(api, z);
    api->con_puts("\n");

    if (SIBERIAN_API_VERSION != 8) return 1;
    if (SIB_KEY_F3 != 0x13 || SIB_KEY_PGDN != 0x84 || SIB_KEY_RELEASE != 0x80) return 2;
    if ((SIB_SPR_VISIBLE | SIB_SPR_W2 | SIB_SPR_H2) != 0x31) return 3;

    if (api->version >= 8) {
        u8 nop_cmd = 0;
        api->delay_ms(5);
        api->link_div(13);
        api->gfx_raw(&nop_cmd, 0);
        int ack = api->gfx_wait_ack(5);
        (void)ack;
        api->link_reset();
    }

    api->con_puts("T08 V8 OK\n");
    return 0;
}
