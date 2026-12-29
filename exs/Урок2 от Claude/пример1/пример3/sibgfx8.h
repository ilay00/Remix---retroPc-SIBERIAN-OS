/* sibgfx8.h - графика Siberian OS v8 для программ на C (нужно ядро API v8).
 *
 * Подключать после siberian_api.h:   #include "siberian_api.h"
 *                                    #include "sibgfx8.h"
 * Одна единица трансляции: вся библиотека статическая и лежит в заголовке.
 *
 * Что даёт движок v8 (ESP32 как видеочип):
 *   - фоновые тайлы: до 1023 (4 страницы по 255), карта до 79x61 клеток, плавная прокрутка по пикселям, неподвижная шапка (HUD);
 *   - ОТДЕЛЬНЫЙ банк тайлов спрайтов: 1024 тайла (память не делится с фоном);
 *   - до 64 спрайтов, каждый от 8x8 до 32x32 (в тайлах 1..4 x 1..4), зеркала по X и Y;
 *   - приоритет: спрайт "за фоном" (виден только там, где под ним цвет 0 фона) - деревья, стены, колонны;
 *   - палитры спрайтов (8 штук): один рисунок разными цветами (враги, вспышка попадания);
 *   - набор цветов: яркий / C64 Pepto / C64 Colodore (F8 на клавиатуре или sg8_palset);
 *   - быстрый линк D1<->ESP32 до 1500000 бод (13x быстрее обычного): 64 спрайта за кадр;
 *   - (v9) полосы параллакса: до 3 горизонтальных полос окна прокручиваются каждая со своей скоростью (sg8_band, sg8_bscroll).
 *
 * Правила:
 *   1. Сначала sg8_init(api); если вернулся не 0 - ядро старое (нужно обновить).
 *   2. sg8_open() включает режим тайлов; sg8_link(4) пробует самую быструю скорость (вернёт номер скорости, 0 = осталась обычная).
 *      В конце sg8_close() - линк сам вернётся на 115200. Если программа упала, оболочка вернёт линк сама.
 *   3. Кадр = команды рисования + sg8_sync(). Библиотека сама подставляет sync, если за кадр накопилось слишком много байт
 *      (ESP32 принимает без подтверждений только около 2 КБ).
 *   4. Размеры спрайтов только растут (FabGL выделяет память при привязке): до игры покажите невидимыми спрайты максимального размера
 *      (sg8_spr_reserve), иначе при первом появлении большого спрайта будет одна медленная пауза.
 *
 * Тайл: 32 байта, 8 строк по 4 байта, в байте две точки (старшая половина - левая), цвет 0 = фон/прозрачно, 1..15 = палитра.
 */
#ifndef SIBGFX8_H
#define SIBGFX8_H
#include <stdint.h>
#include "siberian_api.h"

#define SG8_VISIBLE 0x01
#define SG8_HFLIP   0x02
#define SG8_VFLIP   0x04
#define SG8_BEHIND  0x08          /* за фоном: виден только над цветом 0 фона */

#define SG8_NSPR    64
#define SG8_FLOW_BYTES 1500       /* больше этого за кадр на быстром линке - вставляем sync */

static const siberian_api_t *sg8_a;
static int      sg8_speed;                      /* 0 = 115200, 1..4 = 250K 500K 750K 1.5M */
static unsigned sg8_since;                      /* байтов отправлено с последнего sync (для контроля потока) */
static unsigned sg8_total;                      /* байтов отправлено всего (для статистики) */
#define SG8_ADD(n) do { unsigned sg8_n_ = (unsigned)(n); sg8_since += sg8_n_; sg8_total += sg8_n_; } while (0)
static int      sg8_page_cur;
static uint8_t  sg8_sflags[SG8_NSPR], sg8_ssize[SG8_NSPR];   /* тень спрайтов: флаги и байт размера/палитры (для sg8_spr_hide, sg8_spr_set_flags) */

