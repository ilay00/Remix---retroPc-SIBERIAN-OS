#ifndef SIBERIAN_API_H
#define SIBERIAN_API_H
#include <stdint.h>

#ifndef SIBERIAN_DIRENT_T
#define SIBERIAN_DIRENT_T
typedef struct { char name[13]; uint32_t size; uint8_t isdir; } siberian_dirent_t;   /* имя "NAME.EXT" */
#endif

/* Таблица функций ядра для программ в DRAM. Ядро передаёт указатель в a0.
 * Первые три поля совпадают с версией 1 — старые программы продолжают работать. */
typedef struct {
    uint32_t version;                                           /* 8 */
    void (*draw_text)(uint16_t x, uint16_t y, uint8_t r, uint8_t g, uint8_t b, const char *s);   /* пиксельный текст */
    void (*clear)(void);                                        /* очистить весь экран (графику и текст) */
    int  (*getkey)(void);                                       /* код клавиши или -1, если нет */
    void (*con_open)(int first_row);                            /* консоль на строках first_row..низ; 0 = весь экран */
    void (*con_clear)(void);
    void (*con_putc)(char c);                                   /* \n \r \b и печатные символы */
    void (*con_puts)(const char *s);
    void (*con_color)(int idx);                                 /* 0..15, палитра C64 */
    int32_t (*fat_load)(const char *path, void *dst, uint32_t max_bytes);  /* размер файла или <0 */
    int  (*con_cols)(void);                                     /* размер текстового экрана (зависит от шрифта) */
    int  (*con_rows)(void);
    /* --- v3 --- */
    void (*con_print_at)(int col, int row, int color, const char *s);   /* текст в клетки (col,row), без курсора и прокрутки */
    uint32_t (*ticks_ms)(void);                                 /* миллисекунды с запуска (обёртка 2^32) */
    /* --- v4: файлы --- */
    int  (*fat_dir)(const char *path, int index, siberian_dirent_t *e);   /* index-й элемент каталога: 0 ок, 1 конец, <0 ошибка */
    int32_t (*fat_save)(const char *path, const void *data, uint32_t len); /* создать/перезаписать файл: 0 ок, <0 ошибка */
    int  (*fat_delete)(const char *path);                                  /* удалить файл: 0 ок, <0 ошибка */
    /* --- v5 --- */
    int  (*sd_selftest)(void);                                             /* проверка записи на SD (сектор 1000): 0 = ок */
    /* --- v6: тайлы и спрайты (ESP32 работает как видеочип). Сетка 8x8 точек, обычно 38x30 клеток (con_cols x 30), цвета 0..15 (0 = фон/прозрачно). --- */
    void (*gfx_open)(void);                                                /* включить режим тайлов: чистый экран, пустая карта, спрайты скрыты */
    void (*gfx_close)(void);                                               /* выйти из режима тайлов (экран пустой, консоль откройте заново: con_open(0)) */
    void (*gfx_tile_def)(int idx, const uint8_t *data32);                  /* картинка тайла 1..255: 32 байта (8 строк по 4 байта, 2 точки в байте, старшая половина - левая точка) */
    void (*gfx_set)(int col, int row, int tile);                           /* клетка карты */
    void (*gfx_row)(int col, int row, const uint8_t *tiles, int n);       /* n тайлов подряд вправо */
    void (*gfx_col)(int col, int row, const uint8_t *tiles, int n);       /* n тайлов подряд вниз */
    void (*gfx_fill)(int col, int row, int w, int h, int tile);           /* прямоугольник одним тайлом */
    void (*gfx_scroll)(int dcols, int drows);                              /* сдвинуть картинку на dcols вправо, drows вниз; освободившиеся клетки пустые, дорисуйте их */
    void (*gfx_sprite)(int id, int x, int y, int tile, int flags);        /* спрайт 0..15: x,y в пикселях (можно отрицательные), тайл, SIB_SPR_* */
    void (*gfx_sprite_move)(int id, int x, int y);                         /* только позиция */
    void (*gfx_sync)(void);                                                /* конец кадра: ESP32 принимает кадр и сразу отвечает (рисует по кадровому импульсу, темп 50 кадров) */
    /* --- v7 --- */
    void (*gfx_scroll_px)(int dx, int dy);                                 /* плавная прокрутка: картинка окна уезжает на dx вправо, dy вниз ПИКСЕЛЕЙ (|d| <= 127).
                                                                              ESP32 помнит тонкий сдвиг 0..7; на границе клетки карта сдвигается, освободившийся край
                                                                              (столбец cols или 0, строка rows или первая строка окна) пустой - дорисуйте его один раз.
                                                                              Карта на 1 столбец шире и на 1 строку выше экрана: gfx_col(cols,...) / gfx_row(...) */
    void (*gfx_split)(int rows);                                           /* первые rows строк (HUD) не прокручиваются; вызвать сразу после gfx_open */
    /* --- v8: сырой канал к ESP32 и скорость линка. Это ПОСЛЕДНЕЕ обязательное обновление ядра для графики: новые команды движка
     * программа формирует сама (sibgfx8.h: банк спрайтов, спрайты до 32x32, приоритет, палитры, страницы тайлов, быстрый линк). --- */
    void (*gfx_raw)(const uint8_t *buf, int n);                            /* отправить n байт в UART2 к ESP32 как есть */
    int  (*gfx_wait_ack)(int timeout_ms);                                  /* ждать ACK (0x06); клавиши по пути уходят в очередь: 0 = получен, -1 = таймаут */
    void (*link_div)(int divisor);                                         /* делитель UART2 (24 МГц / 16 / div): 13=115200, 6=250000, 3=500000, 2=750000, 1=1500000; ждёт конца передачи, чистит приём */
    void (*link_reset)(void);                                              /* вернуть 115200, если был быстрый линк (MODE 0 + делитель 13). Оболочка зовёт после каждой программы */
    void (*delay_ms)(int ms);                                              /* пауза; клавиши и пинги ESP32 в это время обрабатываются */
} siberian_api_t;

/* коды стрелок, приходят из getkey() */
#define SIB_KEY_RIGHT 0x1C
#define SIB_KEY_LEFT  0x1D
#define SIB_KEY_UP    0x1E
#define SIB_KEY_DOWN  0x1F
#define SIB_KEY_DEL   0x7F      /* Delete, Home, End, PgUp, PgDn: приходят от ESP32 с этапа 7 (для редактора) */
#define SIB_KEY_HOME  0x81
#define SIB_KEY_END   0x82
#define SIB_KEY_PGUP  0x83
#define SIB_KEY_PGDN  0x84
/* F1..F4 (F5..F7 служебные, их обрабатывает ESP32) */
#define SIB_KEY_F1    0x11
#define SIB_KEY_F2    0x12
#define SIB_KEY_F3    0x13
#define SIB_KEY_F4    0x14

/* флаги спрайта (gfx_sprite): тайлы 2x2 идут подряд по строкам: t, t+1 / t+2, t+3 */
#define SIB_SPR_VISIBLE 0x01
#define SIB_SPR_HFLIP   0x02
#define SIB_SPR_VFLIP   0x04
#define SIB_SPR_W2      0x10        /* ширина 16 точек */
#define SIB_SPR_H2      0x20        /* высота 16 точек */

/* В режиме тайлов ESP32 присылает и отпускание клавиш: код | 0x80 (стрелки 0x9C..0x9F, пробел 0xA0).
 * Нажатие приходит как обычно (с автоповтором). */
#define SIB_KEY_RELEASE 0x80

#define SIBERIAN_API_VERSION 8
#endif
