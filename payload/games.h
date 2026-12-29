#ifndef GAMES_H
#define GAMES_H
#include "siberian_api.h"

/* Игры SOUP (перенос с ESP32 terminal-версии на C без Arduino).
 * Нужен экран не меньше 38x23 клеток (шрифт по умолчанию 8x8, F6). */
void game_soup1(const siberian_api_t *api);   /* SOUP I   - Cook it!   (выбор ингредиентов) */
void game_soup2(const siberian_api_t *api);   /* SOUP II  - Catch it!  (ловим буквы S-O-U-P) */
void game_soup3(const siberian_api_t *api);   /* SOUP III - Stir it!   (змейка, нужен таймер) */
void game_soup4(const siberian_api_t *api);   /* SOUP IV  - Serve it!  (подай суп гостям!) */

#endif
