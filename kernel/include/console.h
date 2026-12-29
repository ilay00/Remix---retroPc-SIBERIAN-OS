#ifndef SIBERIAN_CONSOLE_H
#define SIBERIAN_CONSOLE_H
#include <stdint.h>

/* Текстовая консоль. Экран символов хранит ESP32 (текстовый режим): ядро только
 * ведёт курсор и шлёт команды. Размер экрана (cols x rows) сообщает ESP32 и он
 * зависит от выбранного шрифта (F6). */
void con_open(int first_row);
void con_clear(void);
void con_putc(char c);
void con_puts(const char *s);
void con_color(int idx);
int  con_cols(void);
int  con_rows(void);
void con_print_at(int col, int row, int color, const char *s);

/* Предоставляет main.c */
extern int siberian_txt_cols, siberian_txt_rows;
void siberian_gpu_txt_puts(int col, int row, int color, const char *s, int n);
void siberian_gpu_txt_scroll(int top, int bottom, int n);   /* строки [top,bottom) вверх на n */
void siberian_gpu_txt_clear(int row0, int count);
#endif
