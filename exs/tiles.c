/* TILES [ИМЯ]: демо тайлов и спрайтов (API v7). Рыцарь бегает по длинному миру, мир плавно прокручивается по пикселям,
 * собираем монеты, бабочки летают спрайтами. Стрелки: бег, Вверх или Пробел: прыжок, ESC: выход, 1..5: скорость.
 * Без параметров мир строится в программе (200x30 клеток). С параметром ИМЯ уровень читается из файлов ИМЯ.TIL и ИМЯ.MAP на карте
 * (их делает tools/png2tiles.py; тайлы уровня должны начинаться с номера 26 или больше: --first 32).
 * Свойства клеток (блок ATTR в .MAP): твёрдое, опасное (возврат на старт), монета, лестница (Вверх/Вниз), платформа "снизу вверх"
 * (стоять можно, Вниз - спрыгнуть), старт. Мир лежит в памяти D1; на ESP32 каждый кадр уходит сдвиг в пикселях и позиции спрайтов,
 * новый столбец карты - только когда камера переходит границу клетки. Верхняя строка (счёт) не прокручивается и закрывает строку 0 карты. */
#include "siberian_api.h"

#define VIEW_W   38              /* видимых клеток по ширине */
#define ROWS     30
#define WORLD_W  200             /* ширина встроенного мира */
#define WORLD_MAX 1024           /* самый широкий уровень из файла */
#define GROUND   26              /* строка травы */
#define MIN_FIRST 26             /* тайлы уровня из файла не должны задевать рисунки программы (1..25) */

#define A_SOLID  1               /* свойства клеток (как в .MAP, блок ATTR) */
#define A_HAZARD 2
#define A_COIN   4
#define A_LADDER 8
#define A_ONEWAY 16
#define A_START  32

#define TIL_ADDR 0x41000000u     /* SCRATCH: сюда грузятся файлы уровня */
#define MAP_ADDR 0x41010000u
#define MAP_MAXB 0x60000u

#define T_BRICK 1
#define T_GRASS 2
#define T_DIRT  3
#define T_STAR  4
#define T_COIN  5
#define T_HERO_A 16              /* 16..19 кадр A, 20..23 кадр B (2x2 тайла) */
#define T_HERO_B 20
#define T_FLY_A  24
#define T_FLY_B  25

static const siberian_api_t *A;
static uint8_t world[ROWS][WORLD_MAX + VIEW_W + 2];   /* справа запас пустых столбцов: кромка прокрутки за последним столбцом */
static uint8_t attr[ROWS][WORLD_MAX + VIEW_W + 2];
static int world_w = WORLD_W;                          /* ширина мира в клетках */
static int total_coins;
static int start_x, start_y;                           /* где стоит рыцарь в начале и после возвращения (левый верх, мировые пиксели) */
static int pit_kills;                                  /* 1: за нижним краем карты пропасть (уровень из файла) */

/* ---------- рисунки: цифры/буквы = цвет палитры C64 (0 фон/прозрачный, 1 белый, 2 красный, 3 бирюзовый, 4 фиолетовый, 5 зелёный,
 * 6 синий, 7 жёлтый, 8 оранжевый, 9 коричневый, A розовый, B тёмно-серый, C серый, D салатовый, E голубой, F светло-серый) ---------- */
static int hexv(char c) { return c <= '9' ? c - '0' : c - 'A' + 10; }

static void def8(int idx, const char *const rows[8])
{
    uint8_t d[32];
    int y, x;
    for (y = 0; y < 8; y++)
        for (x = 0; x < 8; x += 2) d[y * 4 + x / 2] = (uint8_t)((hexv(rows[y][x]) << 4) | hexv(rows[y][x + 1]));
    A->gfx_tile_def(idx, d);
}

