 // SPDX-License-Identifier: GPL-3.0-or-later
// Siberian OS: тайлы и спрайты на ESP32 (ESP32 работает как "видеочип" для D1). ПРОТОКОЛ v9.
// Этот файл - чистая логика: приём команд от D1 по байтам, карта тайлов, спрайты, полосы параллакса.
// Он ничего не знает про Arduino и FabGL: рисует через интерфейс GfxBackend (его делает скетч).
// Поэтому его можно проверять на обычном компьютере.
//
// ---- Команды v7 (работают как раньше; байты 0x30..0x3F) ----
//   0x30 MODE   on            on=1 режим тайлов (экран чистый, карта пустая, спрайты скрыты); on=0 назад в текст.   -> ACK
//   0x31 DEF    idx d[32]     картинка фонового тайла: 8x8, 4 бита на точку, 4 байта на строку, старшая половина = левая точка.
//                             idx 1..255 внутри текущей СТРАНИЦЫ (см. BGPAGE); тайл 0 каждой страницы не используется (0 = пусто).
//                             Цвет 0 = фон (у спрайта прозрачный), 1..15 = палитра (как у текста).
//   0x32 SET    x y t         клетка карты (x,y) = тайл t (внутри текущей страницы; t=0 всегда пусто)
//   0x33 ROW    x y n t...    n тайлов подряд вправо
//   0x34 COL    x y n t...    n тайлов подряд вниз
//   0x35 FILL   x y w h t     прямоугольник из тайла t
//   0x36 SCROLL dx dy         сдвинуть картинку на dx столбцов вправо и dy строк вниз (знаковые байты)
//   0x39 SCROLLPX dx dy       то же в ПИКСЕЛЯХ (-127..127), плавно; карта шире экрана на столбец и выше на строку
//   0x3A SPLIT n              первые n строк экрана не прокручиваются (HUD). Вызывать сразу после MODE on.
//   0x37 SPR    id xh xl yh yl t flags    (v7) спрайт id (0..63) из ФОНОВЫХ тайлов страницы 0; flags: 1 видим, 2 зеркало X, 4 зеркало Y, 0x10 ширина 2, 0x20 высота 2
//   0x38 MOVE   id xh xl yh yl            только новая позиция спрайта (любого вида)
//   0x3F SYNC                 дорисовать всё, дождаться кадрового синхроимпульса; ACK
//
// ---- Команды v8 (байты 0x40..0x4F) ----
//   0x40 SDEF   ih il d[32]   тайл БАНКА СПРАЙТОВ ih:il = 0..1023 (отдельная память от фоновых тайлов), формат как у DEF. Цвет 0 = прозрачный.
//   0x41 SPR2   id xh xl yh yl th tl flags sp   спрайт из банка спрайтов:
//                             позиция в пикселях (знаковая, 16 бит), th:tl = первый тайл (0..1023); тайлы идут по строкам: ширина W, высота H
//                             flags: 1 видим, 2 зеркало X, 4 зеркало Y, 8 ЗА ФОНОМ (спрайт виден только там, где под ним цвет фона = 0)
//                             sp: биты 0..1 = ширина-1, 2..3 = высота-1 (в тайлах, до 4x4 = 32x32 точки), 4..6 = номер палитры спрайта 0..7
//   0x42 SPRT   id th tl      только тайл (анимация)                       (размер, флаги, палитра не меняются)
//   0x43 SPRF   id flags sp   только флаги и размер/палитру
//   0x44 SPAL   n m[16]       палитра спрайта n (0..7): цвет точки i заменяется на m[i] (0..15). 0 остаётся прозрачным; m[i]=0 делает точку прозрачной.
//   0x45 BGPAGE p             страница фоновых тайлов 0..3 для DEF/SET/ROW/COL/FILL (по умолчанию 0): фоновых тайлов до 1023
//   0x46 PALSET n             набор цветов: 0 яркий (как раньше), 1 C64 Pepto (мягкий), 2 C64 Colodore (ярче Pepto)
//   0x47 LINK   idx chk       сменить скорость обмена: idx 0..4 (115200,250000,500000,750000,1500000), chk = idx ^ 0xA5.
//                             ESP32: ACK на старой скорости, переключается, ждёт LCONF 0.4 с; нет - возвращается на 115200.
//   0x48 LCONF  0x5A          подтверждение на новой скорости; ESP32 отвечает ACK и закрепляет скорость
//   0x49 LTEST  n d[n] chk    проверка линка на текущей скорости: chk = (сумма d + n) & 255; верно -> ACK, иначе молчим
//
// ---- Команды v9 (байты 0x4A..0x4B): ПОЛОСЫ ПАРАЛЛАКСА ----
//   0x4A BAND   id r0 r1      полоса id (1..3) = строки r0..r1-1 окна прокрутки (r0 не выше SPLIT, по умолчанию 0). Полоса прокручивается ТОЛЬКО по горизонтали и
//                             сама по себе (свой сдвиг), остальные строки окна - "основной слой" (id 0, команды SCROLL/SCROLLPX). id=0 или r0>=r1: убрать все полосы.
//                             Вызывать сразу после MODE on и SPLIT, до рисования: карта строк полосы очищается, сдвиг = 0.
//                             Пока есть хоть одна полоса, вертикальная прокрутка (dy у SCROLL/SCROLLPX) игнорируется.
//   0x4B BSCROLL id dx        сдвинуть слой id (0 = основной, 1..3 = полоса) на dx ПИКСЕЛЕЙ вправо (знаковый байт -127..127), как SCROLLPX по горизонтали.
//                             Карта слоя шире экрана на столбец: край, который открылся при смене клетки, дорисовывает D1 (как при обычной прокрутке).
//   Параллакс: небо/луна = полоса 1 (двигаем на dx/4), деревья = полоса 2 (dx/2), земля = основной слой (dx). Полосы не пересекаются.
// Правило скорости: при выходе из режима тайлов (MODE 0, очистка экрана) ESP32 сам возвращается на 115200; если D1 молчит
// и не отвечает на PING больше 2.5 с - тоже.
//
// Размеры спрайтов только растут: FabGL выделяет буфер под фон при привязке, поэтому спрайт, который стал больше прежнего
// размера слота, требует повторной привязки (редкая пауза в кадр). Чтобы не было пауз в игре, сначала покажите спрайт
// максимального размера невидимым (SPR2 с flags=0), потом играйте.
#pragma once
#include <stdint.h>
#include <string.h>
#include <stdlib.h>

