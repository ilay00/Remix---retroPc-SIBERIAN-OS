// ============================================================================
// SIBERIAN OS — ядро (Allwinner D1, bare-metal)
// Загрузка: BROM -> этот образ в SRAM -> DDR3 -> BOOT.BIN с SD (FAT32) в DRAM -> прыжок.
// ============================================================================
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include "ddr.h"
#include "fat32.h"
#include "console.h"
#include "siberian_api.h"

// ============================================================================
// 1. РЕГИСТРЫ И КОНСТАНТЫ
// ============================================================================
#define PIO_BASE          0x02000000
#define PB_CFG0_REG       (*(volatile uint32_t *)(PIO_BASE + 0x0030))
#define PB_DATA_REG       (*(volatile uint32_t *)(PIO_BASE + 0x0034))
#define PB_PULL0_REG      (*(volatile uint32_t *)(PIO_BASE + 0x0044))

// Команды Smart GPU (ESP32)
#define CMD_CLEAR_SCREEN  0x01
#define CMD_SET_COLOR     0x02
#define CMD_DRAW_TEXT     0x03
#define CMD_DRAW_RECT     0x04

// UART0 (лог в ПК), UART2 (Smart GPU + клавиатура)
#define UART0_BASE        0x02500000
#define UART0_THR         (*(volatile unsigned int *)(UART0_BASE + 0x00))
#define UART0_LSR         (*(volatile unsigned int *)(UART0_BASE + 0x14))
#define UART2_BASE        0x02500800
#define UART2_RBR         (*(volatile unsigned int *)(UART2_BASE + 0x00))
#define UART2_THR         (*(volatile unsigned int *)(UART2_BASE + 0x00))
#define UART2_LSR         (*(volatile unsigned int *)(UART2_BASE + 0x14))

#define CCU_BASE          0x02001000
#define CCU_UART_BGR_REG0 (*(volatile uint32_t *)(CCU_BASE + 0x090C))

// Загрузка программы с SD
#define PAYLOAD_NAME      "BOOT.BIN"
#define PAYLOAD_LBA       256            // запасной путь: сырой сектор, если FAT недоступен
#define PAYLOAD_SECTORS   64
#define PAYLOAD_ADDR      0x40000000u
#define PAYLOAD_MAX       0x100000u      // 1 МБ
#define PAYLOAD_MAGIC     0x30424953u    // "SIB0" по смещению +4

// Раскладка экрана (пиксели; шрифт ESP32 8 пикселей по ширине)
#define BOOT_X_LABEL      25
#define BOOT_X_VALUE      110
#define BOOT_Y0           75             // строки статуса загрузки
#define ROW_H             15
#define BOOT_END_Y        145            // ниже этой строки (пиксели) — запасная консоль

// ============================================================================
// 2. ПРОТОТИПЫ
// ============================================================================
extern void siberian_sd_hardware_init(void);
extern int  siberian_sd_init_card(void);
extern int  siberian_sd_read_sectors(uint32_t lba, uint32_t count, uint8_t *buf);

void siberian_gpu_draw_text(uint16_t x, uint16_t y, uint8_t r, uint8_t g, uint8_t b, const char *text);
void siberian_gpu_clear(void);
void siberian_redraw_static_ui(void);
int siberian_getkey(void);
int siberian_txt_cols = 40, siberian_txt_rows = 30;   // размер текстового экрана (сообщает ESP32)

// ============================================================================
// 3. МАЛЕНЬКИЕ ПОМОЩНИКИ ДЛЯ СТРОК
// ============================================================================
static char hx[9];
static void hex8(uint32_t v) {
    for (int i = 0; i < 8; i++) hx[i] = "0123456789ABCDEF"[(v >> (28 - 4 * i)) & 15];
    hx[8] = 0;
}

static char *sput(char *d, const char *s) { while (*s) *d++ = *s++; *d = 0; return d; }