/* картинка 16x16 -> 4 тайла подряд: idx (лево-верх), idx+1 (право-верх), idx+2, idx+3 */
static void def16(int idx, const char *const rows[16])
{
    uint8_t d[32];
    int q, y, x;
    for (q = 0; q < 4; q++) {
        int ox = (q & 1) * 8, oy = (q >> 1) * 8;
        for (y = 0; y < 8; y++)
            for (x = 0; x < 8; x += 2) d[y * 4 + x / 2] = (uint8_t)((hexv(rows[oy + y][ox + x]) << 4) | hexv(rows[oy + y][ox + x + 1]));
        A->gfx_tile_def(idx + q, d);
    }
}

static void define_art(void)
{
    static const char *const brick[8] = { "88898888", "88898888", "99999999", "88888988", "88888988", "99999999", "88898888", "99999999" };
    static const char *const grass[8] = { "D5D5D5D5", "55555555", "95959595", "99999999", "99899999", "99999989", "98999999", "99999899" };
    static const char *const dirt[8]  = { "99999999", "99899999", "99999999", "99999989", "98999999", "99999999", "99999899", "99899999" };
    static const char *const star[8]  = { "00000000", "00010000", "00111000", "00010000", "00000000", "00000000", "00000000", "00000000" };
    static const char *const coin[8]  = { "00788700", "07777870", "77777787", "77777787", "77777787", "77777787", "07777870", "00788700" };
    static const char *const flyA[8]  = { "00000000", "0A0000A0", "AAA00AAA", "AA2002AA", "0AA00AA0", "0A0000A0", "00000000", "00000000" };
    static const char *const flyB[8]  = { "00000000", "000AA000", "00AAAA00", "00A22A00", "00AAAA00", "000AA000", "00000000", "00000000" };
    static const char *const heroA[16] = {
        "0000BBBBBBBB0000", "000BCCCCCFFFB000", "00BCCCCCFFFFFB00", "00BAAAAAAAAAAB00",
        "00BA11AAAA11AB00", "00BA1BAAAA1BAB00", "00BAAAAAAAAAAB00", "000BAAA22AAAB000",
        "000B22222222B000", "00B2EEE22EEE2B00", "00BAEEEEEEEEAB00", "00BAEEEEEEEEAB00",
        "000BBEEEEEEBB000", "0000BB6BB6BB0000", "000BB66BB66BB000", "000BBBB00BBBB000" };
    static const char *const heroB[16] = {
        "0000BBBBBBBB0000", "000BCCCCCFFFB000", "00BCCCCCFFFFFB00", "00BAAAAAAAAAAB00",
        "00BA11AAAA11AB00", "00BA1BAAAA1BAB00", "00BAAAAAAAAAAB00", "000BAAA22AAAB000",
        "000B22222222B000", "00B2EEE22EEE2B00", "00BAEEEEEEEEAB00", "00BAEEEEEEEEAB00",
        "000BBEEEEEEBB000", "0000BB6BB6BB0000", "00BB66B00B66BB00", "00BBBB0000BBBB00" };
    def8(T_BRICK, brick); def8(T_GRASS, grass); def8(T_DIRT, dirt); def8(T_STAR, star); def8(T_COIN, coin);
    def8(T_FLY_A, flyA);  def8(T_FLY_B, flyB);
    def16(T_HERO_A, heroA); def16(T_HERO_B, heroB);
}