#define GFX_MAXC   80                       // карта: до 79 видимых столбцов + 1 (кромка прокрутки)
#define GFX_MAXR   62                       // до 60 видимых строк + 1
#define GFX_NSPR   64
#define GFX_SPR_T  4                        // спрайт до 4x4 тайлов (32x32 точки)
#define GFX_SPR_PX (GFX_SPR_T * 8)
#define GFX_BG_PAGES 4
#define GFX_BG_TILES (GFX_BG_PAGES * 256)
#define GFX_SPR_TILES 1024
#define GFX_SPR_CHUNK 128                 // банк спрайтов выделяется кусками по 128 тайлов (4 КБ) по мере надобности
#define GFX_SPR_CHUNKS (GFX_SPR_TILES / GFX_SPR_CHUNK)
#define GFX_NPAL   8

#define GFX_C_MODE   0x30
#define GFX_C_DEF    0x31
#define GFX_C_SET    0x32
#define GFX_C_ROW    0x33
#define GFX_C_COL    0x34
#define GFX_C_FILL   0x35
#define GFX_C_SCROLL 0x36
#define GFX_C_SPR    0x37
#define GFX_C_MOVE   0x38
#define GFX_C_SCROLLPX 0x39
#define GFX_C_SPLIT  0x3A
#define GFX_C_SYNC   0x3F
#define GFX_C_SDEF   0x40
#define GFX_C_SPR2   0x41
#define GFX_C_SPRT   0x42
#define GFX_C_SPRF   0x43
#define GFX_C_SPAL   0x44
#define GFX_C_BGPAGE 0x45
#define GFX_C_PALSET 0x46
#define GFX_C_LINK   0x47
#define GFX_C_LCONF  0x48
#define GFX_C_LTEST  0x49
#define GFX_C_FIRST  0x30
#define GFX_C_BAND   0x4A
#define GFX_C_BSCROLL 0x4B
#define GFX_C_LAST   0x4B
#define GFX_NBAND    4                    // слои: 0 = основной, 1..3 = полосы

#define GFX_F_VISIBLE 0x01
#define GFX_F_HFLIP   0x02
#define GFX_F_VFLIP   0x04
#define GFX_F_BEHIND  0x08
#define GFX_F_W2      0x10                  // только для команды v7 SPR
#define GFX_F_H2      0x20

struct GfxBackend {
  virtual void mode(bool on) = 0;                                        // включили/выключили режим тайлов
  virtual void tileChanged(int idx) = 0;                                 // картинка фонового тайла idx (0..1023) новая
  virtual void cell(int col, int row, uint16_t tile) = 0;                // перерисовать одну клетку карты
  virtual void fill(int col, int row, int w, int h, uint16_t tile) = 0;  // перерисовать прямоугольник клеток одним тайлом
  virtual void scrollBand(int id, int dx) { (void)id; (void)dx; }          // v9: сдвинуть полосу id (1..3) на dx пикселей; сдвиг и карта уже новые
  virtual void scroll(int dx, int dy) = 0;                               // сдвинуть окно прокрутки на dx,dy ПИКСЕЛЕЙ (карта и fx,fy уже новые); кромку дорисовать из карты
  virtual void sprite(int id) = 0;                                       // у спрайта изменились параметры
  virtual void sync() = 0;                                               // конец кадра: показать спрайты, дождаться, ответить ACK
  virtual void ack() = 0;                                                // ответить D1 байтом ACK
  virtual void palette(int set) { (void)set; }                           // v8: набор цветов
  virtual void linkSet(int idx) { (void)idx; }                           // v8: ACK на старой скорости, переключиться на скорость idx, ждать LCONF
  virtual void linkConfirm() {}                                          // v8: LCONF получен - ACK и закрепить скорость
  virtual ~GfxBackend() {}
};

struct GfxSprite {
  int16_t  x, y;
  uint16_t tile;                 // первый тайл
  uint8_t  flags;                // GFX_F_VISIBLE | HFLIP | VFLIP | BEHIND
  uint8_t  pal;                  // палитра спрайта 0..7
  uint8_t  w, h;                 // размер в тайлах 1..4
  uint8_t  bank;                 // 0 - фоновые тайлы (v7 SPR), 1 - банк спрайтов (SPR2)
};

