#include <sibc.h>

int app_main(api_t *api) {
    if (api->version < 8) {
        api->con_puts("NEED API V8\n");
        return 1;
    }

    /* 1. Определяем два тайла 8x8 (32 байта каждый, 4 бита на пиксель) */
    u8 tile_bg[32];
    u8 tile_spr[32];
    for (int i = 0; i < 32; i++) {
        tile_bg[i]  = (i & 4) ? 0x66 : 0xB6; /* тёмно-синий / серый узор */
        tile_spr[i] = 0x77;                  /* ярко-жёлтый квадрат */
    }
    /* Рамка внутри спрайта */
    for (int i = 0; i < 4; i++) {
        tile_spr[i] = 0x22;
        tile_spr[28 + i] = 0x22;
    }

    api->gfx_open();
    api->gfx_tile_def(1, tile_bg);
    api->gfx_tile_def(2, tile_spr);

    /* 2. Заполняем тайловый экран */
    api->gfx_fill(0, 0, 40, 30, 1);

    /* 3. Включаем спрайт 0 (увеличенный 2x2) и двигаем его до нажатия ESC */
    int x = 60, y = 50;
    int vx = 2, vy = 2;
    api->gfx_sprite(0, x, y, 2, SIB_SPR_VISIBLE | SIB_SPR_W2 | SIB_SPR_H2);

    for (;;) {
        int k = api->getkey();
        if (k == KEY_ESC) break;

        x += vx;
        y += vy;
        if (x < 8 || x > 280) vx = -vx;
        if (y < 8 || y > 200) vy = -vy;

        api->gfx_sprite_move(0, x, y);
        api->gfx_sync();
        api->delay_ms(16);
    }

    api->gfx_close();
    api->con_open(0);
    api->con_puts("GFXDEMO OK!\n");
    return 0;
}