/* ---------- мир ---------- */
static void build_world(void)
{
    int c, r, k;
    for (r = 0; r < ROWS; r++) for (c = 0; c < WORLD_W; c++) world[r][c] = 0;
    for (c = 0; c < WORLD_W; c++) {                                  /* земля */
        world[GROUND][c] = T_GRASS;
        for (r = GROUND + 1; r < ROWS; r++) world[r][c] = T_DIRT;
    }
    for (k = 0; k < 11; k++) {                                       /* платформы с монетами */
        int c0 = 10 + k * 17, r0 = 22 - (k % 3), len = 4 + k % 3;
        for (c = c0; c < c0 + len && c < WORLD_W; c++) world[r0][c] = T_BRICK;
        for (c = c0; c < c0 + len && c < WORLD_W; c++) world[r0 - 2][c] = T_COIN;
    }
    for (k = 0; k < 14; k++) {                                       /* ступени из кирпича */
        int c0 = 30 + k * 13;
        for (r = 0; r < 1 + k % 3; r++) for (c = c0; c < c0 + 3 && c < WORLD_W; c++) world[GROUND - 1 - r][c] = T_BRICK;
    }
    for (c = 0; c < WORLD_W; c++) {                                  /* звёзды в небе */
        unsigned h = (unsigned)c * 2654435761u;
        if ((h >> 28) < 3) world[3 + (int)((h >> 8) % 12)][c] = T_STAR;
    }
    world_w = WORLD_W;
    total_coins = 0;
    for (r = 0; r < ROWS; r++) for (c = 0; c < WORLD_W; c++) {
        int t = world[r][c];
        attr[r][c] = (uint8_t)((t == T_BRICK || t == T_GRASS || t == T_DIRT) ? A_SOLID : (t == T_COIN ? A_COIN : 0));
        if (t == T_COIN) total_coins++;
    }
    start_x = 40; start_y = GROUND * 8 - 16;
    pit_kills = 0;
}

static int solid(int c, int r)
{
    if (c < 0 || c >= world_w) return 1;
    if (r < 0) return 0;
    if (r >= ROWS) return pit_kills ? 0 : 1;
    return attr[r][c] & A_SOLID;
}

/* свойство в клетке (мировые клетки), вне карты - ничего */
static int attr_at(int c, int r)
{
    if (c < 0 || c >= world_w || r < 0 || r >= ROWS) return 0;
    return attr[r][c];
}

/* внутри прямоугольника есть клетка с таким свойством? */
static int any_attr(int x, int y, int w, int h, int bit)
{
    int c, r;
    for (r = y >> 3; r <= (y + h - 1) >> 3; r++)
        for (c = x >> 3; c <= (x + w - 1) >> 3; c++)
            if (attr_at(c, r) & bit) return 1;
    return 0;
}

/* платформа "снизу вверх": ноги (дно спрайта на y+16) стоят ровно на её верхней границе */
static int oneway_under(int x, int y)
{
    int b = y + 16, c, r;
    if (b & 7) return 0;
    r = b >> 3;
    for (c = x >> 3; c <= (x + 15) >> 3; c++) {
        int a = attr_at(c, r);
        if ((a & A_ONEWAY) && !(a & A_SOLID)) return 1;
    }
    return 0;
}

static int rd16(const uint8_t *p) { return p[0] | (p[1] << 8); }