struct GfxEngine {
  uint8_t   (*tiles)[32];                // фоновые тайлы: 4 страницы по 256 (память из кучи, страницы 1..3 выделяются по требованию)
  int       tilePages;                   // сколько страниц выделено
  uint8_t   (*schunk[GFX_SPR_CHUNKS])[32];   // банк спрайтов, 1024 тайла кусками по GFX_SPR_CHUNK (кусок выделяется при первом SDEF в него)
  uint16_t  map[GFX_MAXR][GFX_MAXC];
  GfxSprite spr[GFX_NSPR];
  uint8_t   spal[GFX_NPAL][16];          // палитры спрайтов (замена номера цвета)
  uint8_t   page;                        // текущая страница фоновых тайлов
  uint8_t   palSet;                      // номер набора цветов (то, что прислал D1 последним)
  bool      on;
  int       cols, rows;                  // видимая сетка (задаёт владелец; зависит от видеорежима)
  int       split;                       // сколько верхних строк не прокручивается
  uint8_t   rowBand[GFX_MAXR];           // v9: к какому слою относится строка окна (0 = основной, 1..3 = полоса)
  int       fxb[GFX_NBAND];              // v9: тонкий сдвиг полос по X (0..7); fxb[0] не используется (основной слой = fx)
  int       nbands;                      // сколько полос задано
  int       fx, fy;                      // тонкий сдвиг окна прокрутки в пикселях (0..7): клетка (c,r) окна лежит в x0+c*8-fx, r*8-fy
  GfxBackend *be;

  // ---- состояние спрайтов для бэкенда ----
  uint64_t  sprDirty;                    // у каких спрайтов изменились позиция/вид (бэкенд применяет при SYNC)
  uint64_t  sprRecompose;                // у каких спрайтов надо склеить картинку заново
  int       sprCount;                    // наибольший использованный номер + 1
  uint8_t   slotW[GFX_NSPR], slotH[GFX_NSPR];   // размер слота (в тайлах), только растёт
  bool      attachDirty;                 // слоты выросли или появились новые: бэкенду нужна повторная привязка спрайтов

  // ---- разбор команды ----
  uint8_t cmd;
  uint8_t buf[96];
  int     need, got;
  uint8_t acc;                           // для LTEST: сумма байтов

  // ---- служебное ----
  uint32_t statLinkOk, statLinkBad;

  GfxEngine() : tiles(nullptr), tilePages(0), page(0), palSet(0), on(false), cols(38), rows(30), split(0), nbands(0), fx(0), fy(0), be(nullptr),
                sprDirty(0), sprRecompose(0), sprCount(0), attachDirty(false), cmd(0), need(0), got(0), acc(0), statLinkOk(0), statLinkBad(0) {
    memset(map, 0, sizeof map); memset(spr, 0, sizeof spr); memset(slotW, 0, sizeof slotW); memset(slotH, 0, sizeof slotH);
    memset(rowBand, 0, sizeof rowBand); memset(fxb, 0, sizeof fxb);
    memset(schunk, 0, sizeof schunk);
    resetPalettes();
    growTiles(1);
  }
  ~GfxEngine() { free(tiles); freeSpriteBank(); }
  GfxEngine(const GfxEngine &) = delete;
  GfxEngine &operator=(const GfxEngine &) = delete;

  bool growTiles(int pages) {
    if (pages <= tilePages) return true;
    uint8_t (*n)[32] = (uint8_t (*)[32])realloc(tiles, (size_t)pages * 256 * 32);
    if (!n) return false;
    memset(n + tilePages * 256, 0, (size_t)(pages - tilePages) * 256 * 32);
    tiles = n; tilePages = pages;
    return true;
  }
  bool ensureSpriteTile(int idx) {                                 // кусок банка, в котором лежит тайл idx
    int c = idx / GFX_SPR_CHUNK;
    if (c < 0 || c >= GFX_SPR_CHUNKS) return false;
    if (schunk[c]) return true;
    schunk[c] = (uint8_t (*)[32])calloc(GFX_SPR_CHUNK, 32);
    return schunk[c] != nullptr;
  }
  void freeSpriteBank() { for (int c = 0; c < GFX_SPR_CHUNKS; c++) { free(schunk[c]); schunk[c] = nullptr; } }
  void resetPalettes() { for (int p = 0; p < GFX_NPAL; p++) for (int i = 0; i < 16; i++) spal[p][i] = (uint8_t)i; }

  // данные фонового тайла (для незаведённой страницы - пустой тайл)
  const uint8_t *tile(int t) const {
    static const uint8_t blank[32] = { 0 };
    if (t < 0 || t >= tilePages * 256) return blank;
    return tiles[t];
  }
  const uint8_t *stile(int t) const {
    static const uint8_t blank[32] = { 0 };
    if (t < 0 || t >= GFX_SPR_TILES || !schunk[t / GFX_SPR_CHUNK]) return blank;
    return schunk[t / GFX_SPR_CHUNK][t % GFX_SPR_CHUNK];
  }

  bool busy() const { return need > 0; }          // идёт приём параметров команды

  void clearMapAndSprites() {
    memset(map, 0, sizeof map); memset(spr, 0, sizeof spr); split = 0; fx = fy = 0; clearBands();
    memset(slotW, 0, sizeof slotW); memset(slotH, 0, sizeof slotH);
    sprCount = 0; sprDirty = 0; sprRecompose = 0; attachDirty = false; page = 0;
    resetPalettes();
  }

  void clearBands() { memset(rowBand, 0, sizeof rowBand); memset(fxb, 0, sizeof fxb); nbands = 0; }
  // слой строки окна: 0xFF = неподвижная (шапка), 0 = основной, 1..3 = полоса
  int layerOf(int r) const { return r < split ? 0xFF : (r < GFX_MAXR ? rowBand[r] : 0); }
  // тонкий сдвиг слоя по X (0..7)
  int fxOfLayer(int L) const { return L == 0xFF ? 0 : (L == 0 ? fx : fxb[L & (GFX_NBAND - 1)]); }
  int fxOfRow(int r) const { return fxOfLayer(layerOf(r)); }