static char *uput(char *d, uint32_t v) {          // беззнаковое число в десятичном виде
    char t[11]; int n = 0;
    do { t[n++] = (char)('0' + v % 10); v /= 10; } while (v);
    while (n) *d++ = t[--n];
    *d = 0; return d;
}

static char *iput(char *d, int32_t v) {           // со знаком
    if (v < 0) { *d++ = '-'; return uput(d, (uint32_t)(-v)); }
    return uput(d, (uint32_t)v);
}

// ============================================================================
// 4. UART
// ============================================================================
void siberian_dual_uart_init(void) {
    // Такты и сброс UART0 (бит 0/16) и UART2 (бит 2/18)
    CCU_UART_BGR_REG0 |= (1U << 16) | (1U << 0) | (1U << 18) | (1U << 2);
    for (volatile int i = 0; i < 100000; i++) { asm volatile("nop"); }

    uint32_t pb_cfg = PB_CFG0_REG;                 // PB0/PB1 -> функция UART
    pb_cfg &= ~((0xF << 0) | (0xF << 4));
    pb_cfg |= ((7 << 0) | (7 << 4));
    PB_CFG0_REG = pb_cfg;

    const unsigned int divisor = 13;               // 115200
    const uint32_t base[2] = { UART0_BASE, UART2_BASE };
    for (int i = 0; i < 2; i++) {
        volatile unsigned int *u = (volatile unsigned int *)(uintptr_t)base[i];
        u[0x0C / 4] = 0x83;                        // DLAB=1
        u[0x00 / 4] = divisor & 0xFF;
        u[0x04 / 4] = (divisor >> 8) & 0xFF;
        u[0x0C / 4] = 0x03;                        // 8N1
        u[0x04 / 4] = 0x00;
        u[0x08 / 4] = 0x07;                        // FIFO вкл, сброс
    }
    for (volatile int i = 0; i < 4000000; i++) { asm volatile("nop"); }
}

void uart2_putchar(char c) { while (!(UART2_LSR & 0x20)); UART2_THR = (unsigned char)c; }
int  uart2_available(void) { return (UART2_LSR & 0x01); }
char uart2_read_byte(void) { return (char)(UART2_RBR & 0xFF); }

// ============================================================================
// 5. SMART GPU (ESP32)
// ============================================================================
// --- Приём от ESP32: клавиши в очередь, служебные байты разбираем ---
#define KEYQ_SIZE 64
static volatile uint8_t keyq[KEYQ_SIZE];
static volatile uint8_t kq_head = 0, kq_tail = 0;
static int rx_state = 0, rx_a = 0, rx_b = 0;
int siberian_cell_h = 8;                        // высота клетки шрифта в пикселях (сообщает ESP32)

static void rx_byte(uint8_t c) {
    if (rx_state == 1) {                         // 0xF6 cols|0x80 rows|0x80 cellh|0x80
        if (c & 0x80) { rx_a = c & 0x7F; rx_state = 2; return; }
        rx_state = 0;                            // потеряли байт: разбираем c как обычный
    } else if (rx_state == 2) {
        if (c & 0x80) { rx_b = c & 0x7F; rx_state = 3; return; }
        rx_state = 0;
    } else if (rx_state == 3) {
        if (c & 0x80) {
            siberian_txt_cols = rx_a; siberian_txt_rows = rx_b; siberian_cell_h = c & 0x7F;
            rx_state = 0; return;
        }
        rx_state = 0;
    }
    if (c == 0xF6) { rx_state = 1; return; }
    if (c == 0xF5) { uart2_putchar((char)0xF5); return; }      // рукопожатие с ESP32
    if (c == 0x06) return;                                      // чужой ACK
    uint8_t nx = (uint8_t)((kq_head + 1) % KEYQ_SIZE);
    if (nx != kq_tail) { keyq[kq_head] = c; kq_head = nx; }     // клавиша
}

static void rx_poll(void) { while (uart2_available()) rx_byte((uint8_t)uart2_read_byte()); }

