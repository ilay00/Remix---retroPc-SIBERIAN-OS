/* STARS: звёздное небо из цветных звёздочек, любая клавиша - выход. Показывает ticks_ms и getkey. */
#include "siberian_api.h"

static uint32_t rng = 1;
static uint32_t rnd(uint32_t n) { rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; return rng % n; }

int app_main(const siberian_api_t *A, const char *args)
{
    int cols = A->con_cols(), rows = A->con_rows();
    uint32_t t = A->ticks_ms(), last = t;
    (void)args;
    rng = t | 1;
    A->con_clear();
    A->con_print_at(0, 0, 1, "STARS - ANY KEY TO EXIT");
    for (;;) {
        if (A->getkey() >= 0) break;
        t = A->ticks_ms();
        if (t - last < 40) continue;                  /* ~25 звёзд в секунду */
        last = t;
        int x = (int)rnd((uint32_t)cols), y = 1 + (int)rnd((uint32_t)(rows - 1));
        static const char glyph[3] = { '.', '*', '+' };
        char s[2]; s[0] = glyph[rnd(3)]; s[1] = 0;
        A->con_print_at(x, y, 1 + (int)rnd(15), s);
    }
    return 1;                                         /* оболочке: перерисовать экран */
}