  // границы карты: в верхних (неподвижных) строках cols столбцов, в окне прокрутки cols+1; строк rows+1, если окно есть
  int maxC(int r) const { return r < split ? cols : cols + 1; }
  int maxR() const { return split < rows ? rows + 1 : rows; }
  // экранные пиксели левого верхнего угла клетки (x0 - левое поле сетки)
  int cellX(int x0, int c, int r) const { return x0 + c * 8 - fxOfRow(r); }
  int cellY(int r) const { return r * 8 - ((r >= split && layerOf(r) == 0) ? fy : 0); }

  // Цвет фоновой картинки (0..15) в точке сетки (gx,gy), считая от левого верхнего угла сетки; вне сетки 0. Тот же результат, что рисует рендерер.
  int bgPixel(int gx, int gy) const {
    if (gx < 0 || gy < 0 || gx >= cols * 8 || gy >= rows * 8) return 0;
    int r, c, ix, iy;
    int sr = gy >> 3, L = layerOf(sr);
    if (L == 0xFF) { r = gy >> 3; iy = gy & 7; c = gx >> 3; ix = gx & 7; }
    else if (L == 0) { r = (gy + fy) >> 3; iy = (gy + fy) & 7; c = (gx + fx) >> 3; ix = (gx + fx) & 7; }
    else { int f = fxb[L & (GFX_NBAND - 1)]; r = gy >> 3; iy = gy & 7; c = (gx + f) >> 3; ix = (gx + f) & 7; }
    if (r >= GFX_MAXR || c >= GFX_MAXC) return 0;
    int t = map[r][c];
    if (!t) return 0;
    uint8_t v = tile(t)[iy * 4 + (ix >> 1)];
    return (ix & 1) ? (v & 15) : (v >> 4);
  }

  // нужно ли начинать кадр (дождаться предыдущего и заморозить рисование) перед этой командой
  static bool startsFrame(uint8_t c) { return (c >= GFX_C_DEF && c <= GFX_C_SCROLL) || c == GFX_C_SCROLLPX || c == GFX_C_BSCROLL || c == GFX_C_SYNC; }
  // байт - начало команды движка?
  static bool isCmd(uint8_t c) { return c >= GFX_C_FIRST && c <= GFX_C_LAST; }

  // длина параметров; -1 = неизвестная команда
  static int paramLen(uint8_t c) {
    switch (c) {
      case GFX_C_MODE:   return 1;
      case GFX_C_DEF:    return 33;
      case GFX_C_SET:    return 3;
      case GFX_C_ROW:    return 3;            // потом ещё n байт
      case GFX_C_COL:    return 3;
      case GFX_C_FILL:   return 5;
      case GFX_C_SCROLL: return 2;
      case GFX_C_SCROLLPX: return 2;
      case GFX_C_SPLIT:  return 1;
      case GFX_C_SPR:    return 7;
      case GFX_C_MOVE:   return 5;
      case GFX_C_SYNC:   return 0;
      case GFX_C_SDEF:   return 34;
      case GFX_C_SPR2:   return 9;
      case GFX_C_SPRT:   return 3;
      case GFX_C_SPRF:   return 3;
      case GFX_C_SPAL:   return 17;
      case GFX_C_BGPAGE: return 1;
      case GFX_C_PALSET: return 1;
      case GFX_C_LINK:   return 2;
      case GFX_C_LCONF:  return 1;
      case GFX_C_BAND:   return 3;
      case GFX_C_BSCROLL: return 2;
      case GFX_C_LTEST:  return 1;            // потом n байт данных и контрольный байт
      default:           return -1;
    }
  }

  // Подать байт. Вызывать для байта-команды (isCmd(), когда !busy()) и для всех её параметров.
  void feed(uint8_t b) {
    if (need == 0) {
      if (!isCmd(b)) return;
      int n = paramLen(b);
      if (n < 0) return;
      cmd = b; got = 0; need = n; acc = 0;
      if (need == 0) exec();
      return;
    }
    if (cmd == GFX_C_LTEST) {
      if (got >= 1 && got < need - 1) acc = (uint8_t)(acc + b);      // данные (без числа n и без контрольного байта)
      if (got == 0) buf[0] = b;
      else if (got == need - 1) buf[1] = b;                            // контрольный байт
    } else if (got < (int)sizeof buf) buf[got] = b;
    got++;
    if ((cmd == GFX_C_ROW || cmd == GFX_C_COL) && got == 3) need = 3 + buf[2];   // n тайлов следом
    if (cmd == GFX_C_LTEST && got == 1) need = 1 + buf[0] + 1;                   // n данных + контрольный байт
    if (got >= need) { int g = got; need = 0; got = 0; exec2(g); }
  }

 private:
  void exec() { exec2(0); }

  // карта окна прокрутки (строки split..maxR) сдвигается на одну клетку; освободившаяся клетка = 0
  void shiftCols(int dir, int L = 0) {                           // dir>0: картинка вправо; L - слой (0 основной, 1..3 полоса)
    for (int r = split; r < maxR(); r++) {
      if (layerOf(r) != L) continue;
      if (dir > 0) { for (int c = cols; c > 0; c--) map[r][c] = map[r][c - 1]; map[r][0] = 0; }
      else         { for (int c = 0; c < cols; c++) map[r][c] = map[r][c + 1]; map[r][cols] = 0; }
    }
  }
  void shiftRows(int dir) {                                      // dir>0: картинка вниз
    int last = maxR() - 1;
    if (dir > 0) { for (int r = last; r > split; r--) memcpy(map[r], map[r - 1], sizeof map[0]); memset(map[split], 0, sizeof map[0]); }
    else         { for (int r = split; r < last; r++) memcpy(map[r], map[r + 1], sizeof map[0]); memset(map[last], 0, sizeof map[0]); }
  }