int siberian_getkey(void) {
    rx_poll();
    if (kq_head == kq_tail) return -1;
    uint8_t k = keyq[kq_tail];
    kq_tail = (uint8_t)((kq_tail + 1) % KEYQ_SIZE);
    return k;
}

int siberian_wait_ack(void) {
    volatile uint32_t timeout = 0;
    while (timeout < 80000000) {
        if (uart2_available()) {
            uint8_t c = (uint8_t)uart2_read_byte();
            if (c == 0x06) {
                for (volatile int d = 0; d < 100000; d++);
                return 1;
            }
            rx_byte(c);
        }
        timeout++;
    }
    return 0;
}

/* то же, но без паузы после ACK (для покадровой работы с тайлами) */
int siberian_wait_ack_fast(void) {
    volatile uint32_t timeout = 0;
    while (timeout < 80000000) {
        if (uart2_available()) {
            uint8_t c = (uint8_t)uart2_read_byte();
            if (c == 0x06) return 1;
            rx_byte(c);
        }
        timeout++;
    }
    return 0;
}

void siberian_gpu_clear(void) {
    uart2_putchar(CMD_CLEAR_SCREEN);
    siberian_wait_ack();
}

static void siberian_gpu_set_color(uint8_t r, uint8_t g, uint8_t b) {
    uart2_putchar(CMD_SET_COLOR);
    uart2_putchar((char)r); uart2_putchar((char)g); uart2_putchar((char)b);
    siberian_wait_ack();
}

void siberian_gpu_draw_text(uint16_t x, uint16_t y, uint8_t r, uint8_t g, uint8_t b, const char *text) {
    siberian_gpu_set_color(r, g, b);
    uart2_putchar(CMD_DRAW_TEXT);
    uart2_putchar((x >> 8) & 0xFF); uart2_putchar(x & 0xFF);
    uart2_putchar((y >> 8) & 0xFF); uart2_putchar(y & 0xFF);
    for (int i = 0; text[i] != '\0'; i++) uart2_putchar(text[i]);
    uart2_putchar('\n');
    siberian_wait_ack();
}

static void siberian_gpu_draw_rect(uint16_t x1, uint16_t y1, uint16_t x2, uint16_t y2,
                                   uint8_t r, uint8_t g, uint8_t b) {
    siberian_gpu_set_color(r, g, b);
    uart2_putchar(CMD_DRAW_RECT);
    uart2_putchar((x1 >> 8) & 0xFF); uart2_putchar(x1 & 0xFF);
    uart2_putchar((y1 >> 8) & 0xFF); uart2_putchar(y1 & 0xFF);
    uart2_putchar((x2 >> 8) & 0xFF); uart2_putchar(x2 & 0xFF);
    uart2_putchar((y2 >> 8) & 0xFF); uart2_putchar(y2 & 0xFF);
    siberian_wait_ack();
}

// --- Текстовый режим ESP32 ---
void siberian_gpu_txt_puts(int col, int row, int color, const char *s, int n) {
    uart2_putchar(0x10);
    uart2_putchar((char)col); uart2_putchar((char)row); uart2_putchar((char)color); uart2_putchar((char)n);
    for (int i = 0; i < n; i++) uart2_putchar(s[i]);
    siberian_wait_ack();
}
void siberian_gpu_txt_scroll(int top, int bottom, int n) {
    uart2_putchar(0x11); uart2_putchar((char)top); uart2_putchar((char)bottom); uart2_putchar((char)n);
    siberian_wait_ack();
}
void siberian_gpu_txt_clear(int row0, int count) {
    if (count <= 0) return;
    uart2_putchar(0x12); uart2_putchar((char)row0); uart2_putchar((char)count);
    siberian_wait_ack();
}
static void siberian_gpu_txt_query(void) {          // ESP32 ответит 0xF6 cols rows и ACK
    uart2_putchar(0x13);
    siberian_wait_ack();
}