static inline int sg8_init(const siberian_api_t *a)
{
    sg8_a = a; sg8_speed = 0; sg8_since = 0; sg8_total = 0; sg8_page_cur = 0;
    for (int i = 0; i < SG8_NSPR; i++) { sg8_sflags[i] = 0; sg8_ssize[i] = 0; }
    return a->version >= 8 ? 0 : -1;
}

/* ---- базовое ---- */
static inline void sg8_sync(void) { sg8_a->gfx_sync(); sg8_since = 0; }

static inline void sg8_raw(const uint8_t *b, int n)
{
    if (sg8_speed && sg8_since + (unsigned)n > SG8_FLOW_BYTES) sg8_sync();    /* ESP32 успевает принять не больше кадра за раз */
    sg8_a->gfx_raw(b, n);
    SG8_ADD((unsigned)n);
}

static inline void sg8_open(void)  { sg8_a->gfx_open(); sg8_since = 0; sg8_page_cur = 0; for (int i = 0; i < SG8_NSPR; i++) { sg8_sflags[i] = 0; sg8_ssize[i] = 0; } }
static inline void sg8_close(void) { sg8_a->gfx_close(); sg8_speed = 0; sg8_since = 0; }   /* ядро само вернёт 115200 */

/* ---- быстрый линк ----
 * Пробует скорости от top (4 = 1.5M, 3 = 750K, 2 = 500K, 1 = 250K) вниз: смена, подтверждение, проверка 4 блоков по 200 байт.
 * Возвращает выбранную скорость (0 = осталось 115200). Вызывать после sg8_open(). */
static const uint8_t sg8_divs[5] = { 13, 6, 3, 2, 1 };

static inline int sg8_try(int idx)
{
    uint8_t c[3] = { 0x47, (uint8_t)idx, (uint8_t)(idx ^ 0xA5) };
    sg8_a->gfx_raw(c, 3);
    if (sg8_a->gfx_wait_ack(100) != 0) return -1;             /* старый скетч ESP32 не знает LINK */
    sg8_a->link_div(sg8_divs[idx]);
    sg8_a->delay_ms(3);
    {
        uint8_t l[2] = { 0x48, 0x5A };
        sg8_a->gfx_raw(l, 2);
        if (sg8_a->gfx_wait_ack(60) != 0) {                   /* ESP32 не услышал нас на новой скорости: он вернётся на 115200 сам */
            sg8_a->link_div(13);
            sg8_a->delay_ms(450);
            return -1;
        }
    }
    {
        uint8_t blk[204];
        uint32_t seed = 12345u + (uint32_t)idx;
        for (int b = 0; b < 4; b++) {
            unsigned sum = 200;
            blk[0] = 0x49; blk[1] = 200;
            for (int i = 0; i < 200; i++) { seed = seed * 1103515245u + 12345u; blk[2 + i] = (uint8_t)(seed >> 16); sum += blk[2 + i]; }
            blk[202] = (uint8_t)sum;
            sg8_a->gfx_raw(blk, 203);
            if (sg8_a->gfx_wait_ack(60) != 0) {
                uint8_t back[3] = { 0x47, 0, 0xA5 };         /* линк шумит: просим вернуться (пока ESP32 ещё слышит нас) */
                sg8_a->gfx_raw(back, 3);
                if (sg8_a->gfx_wait_ack(100) == 0) { sg8_a->link_div(13); sg8_a->delay_ms(20); }
                else { sg8_a->link_div(13); sg8_a->delay_ms(2700); }   /* иначе ESP32 вернётся сам, когда мы замолчим */
                return -1;
            }
        }
    }
    sg8_speed = idx;
    return 0;
}

static inline int sg8_link(int top)
{
    if (top > 4) top = 4;
    for (int i = top; i >= 1; i--) if (sg8_try(i) == 0) return i;
    return 0;
}