  // dx,dy: на сколько пикселей картинка уезжает вправо/вниз
  void scrollPx(int dx, int dy) {
    if (nbands) dy = 0;                                          // с полосами вертикальной прокрутки нет
    if (split >= rows || (dx == 0 && dy == 0)) return;
    fx -= dx; fy -= dy;
    while (fx < 0)  { shiftCols(+1, 0); fx += 8; }
    while (fx >= 8) { shiftCols(-1, 0); fx -= 8; }
    while (fy < 0)  { shiftRows(+1); fy += 8; }
    while (fy >= 8) { shiftRows(-1); fy -= 8; }
    if (be) be->scroll(dx, dy);
    sprRecompose |= behindMask();                                // спрайты "за фоном" зависят от сдвига картинки
  }

  // v9: полоса id (1..3) уехала на dx пикселей вправо
  void scrollBandPx(int id, int dx) {
    if (id < 1 || id >= GFX_NBAND || dx == 0) return;
    int &f = fxb[id];
    f -= dx;
    while (f < 0)  { shiftCols(+1, id); f += 8; }
    while (f >= 8) { shiftCols(-1, id); f -= 8; }
    if (be) be->scrollBand(id, dx);
    sprRecompose |= behindMask();
  }
  // полоса id: строки r0..r1-1 (id=0 или пустой диапазон - убрать все полосы)
  void setBand(int id, int r0, int r1) {
    if (id == 0 || r0 >= r1) { clearBands(); return; }
    if (id >= GFX_NBAND) return;
    if (r0 < split) r0 = split;
    if (r1 > rows) r1 = rows;
    if (r0 >= r1) return;
    for (int r = 0; r < GFX_MAXR; r++) if (rowBand[r] == id) rowBand[r] = 0;      // полоса с этим номером задаётся заново
    for (int r = r0; r < r1; r++) { rowBand[r] = (uint8_t)id; memset(map[r], 0, sizeof map[r]); }
    fxb[id] = 0;
    nbands = 0;
    for (int r = 0; r < GFX_MAXR; r++) if (rowBand[r]) { nbands = 1; break; }
    if (nbands) fy = 0;
    // основной слой тоже начинает с нуля: его строки до полосы не должны иметь сдвига по Y
  }

  uint64_t behindMask() const {
    uint64_t m = 0;
    for (int i = 0; i < sprCount; i++) if (spr[i].flags & GFX_F_BEHIND) m |= (1ull << i);
    return m;
  }

  static int8_t sb(uint8_t v) { return (int8_t)v; }
  uint16_t mapTile(uint8_t t) const { return t ? (uint16_t)(page * 256 + t) : 0; }

  void touchSlot(int id) {                                       // слот должен вмещать спрайт
    GfxSprite &s = spr[id];
    if (s.w > slotW[id]) { slotW[id] = s.w; attachDirty = true; }
    if (s.h > slotH[id]) { slotH[id] = s.h; attachDirty = true; }
    if (id + 1 > sprCount) { sprCount = id + 1; attachDirty = true; }
  }
  void setSpr2Fields(int id, uint8_t flags, uint8_t sp) {
    GfxSprite &s = spr[id];
    uint8_t w = (uint8_t)((sp & 3) + 1), h = (uint8_t)(((sp >> 2) & 3) + 1), pal = (uint8_t)((sp >> 4) & 7);
    uint8_t f = (uint8_t)(flags & 0x0F);
    if (s.bank != 1 || s.flags != f || s.pal != pal || s.w != w || s.h != h) sprRecompose |= (1ull << id);
    s.bank = 1; s.flags = f; s.pal = pal; s.w = w; s.h = h;
    touchSlot(id);
    if (f & GFX_F_BEHIND) sprRecompose |= (1ull << id);
  }