// Рамка и заголовок
void siberian_redraw_static_ui(void) {
    siberian_gpu_draw_rect(5, 5, 310, 230, 255, 255, 255);
    siberian_gpu_draw_rect(5, 25, 310, 25, 255, 255, 255);
    siberian_gpu_draw_text(15, 12, 0, 255, 0, "--- SIBERIAN OS BARE-METAL KERNEL ---");
    siberian_gpu_draw_text(15, 40, 255, 255, 255, "ALLWINNER D1 RISC-V CORE: ONLINE");
    siberian_gpu_draw_text(15, 55, 255, 255, 0, "SMART GPU COPROCESSOR: CONNECTED");
}

static void wait_esp32(void) {
    for (volatile uint32_t t = 0; t < 40000000; t++) {
        if (uart2_available()) {
            if (uart2_read_byte() == (char)0xF5) { uart2_putchar((char)0xF5); break; }
        }
    }
    for (volatile int d = 0; d < 4000000; d++) { asm volatile("nop"); }
}

// Миллисекунды с запуска: CSR time тикает на 24 МГц
uint32_t siberian_ticks_ms(void) {
    uint64_t t;
    __asm__ volatile("rdtime %0" : "=r"(t));
    return (uint32_t)(t / 24000);
}

// ---- v8: сырой канал, ожидание ACK по таймеру, скорость линка ----
int siberian_link_cur = 13;                      // текущий делитель UART2 (13 = 115200)

void siberian_gfx_raw(const uint8_t *buf, int n) {
    while (n-- > 0) uart2_putchar((char)*buf++);
}

int siberian_gfx_wait_ack(int timeout_ms) {
    uint32_t t0 = siberian_ticks_ms();
    for (;;) {
        while (uart2_available()) {
            uint8_t c = (uint8_t)uart2_read_byte();
            if (c == 0x06) return 0;
            rx_byte(c);                          // клавиши и пинги ESP32 обрабатываем по пути
        }
        if ((uint32_t)(siberian_ticks_ms() - t0) >= (uint32_t)timeout_ms) return -1;
    }
}

void siberian_delay_ms(int ms) {
    uint32_t t0 = siberian_ticks_ms();
    while ((uint32_t)(siberian_ticks_ms() - t0) < (uint32_t)ms) rx_poll();
}

void siberian_link_div(int divisor) {
    if (divisor < 1) divisor = 1;
    if (divisor > 255) divisor = 255;
    while (!(UART2_LSR & 0x40)) { }              // TEMT: передатчик пуст (всё, что отправили, ушло на старой скорости)
    volatile unsigned int *u = (volatile unsigned int *)(uintptr_t)UART2_BASE;
    u[0x0C / 4] = 0x83;                          // DLAB=1
    u[0x00 / 4] = divisor & 0xFF;
    u[0x04 / 4] = (divisor >> 8) & 0xFF;
    u[0x0C / 4] = 0x03;                          // 8N1
    siberian_link_cur = divisor;
    u[0x08 / 4] = 0x07;                          // сбросить FIFO: байты, пойманные при переключении, мусор
    while (uart2_available()) (void)uart2_read_byte();
}

void siberian_link_reset(void) {
    if (siberian_link_cur == 13) return;
    uart2_putchar(0x30); uart2_putchar(0);       // MODE 0: ESP32 отвечает ACK и возвращается на 115200 (если ещё на быстрой)
    siberian_gfx_wait_ack(150);
    siberian_link_div(13);
    siberian_delay_ms(20);                       // ESP32 успеет закончить переключение, пока D1 молчит
}

extern int siberian_sd_selftest(void);
extern void siberian_gfx_open(void), siberian_gfx_close(void), siberian_gfx_tile_def(int, const uint8_t *);
extern void siberian_gfx_set(int, int, int), siberian_gfx_row(int, int, const uint8_t *, int), siberian_gfx_col(int, int, const uint8_t *, int);
extern void siberian_gfx_fill(int, int, int, int, int), siberian_gfx_scroll(int, int), siberian_gfx_scroll_px(int, int), siberian_gfx_split(int);
extern void siberian_gfx_sprite(int, int, int, int, int), siberian_gfx_sprite_move(int, int, int), siberian_gfx_sync(void);

