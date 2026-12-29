#include "SIBGFX8C.H"

#define TEST_BUF ((u8 *)(u64)0x41000000ULL)

static void print_u32(api_t *api, u32 v) {
    char buf[16];
    int p = 0;
    if (v == 0) { api->con_puts("0"); return; }
    while (v > 0 && p < 15) {
        buf[p++] = (char)('0' + (v % 10));
        v /= 10;
    }
    while (p > 0) {
        char s[2] = { buf[--p], 0 };
        api->con_puts(s);
    }
}

static u32 detect_ddr_mb(void) {
    /* Начало DDR3 на Allwinner D1 = 0x40000000. Проверяем шагом 64 МБ до 1024 МБ */
    u64 base = 0x40000000ULL;
    u32 mb = 64;
    for (; mb <= 1024; mb += 64) {
        volatile u32 *p = (volatile u32 *)(base + (u64)(mb - 1) * 1048576ULL + 0x1000ULL);
        u32 saved = *p;
        *p = 0xA55A1234U;
        if (*p != 0xA55A1234U) break;
        *p = saved;
        /* Проверка на зеркалирование адресов (алиасинг 512 МБ на 1024 МБ) */
        if (mb > 64) {
            volatile u32 *p0 = (volatile u32 *)(base + 0x1000ULL);
            u32 s0 = *p0;
            *p = 0x55AA9876U;
            int aliased = (*p0 == 0x55AA9876U);
            *p = saved;
            *p0 = s0;
            if (aliased) break;
        }
    }
    return mb - 64;
}

int app_main(api_t *api) {
    api->con_puts("=== D1 HARDWARE & DDR3 INFO ===\n");

    /* 1. Определение объёма DDR3 */
    u32 ddr_mb = detect_ddr_mb();
    api->con_puts("1. DDR3 RAM SIZE: ");
    print_u32(api, ddr_mb);
    api->con_puts(" MB (0x40000000)\n");

    /* 2. Быстрый 64-битный тест пропускной способности DDR3 (1 МБ) */
    u64 *src64 = (u64 *)TEST_BUF;
    u64 *dst64 = (u64 *)(TEST_BUF + 65536);
    for (int i = 0; i < 8192; i++) src64[i] = 0x1122334455667788ULL;
    u32 t0 = api->ticks_ms();
    for (int pass = 0; pass < 16; pass++) {
        for (int i = 0; i < 8192; i++) dst64[i] = src64[i];
    }
    u32 t_ddr = api->ticks_ms() - t0;
    if (t_ddr == 0) t_ddr = 1;
    api->con_puts("2. DDR3 64-BIT 1MB: ");
    print_u32(api, t_ddr);
    api->con_puts(" MS (");
    print_u32(api, 1024000U / t_ddr);
    api->con_puts(" KB/S)\n");

    /* 3. Тест SD-карты (запись и чтение 32 KB) */
    u8 *src = TEST_BUF;
    u8 *dst = TEST_BUF + 65536;
    t0 = api->ticks_ms();
    int wr_ok = api->fat_save("BENCH.TMP", src, 32768);
    u32 t_wr = api->ticks_ms() - t0;
    if (t_wr == 0) t_wr = 1;

    t0 = api->ticks_ms();
    i32 rd_sz = api->fat_load("BENCH.TMP", dst, 32768);
    u32 t_rd = api->ticks_ms() - t0;
    if (t_rd == 0) t_rd = 1;

    if (wr_ok == 0 && rd_sz == 32768) {
        api->con_puts("3. SD WRITE 32K: ");
        print_u32(api, t_wr);
        api->con_puts(" MS (");
        print_u32(api, 32000U / t_wr);
        api->con_puts(" KB/S)\n");

        api->con_puts("4. SD READ  32K: ");
        print_u32(api, t_rd);
        api->con_puts(" MS (");
        print_u32(api, 32000U / t_rd);
        api->con_puts(" KB/S)\n");
    } else {
        api->con_puts("3. SD TEST ERROR!\n");
    }

    api->con_puts("DONE! PRESS ANY KEY...\n");
    while (api->getkey() < 0) {}
    return 0;
}