  void exec2(int n) {
    (void)n;
    if (cmd == GFX_C_MODE) {
      bool want = buf[0] != 0;
      if (want) { clearMapAndSprites(); } else { freeSpriteBank(); }   // выход из режима: память банка спрайтов возвращается
      on = want;
      if (be) { be->mode(want); be->ack(); }
      return;
    }
    if (cmd >= GFX_C_LINK && cmd <= GFX_C_LTEST) {                                     // команды линка работают и вне режима тайлов
      execLink();
      return;
    }
    if (!on) { if (cmd == GFX_C_SYNC && be) be->ack(); return; }   // вне режима тайлов остальное игнорируем

    switch (cmd) {
      case GFX_C_DEF: {
        int idx = buf[0];
        if (idx == 0) break;                                    // тайл 0 всегда пустой (= фон)
        int t = page * 256 + idx;
        if (!growTiles(page + 1)) break;
        memcpy(tiles[t], buf + 1, 32);
        sprRecompose |= ~0ull;                                  // v7-спрайты берут картинку из фоновых тайлов
        if (be) {
          be->tileChanged(t);
          for (int r = 0; r < maxR(); r++) for (int c = 0; c < maxC(r); c++) if (map[r][c] == t) be->cell(c, r, (uint16_t)t);
        }
        break;
      }
      case GFX_C_SET: {
        int x = buf[0], y = buf[1];
        if (y < maxR() && x < maxC(y)) { map[y][x] = mapTile(buf[2]); if (be) be->cell(x, y, map[y][x]); }
        if (behindAny()) sprRecompose |= behindMask();
        break;
      }
      case GFX_C_ROW: {
        int x = buf[0], y = buf[1], cnt = buf[2];
        if (cnt > 80) cnt = 80;
        for (int i = 0; i < cnt; i++) {
          int xx = x + i;
          if (y >= maxR() || xx >= maxC(y)) break;
          map[y][xx] = mapTile(buf[3 + i]); if (be) be->cell(xx, y, map[y][xx]);
        }
        if (behindAny()) sprRecompose |= behindMask();
        break;
      }
      case GFX_C_COL: {
        int x = buf[0], y = buf[1], cnt = buf[2];
        if (cnt > 80) cnt = 80;
        for (int i = 0; i < cnt; i++) {
          int yy = y + i;
          if (yy >= maxR() || x >= maxC(yy)) break;
          map[yy][x] = mapTile(buf[3 + i]); if (be) be->cell(x, yy, map[yy][x]);
        }
        if (behindAny()) sprRecompose |= behindMask();
        break;
      }
      case GFX_C_FILL: {
        int x = buf[0], y = buf[1], w = buf[2], h = buf[3]; uint16_t t = mapTile(buf[4]);
        if (y >= maxR() || x >= maxC(y)) break;
        if (y + h > maxR()) h = maxR() - y;
        if (w <= 0 || h <= 0) break;
        for (int r = y; r < y + h; r++) {
          int ww = w; if (x + ww > maxC(r)) ww = maxC(r) - x;
          for (int c = x; c < x + ww; c++) map[r][c] = t;
        }
        if (be) be->fill(x, y, w, h, t);                       // бэкенд сам обрежет по maxC
        if (behindAny()) sprRecompose |= behindMask();
        break;
      }
      case GFX_C_SCROLL:   scrollPx(sb(buf[0]) * 8, sb(buf[1]) * 8); break;
      case GFX_C_SCROLLPX: scrollPx(sb(buf[0]), sb(buf[1])); break;
      case GFX_C_SPLIT: {
        int n = buf[0]; if (n > rows) n = rows;
        split = n; fx = fy = 0; clearBands();
        break;
      }
      case GFX_C_SPR: {                                          // v7
        int id = buf[0];
        if (id < GFX_NSPR) {
          GfxSprite &s = spr[id];
          s.x = (int16_t)((buf[1] << 8) | buf[2]);
          s.y = (int16_t)((buf[3] << 8) | buf[4]);
          uint8_t w = (buf[6] & GFX_F_W2) ? 2 : 1, h = (buf[6] & GFX_F_H2) ? 2 : 1, f = buf[6] & 7;
          if (s.bank != 0 || s.tile != buf[5] || s.flags != f || s.w != w || s.h != h || s.pal != 0) sprRecompose |= (1ull << id);
          s.tile = buf[5]; s.flags = f; s.w = w; s.h = h; s.pal = 0; s.bank = 0;
          touchSlot(id);
          sprDirty |= (1ull << id);
          if (be) be->sprite(id);
        }
        break;
      }
      case GFX_C_MOVE: {
        int id = buf[0];
        if (id < GFX_NSPR) {
          spr[id].x = (int16_t)((buf[1] << 8) | buf[2]);
          spr[id].y = (int16_t)((buf[3] << 8) | buf[4]);
          if (spr[id].flags & GFX_F_BEHIND) sprRecompose |= (1ull << id);
          sprDirty |= (1ull << id);
          if (be) be->sprite(id);
        }
        break;
      }
      case GFX_C_SYNC:
        if (be) { be->sync(); be->ack(); }
        break;
      case GFX_C_BAND:    setBand(buf[0], buf[1], buf[2]); break;
      case GFX_C_BSCROLL: if (buf[0] == 0) scrollPx(sb(buf[1]), 0); else scrollBandPx(buf[0], sb(buf[1])); break;

      // ---- v8 ----
      case GFX_C_SDEF: {
        int idx = (buf[0] << 8) | buf[1];
        if (idx >= GFX_SPR_TILES || !ensureSpriteTile(idx)) break;
        memcpy(schunk[idx / GFX_SPR_CHUNK][idx % GFX_SPR_CHUNK], buf + 2, 32);
        sprRecompose |= ~0ull;
        break;
      }
      case GFX_C_SPR2: {
        int id = buf[0];
        if (id < GFX_NSPR) {
          GfxSprite &s = spr[id];
          s.x = (int16_t)((buf[1] << 8) | buf[2]);
          s.y = (int16_t)((buf[3] << 8) | buf[4]);
          uint16_t t = (uint16_t)(((buf[5] << 8) | buf[6]) & (GFX_SPR_TILES - 1));
          if (s.tile != t) sprRecompose |= (1ull << id);
          s.tile = t;
          setSpr2Fields(id, buf[7], buf[8]);
          sprDirty |= (1ull << id);
          if (be) be->sprite(id);
        }
        break;
      }
      case GFX_C_SPRT: {
        int id = buf[0];
        if (id < GFX_NSPR) {
          uint16_t t = (uint16_t)(((buf[1] << 8) | buf[2]) & (GFX_SPR_TILES - 1));
          if (spr[id].tile != t) sprRecompose |= (1ull << id);
          spr[id].tile = t;
          touchSlot(id);
          sprDirty |= (1ull << id);
          if (be) be->sprite(id);
        }
        break;
      }
      case GFX_C_SPRF: {
        int id = buf[0];
        if (id < GFX_NSPR) {
          setSpr2Fields(id, buf[1], buf[2]);
          sprDirty |= (1ull << id);
          if (be) be->sprite(id);
        }
        break;
      }
      case GFX_C_SPAL: {
        int p = buf[0] & (GFX_NPAL - 1);
        for (int i = 0; i < 16; i++) spal[p][i] = buf[1 + i] & 15;
        sprRecompose |= ~0ull;
        break;
      }
      case GFX_C_BGPAGE:
        page = buf[0] & (GFX_BG_PAGES - 1);
        break;
      case GFX_C_PALSET:
        palSet = buf[0];
        sprRecompose |= ~0ull;
        if (be) be->palette(buf[0]);
        break;
    }
  }