/* перейти на скорость idx (0 = 115200, 1..4); возвращает фактическую */
static inline int sg8_set_link(int idx)
{
    if (idx == sg8_speed) return idx;
    if (idx == 0) {
        uint8_t back[3] = { 0x47, 0, 0xA5 };
        sg8_a->gfx_raw(back, 3);
        if (sg8_a->gfx_wait_ack(100) == 0) { sg8_a->link_div(13); sg8_a->delay_ms(20); }
        else { sg8_a->link_div(13); sg8_a->delay_ms(2700); }
        sg8_speed = 0; sg8_since = 0;
        return 0;
    }
    if (sg8_try(idx) == 0) return idx;
    sg8_speed = 0;
    return 0;
}

static inline const char *sg8_speed_name(void)
{
    static const char *n[5] = { "115200", "250000", "500000", "750000", "1500000" };
    return n[sg8_speed];
}

/* ---- фон ---- */
static inline void sg8_bg_page(int p)                      /* страница фоновых тайлов 0..3 для sg8_bg_def/set/row/col/fill */
{
    uint8_t c[2] = { 0x45, (uint8_t)(p & 3) };
    sg8_page_cur = p & 3;
    sg8_raw(c, 2);
}
static inline void sg8_bg_def(int idx, const uint8_t *d32) { sg8_a->gfx_tile_def(idx, d32); SG8_ADD(34); }   /* idx 1..255 в текущей странице */
static inline void sg8_set(int c, int r, int t)            { sg8_a->gfx_set(c, r, t); SG8_ADD(4); }
static inline void sg8_row(int c, int r, const uint8_t *t, int n) { sg8_a->gfx_row(c, r, t, n); SG8_ADD((unsigned)n + 4); }
static inline void sg8_col(int c, int r, const uint8_t *t, int n) { sg8_a->gfx_col(c, r, t, n); SG8_ADD((unsigned)n + 4); }
static inline void sg8_fill(int c, int r, int w, int h, int t)    { sg8_a->gfx_fill(c, r, w, h, t); SG8_ADD(6); }
static inline void sg8_scroll_px(int dx, int dy)           { sg8_a->gfx_scroll_px(dx, dy); SG8_ADD(3); }
static inline void sg8_split(int rows)                     { sg8_a->gfx_split(rows); }

/* ---- полосы параллакса (движок v9, нужен скетч ESP32 v9; ядро не меняется) ----
 * sg8_band(id, r0, r1): полоса id (1..3) = строки r0..r1-1 окна прокрутки. Полоса едет только по горизонтали и со своей скоростью.
 *                       Остальные строки окна - основной слой (id 0). Вызывать сразу после sg8_open() и sg8_split(), до рисования фона.
 *                       sg8_band(0, 0, 0) убирает все полосы. Пока полосы есть, вертикальной прокрутки нет (dy игнорируется).
 * sg8_bscroll(id, dx):  слой id (0 основной, 1..3 полоса) уезжает на dx пикселей вправо (-127..127). Край, открывшийся при смене клетки
 *                       (столбец 0 или cols), дорисуйте как обычно: sg8_col/sg8_set по строкам этого слоя.
 * Типично: небо = полоса 1 (скорость 1/4), деревья = полоса 2 (1/2), земля = основной слой (1). */
static inline void sg8_band(int id, int r0, int r1)
{
    uint8_t b[4] = { 0x4A, (uint8_t)id, (uint8_t)r0, (uint8_t)r1 };
    sg8_raw(b, 4);
}
static inline void sg8_bscroll(int id, int dx)
{
    uint8_t b[3] = { 0x4B, (uint8_t)id, (uint8_t)dx };
    sg8_raw(b, 3);
}

/* ---- спрайты ---- */
static inline void sg8_stile(int idx, const uint8_t *d32)  /* тайл банка спрайтов 0..1023 */
{
    uint8_t b[35];
    b[0] = 0x40; b[1] = (uint8_t)(idx >> 8); b[2] = (uint8_t)idx;
    for (int i = 0; i < 32; i++) b[3 + i] = d32[i];
    sg8_raw(b, 35);
}