// Таблица функций ядра для программ в DRAM (описание в include/siberian_api.h)
static const siberian_api_t siberian_api = {
    SIBERIAN_API_VERSION,
    siberian_gpu_draw_text,
    siberian_gpu_clear,
    siberian_getkey,
    con_open, con_clear, con_putc, con_puts, con_color,
    siberian_fat_load,
    con_cols, con_rows,
    con_print_at, siberian_ticks_ms,
    siberian_fat_dir, siberian_fat_save, siberian_fat_delete,
    siberian_sd_selftest,
    siberian_gfx_open, siberian_gfx_close, siberian_gfx_tile_def, siberian_gfx_set, siberian_gfx_row, siberian_gfx_col,
    siberian_gfx_fill, siberian_gfx_scroll, siberian_gfx_sprite, siberian_gfx_sprite_move, siberian_gfx_sync,
    siberian_gfx_scroll_px, siberian_gfx_split,
    siberian_gfx_raw, siberian_gfx_wait_ack, siberian_link_div, siberian_link_reset, siberian_delay_ms
};

// ============================================================================
// 6. СТРОКИ СТАТУСА ЗАГРУЗКИ:  "МЕТКА:   значение"
// ============================================================================
enum { ST_OK = 0, ST_WARN = 1, ST_FAIL = 2 };

static void boot_label(int row, const char *s) {
    siberian_gpu_draw_text(BOOT_X_LABEL, BOOT_Y0 + row * ROW_H, 255, 255, 255, s);
}

static void boot_value(int row, int state, const char *s) {
    uint8_t r = state == ST_OK ? 0   : 255;
    uint8_t g = state == ST_FAIL ? 60 : (state == ST_WARN ? 160 : 255);
    uint8_t b = state == ST_FAIL ? 60 : 0;
    siberian_gpu_draw_text(BOOT_X_VALUE, BOOT_Y0 + row * ROW_H, r, g, b, s);
}

// ============================================================================
// 7. ЗАГРУЗКА ПРОГРАММЫ С SD И ЗАПУСК
// ============================================================================
// Пауза на экране загрузки: ~BOOT_HOLD_MS мс или до нажатия любой клавиши.
// Время берём из CSR time (24 МГц); если он не тикает — страхует счётчик итераций.
#define BOOT_HOLD_MS 2000
static void boot_hold(void) {
    uint64_t t0, t;
    __asm__ volatile("rdtime %0" : "=r"(t0));
    for (uint32_t i = 0; i < 300000000u; i++) {
        __asm__ volatile("rdtime %0" : "=r"(t));
        if ((t - t0) >= (uint64_t)24000 * BOOT_HOLD_MS) break;
        if ((i & 0xFFF) == 0 && siberian_getkey() >= 0) break;
    }
}