  bool behindAny() const { return behindMask() != 0; }

  void execLink() {
    switch (cmd) {
      case GFX_C_LINK:
        if (buf[0] <= 4 && buf[1] == (uint8_t)(buf[0] ^ 0xA5)) { if (be) be->linkSet(buf[0]); }
        else statLinkBad++;
        break;
      case GFX_C_LCONF:
        if (buf[0] == 0x5A) { if (be) be->linkConfirm(); statLinkOk++; }
        else statLinkBad++;
        break;
      case GFX_C_LTEST: {
        uint8_t sum = (uint8_t)(acc + buf[0]);
        if (sum == buf[1]) { statLinkOk++; if (be) be->ack(); }
        else statLinkBad++;
        break;
      }
    }
  }
};

// ---- вспомогательное: пиксели в RGBA (R - младший байт, A - старший), цвет 0 прозрачный ----
static inline int gfxPix(const uint8_t *t32, int px, int py) {       // индекс цвета 0..15 точки (px,py) тайла 8x8
  uint8_t v = t32[py * 4 + (px >> 1)];
  return (px & 1) ? (v & 15) : (v >> 4);
}

// тайл 8x8 -> 64 пикселя RGBA; pal[16]: готовые значения (pal[0] обычно 0 = прозрачно)
static inline void gfxTileRGBA(const uint8_t *t32, const uint32_t *pal, uint32_t *out) {
  for (int y = 0; y < 8; y++) for (int x = 0; x < 8; x++) out[y * 8 + x] = pal[gfxPix(t32, x, y)];
}

static inline bool gfxTileBlank(const uint8_t *t32) {
  for (int i = 0; i < 32; i++) if (t32[i]) return false;
  return true;
}

// Спрайт id -> картинка out размером (outW x outH) точек (RGBA, строка = outW пикселей): слот может быть больше спрайта,
// остальное прозрачное. pal[16] - готовые цвета (pal[0] = 0: прозрачно). Для спрайта "за фоном" точки, под которыми фон не нулевой, прозрачны.
static inline void gfxComposeSprite(const GfxEngine &g, int id, const uint32_t *pal, uint32_t *out, int outW, int outH) {
  const GfxSprite &s = g.spr[id];
  int w = s.w < 1 ? 1 : (s.w > GFX_SPR_T ? GFX_SPR_T : s.w), h = s.h < 1 ? 1 : (s.h > GFX_SPR_T ? GFX_SPR_T : s.h);
  int W = w * 8, H = h * 8;
  for (int i = 0; i < outW * outH; i++) out[i] = 0;
  const uint8_t *pm = g.spal[s.pal & (GFX_NPAL - 1)];
  bool behind = (s.flags & GFX_F_BEHIND) != 0;
  for (int y = 0; y < H && y < outH; y++) for (int x = 0; x < W && x < outW; x++) {
    int sx = (s.flags & GFX_F_HFLIP) ? W - 1 - x : x;
    int sy = (s.flags & GFX_F_VFLIP) ? H - 1 - y : y;
    int t = s.tile + (sy >> 3) * w + (sx >> 3);
    const uint8_t *td = s.bank ? g.stile(t) : g.tile(t & 255);
    int ci = gfxPix(td, sx & 7, sy & 7);
    if (ci == 0) continue;
    ci = pm[ci];
    if (ci == 0) continue;
    if (behind && g.bgPixel(s.x + x, s.y + y) != 0) continue;
    out[y * outW + x] = pal[ci];
  }
}

// ============================================================================
// Рисование тайлов с пиксельной прокруткой. Не зависит от FabGL: рисует через GfxCanvas
// (в скетче - переходник на Canvas, в хост-тесте - модель экрана), поэтому геометрия проверяется на компьютере.
// ============================================================================
struct GfxCanvas {
  virtual void setClip(int x0, int y0, int x1, int y1) = 0;                         // прямоугольник, за который не рисуем (включительно)
  virtual void fillBg(int x0, int y0, int x1, int y1) = 0;                          // залить цветом фона
  virtual void drawTile(int x, int y, uint16_t t) = 0;                              // тайл 8x8 с фоном внутри (пустой - заливка), x,y левый верх, с учётом clip
  virtual void scrollRegion(int x0, int y0, int x1, int y1, int dx, int dy) = 0;    // сдвинуть картинку области вправо на dx, вниз на dy
  virtual ~GfxCanvas() {}
};

struct GfxRenderer {
  GfxEngine &g; GfxCanvas &cv; int x0;                 // x0 - левое поле сетки в пикселях
  GfxRenderer(GfxEngine &e, GfxCanvas &c, int left) : g(e), cv(c), x0(left) {}

  int gx1() const { return x0 + g.cols * 8 - 1; }
  int gy1() const { return g.rows * 8 - 1; }
  void gridClip() { cv.setClip(x0, 0, gx1(), gy1()); }

