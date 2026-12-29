/* sibc.h - заголовок для программ на SibC (подмножество C для Siberian OS).
 * Эквивалент siberian_api.h, но без <stdint.h>: компилятор встраивает этот файл сам (или лежит рядом на карте). */
#ifndef SIBC_H
#define SIBC_H

typedef unsigned char      u8;
typedef unsigned short     u16;
typedef unsigned int       u32;
typedef signed char        i8;
typedef short              i16;
typedef int                i32;
typedef long               i64;     /* long = 64 бита, int = 32 бита, указатель = 64 бита (LP64) */
typedef unsigned long      u64;

typedef struct {
    char name[13]; u32 size; u8 isdir;
} dirent_t;

typedef struct {
    u32 version;
    void (*draw_text)(u16 x, u16 y, u8 r, u8 g, u8 b, const char *s);
    void (*clear)(void);
    int  (*getkey)(void);
    void (*con_open)(int first_row);
    void (*con_clear)(void);
    void (*con_putc)(char c);
    void (*con_puts)(const char *s);
    void (*con_color)(int idx);
    i32  (*fat_load)(const char *path, void *dst, u32 max_bytes);
    int  (*con_cols)(void);
    int  (*con_rows)(void);
    void (*con_print_at)(int col, int row, int color, const char *s);
    u32  (*ticks_ms)(void);
    int  (*fat_dir)(const char *path, int index, dirent_t *e);
    i32  (*fat_save)(const char *path, const void *data, u32 len);
    int  (*fat_delete)(const char *path);
    int  (*sd_selftest)(void);
    void (*gfx_open)(void);
    void (*gfx_close)(void);
    void (*gfx_tile_def)(int idx, const u8 *data32);
    void (*gfx_set)(int col, int row, int tile);
    void (*gfx_row)(int col, int row, const u8 *tiles, int n);
    void (*gfx_col)(int col, int row, const u8 *tiles, int n);
    void (*gfx_fill)(int col, int row, int w, int h, int tile);
    void (*gfx_scroll)(int dcols, int drows);
    void (*gfx_sprite)(int id, int x, int y, int tile, int flags);
    void (*gfx_sprite_move)(int id, int x, int y);
    void (*gfx_sync)(void);
    void (*gfx_scroll_px)(int dx, int dy);
    void (*gfx_split)(int rows);
} api_t;

#define NULL 0
#define KEY_RIGHT 0x1C
#define KEY_LEFT  0x1D
#define KEY_UP    0x1E
#define KEY_DOWN  0x1F
#define KEY_ESC   0x1B

#endif