static inline uint8_t sg8_sz(int w, int h, int pal) { return (uint8_t)(((w - 1) & 3) | (((h - 1) & 3) << 2) | ((pal & 7) << 4)); }

/* показать/обновить спрайт: тайлы tile, tile+1.. идут по строкам; w,h - размер в тайлах (1..4); pal - палитра спрайта 0..7 */
static inline void sg8_spr(int id, int x, int y, int tile, int flags, int w, int h, int pal)
{
    uint8_t b[10];
    if ((unsigned)id >= SG8_NSPR) return;
    sg8_sflags[id] = (uint8_t)flags; sg8_ssize[id] = sg8_sz(w, h, pal);
    b[0] = 0x41; b[1] = (uint8_t)id; b[2] = (uint8_t)(x >> 8); b[3] = (uint8_t)x; b[4] = (uint8_t)(y >> 8); b[5] = (uint8_t)y;
    b[6] = (uint8_t)(tile >> 8); b[7] = (uint8_t)tile; b[8] = (uint8_t)flags; b[9] = sg8_ssize[id];
    sg8_raw(b, 10);
}
static inline void sg8_spr_move(int id, int x, int y)      { sg8_a->gfx_sprite_move(id, x, y); SG8_ADD(6); }
static inline void sg8_spr_tile(int id, int tile)          /* только тайл (анимация) */
{
    uint8_t b[4] = { 0x42, (uint8_t)id, (uint8_t)(tile >> 8), (uint8_t)tile };
    if ((unsigned)id >= SG8_NSPR) return;
    sg8_raw(b, 4);
}
static inline void sg8_spr_set_flags(int id, int flags)    /* флаги, размер и палитра остаются */
{
    uint8_t b[4] = { 0x43, (uint8_t)id, (uint8_t)flags, 0 };
    if ((unsigned)id >= SG8_NSPR) return;
    sg8_sflags[id] = (uint8_t)flags; b[3] = sg8_ssize[id];
    sg8_raw(b, 4);
}
static inline void sg8_spr_hide(int id)                    { if ((unsigned)id < SG8_NSPR) sg8_spr_set_flags(id, sg8_sflags[id] & ~SG8_VISIBLE); }
static inline void sg8_spr_show(int id)                    { if ((unsigned)id < SG8_NSPR) sg8_spr_set_flags(id, sg8_sflags[id] | SG8_VISIBLE); }
static inline void sg8_spr_pal(int id, int pal)            /* сменить палитру спрайта */
{
    uint8_t b[4] = { 0x43, (uint8_t)id, 0, 0 };
    if ((unsigned)id >= SG8_NSPR) return;
    sg8_ssize[id] = (uint8_t)((sg8_ssize[id] & 0x0F) | ((pal & 7) << 4));
    b[2] = sg8_sflags[id]; b[3] = sg8_ssize[id];
    sg8_raw(b, 4);
}
static inline void sg8_spr_reserve(int id, int w, int h)   /* зарезервировать слот под размер w x h тайлов (спрайт невидим) */
{
    sg8_spr(id, 0, 0, 0, 0, w, h, 0);
}

/* палитра спрайта n (0..7): map[i] - какой цвет (0..15) рисовать вместо цвета i. map[0] игнорируется; map[i]=0 - точка прозрачна */
static inline void sg8_pal_def(int n, const uint8_t *map16)
{
    uint8_t b[18];
    b[0] = 0x44; b[1] = (uint8_t)(n & 7);
    for (int i = 0; i < 16; i++) b[2 + i] = map16[i] & 15;
    sg8_raw(b, 18);
}
/* палитра "замена одного цвета другим": from -> to (остальные цвета как есть) */
static inline void sg8_pal_swap1(int n, int from, int to)
{
    uint8_t m[16];
    for (int i = 0; i < 16; i++) m[i] = (uint8_t)i;
    m[from & 15] = (uint8_t)to;
    sg8_pal_def(n, m);
}
/* палитра "всё одним цветом" (вспышка попадания) */
static inline void sg8_pal_flash(int n, int color)
{
    uint8_t m[16];
    m[0] = 0;
    for (int i = 1; i < 16; i++) m[i] = (uint8_t)color;
    sg8_pal_def(n, m);
}