static void siberian_run_payload(int row) {
    char msg[40], *p;

    boot_label(row, PAYLOAD_NAME ":");
    int32_t n = siberian_fat_load(PAYLOAD_NAME, (void *)PAYLOAD_ADDR, PAYLOAD_MAX);
    if (n > 0) {
        p = sput(msg, "FAT32, "); p = uput(p, (uint32_t)n); sput(p, " BYTES");
        boot_value(row, ST_OK, msg);
    } else {
        // запасной путь: сырой сектор PAYLOAD_LBA
        if (siberian_sd_read_sectors(PAYLOAD_LBA, PAYLOAD_SECTORS, (uint8_t *)PAYLOAD_ADDR)) {
            p = sput(msg, "READ ERROR, FAT "); iput(p, n);
            boot_value(row, ST_FAIL, msg);
            return;
        }
        p = sput(msg, "RAW LBA256, FAT "); iput(p, n);
        boot_value(row, ST_WARN, msg);
    }

    if (*(volatile uint32_t *)(PAYLOAD_ADDR + 4) != PAYLOAD_MAGIC) {
        boot_label(row + 1, "PROGRAM:");
        boot_value(row + 1, ST_FAIL, "BAD MAGIC (NOT SIB0)");
        return;
    }

    boot_label(row + 1, "PROGRAM:");
    boot_value(row + 1, ST_OK, "STARTING...");
    boot_hold();

    // код записан процессором: сбросить I-кэш (T-Head icache.iall + fence.i)
    __asm__ volatile(".long 0x0100000b" ::: "memory");
    __asm__ volatile("fence rw, rw\n fence.i" ::: "memory");
    ((void (*)(const siberian_api_t *))PAYLOAD_ADDR)(&siberian_api);

    boot_label(row + 1, "PROGRAM:");
    boot_value(row + 1, ST_OK, "RETURNED");
}

// ============================================================================
// 8. ТОЧКА ВХОДА
// ============================================================================
int main(void) {
    siberian_dual_uart_init();
    wait_esp32();

    siberian_gpu_clear();
    siberian_gpu_txt_query();
    siberian_redraw_static_ui();

    // --- SD-карта (иногда нужна повторная инициализация) ---
    char msg[40], *p;
    boot_label(0, "SD CARD:");
    int ci = -1;
    for (int t = 0; t < 5 && ci != 1; t++) {
        siberian_sd_hardware_init();
        ci = siberian_sd_init_card();
    }
    if (ci == 1) { boot_value(0, ST_OK, "OK"); }
    else { p = sput(msg, "INIT FAIL "); iput(p, ci); boot_value(0, ST_FAIL, msg); }

    // --- DRAM ---
    boot_label(1, "DRAM:");
    int mb = siberian_ddr_init();
    int dram_ok = 0;
    if (mb <= 0) {
        boot_value(1, ST_FAIL, "INIT FAIL");
    } else if (siberian_ddr_test((unsigned)mb) != 0) {
        hex8(siberian_ddr_fail_addr);
        p = sput(msg, "TEST FAIL AT "); sput(p, hx);
        boot_value(1, ST_FAIL, msg);
    } else {
        p = uput(msg, (uint32_t)mb); sput(p, " MB, TEST OK");
        boot_value(1, ST_OK, msg);
        dram_ok = 1;
    }

    // --- Программа с карты ---
    if (ci == 1 && dram_ok) siberian_run_payload(2);

    // --- Подтяжки для опроса USB-A (DP/DM на PB8/PB9) ---
    uint32_t pull = PB_PULL0_REG;
    pull &= ~((0x3 << 16) | (0x3 << 18));
    pull |= ((0x2 << 16) | (0x2 << 18));
    PB_PULL0_REG = pull;

    uint32_t current_tick = 0, connect_filter = 0;

    // --- Запасная консоль под строками статуса: печать клавиш (если программа не запущена/вернулась) ---
    con_open((BOOT_END_Y + siberian_cell_h - 1) / siberian_cell_h);
    con_puts("READY.\n");

    while (1) {
        int k = siberian_getkey();
        if (k >= 0) {
            if (k == '\r') con_putc('\n');
            else if (k == 0x7F) con_putc('\b');
            else con_putc((char)k);
        }

        // Опрос линий USB-A (эксперимент)
        uint32_t port_b = PB_DATA_REG;
        int dp = (port_b >> 8) & 1, dm = (port_b >> 9) & 1;
        if (dm && !dp) { if (connect_filter < 500) connect_filter++; }
        else           { if (connect_filter > 0)   connect_filter--; }

        if (++current_tick % 1500000 == 0 && connect_filter > 300)
            siberian_gpu_draw_text(25, 245, 0, 255, 0, "USB-A: CONNECTED (LOW-SPEED)");
    }
    return 0;
}
