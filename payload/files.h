#ifndef FILES_H
#define FILES_H
#include "siberian_api.h"

/* Файловые команды оболочки. Каждая печатает результат в консоль. */
void cmd_dir (const siberian_api_t *A, const char *path);          /* DIR [путь]        */
void cmd_type(const siberian_api_t *A, const char *name);          /* TYPE имя          */
int  cmd_run (const siberian_api_t *A, const char *line, int quiet); /* RUN имя [параметры]: код возврата программы 1 = перерисовать экран, 2 = выполнить команды из SCRATCH (EDIT F3), 3 = ошибка, иначе 0; -1 = не найдено/не запустилась (при quiet не печатает) */
void cmd_write (const siberian_api_t *A, const char *line);        /* WRITE имя текст   */
void cmd_del   (const siberian_api_t *A, const char *line);        /* DEL имя           */
void cmd_copy  (const siberian_api_t *A, const char *line);        /* COPY из в         */
void cmd_sdtest(const siberian_api_t *A);                          /* SDTEST            */
#endif