  // кисть на весь экран кладёт сетка: за её пределы (поля) не рисуем никогда
  void begin() { gridClip(); }

  void cell(int c, int r, uint16_t t) {
    int x = g.cellX(x0, c, r), y = g.cellY(r);
    bool topClip = (r == g.split && g.split > 0 && g.fy > 0);        // верхняя клетка окна заезжает на неподвижные строки
    if (topClip) cv.setClip(x0, g.split * 8, gx1(), gy1());
    cv.drawTile(x, y, t);
    if (topClip) gridClip();
  }

  void fill(int c, int r, int w, int h, uint16_t t) {
    for (int rr = r; rr < r + h && rr < g.maxR(); rr++) {
      int ww = w; if (c + ww > g.maxC(rr)) ww = g.maxC(rr) - c;
      if (ww <= 0) continue;
      if (t == 0 || gfxTileBlank(g.tile(t))) {
        int x = g.cellX(x0, c, rr), y = g.cellY(rr);
        bool topClip = (rr == g.split && g.split > 0 && g.fy > 0);
        if (topClip) cv.setClip(x0, g.split * 8, gx1(), gy1());
        cv.fillBg(x, y, x + ww * 8 - 1, y + 7);
        if (topClip) gridClip();
      } else {
        for (int cc = c; cc < c + ww; cc++) cell(cc, rr, t);
      }
    }
  }

  // пиксельный прямоугольник окна прокрутки перерисовать целиком из карты (прямоугольник лежит внутри строк одного слоя)
  void repaint(int X0, int Y0, int X1, int Y1) {
    cv.setClip(X0, Y0, X1, Y1);
    cv.fillBg(X0, Y0, X1, Y1);
    int r0 = (Y0 + g.fy) >> 3, r1 = (Y1 + g.fy) >> 3;                 // fy не ноль только когда полос нет
    for (int r = r0; r <= r1 && r < g.maxR(); r++) {
      int f = g.fxOfRow(r);
      int c0 = (X0 - x0 + f) >> 3, c1 = (X1 - x0 + f) >> 3;
      for (int c = c0; c <= c1 && c < g.maxC(r); c++) {
        uint16_t t = g.map[r][c];
        if (t && !gfxTileBlank(g.tile(t))) cv.drawTile(g.cellX(x0, c, r), g.cellY(r), t);
      }
    }
    gridClip();
  }

  // картинка слоя L (0 основной, 1..3 полоса) уехала на dx,dy пикселей вправо/вниз (карта и сдвиги уже обновлены движком).
  // Строки слоя могут идти не подряд (основной слой между полосами): каждый отрезок двигается отдельно.
  void scrollLayer(int L, int dx, int dy) {
    int W = g.cols * 8;
    if (W <= 0) return;
    int bx0 = x0, bx1 = x0 + W - 1;
    int r = g.split;
    while (r < g.rows) {
      if (g.layerOf(r) != L) { r++; continue; }
      int ra = r;
      while (r < g.rows && g.layerOf(r) == L) r++;
      int by0 = ra * 8, by1 = r * 8 - 1, H = by1 - by0 + 1;
      if (dx >= W || -dx >= W || dy >= H || -dy >= H) { repaint(bx0, by0, bx1, by1); continue; }
      cv.scrollRegion(bx0, by0, bx1, by1, dx, dy);
      if (dx > 0) repaint(bx0, by0, bx0 + dx - 1, by1);
      if (dx < 0) repaint(bx1 + dx + 1, by0, bx1, by1);
      if (dy > 0) repaint(bx0, by0, bx1, by0 + dy - 1);
      if (dy < 0) repaint(bx0, by1 + dy + 1, bx1, by1);
    }
  }
  void scroll(int dx, int dy) { scrollLayer(0, dx, dy); }
  void scrollBand(int id, int dx) { scrollLayer(id, dx, 0); }
};

// ============================================================================
// Мост ПК <-> D1: фильтр потока в сторону ПК. Байты FE FD FC FB (выход из моста) не пересылаются, остальное идёт как есть.
// (Лежит здесь, чтобы тот же код проверялся хост-тестом.)
// ============================================================================
struct BridgeFilter {
  int esc;                                      // сколько байт выхода уже совпало
  BridgeFilter() : esc(0) {}
  static const uint8_t *seq() { static const uint8_t s[4] = { 0xFE, 0xFD, 0xFC, 0xFB }; return s; }
  // in -> out (out не меньше n+3); возвращает число байт для пересылки; quit=true, когда выход распознан (дальше in не разбирается)
  size_t process(const uint8_t *in, size_t n, uint8_t *out, bool &quit) {
    size_t m = 0; quit = false;
    const uint8_t *S = seq();
    for (size_t i = 0; i < n; i++) {
      uint8_t b = in[i];
      if (b == S[esc]) { if (++esc == 4) { quit = true; esc = 0; break; } continue; }
      if (esc) { for (int k = 0; k < esc; k++) out[m++] = S[k]; esc = 0; if (b == S[0]) { esc = 1; continue; } }
      out[m++] = b;
    }
    return m;
  }
  // Если после совпавшего начала выхода долго нет новых байтов, это были обычные данные (например, последний байт кадра = FE):
  // отдать задержанное. Настоящий выход приходит подряд (4 байта за доли миллисекунды), поэтому пауза в 3 мс надёжно отличает.
  size_t flushHeld(uint8_t *out) {
    size_t m = 0;
    for (int k = 0; k < esc; k++) out[m++] = seq()[k];
    esc = 0;
    return m;
  }
};
