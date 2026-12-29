/* Siberian OS: тайлы и спрайты - команды ESP32 (протокол в esp32/gfx_engine.h). */
#include <stdint.h>

extern void uart2_putchar(char c);
extern int  siberian_wait_ack_fast(void);          /* main.c: ждать ACK (0x06), клавиши по пути уходят в очередь */
extern int  siberian_link_cur;                     /* main.c: делитель UART2 (13 = 115200) */
extern void siberian_link_div(int divisor);
extern void siberian_delay_ms(int ms);

static void pc(int v) { uart2_putchar((char)v); }

void siberian_gfx_open(void)  { pc(0x30); pc(1); siberian_wait_ack_fast(); }
void siberian_gfx_close(void)
{
    pc(0x30); pc(0); siberian_wait_ack_fast();
    if (siberian_link_cur != 13) {                  /* быстрый линк (v8) заканчивается вместе с режимом тайлов: ESP32 уже вернул 115200 */
        siberian_link_div(13);
        siberian_delay_ms(20);
    }
}

void siberian_gfx_tile_def(int idx, const uint8_t *d)
{
    int i;
    if (idx < 1 || idx > 255 || !d) return;
    pc(0x31); pc(idx);
    for (i = 0; i < 32; i++) pc(d[i]);
}

void siberian_gfx_set(int col, int row, int tile)
{
    if (col < 0 || row < 0 || col > 255 || row > 255) return;
    pc(0x32); pc(col); pc(row); pc(tile);
}

static void run(int cmd, int col, int row, const uint8_t *t, int n)
{
    if (col < 0 || row < 0 || col > 255 || row > 255 || !t) return;
    while (n > 0) {
        int k = n > 64 ? 64 : n, i;
        pc(cmd); pc(col); pc(row); pc(k);
        for (i = 0; i < k; i++) pc(t[i]);
        t += k; n -= k;
        if (cmd == 0x33) col += k; else row += k;
    }
}
void siberian_gfx_row(int col, int row, const uint8_t *t, int n) { run(0x33, col, row, t, n); }
void siberian_gfx_col(int col, int row, const uint8_t *t, int n) { run(0x34, col, row, t, n); }

void siberian_gfx_fill(int col, int row, int w, int h, int tile)
{
    if (col < 0 || row < 0 || w <= 0 || h <= 0 || col > 255 || row > 255) return;
    if (w > 255) w = 255;
    if (h > 255) h = 255;
    pc(0x35); pc(col); pc(row); pc(w); pc(h); pc(tile);
}

void siberian_gfx_scroll(int dc, int dr)
{
    if (dc < -127) dc = -127; if (dc > 127) dc = 127;
    if (dr < -127) dr = -127; if (dr > 127) dr = 127;
    pc(0x36); pc(dc); pc(dr);
}

void siberian_gfx_scroll_px(int dx, int dy)
{
    if (dx < -127) dx = -127; if (dx > 127) dx = 127;
    if (dy < -127) dy = -127; if (dy > 127) dy = 127;
    if (dx == 0 && dy == 0) return;
    pc(0x39); pc(dx); pc(dy);
}

void siberian_gfx_split(int rows)
{
    if (rows < 0) rows = 0; if (rows > 255) rows = 255;
    pc(0x3A); pc(rows);
}

void siberian_gfx_sprite(int id, int x, int y, int tile, int flags)
{
    pc(0x37); pc(id); pc(x >> 8); pc(x); pc(y >> 8); pc(y); pc(tile); pc(flags);
}

void siberian_gfx_sprite_move(int id, int x, int y)
{
    pc(0x38); pc(id); pc(x >> 8); pc(x); pc(y >> 8); pc(y);
}

void siberian_gfx_sync(void) { pc(0x3F); siberian_wait_ack_fast(); }