/* набор цветов: 0 яркий, 1 C64 Pepto (мягкий), 2 C64 Colodore */
static inline void sg8_palset(int n) { uint8_t b[2] = { 0x46, (uint8_t)n }; sg8_raw(b, 2); }

/* ---- файлы спрайтов (.SPR, делает tools/png2spr.py) ----
 * sg8_load_spr: прочитать файл в буфер buf (bufsize байт, например SCRATCH 0x41000000), отправить все тайлы в банк спрайтов и заполнить таблицу кадров.
 * Вызывать после sg8_open(). Возврат: число кадров (>=1) или отрицательный код: -1 нет файла/не читается, -2 не формат SSP8, -3 файл не поместился в буфер.
 * Кадр k показывается так:  sg8_spr(id, x, y, out->f[k].tile, SG8_VISIBLE, out->f[k].w, out->f[k].h, 0)   (только первые SG8_MAXFRAMES кадров попадают в таблицу,
 * но тайлы грузятся все: остальные кадры можно вычислить как first + смещение). */
#define SG8_MAXFRAMES 64
typedef struct { uint16_t tile; uint8_t w, h; } sg8_frame_t;
typedef struct { int first, ntiles, nframes, palset; sg8_frame_t f[SG8_MAXFRAMES]; } sg8_sprfile_t;

static inline int sg8_load_spr(const char *path, void *buf, uint32_t bufsize, sg8_sprfile_t *out)
{
    const uint8_t *p = (const uint8_t *)buf;
    int32_t n = sg8_a->fat_load(path, buf, bufsize);
    int nf, nt, first, i;
    if (n < 0) return -1;
    if (n < 10 || p[0] != 'S' || p[1] != 'S' || p[2] != 'P' || p[3] != '8') return -2;
    first = p[4] | (p[5] << 8); nt = p[6] | (p[7] << 8); nf = p[8];
    if (nf < 1 || nt < 1 || first + nt > 1024) return -2;
    if ((uint32_t)n != 10u + 4u * (uint32_t)nf + 32u * (uint32_t)nt) return (uint32_t)n >= bufsize ? -3 : -2;
    out->first = first; out->ntiles = nt; out->nframes = nf; out->palset = p[9];
    for (i = 0; i < nf && i < SG8_MAXFRAMES; i++) {
        const uint8_t *r = p + 10 + 4 * i;
        out->f[i].w = r[0]; out->f[i].h = r[1]; out->f[i].tile = (uint16_t)(r[2] | (r[3] << 8));
    }
    for (i = 0; i < nt; i++) sg8_stile(first + i, p + 10 + 4 * nf + 32 * i);
    return nf;
}

/* ---- файлы фона v8 (.TL8 / .MP8, делает tools/png2bg.py): до 1020 тайлов в 4 страницах по 255 ----
 * Порядковый номер тайла n (1..1020) = страница (n-1)/255, номер на странице (n-1)%255+1. Значение клетки карты (u16) = страница*256 + номер на странице, 0 = пусто.
 * sg8_load_til(path, buf, bufsize, &first): прочитать TL8 в buf, отправить все тайлы на ESP32 (страницы переключаются сами, в конце текущая страница 0).
 *                                           Вызывать после sg8_open(). Возврат: число тайлов (>=1) или -1 нет файла, -2 не формат STL8, -3 не влез в буфер.
 * sg8_load_map(path, buf, bufsize, &w, &h): прочитать MP8 в buf; возврат: указатель на w*h значений u16 внутри buf (строка за строкой) или 0 при ошибке.
 * sg8_row16(c, r, v, n) / sg8_col16(c, r, v, n): как sg8_row / sg8_col, но из значений u16 карты; нули - "пусто на любой странице", разные страницы в одной
 *                                           строке разбиваются на отрезки сами (лишних переключений страниц нет). После вызова текущая страница может быть любой:
 *                                           если рисуете sg8_set/sg8_fill номерами 1..255, сначала sg8_bg_page(нужная). */