/* уровень из файлов ИМЯ.TIL и ИМЯ.MAP; 0 - нет, <0 - ошибка (сообщение уже напечатано). Тайлы определяет gfx_tile_def, поэтому вызывать после gfx_open. */
static int load_level(const char *name, int nlen, int define_now)
{
    const uint8_t *til = (const uint8_t *)(uintptr_t)TIL_ADDR;
    const uint8_t *map = (const uint8_t *)(uintptr_t)MAP_ADDR;
    char path[16];
    int32_t tn, mn;
    int first, count, mw, mh, ro, r, c, i, has_attr, wh;
    for (i = 0; i < nlen; i++) path[i] = name[i];
    path[nlen] = '.'; path[nlen + 1] = 'T'; path[nlen + 2] = 'I'; path[nlen + 3] = 'L'; path[nlen + 4] = 0;
    tn = A->fat_load(path, (void *)(uintptr_t)TIL_ADDR, MAP_ADDR - TIL_ADDR);
    if (tn < 0) { A->con_puts("?CANNOT LOAD "); A->con_puts(path); A->con_puts("\n"); return -1; }
    path[nlen + 1] = 'M'; path[nlen + 2] = 'A'; path[nlen + 3] = 'P';
    mn = A->fat_load(path, (void *)(uintptr_t)MAP_ADDR, MAP_MAXB);
    if (mn < 0) { A->con_puts("?CANNOT LOAD "); A->con_puts(path); A->con_puts("\n"); return -1; }
    if (tn < 8 || til[0] != 'S' || til[1] != 'T' || til[2] != 'I' || til[3] != 'L') { A->con_puts("?BAD TIL FILE\n"); return -1; }
    first = til[4]; count = til[5];
    if (first < 1 || tn < 8 + 32 * count || first + count > 256) { A->con_puts("?BAD TIL FILE\n"); return -1; }
    if (count && first < MIN_FIRST) { A->con_puts("?TILES MUST START AT 26+ (--first 32)\n"); return -1; }
    if (mn < 8 || map[0] != 'S' || map[1] != 'M' || map[2] != 'A' || map[3] != 'P') { A->con_puts("?BAD MAP FILE\n"); return -1; }
    mw = rd16(map + 4); mh = rd16(map + 6); wh = mw * mh;
    if (mw < 1 || mh < 1 || mn < 8 + wh) { A->con_puts("?BAD MAP FILE\n"); return -1; }
    if (mh > ROWS) { A->con_puts("?MAP TOO TALL (MAX 30 ROWS)\n"); return -1; }
    if (mw > WORLD_MAX) { A->con_puts("?MAP TOO WIDE (MAX 1024)\n"); return -1; }
    has_attr = mn >= 8 + 2 * wh + 4 && map[8 + wh] == 'A' && map[9 + wh] == 'T' && map[10 + wh] == 'T' && map[11 + wh] == 'R';
    if (!define_now) return 1;
    for (i = 0; i < count; i++) A->gfx_tile_def(first + i, til + 8 + 32 * i);
    ro = ROWS - mh;                                                   /* низ карты = низ экрана */
    for (r = 0; r < ROWS; r++) for (c = 0; c < mw; c++) { world[r][c] = 0; attr[r][c] = 0; }
    total_coins = 0; start_x = -1; start_y = 0;
    for (r = 0; r < mh; r++) for (c = 0; c < mw; c++) {
        int t = map[8 + r * mw + c];
        int a = has_attr ? map[12 + wh + r * mw + c] : (t ? A_SOLID : 0);
        world[r + ro][c] = (uint8_t)t;
        attr[r + ro][c] = (uint8_t)a;
        if (a & A_COIN) total_coins++;
        if ((a & A_START) && start_x < 0) { start_x = c * 8; start_y = (r + ro + 1) * 8 - 16; }
    }
    world_w = mw;
    pit_kills = 1;
    if (start_x < 0) {                                                /* старта нет: ставим на первую твёрдую клетку в столбцах 5..6 */
        start_x = 40; start_y = 0;
        for (r = 1; r < ROWS; r++) if (solid(5, r) || solid(6, r)) { start_y = r * 8 - 16; break; }
        if (start_y < 0) start_y = 0;
    }
    return 1;
}

/* прямоугольник x,y,w,h (мировые пиксели) упирается в твёрдое? */
static int blocked(int x, int y, int w, int h)
{
    int c, r;
    for (r = y >> 3; r <= (y + h - 1) >> 3; r++)
        for (c = x >> 3; c <= (x + w - 1) >> 3; c++)
            if (solid(c, r)) return 1;
    return 0;
}

/* ---------- вывод ---------- */
static int cam;                                                      /* камера: мировой пиксель у левого края окна */

/* мировой столбец wc нарисовать в окне (индекс на экране = wc - cam/8); строки 1..ROWS-1 (строка 0 - неподвижный счёт) */
static void draw_column(int wc)
{
    uint8_t col[ROWS - 1];
    int r;
    for (r = 1; r < ROWS; r++) col[r - 1] = world[r][wc];
    A->gfx_col(wc - (cam >> 3), 1, col, ROWS - 1);
}

