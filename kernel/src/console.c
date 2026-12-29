/* Siberian OS: консоль поверх текстового режима ESP32. */
#include "console.h"

static int row0, cx, cy;
static uint8_t cur = 14;                 /* светло-синий, как на C64 */

int con_cols(void) { return siberian_txt_cols; }
int con_rows(void) { return siberian_txt_rows; }
void con_color(int idx) { cur = (uint8_t)(idx & 15); }

static void sync(void)
{
    if (cy >= siberian_txt_rows) cy = siberian_txt_rows - 1;
    if (cy < row0) cy = row0;
    if (cx >= siberian_txt_cols) cx = siberian_txt_cols - 1;
}

void con_clear(void)
{
    cx = 0; cy = row0;
    sync();
    siberian_gpu_txt_clear(row0, siberian_txt_rows - row0);
}

void con_open(int first_row)
{
    row0 = first_row < 0 ? 0 : first_row;
    con_clear();
}

static void newline(void)
{
    cx = 0;
    if (cy + 1 < siberian_txt_rows) cy++;
    else siberian_gpu_txt_scroll(row0, siberian_txt_rows, 1);
}

void con_putc(char c)
{
    sync();
    if (c == '\n') { newline(); return; }
    if (c == '\r') { cx = 0; return; }
    if (c == '\b') {
        if (cx > 0) { cx--; siberian_gpu_txt_puts(cx, cy, cur, " ", 1); }
        return;
    }
    if (c < 0x20 || c >= 0x7F) return;
    siberian_gpu_txt_puts(cx, cy, cur, &c, 1);
    if (++cx >= siberian_txt_cols) newline();
}

void con_puts(const char *s)
{
    char b[48];
    int n = 0, sx;
    sync();
    sx = cx;
    for (; *s; s++) {
        char c = *s;
        if (c >= 0x20 && c < 0x7F) {
            b[n++] = c; cx++;
            if (cx >= siberian_txt_cols || n >= 40) {
                siberian_gpu_txt_puts(sx, cy, cur, b, n); n = 0;
                if (cx >= siberian_txt_cols) newline();
                sx = cx;
            }
        } else {
            if (n) { siberian_gpu_txt_puts(sx, cy, cur, b, n); n = 0; }
            con_putc(c);
            sx = cx;
        }
    }
    if (n) siberian_gpu_txt_puts(sx, cy, cur, b, n);
}

/* Текст прямо в клетки экрана (для игр): курсор и прокрутка не затрагиваются */
void con_print_at(int col, int row, int color, const char *s)
{
    char b[40];
    int n = 0;
    if (row < 0 || row >= siberian_txt_rows || col < 0) return;
    for (; *s && col + n < siberian_txt_cols; s++) {
        char c = *s;
        b[n++] = (c >= 0x20 && c < 0x7F) ? c : ' ';
        if (n == 40) { siberian_gpu_txt_puts(col, row, color & 15, b, n); col += n; n = 0; }
    }
    if (n) siberian_gpu_txt_puts(col, row, color & 15, b, n);
}