static inline int sg8_load_til(const char *path, void *buf, uint32_t bufsize, int *first_out)
{
    const uint8_t *p = (const uint8_t *)buf;
    int32_t n = sg8_a->fat_load(path, buf, bufsize);
    int nt, first, k, pg = -1;
    if (n < 0) return -1;
    if (n < 8 || p[0] != 'S' || p[1] != 'T' || p[2] != 'L' || p[3] != '8') return -2;
    nt = p[4] | (p[5] << 8); first = p[6] | (p[7] << 8);
    if (nt < 1 || first < 1 || first + nt - 1 > 1020) return -2;
    if ((uint32_t)n != 8u + 32u * (uint32_t)nt) return (uint32_t)n >= bufsize ? -3 : -2;
    for (k = 0; k < nt; k++) {
        int o = first + k - 1, page = o / 255, idx = o % 255 + 1;
        if (page != pg) { sg8_bg_page(page); pg = page; }
        if (sg8_speed && sg8_since + 40u > SG8_FLOW_BYTES) sg8_sync();      /* ESP32 принимает не больше кадра за раз */
        sg8_bg_def(idx, p + 8 + 32 * k);
    }
    sg8_bg_page(0);
    if (first_out) *first_out = first;
    return nt;
}

static inline const uint16_t *sg8_load_map(const char *path, void *buf, uint32_t bufsize, int *w, int *h)
{
    const uint8_t *p = (const uint8_t *)buf;
    int32_t n = sg8_a->fat_load(path, buf, bufsize);
    int mw, mh;
    if (n < 8 || p[0] != 'S' || p[1] != 'M' || p[2] != 'P' || p[3] != '8') return 0;
    mw = p[4] | (p[5] << 8); mh = p[6] | (p[7] << 8);
    if (mw < 1 || mh < 1 || (uint32_t)n != 8u + 2u * (uint32_t)mw * (uint32_t)mh) return 0;
    *w = mw; *h = mh;
    return (const uint16_t *)(p + 8);
}

#define SG8_RUN16 96
static inline void sg8_run16(int vertical, int c, int r, const uint16_t *v, int n)
{
    int i = 0;
    while (i < n) {
        uint8_t b[SG8_RUN16];
        int j = i, pg = -1;
        while (j < n && j - i < SG8_RUN16) {
            unsigned t = v[j];
            if (t) { int pp = (int)(t >> 8) & 3; if (pg < 0) pg = pp; else if (pp != pg) break; }
            b[j - i] = (uint8_t)(t & 255);
            j++;
        }
        if (pg >= 0 && pg != sg8_page_cur) sg8_bg_page(pg);
        if (vertical) sg8_col(c, r + i, b, j - i); else sg8_row(c + i, r, b, j - i);
        i = j;
    }
}
static inline void sg8_row16(int c, int r, const uint16_t *v, int n) { sg8_run16(0, c, r, v, n); }
static inline void sg8_col16(int c, int r, const uint16_t *v, int n) { sg8_run16(1, c, r, v, n); }

/* ---- столкновения ---- */
static inline int sg8_hit(int ax, int ay, int aw, int ah, int bx, int by, int bw, int bh)
{
    return ax < bx + bw && bx < ax + aw && ay < by + bh && by < ay + ah;
}

#endif