static void draw_all(void)
{
    int r;
    for (r = 1; r < ROWS; r++) A->gfx_row(0, r, &world[r][cam >> 3], VIEW_W + 1);     /* и кромка справа (частично видимый столбец) */
}

static void put_num(char *dst, int v)                                /* десятичное число без ведущих нулей */
{
    char t[8]; int n = 0, i = 0;
    if (v == 0) t[n++] = '0';
    while (v > 0 && n < 7) { t[n++] = (char)('0' + v % 10); v /= 10; }
    while (n) dst[i++] = t[--n];
    dst[i] = 0;
}

static void hud(int coins, int speed)
{
    char b[VIEW_W + 1];
    const char *s = "COINS ";
    int i = 0, k;
    for (; *s; s++) b[i++] = *s;
    put_num(b + i, coins);
    while (b[i]) i++;
    if (total_coins) { b[i++] = '/'; put_num(b + i, total_coins); while (b[i]) i++; }
    s = "  SPEED ";
    for (; *s && i < VIEW_W; s++) b[i++] = *s;
    if (i < VIEW_W) b[i++] = (char)('1' + speed);
    s = " (1-5)  ESC EXIT";
    for (; *s && i < VIEW_W; s++) b[i++] = *s;
    for (k = i; k < VIEW_W; k++) b[k] = ' ';
    b[VIEW_W] = 0;
    A->con_print_at(0, 0, 1, b);
}

static const int8_t SINT[32] = { 0, 3, 6, 9, 11, 13, 14, 15, 15, 15, 14, 13, 11, 9, 6, 3, 0, -3, -6, -9, -11, -13, -14, -15, -15, -15, -14, -13, -11, -9, -6, -3 };

/* Игра идёт шагами по 20 мс = один кадр экрана 50 Гц. Шаги считаем по часам с накоплением остатка:
 * при ровных кадрах это ровно один шаг на кадр (без рывков), при пропущенном кадре - два. */
#define STEP_MS 20

/* Скорость игры: клавиши 1..5 (по умолчанию 3). Положение и скорости в 1/64 точки.
 * Базовые (100%): бег 2.5 т/шаг, прыжок -9.4 т/шаг, тяжесть 0.81 т/шаг^2, предел падения 10 т/шаг.
 * При проценте p скорости идут как p/100, а тяжесть как (p/100)^2 - высота прыжка остаётся той же, просто всё медленнее. */
static const int SPEED_PCT[5] = { 35, 48, 60, 80, 100 };
#define FX 64
#define FXS 6
static int sp_run, sp_jump, sp_grav, sp_fall;
static void set_speed(int lvl)
{
    int p = SPEED_PCT[lvl];
    sp_run  = 160 * p / 100;
    sp_jump = 600 * p / 100;
    sp_grav = (52 * p * p + 5000) / 10000;
    sp_fall = 640 * p / 100;
}

/* спрайт: шлём полный набор параметров только если изменились тайл или флаги, иначе только позицию (6 байт вместо 8) */
static int last_tile[16], last_flags[16];
static void spr(int id, int x, int y, int tile, int flags)
{
    if (tile == last_tile[id] && flags == last_flags[id]) A->gfx_sprite_move(id, x, y);
    else { A->gfx_sprite(id, x, y, tile, flags); last_tile[id] = tile; last_flags[id] = flags; }
}

