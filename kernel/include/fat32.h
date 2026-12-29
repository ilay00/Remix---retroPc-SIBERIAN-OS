#ifndef SIBERIAN_FAT32_H
#define SIBERIAN_FAT32_H
#include <stdint.h>

/* FAT32 (чтение и запись). FAT32, секторы по 512 Б, имена 8.3 (длинные имена пропускаются),
 * путь вида "BOOT.BIN" или "GAMES/SNAKE.BIN" (регистр не важен). */
int      siberian_fat_mount(void);                       /* 0 = ок, <0 = ошибка */
int32_t  siberian_fat_load(const char *path, void *dst, uint32_t max_bytes); /* размер файла или <0 */

#ifndef SIBERIAN_DIRENT_T
#define SIBERIAN_DIRENT_T
typedef struct { char name[13]; uint32_t size; uint8_t isdir; } siberian_dirent_t;
#endif
/* index-й элемент каталога path ("" = корень): 0 = ок, 1 = конец списка, <0 = ошибка */
int siberian_fat_dir(const char *path, int index, siberian_dirent_t *out);

/* Создать или перезаписать файл path (имя строго 8.3, каталог должен существовать). 0 = ок */
int32_t siberian_fat_save(const char *path, const void *data, uint32_t len);
/* Удалить файл (каталоги нельзя). 0 = ок */
int     siberian_fat_delete(const char *path);

/* коды: -1 нет карты/чтение, -2 не FAT32, -3 файл не найден, -4 не влезает в max_bytes,
 *       -5 путь/каталог/плохое имя, -6 битая цепочка кластеров; для записи ещё: -4 нет места на карте, -7 запись недоступна */
#endif