int app_main(const siberian_api_t *api, const char *args)
{
    uint8_t down[256];
    /* положение рыцаря в 1/64 точки, скорость в 1/64 точки за шаг */
    int xf, yf, vy = 0, speed = 2;
    int px, py, onground = 0, face = 0, moved = 0, dead = 0, nlen = 0;
    int coins = 0, tick = 0, i, quit = 0, hud_dirty = 1;
    int camf;                                                       /* камера в 1/16 точки (плавно догоняет цель) */
    int acc = 0, on_lad = 0, climbing = 0, drop = 0, snap = 0;
    uint32_t last;
    A = api;
    if (A->version < 7) { A->con_puts("?NEED API V7\n"); return 0; }
    for (i = 0; i < 256; i++) down[i] = 0;
    for (i = 0; i < 16; i++) { last_tile[i] = -1; last_flags[i] = -1; }

    set_speed(speed);
    while (args && *args == ' ') args++;
    while (args && args[nlen] && args[nlen] != ' ' && args[nlen] != '.' && nlen < 8) nlen++;
    if (nlen) { if (load_level(args, nlen, 0) < 0) return 3; }        /* сначала проверка файлов: ошибки печатаются в консоль */
    else build_world();
    A->gfx_open();
    A->gfx_split(1);                                                /* верхняя строка - счёт, не едет */
    define_art();
    if (nlen) load_level(args, nlen, 1);                              /* уровень поверх: тайлы начинаются с 26 */
    xf = start_x * FX; yf = start_y * FX;
    cam = 0; camf = 0;
    draw_all();
    last = A->ticks_ms();

    while (!quit) {
        int k, steps, n, sx;
        uint32_t now;

        while ((k = A->getkey()) >= 0) {                            /* нажатия и отпускания */
            if (k == 0x1B) quit = 1;
            else if (k >= '1' && k <= '5') { speed = k - '1'; set_speed(speed); hud_dirty = 1; }
            else if (k & SIB_KEY_RELEASE) down[k & 0x7F] = 0;
            else down[k] = 1;
        }

        now = A->ticks_ms();
        acc += (int)(now - last); last = now;
        steps = (acc + STEP_MS / 2) / STEP_MS;                      /* сколько шагов набежало (с округлением) */
        if (steps > 4) { steps = 4; acc = 0; } else acc -= steps * STEP_MS;
        px = xf >> FXS; py = yf >> FXS;

        while (steps-- > 0) {
            int dxi, dyi;
            tick++;
            moved = 0;
            if (down[SIB_KEY_LEFT])  { xf -= sp_run; face = 1; }
            if (down[SIB_KEY_RIGHT]) { xf += sp_run; face = 0; }
            on_lad = any_attr(px + 4, py + 4, 8, 8, A_LADDER);
            climbing = on_lad && (down[SIB_KEY_UP] || down[SIB_KEY_DOWN]);
            drop = down[SIB_KEY_DOWN] && !on_lad;                      /* Вниз на платформе "снизу вверх" - спрыгнуть */
            /* по X: идём к новому положению по точке, пока не упрёмся */
            dxi = (xf >> FXS) - px;
            for (n = 0; n < (dxi < 0 ? -dxi : dxi); n++) {
                int st = dxi < 0 ? -1 : 1;
                if (blocked(px + st, py, 16, 16)) { xf = px << FXS; break; }
                px += st; moved = 1;
            }
            xf = (px << FXS) | (xf & (FX - 1));
            if ((down[' '] || (down[SIB_KEY_UP] && !on_lad)) && (onground || (on_lad && down[' ']))) { vy = -sp_jump; onground = 0; }
            else if (climbing) { vy = 0; yf += (down[SIB_KEY_DOWN] ? sp_run : 0) - (down[SIB_KEY_UP] ? sp_run : 0); }
            else if (on_lad && vy >= 0) vy = 0;                        /* на лестнице без клавиш: держимся */
            if (!climbing && !(on_lad && vy == 0)) { vy += sp_grav; if (vy > sp_fall) vy = sp_fall; }   /* тяжесть */
            onground = 0;
            yf += vy;
            dyi = (yf >> FXS) - py;
            for (n = 0; n < (dyi < 0 ? -dyi : dyi); n++) {
                int st = dyi < 0 ? -1 : 1;
                if (blocked(px, py + st, 16, 16) || (st > 0 && !drop && !climbing && oneway_under(px, py))) { if (st > 0) onground = 1; vy = 0; yf = py << FXS; break; }
                py += st;
            }
            yf = (py << FXS) | (yf & (FX - 1));
            if (py < 0) { py = 0; vy = 0; yf = 0; }
            if (blocked(px, py + 1, 16, 16) || (!drop && !climbing && oneway_under(px, py))) onground = 1;

            {                                                       /* монета под рыцарем */
                int cc = (px + 8) >> 3, rr = (py + 8) >> 3;
                if (rr >= 0 && rr < ROWS && cc >= 0 && cc < world_w && (attr[rr][cc] & A_COIN)) {
                    attr[rr][cc] &= (uint8_t)~A_COIN;
                    world[rr][cc] = 0;
                    coins++; hud_dirty = 1;
                    if (rr >= 1 && cc - (cam >> 3) >= 0 && cc - (cam >> 3) <= VIEW_W) A->gfx_set(cc - (cam >> 3), rr, 0);
                }
            }
            if (any_attr(px + 3, py + 3, 10, 10, A_HAZARD) || py > ROWS * 8) dead = 1;      /* шипы или пропасть */
            if (dead) {                                             /* вернуться на старт */
                dead = 0; snap = 1; xf = start_x * FX; yf = start_y * FX; vy = 0; onground = 0;
                px = xf >> FXS; py = yf >> FXS;
            }
        }

        /* камера: плавно догоняет точку "рыцарь по центру окна"; ограничена краями мира */
        {
            int target = (px - 144) * 16, nc, old, d, rounds = 0;
            if (target < 0) target = 0;
            if (target > (world_w - VIEW_W) * 8 * 16) target = (world_w - VIEW_W) * 8 * 16;
            if (target < 0) target = 0;                             /* уровень уже окна: стоит на месте */
            if (snap) { camf = target; snap = 0; }                  /* возврат на старт: камера прыгает сразу */
            else {
                camf += (target - camf) / 6;
                if ((target - camf) > 0 && (target - camf) < 6) camf = target;      /* дотягиваем остаток до цели */
                if ((camf - target) > 0 && (camf - target) < 6) camf = target;
            }
            nc = camf >> 4;
            do {                                                    /* за раз не больше 100 точек (предел команды), при прыжке камеры - несколько раз подряд */
                old = cam;
                d = nc - old;
                if (d > 100) d = 100;
                if (d < -100) d = -100;
                if (d) {
                    int oc = old >> 3, ncl;
                    cam = old + d; ncl = cam >> 3;
                    A->gfx_scroll_px(-d, 0);                         /* картинка уезжает навстречу камере */
                    if (ncl > oc) { int w; for (w = oc + VIEW_W + 1; w <= ncl + VIEW_W; w++) draw_column(w); }   /* справа вошли новые столбцы */
                    else if (ncl < oc) { int w; for (w = ncl; w < oc; w++) draw_column(w); }                      /* слева */
                }
            } while (cam != nc && ++rounds < 40);
        }
        sx = px - cam;

        {   /* спрайты */
            int walk = moved && onground ? ((tick >> 2) & 1) : 0;
            int flags = SIB_SPR_VISIBLE | SIB_SPR_W2 | SIB_SPR_H2 | (face ? SIB_SPR_HFLIP : 0);
            spr(0, sx, py, walk ? T_HERO_B : T_HERO_A, flags);
            for (i = 0; i < 3; i++) {                                /* бабочки (над миром: летают независимо от камеры) */
                int bx = 40 + i * 90 + SINT[(tick + i * 9) & 31] * 3;
                int by = 40 + i * 22 + SINT[(tick * 3 / 2 + i * 5 + 8) & 31];
                spr(1 + i, bx, by, ((tick >> 4) & 1) ? T_FLY_A : T_FLY_B, SIB_SPR_VISIBLE);
            }
        }
        if (hud_dirty) { hud(coins, speed); hud_dirty = 0; }
        A->gfx_sync();                                              /* ESP32 принимает кадр и сразу отвечает; рисует по кадровому импульсу */
    }
    A->gfx_close();
    return 1;                                                         /* оболочка перерисует шапку */
}
