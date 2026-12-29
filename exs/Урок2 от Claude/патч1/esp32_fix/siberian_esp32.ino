#include <Arduino.h>
#include <Preferences.h>

// Делаем скрытые методы библиотеки публичными (нужно для updateRGB2PaletteLUT)
#define protected public
#include "fabgl.h"
#undef protected
#include "gfx_engine.h"     // тайлы и спрайты (этот файл лежит рядом со скетчем)

// ============================================================================
// 1. НАСТРОЙКИ
// ============================================================================
#define RXD2 16
#define TXD2 17
#define ACK_BYTE 0x06
#define PING_BYTE 0xF5          // рукопожатие с D1
static const uint32_t BR_BAUDS[5] = { 115200, 250000, 500000, 750000, 1500000 };   // скорости линка D1<->ESP32 и моста (индекс в командах LINK и 0x50)

// Клавиатура PS/2 на пинах 33 (CLK) и 32 (DATA) — задаётся пресетом KeyboardPort0

fabgl::CVBS16Controller DisplayController;
fabgl::Canvas           Canvas(&DisplayController);
fabgl::PS2Controller    ps2Controller;

// ---- Фон: F5 переключает по кругу ----
// 0 - морская волна (бирюзовый), 1 - синий как на C64, 2 - чёрный
static const RGB888 BG_COLORS[3] = {
  RGB888(0, 90, 90),
  RGB888(64, 49, 141),      // C64: #40318D, ложится на палитровый слот 8 (см. setup)
  RGB888(0, 0, 0)
};
static int bgIndex = 0;

// ---- Шрифт: F6 переключает по кругу (все шрифты шириной 8 пикселей, как ждёт D1) ----
// 0 - мелкий 8x8 (по умолчанию), 1 - 8x13, 2 - 8x16
static const fabgl::FontInfo * const FONTS[3] = {
  &fabgl::FONT_8x8,
  &fabgl::FONT_8x13,
  &fabgl::FONT_8x16
};
static int fontIndex = 0;

// ---- Видеорежим: F7 переключает по кругу (если монитор через переходник не синхронизируется) ----
// Первые четыре — стандартные режимы (320 пикселей по ширине), последние два — с шириной 640 (80 колонок).
// Выбор запоминается во флеше и применяется при следующем включении.
struct VMode { const char *name; int hrate; };
static const VMode VMODES[] = {
  {"P-PAL-B", 2},   // 320x240, как раньше (хорошо для ТВ)
  {"I-PAL-B", 2},   // чересстрочный PAL 625i
  {"P-NTSC-M", 2},  // NTSC 60 Гц
  {"I-NTSC-M", 2},  // чересстрочный NTSC 525i
  {"P-PAL-B", 1},   // 640x240
  {"I-PAL-B", 1}    // 640x480 (много памяти; если не получилось — нажми F7 дальше)
};
#define NVMODES (int)(sizeof(VMODES) / sizeof(VMODES[0]))
static int vmodeIndex = 0;
static bool sprAttached = false;           // спрайты привязаны к контроллеру (см. раздел тайлов)
static bool gfxIsOn();                     // включён ли режим тайлов (определена в разделе тайлов)
static Preferences prefs;

// ============================================================================
// 2. «ТЕНЬ» ЭКРАНА: помним всё, что нарисовал D1, чтобы перерисовать
//    после смены фона/шрифта (иначе экран пропадал бы).
// ============================================================================
#define MAX_ITEMS 320
#define POOL_SIZE 6144

struct Item {
  uint8_t  type;            // 1 - текст, 2 - прямоугольник
  uint8_t  r, g, b;
  uint16_t x, y, x2, y2;
  uint16_t off;             // смещение текста в pool
  uint8_t  len;
};
static Item  items[MAX_ITEMS];
static int   nItems = 0;
static char  pool[POOL_SIZE];
static int   poolUsed = 0;

static uint8_t penR = 255, penG = 255, penB = 255;   // текущий цвет пера от D1

static void shadowReset() { nItems = 0; poolUsed = 0; }

static void shadowAddText(uint16_t x, uint16_t y, const char *text) {
  int len = strlen(text);
  if (len > 250) len = 250;
  // тот же (x,y) — заменяем, чтобы тень не росла
  for (int i = 0; i < nItems; i++) {
    Item &it = items[i];
    if (it.type == 1 && it.x == x && it.y == y) {
      if (len <= it.len) {
        memcpy(pool + it.off, text, len); pool[it.off + len] = 0; it.len = len;
        it.r = penR; it.g = penG; it.b = penB;
        return;
      }
      if (poolUsed + len + 1 > POOL_SIZE) { shadowReset(); break; }
      memcpy(pool + poolUsed, text, len); pool[poolUsed + len] = 0;
      it.off = poolUsed; it.len = len; poolUsed += len + 1;
      it.r = penR; it.g = penG; it.b = penB;
      return;
    }
  }
  if (nItems >= MAX_ITEMS || poolUsed + len + 1 > POOL_SIZE) shadowReset();
  Item &it = items[nItems++];
  it.type = 1; it.x = x; it.y = y; it.x2 = 0; it.y2 = 0;
  it.r = penR; it.g = penG; it.b = penB;
  memcpy(pool + poolUsed, text, len); pool[poolUsed + len] = 0;
  it.off = poolUsed; it.len = len; poolUsed += len + 1;
}

static void shadowAddRect(uint16_t x1, uint16_t y1, uint16_t x2, uint16_t y2) {
  for (int i = 0; i < nItems; i++) {
    Item &it = items[i];
    if (it.type == 2 && it.x == x1 && it.y == y1 && it.x2 == x2 && it.y2 == y2) {
      it.r = penR; it.g = penG; it.b = penB;
      return;
    }
  }
  if (nItems >= MAX_ITEMS) shadowReset();
  Item &it = items[nItems++];
  it.type = 2; it.x = x1; it.y = y1; it.x2 = x2; it.y2 = y2;
  it.r = penR; it.g = penG; it.b = penB; it.off = 0; it.len = 0;
}

// ============================================================================
// 2б. ТЕКСТОВЫЙ РЕЖИМ (как экранная память C64): сетка символов до 80x60, цвет 0..15.
//     D1 пишет в сетку командами 0x10..0x13, ESP32 сам рисует, прокручивает и
//     перерисовывает при смене шрифта. Размер экрана (cols x rows) зависит от шрифта.
// ============================================================================
#define TXT_MAXC 80
#define TXT_MAXR 60
static char    txtCh[TXT_MAXR][TXT_MAXC];
static uint8_t txtCl[TXT_MAXR][TXT_MAXC];

// ---- Палитры. F8 переключает набор (запоминается во флеше); D1 может выбрать набор командой PALSET.
//   0 - яркая, как было: цвета подбираются по ближайшему из 16 цветов видеоконтроллера (CVBS16Controller).
//   1 - C64 "Pepto" (мягкие, как на настоящем C64), 2 - C64 "Colodore" (чуть ярче).
//   В наборах 1 и 2 все 16 палитровых слотов контроллера переопределяются: слот 0 = цвет фона (F5), слоты 1..15 = цвета C64.
//   Таблица подбора цвета (RGB222 -> слот) исправляется так, чтобы каждому цвету досталась своя корзина: цвета не склеиваются,
//   а на экране получается точный цвет набора (сигнал считается по полному RGB888, а не по 2 битам).
static const uint8_t PAL_BRIGHT[16][3] = {
  {0,0,0},{255,255,255},{136,0,0},{170,255,238},{204,68,204},{0,204,85},{0,0,170},{238,238,119},
  {221,136,85},{102,68,0},{255,119,119},{51,51,51},{119,119,119},{170,255,102},{0,136,255},{187,187,187}
};
static const uint8_t PAL_SETS[2][16][3] = {
  { {0,0,0},{255,255,255},{0x68,0x37,0x2B},{0x70,0xA4,0xB2},{0x6F,0x3D,0x86},{0x58,0x8D,0x43},{0x35,0x28,0x79},{0xB8,0xC7,0x6F},
    {0x6F,0x4F,0x25},{0x43,0x39,0x00},{0x9A,0x67,0x59},{0x44,0x44,0x44},{0x6C,0x6C,0x6C},{0x9A,0xD2,0x84},{0x6C,0x5E,0xB5},{0x95,0x95,0x95} },
  { {0,0,0},{255,255,255},{0x81,0x33,0x38},{0x75,0xCE,0xC8},{0x8E,0x3C,0x97},{0x56,0xAC,0x4D},{0x2E,0x2C,0x9B},{0xED,0xF1,0x71},
    {0x8E,0x50,0x29},{0x55,0x38,0x00},{0xC4,0x6C,0x71},{0x4A,0x4A,0x4A},{0x7B,0x7B,0x7B},{0xA9,0xFF,0x9F},{0x70,0x6D,0xEB},{0xB2,0xB2,0xB2} }
};
#define NPALSETS 3
static uint8_t PAL[16][3];                 // чем рисовать цвет i (для набора 0 - его цвет, для 1 и 2 - "адрес" своей корзины RGB222)
static int palIndex = 0;
static RGB888 bgRGB();

static int fontH() { return FONTS[fontIndex]->height; }
// поля слева/справа по 1 клетке (овerscan: край картинки на ТВ обрезается)
#define TXT_X0 8
static int txtCols() { int c = Canvas.getWidth() / 8 - 2; return c > TXT_MAXC ? TXT_MAXC : (c < 1 ? 1 : c); }
static int txtRows() { int r = Canvas.getHeight() / fontH(); return r > TXT_MAXR ? TXT_MAXR : (r < 1 ? 1 : r); }

static void txtClearAll() {
  for (int r = 0; r < TXT_MAXR; r++) for (int c = 0; c < TXT_MAXC; c++) { txtCh[r][c] = ' '; txtCl[r][c] = 14; }
}

// нарисовать участок строки row [c0, c0+n) одним цветом (включая пробелы: они стирают)
static void txtDrawRun(int row, int c0, int n, uint8_t color) {
  if (row < 0 || row >= txtRows() || c0 >= txtCols()) return;
  if (c0 + n > txtCols()) n = txtCols() - c0;
  if (n <= 0) return;
  char b[TXT_MAXC + 1];
  for (int i = 0; i < n; i++) b[i] = txtCh[row][c0 + i];
  b[n] = 0;
  if (color == 15) {                                    // цвет 15 = инверсия: фон цветом текста, буквы цветом фона (курсор, строка статуса редактора)
    Canvas.setPenColor(bgRGB());
    Canvas.setBrushColor(RGB888(PAL[15][0], PAL[15][1], PAL[15][2]));
    Canvas.drawText(TXT_X0 + c0 * 8, row * fontH(), b);
    Canvas.setBrushColor(bgRGB());
    return;
  }
  Canvas.setPenColor(RGB888(PAL[color][0], PAL[color][1], PAL[color][2]));
  Canvas.drawText(TXT_X0 + c0 * 8, row * fontH(), b);
}

// полная перерисовка строки row: только непустые клетки (чтобы не затирать графику под ними)
static void txtDrawRow(int row) {
  int cols = txtCols(), c = 0;
  while (c < cols) {
    while (c < cols && txtCh[row][c] == ' ' && txtCl[row][c] != 15) c++;
    if (c >= cols) break;
    int e = c;
    while (e < cols && txtCl[row][e] == txtCl[row][c]) e++;
    int t = e; if (txtCl[row][c] != 15) while (t > c && txtCh[row][t - 1] == ' ') t--;
    txtDrawRun(row, c, t - c, txtCl[row][c]);
    c = e;
  }
}

// ============================================================================
// 3. ВИДЕО: фон, шрифт, перерисовка
// ============================================================================
uint32_t lastD1Activity = 0;
bool     d1_connected = true;
bool     d1_handshake = false;      // D1 ответил на пинг

static void drawAlert() {
  Canvas.setPenColor(RGB888(255, 0, 0));
  Canvas.drawText(25, 232, "SYSTEM ALERT: D1 CORE DISCONNECTED");
}

static RGB888 bgRGB() { return palIndex == 0 ? BG_COLORS[bgIndex] : RGB888(PAL[0][0], PAL[0][1], PAL[0][2]); }
static void applyBg()   { Canvas.setBrushColor(bgRGB()); }

// Настроить палитру контроллера под выбранный набор (после setResolution, при смене фона и набора)
static void applyPaletteHw() {
  if (palIndex == 0) {
    memcpy(PAL, PAL_BRIGHT, sizeof PAL);
    DisplayController.setPaletteItem(8, BG_COLORS[1]);      // слот 8 -> синий C64
    DisplayController.updateRGB2PaletteLUT();
    return;
  }
  const uint8_t (*set)[3] = PAL_SETS[palIndex - 1];
  RGB888 cols[16];
  cols[0] = BG_COLORS[bgIndex];
  for (int i = 1; i < 16; i++) cols[i] = RGB888(set[i][0], set[i][1], set[i][2]);
  for (int i = 0; i < 16; i++) DisplayController.setPaletteItem(i, cols[i]);
  DisplayController.updateRGB2PaletteLUT();
  bool used[64]; memset(used, 0, sizeof used);
  for (int n = 1; n <= 16; n++) {                           // порядок 1..15, потом 0 (фон)
    int i = n & 15;
    int qr = cols[i].R >> 6, qg = cols[i].G >> 6, qb = cols[i].B >> 6;
    int best = -1, bd = 1 << 30;
    for (int b = 0; b < 64; b++) {
      if (used[b]) continue;
      int dr = (b & 3) - qr, dg = ((b >> 2) & 3) - qg, db = ((b >> 4) & 3) - qb;
      int d = dr * dr + dg * dg + db * db;
      if (d < bd) { bd = d; best = b; }
    }
    used[best] = true;
    DisplayController.m_packedRGB222_to_PaletteIndex[best] = (uint8_t)i;
    PAL[i][0] = (best & 3) * 85; PAL[i][1] = ((best >> 2) & 3) * 85; PAL[i][2] = ((best >> 4) & 3) * 85;
  }
}
static void applyFont() { Canvas.selectFont(FONTS[fontIndex]); }

// Включить видеорежим vmodeIndex (можно вызывать повторно, например по F7)
static void applyVideoMode() {
  gfxRelease();
  const VMode &m = VMODES[vmodeIndex];
  DisplayController.setHorizontalRate(m.hrate);
  sprAttached = false;                       // смена режима сбрасывает спрайты контроллера - привяжем заново
  DisplayController.setResolution(m.name);
  DisplayController.enableBackgroundPrimitiveTimeout(!gfxIsOn());
  // setResolution сбрасывает палитру и состояние рисования — настраиваем заново
  applyPaletteHw();
  Canvas.setGlyphOptions(fabgl::GlyphOptions().FillBackground(true));
  applyBg();
  applyFont();
  Canvas.clear();
}

// заставка: показывается, пока D1 не ответил; режим пишется настоящий
static void drawSplash() {
  char b[48];
  const VMode &m = VMODES[vmodeIndex];
  Canvas.setPenColor(RGB888(255, 255, 255)); Canvas.drawText(10, 10, "SIBERIAN OS CO-PROCESSOR");
  snprintf(b, sizeof b, "%s %s %dX%d", m.name, "CVBS", (int)Canvas.getWidth(), (int)Canvas.getHeight());
  Canvas.setPenColor(RGB888(255, 255, 0));   Canvas.drawText(10, 10 + fontH() + 2, b);
  Canvas.setPenColor(RGB888(128, 255, 128)); Canvas.drawText(10, 10 + 2 * (fontH() + 2), "F5 BG  F6 FONT  F7 VIDEO  F8 COLORS");
}


// ============================================================================
// 3б. ТАЙЛЫ И СПРАЙТЫ (логика разбора команд и геометрия прокрутки - в gfx_engine.h, здесь только рисование через FabGL)
//     Сетка тайлов = сетка текста при шрифте 8x8: клетка (col,row) -> пиксели (TXT_X0+col*8, row*8), окно прокрутки сдвинуто на fx,fy.
//     Фон = цвет фона экрана (F5); у спрайтов цвет 0 прозрачный. Текст рисуется поверх тайлов (HUD в неподвижных строках).
//
//     КАДРЫ. Библиотека исполняет очередь рисования один раз за кадровый импульс. Чтобы картинка не рвалась,
//     каждый кадр D1 (от первой команды рисования до SYNC) копится в очереди при ПРИОСТАНОВЛЕННОМ исполнении и
//     отпускается целиком по SYNC; ACK уходит сразу, поэтому D1 готовит следующий кадр, пока ESP32 показывает этот.
//     Перед началом следующего кадра ждём, пока предыдущий полностью нарисован: темп = частота экрана (50 кадров/с).
// ============================================================================
static void ackD1();

static GfxEngine      gfx;
static bool gfxIsOn() { return gfx.on; }
static uint32_t       gfxPal[16];                           // RGBA для тайлов и спрайтов (индекс 0 = прозрачный)
static fabgl::Bitmap *tileBmp[GFX_BG_TILES];                // картинки фоновых тайлов (цвет 0 = фон экрана), создаются при первом показе
static int            tileCacheBg = -1;                     // для какого фона (F5) и набора цветов (F8) сделаны картинки
static uint32_t       tilePix[64];
static uint8_t        tilePix8[64];                          // то же в RGBA2222 (1 байт на точку: в 4 раза меньше памяти, на экране результат тот же:
static uint32_t       sprCompose[GFX_SPR_T * 8 * GFX_SPR_T * 8];   // контроллер всё равно берёт RGB222) - картинки тайлов и спрайтов хранятся так
// RGBA8888 (R - младший байт, A - старший, 0 = прозрачно) -> RGBA2222 (AABBGGRR); непрозрачный чёрный = 0xC0 (альфа не нулевая)
static inline uint8_t gfxPack2222(uint32_t v) {
  if (!(v >> 24)) return 0;
  return (uint8_t)(0xC0 | (((v >> 22) & 3) << 4) | (((v >> 14) & 3) << 2) | ((v >> 6) & 3));
}
static fabgl::Sprite  fsprites[GFX_NSPR];
static uint8_t       *sprPix[GFX_NSPR];                     // картинка спрайта (слот: slotW x slotH тайлов, растёт по мере надобности)
static fabgl::Bitmap *sprBmp[GFX_NSPR];
static uint8_t        sprAllocW[GFX_NSPR], sprAllocH[GFX_NSPR];   // размер выделенной картинки в тайлах
static uint32_t       sprNoMem = 0;                         // сколько раз не хватило памяти на картинку спрайта
#define GFX_MIN_HEAP 12000                                  // не создаём картинки, если памяти мало
static bool     tileFlushPending = false;                   // памяти мало: сбросить картинки тайлов, как только очередь рисования опустеет
static uint32_t gfxTileFlushN = 0, gfxTileDirectN = 0;      // сколько раз сбрасывали / рисовали тайл без картинки (статистика)

// статистика (печатается при выходе из режима тайлов)
static uint32_t gfxFrames = 0, gfxT0 = 0, gfxWaitUs = 0, gfxLastSync = 0, gfxMaxDt = 0, gfxSlow = 0, gfxPrimTotal = 0;
// разбор времени кадра (печатается вместе со статистикой): gap = от нашего ACK до следующего SYNC (темп D1 + приём по линку),
// spr = обновление спрайтов внутри SYNC, text = байты не-движка (текст шапки и т.п.) пока идёт режим тайлов
static uint32_t gfxAckAt = 0, gfxGapUs = 0, gfxGapMax = 0, gfxSprUs = 0, gfxSprMax = 0, gfxTextUs = 0, gfxTextMax = 0, gfxTextN = 0;
struct GfxTextTimer {
  uint32_t t0; bool text;
  explicit GfxTextTimer(bool t) : t0(micros()), text(t) {}
  ~GfxTextTimer() { if (text && gfx.on) { uint32_t d = micros() - t0; gfxTextUs += d; gfxTextN++; if (d > gfxTextMax) gfxTextMax = d; } }
};
// кадр открыт: исполнение очереди приостановлено, рисуем в очередь
static bool     gfxFrameOpen = false;
static uint32_t gfxFrameOpenAt = 0;
static int      gfxPrims = 0;

static void gfxInitPal() {
  gfxPal[0] = 0;
  for (int i = 1; i < 16; i++) gfxPal[i] = (uint32_t)PAL[i][0] | ((uint32_t)PAL[i][1] << 8) | ((uint32_t)PAL[i][2] << 16) | 0xFF000000u;
}

static void gfxSetGrid() {
  int c = txtCols(); if (c > GFX_MAXC - 1) c = GFX_MAXC - 1;
  gfx.cols = c;
  int r = Canvas.getHeight() / 8;
  gfx.rows = r > GFX_MAXR - 1 ? GFX_MAXR - 1 : r;
}

static void gfxFlushTileCache() {
  for (int i = 0; i < GFX_BG_TILES; i++) if (tileBmp[i]) { delete tileBmp[i]; tileBmp[i] = nullptr; }
  tileCacheBg = bgIndex + 4 * palIndex;
  tileFlushPending = false;
}

// ---- кадры ----
// Библиотека рисует очередь сама по импульсу кадра, но для CVBS16 этот импульс приходит не на каждый полукадр
// (на железе получалось ровно 2 кадра экрана на кадр игры = 40 мс). Поэтому очередь держим приостановленной
// и запускаем рисующую задачу сами, ровно в конце картинки каждого полукадра (во время гашения).
static bool     gfxHeld = false;                                    // мы держим очередь приостановленной
static bool     gfxPending = false;                                 // кадр принят (лежит в очереди), ждёт показа
static uint32_t gfxKickAt = 0, gfxBatchUs = 0, gfxBatchMax = 0;

// очередь пуста и рисующая задача закончила
static void gfxIdleSpin() {
  Canvas.waitCompletion(true);
  while (DisplayController.m_taskProcessingPrimitives) { }
}

// ждать конца картинки (строка развёртки у нижнего края), не чаще раза за полукадр
static void gfxFieldWait() {
  uint32_t t0 = micros();
  while (micros() - gfxKickAt < 12000) { }
  int endLine = (int)Canvas.getHeight() - 8;
  while (fabgl::CVBSGenerator::pictureLine() < endLine && micros() - t0 < 60000) { }
  gfxWaitUs += micros() - t0;
}

// показать принятый кадр: запустить рисующую задачу, дождаться конца рисования
static void gfxShow() {
  if (!gfxPending) return;
  gfxPending = false;
  gfxFieldWait();
  uint32_t t1 = micros();
  gfxKickAt = t1;
  DisplayController.resumeBackgroundPrimitiveExecution();
  xTaskNotifyGive(DisplayController.m_primitiveExecTask);
  gfxIdleSpin();
  if (tileFlushPending) { gfxFlushTileCache(); tileFlushPending = false; gfxTileFlushN++; }   // очередь пуста: картинок тайлов никто не ждёт
  DisplayController.suspendBackgroundPrimitiveExecution();
  uint32_t d = micros() - t1;
  gfxBatchUs += d; if (d > gfxBatchMax) gfxBatchMax = d;
}

static void gfxFrameBegin() {
  if (gfxFrameOpen || !gfx.on) return;
  gfxShow();                                                         // прошлый кадр - на экран, потом начинаем новый
  if (!gfxHeld) { gfxIdleSpin(); DisplayController.suspendBackgroundPrimitiveExecution(); gfxHeld = true; }
  gfxFrameOpen = true; gfxFrameOpenAt = millis(); gfxPrims = 0;
}

static void gfxFrameEnd() {                                         // кадр принят целиком: ждёт показа
  if (!gfxFrameOpen) return;
  gfxFrameOpen = false;
  gfxPending = true;
}

// вернуть библиотеке обычное исполнение очереди (выход из режима тайлов, перерисовка, смена видеорежима, мост)
static void gfxRelease() {
  if (gfxFrameOpen) { gfxFrameOpen = false; gfxPending = true; }
  if (gfxPending) gfxShow();
  if (gfxHeld) { DisplayController.resumeBackgroundPrimitiveExecution(); gfxHeld = false; }
}

// учёт операций в кадре: очередь на 1024 штуки, при приостановленном исполнении переполнение = зависание, поэтому сбрасываем заранее
static void gfxPrim(int n) {
  gfxPrimTotal += n;
  gfxPrims += n;
  if (gfxFrameOpen && gfxPrims > 700) { Canvas.waitCompletion(false); gfxPrims = 0; }
}

// ---- рисование через переходник ----
// тайл без картинки в памяти: рисуем отрезками одного цвета (память не нужна). pal[0] = цвет фона, чтобы фон тайла совпал с экраном
static void gfxDrawTileDirect(int x, int y, uint16_t t) {
  uint32_t pal[16];
  memcpy(pal, gfxPal, sizeof pal);
  RGB888 bg = bgRGB();
  pal[0] = (uint32_t)bg.R | ((uint32_t)bg.G << 8) | ((uint32_t)bg.B << 16) | 0xFF000000u;
  gfxTileRGBA(gfx.tile(t), pal, tilePix);
  gfxTileDirectN++;
  for (int r = 0; r < 8; r++) {
    int c = 0;
    while (c < 8) {
      uint32_t v = tilePix[r * 8 + c];
      int e = c;
      while (e + 1 < 8 && tilePix[r * 8 + e + 1] == v) e++;
      Canvas.setBrushColor(RGB888((uint8_t)(v & 255), (uint8_t)((v >> 8) & 255), (uint8_t)((v >> 16) & 255)));
      Canvas.fillRectangle(x + c, y + r, x + e, y + r);
      gfxPrim(2);
      c = e + 1;
    }
  }
  applyBg();                                                         // кисть всегда цвета фона (fillBg так и рассчитывает)
}

static void gfxDrawTile(int x, int y, uint16_t t) {
  if (t == 0 || gfxTileBlank(gfx.tile(t))) { Canvas.fillRectangle(x, y, x + 7, y + 7); return; }
  // Пока идёт кадр тайлов (очередь рисования приостановлена и держит команды с картинками тайлов), картинки удалять нельзя:
  // вместо рисунка получится мусор или пустота. Поэтому в кадре при нехватке памяти и смене фона/цветов только просим сброс
  // (он выполнится в gfxShow, когда очередь пуста), а тайл без годной картинки рисуем без картинки (gfxDrawTileDirect).
  bool stale = (tileCacheBg != bgIndex + 4 * palIndex);
  if (stale) { if (gfxHeld) tileFlushPending = true; else { gfxFlushTileCache(); stale = false; } }
  fabgl::Bitmap *b = stale ? nullptr : tileBmp[t];
  if (!b) {
    bool low = heap_caps_get_free_size(MALLOC_CAP_8BIT) < GFX_MIN_HEAP;
    if (low && !gfxHeld) { gfxFlushTileCache(); low = heap_caps_get_free_size(MALLOC_CAP_8BIT) < GFX_MIN_HEAP; }   // перерисовка вне кадра: как раньше
    if (stale || low) {
      if (gfxHeld) tileFlushPending = true;
      gfxDrawTileDirect(x, y, t);
      return;
    }
    uint32_t pal[16];
    memcpy(pal, gfxPal, sizeof pal);
    RGB888 bg = bgRGB();
    pal[0] = (uint32_t)bg.R | ((uint32_t)bg.G << 8) | ((uint32_t)bg.B << 16) | 0xFF000000u;
    gfxTileRGBA(gfx.tile(t), pal, tilePix);
    for (int i = 0; i < 64; i++) tilePix8[i] = gfxPack2222(tilePix[i]);
    b = new fabgl::Bitmap(8, 8, tilePix8, fabgl::PixelFormat::RGBA2222, true);
    tileBmp[t] = b;
  }
  Canvas.drawBitmap(x, y, b);
}

struct FabCanvas : GfxCanvas {
  void setClip(int x0, int y0, int x1, int y1) override { Canvas.setClippingRect(fabgl::Rect(x0, y0, x1, y1)); gfxPrim(1); }
  void fillBg(int x0, int y0, int x1, int y1) override { Canvas.fillRectangle(x0, y0, x1, y1); gfxPrim(1); }   // кисть всегда цвета фона (applyBg)
  void drawTile(int x, int y, uint16_t t) override { gfxDrawTile(x, y, t); gfxPrim(1); }
  void scrollRegion(int x0, int y0, int x1, int y1, int dx, int dy) override {
    Canvas.setScrollingRegion(x0, y0, x1, y1);
    Canvas.scroll(dx, dy);
    gfxPrim(2);
  }
};
static FabCanvas   fabCanvas;
static GfxRenderer gfxRender(gfx, fabCanvas, TXT_X0);

// Привязка спрайтов к контроллеру: размеры картинок берутся из слотов движка (gfx.slotW/slotH, только растут).
// FabGL выделяет буфер под фон спрайта при setSprites по самому большому кадру, поэтому при росте слота привязываем заново.
static bool gfxSprAlloc(int i) {
  int w = gfx.slotW[i], h = gfx.slotH[i];
  if (w == 0 || h == 0) return true;
  if (sprPix[i] && sprAllocW[i] == w && sprAllocH[i] == h) return true;
  if (sprBmp[i]) { delete sprBmp[i]; sprBmp[i] = nullptr; }
  free(sprPix[i]); sprPix[i] = nullptr;
  size_t bytes = (size_t)w * 8 * h * 8;
  if (heap_caps_get_free_size(MALLOC_CAP_8BIT) < GFX_MIN_HEAP + bytes + 1200) { sprNoMem++; return false; }
  sprPix[i] = (uint8_t *)calloc(w * 8 * h * 8, 1);
  if (!sprPix[i]) { sprNoMem++; return false; }
  sprBmp[i] = new fabgl::Bitmap(w * 8, h * 8, sprPix[i], fabgl::PixelFormat::RGBA2222, false);
  sprAllocW[i] = w; sprAllocH[i] = h;
  return true;
}

static void gfxAttachSprites() {
  // ВАЖНО: DisplayController.setSprites() внутри ждёт, пока очередь рисования опустеет (primitivesExecutionWait). Если мы держим очередь
  // приостановленной (кадр открыт, gfxHeld), она не опустеет никогда - ESP32 зависает навсегда. Поэтому сначала отпускаем очередь.
  // (Первая привязка делается из SYNC, когда кадр уже открыт; в v7 привязка была только при включении режима - там очередь свободна.)
  gfxRelease();
  int n = gfx.sprCount;
  for (int i = 0; i < GFX_NSPR; i++) {
    fsprites[i].visible = false;
    fsprites[i].clearBitmaps();
    if (i < n && gfxSprAlloc(i) && sprBmp[i]) fsprites[i].addBitmap(sprBmp[i]);
    fsprites[i].allowDraw = true;
  }
  gfx.sprRecompose = ~0ull;                                          // картинки склеим заново при ближайшем SYNC
  gfx.sprDirty = ~0ull;
  if (n > 0) { DisplayController.setSprites(fsprites, n); sprAttached = true; }
  else sprAttached = false;
  gfx.attachDirty = false;
  Serial.printf("[GFX] sprites attached: %d slots, no-mem %u, free heap %u, largest block %u\r\n", n, (unsigned)sprNoMem,
                (unsigned)heap_caps_get_free_size(MALLOC_CAP_8BIT), (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT));
}

static void gfxDetachSprites() {
  if (!sprAttached) return;
  gfxRelease();
  for (int i = 0; i < GFX_NSPR; i++) fsprites[i].visible = false;
  DisplayController.refreshSprites();
  Canvas.waitCompletion(false);
  DisplayController.removeSprites();
  sprAttached = false;
}

// Повторная привязка (слоты выросли или появились новые спрайты). Вызывать, когда очередь рисования не приостановлена.
static void gfxReattachSprites() {
  gfxDetachSprites();
  gfxAttachSprites();
}

static void gfxFreeSprites() {                                       // выход из режима тайлов: картинки спрайтов больше не нужны
  for (int i = 0; i < GFX_NSPR; i++) {
    fsprites[i].clearBitmaps();
    if (sprBmp[i]) { delete sprBmp[i]; sprBmp[i] = nullptr; }
    free(sprPix[i]); sprPix[i] = nullptr; sprAllocW[i] = sprAllocH[i] = 0;
  }
}

static void gfxSpriteUpdate(int id) {
  if (!sprAttached || id >= gfx.sprCount) return;
  GfxSprite &s = gfx.spr[id];
  if (!sprPix[id] || !sprBmp[id]) { fsprites[id].visible = false; return; }
  if (((gfx.sprRecompose >> id) & 1) || (s.flags & GFX_F_BEHIND)) {
    int ow = sprAllocW[id] * 8, oh = sprAllocH[id] * 8;
    gfxComposeSprite(gfx, id, gfxPal, sprCompose, ow, oh);
    for (int k = 0; k < ow * oh; k++) sprPix[id][k] = gfxPack2222(sprCompose[k]);
    gfx.sprRecompose &= ~(1ull << id);
  }
  fsprites[id].x = (int16_t)(TXT_X0 + s.x);
  fsprites[id].y = s.y;
  fsprites[id].visible = (s.flags & GFX_F_VISIBLE) != 0;
}

static void gfxRedrawCells() {
  gfxRender.begin();
  for (int r = 0; r < gfx.maxR(); r++) for (int c = 0; c < gfx.maxC(r); c++) if (gfx.map[r][c]) gfxRender.cell(c, r, gfx.map[r][c]);
}

static void gfxStatsPrint() {
  if (gfxFrames > 1)
    Serial.printf("[GFX] %u frames, %u ms/frame avg (max %u ms, %u slower than 30 ms), field wait %u us/frame, draw %u us/frame (max %u), %u prims/frame, free heap %u\r\n",
                  (unsigned)gfxFrames, (unsigned)((millis() - gfxT0) / gfxFrames), (unsigned)(gfxMaxDt / 1000), (unsigned)gfxSlow,
                  (unsigned)(gfxWaitUs / gfxFrames), (unsigned)(gfxBatchUs / gfxFrames), (unsigned)gfxBatchMax,
                  (unsigned)(gfxPrimTotal / gfxFrames), (unsigned)heap_caps_get_free_size(MALLOC_CAP_8BIT));
  if (gfxFrames > 1)
    Serial.printf("[GFX] tile picture cache: %u flushes, %u tiles drawn without picture (low heap), %u sprite no-mem\r\n",
                  (unsigned)gfxTileFlushN, (unsigned)gfxTileDirectN, (unsigned)sprNoMem);
  if (gfxFrames > 1)
    Serial.printf("[GFX] gap ACK->SYNC avg %u us (max %u us); sprites in SYNC avg %u us (max %u us); text bytes: %u cmds, avg %u us, max %u us, total %u ms\r\n",
                  (unsigned)(gfxGapUs / gfxFrames), (unsigned)gfxGapMax, (unsigned)(gfxSprUs / gfxFrames), (unsigned)gfxSprMax,
                  (unsigned)gfxTextN, (unsigned)(gfxTextN ? gfxTextUs / gfxTextN : 0), (unsigned)gfxTextMax, (unsigned)(gfxTextUs / 1000));
}

// ---- скорость линка D1<->ESP32 (команды LINK/LCONF): 0 = 115200. ----
//   LINK: ACK на старой скорости, переключаемся и ждём LCONF 0.4 с (иначе назад на 115200). Выход из режима тайлов, очистка экрана
//   и 2.5 с без ответа D1 на пинги тоже возвращают 115200: линк не может "потеряться".
static int      linkIdx = 0;
static bool     linkTentative = false;
static uint32_t linkTentAt = 0;
static bool     linkRevertAfterAck = false;
static void linkApply(int idx) {
  Serial2.flush();
  Serial2.updateBaudRate(BR_BAUDS[idx]);
  linkIdx = idx;
  delayMicroseconds(300);
  while (Serial2.available()) Serial2.read();                        // то, что пришло в момент переключения - мусор
}
static void linkRevert() { linkTentative = false; linkRevertAfterAck = false; if (linkIdx != 0) linkApply(0); }

static void redrawAll();
static void setPalette(int set, bool save);

struct FabGfx : GfxBackend {
  void mode(bool on) override {
    gfxRelease();
    if (on) {
      txtClearAll();                                                 // старый текст на экране не нужен
      gfxSetGrid();
      applyBg();
      Canvas.clear();
      DisplayController.enableBackgroundPrimitiveTimeout(false);     // без лимита времени на рисование в кадре
      gfxAttachSprites();                                            // у новой сессии спрайтов нет (sprCount=0): привяжем при первом SPR
      gfxRender.begin();                                             // за поля сетки не рисуем (кромка прокрутки обрезается)
      gfxGapUs = gfxGapMax = gfxSprUs = gfxSprMax = gfxTextUs = gfxTextMax = gfxTextN = 0; gfxAckAt = 0;
      gfxFrames = 0; gfxT0 = millis(); gfxWaitUs = 0; gfxBatchUs = 0; gfxBatchMax = 0; gfxLastSync = 0; gfxMaxDt = 0; gfxSlow = 0; gfxPrimTotal = 0; gfxPrims = 0;
      sprNoMem = 0;
    } else {
      DisplayController.enableBackgroundPrimitiveTimeout(true);
      gfxStatsPrint();
      gfxDetachSprites();
      gfxFreeSprites();
      Canvas.setClippingRect(fabgl::Rect(0, 0, Canvas.getWidth() - 1, Canvas.getHeight() - 1));
      txtClearAll();
      applyBg();
      Canvas.clear();                                                // пустой экран; дальше D1 открывает консоль заново
      if (linkIdx != 0) linkRevertAfterAck = true;                   // вернём 115200 сразу после ACK на MODE 0
    }
  }
  void tileChanged(int idx) override {
    if (tileBmp[idx]) { delete tileBmp[idx]; tileBmp[idx] = nullptr; }
  }
  void cell(int c, int r, uint16_t t) override { gfxRender.cell(c, r, t); }
  void fill(int c, int r, int w, int h, uint16_t t) override { gfxRender.fill(c, r, w, h, t); }
  void scroll(int dx, int dy) override { gfxRender.scroll(dx, dy); }
  void scrollBand(int id, int dx) override { gfxRender.scrollBand(id, dx); }
  void sprite(int) override { }                                      // состояние в движке (gfx.sprDirty); применим при SYNC, так рисующая задача не видит полузаписанный спрайт
  void sync() override {
    uint32_t tIn = micros();
    if (gfxAckAt) { uint32_t g = tIn - gfxAckAt; gfxGapUs += g; if (g > gfxGapMax) gfxGapMax = g; }
    if (gfx.attachDirty) gfxReattachSprites();                       // слоты выросли: привязать заново (один раз, редко)
    gfxFrameBegin();
    uint32_t tSpr = micros();                                                 // если кадр без рисования (только спрайты): всё равно ждём предыдущий - это и есть темп
    for (int i = 0; i < gfx.sprCount; i++)
      if (((gfx.sprDirty | gfx.sprRecompose) >> i) & 1 || ((gfx.spr[i].flags & (GFX_F_BEHIND | GFX_F_VISIBLE)) == (GFX_F_BEHIND | GFX_F_VISIBLE))) gfxSpriteUpdate(i);
    gfx.sprDirty = 0;
    DisplayController.refreshSprites();                              // в той же очереди, после картинки кадра
    gfxFrameEnd();
    uint32_t now = micros();
    { uint32_t d = now - tSpr; gfxSprUs += d; if (d > gfxSprMax) gfxSprMax = d; }
    if (gfxLastSync) { uint32_t dt = now - gfxLastSync; if (dt > gfxMaxDt) gfxMaxDt = dt; if (dt > 30000) gfxSlow++; }
    gfxLastSync = now;
    gfxFrames++;
  }
  void ack() override {
    ackD1();
    gfxAckAt = micros();
    if (linkRevertAfterAck) { linkRevertAfterAck = false; if (linkIdx != 0) linkApply(0); }
  }
  void palette(int set) override { setPalette(set, false); }
  void linkSet(int idx) override {
    ackD1();                                                         // ответ ещё на старой скорости
    if (idx == linkIdx) return;
    linkApply(idx);
    linkTentative = (idx != 0); linkTentAt = millis();
  }
  void linkConfirm() override {
    if (linkIdx != 0) linkTentative = false;
    ackD1();                                                         // уже на новой скорости
  }
};
static FabGfx fabGfx;

static void redrawAll() {
  gfxRelease();                                                     // идёт кадр тайлов: отпустить очередь, иначе перерисовка зависнет
  applyBg();
  Canvas.clear();
  applyFont();
  if (!d1_handshake) drawSplash();
  if (gfx.on) { gfxSetGrid(); gfxRedrawCells(); }
  for (int i = 0; i < nItems; i++) {
    Item &it = items[i];
    Canvas.setPenColor(RGB888(it.r, it.g, it.b));
    if (it.type == 1) Canvas.drawText(it.x, it.y, pool + it.off);
    else              Canvas.drawRectangle(it.x, it.y, it.x2, it.y2);
  }
  int rows = txtRows();
  for (int r = 0; r < rows; r++) txtDrawRow(r);
  if (!d1_connected) drawAlert();
  Canvas.setPenColor(RGB888(penR, penG, penB));
  if (gfx.on) {                                                      // спрайты после перерисовки (режим мог смениться)
    if (!sprAttached || gfx.attachDirty) gfxReattachSprites();
    gfx.sprRecompose = ~0ull;
    for (int i = 0; i < gfx.sprCount; i++) gfxSpriteUpdate(i);
    DisplayController.refreshSprites();
  }
}

// выбрать набор цветов (F8 или команда D1): настроить палитру контроллера, пересчитать картинки тайлов и спрайтов, перерисовать экран
static void setPalette(int set, bool save) {
  if (set < 0 || set >= NPALSETS) return;
  if (save) prefs.putUChar("pal", set);
  if (set == palIndex) return;
  gfxRelease();
  palIndex = set;
  applyPaletteHw();
  gfxInitPal();
  gfxFlushTileCache();
  gfx.sprRecompose = ~0ull;
  redrawAll();
}

// ============================================================================
// 3в. МОСТ ПК <-> D1 (передача файлов на SD-карту без её извлечения)
//     D1 командой 0x50 idx просит включить мост: ESP32 отвечает ACK, переключает ОБА порта (USB к ПК и UART к D1)
//     на скорость BR_BAUDS[idx] и дальше просто перекладывает байты в обе стороны. Протокол передачи (блоки, CRC)
//     целиком между скриптом на ПК и программой RX на D1; ESP32 его не разбирает.
//     Выход: D1 шлёт четыре байта FE FD FC FB (в сторону ПК они не пересылаются); либо 2 минуты полной тишины.
//     После выхода скорость 115200, ESP32 отправляет D1 байт ACK.
// ============================================================================
static BridgeFilter brFilter;
static bool     brActive = false;
static uint32_t brLast = 0, brBytes = 0, brHeldAt = 0;
static uint8_t  brBuf[512], brOut[512 + 8];

static void bridgeEnter() {
  uint32_t t = millis();
  while (!Serial2.available()) { if (millis() - t > 100) return; }
  int idx = Serial2.read();
  if (idx < 0 || idx > 4) idx = 0;
  gfxRelease();
  ackD1();                                                           // ответ ещё на старой скорости
  delay(5);
  Serial.flush();
  Serial2.updateBaudRate(BR_BAUDS[idx]);
  Serial.updateBaudRate(BR_BAUDS[idx]);
  while (Serial.available()) Serial.read();
  brActive = true; brFilter.esc = 0; brBytes = 0; brLast = millis();
}

static void bridgeLeave() {
  Serial.flush(); Serial2.flush();
  Serial2.updateBaudRate(115200);
  Serial.updateBaudRate(115200);
  brActive = false; brFilter.esc = 0;
  while (Serial2.available()) Serial2.read();
  delay(40);                                                         // D1 успеет вернуть свою скорость
  ackD1();
  lastD1Activity = millis();
  Serial.printf("\r\n[BRIDGE] done, %u bytes from PC\r\n", (unsigned)brBytes);
}

static void bridgeStep() {
  size_t n = Serial.available();
  if (n) {                                                           // ПК -> D1
    if (n > sizeof brBuf) n = sizeof brBuf;
    n = Serial.readBytes(brBuf, n);
    Serial2.write(brBuf, n);
    brBytes += n; brLast = millis();
  }
  n = Serial2.available();
  if (n) {                                                           // D1 -> ПК (кроме последовательности выхода)
    if (n > sizeof brBuf) n = sizeof brBuf;
    n = Serial2.readBytes(brBuf, n);
    brLast = millis();
    bool quit = false;
    size_t m = brFilter.process(brBuf, n, brOut, quit);
    if (m) Serial.write(brOut, m);
    if (quit) { bridgeLeave(); return; }
    if (brFilter.esc) brHeldAt = millis();
  }
  if (brFilter.esc && millis() - brHeldAt >= 3) {                    // начало выхода без продолжения: это были данные
    size_t m = brFilter.flushHeld(brOut);
    Serial.write(brOut, m);
  }
  if (millis() - brLast > 120000UL) { bridgeLeave(); return; }
  auto kb = ps2Controller.keyboard();                                // клавиши пока не нужны: не копим
  if (kb) { fabgl::VirtualKeyItem it; while (kb->virtualKeyAvailable() > 0) kb->getNextVirtualKey(&it, 0); }
}

// сообщить D1 размер текстового экрана: 0xF6, cols|0x80, rows|0x80, высота клетки|0x80
static void sendDims() {
  Serial2.write(0xF6); Serial2.write(0x80 | txtCols()); Serial2.write(0x80 | txtRows()); Serial2.write(0x80 | fontH());
  Serial2.flush();
}

static void ackD1() { Serial2.write(ACK_BYTE); Serial2.flush(); }

// ============================================================================
// 4. SETUP
// ============================================================================
void setup() {
  Serial2.setRxBufferSize(4096);            // тайлы и спрайты идут потоком без подтверждений; мост ПК<->D1 тоже
  Serial2.begin(115200, SERIAL_8N1, RXD2, TXD2);
  Serial.setRxBufferSize(4096);
  Serial.begin(115200);
  Serial.println("\r\n[ESP32]: Siberian video start");

  // Сохранённые настройки: фон, шрифт, видеорежим
  prefs.begin("siberian", false);
  // Защита от зацикленной перезагрузки: флаг "start" ставится при включении и снимается через 3 с работы (см. loop).
  // Если при включении он ещё стоит - прошлый запуск упал, не дожив до этого. Сбрасываем сохранённые фон/шрифт/режим/цвета на стандартные.
  if (prefs.getUChar("start", 0)) {
    prefs.putUChar("bg", 0); prefs.putUChar("font", 0); prefs.putUChar("vmode", 0); prefs.putUChar("pal", 0);
    Serial.println("[ESP32]: previous start crashed - saved settings reset to defaults");
  }
  prefs.putUChar("start", 1);
  bgIndex = prefs.getUChar("bg", 0);        if (bgIndex < 0 || bgIndex > 2) bgIndex = 0;
  fontIndex = prefs.getUChar("font", 0);    if (fontIndex < 0 || fontIndex > 2) fontIndex = 0;
  vmodeIndex = prefs.getUChar("vmode", 0);  if (vmodeIndex < 0 || vmodeIndex >= NVMODES) vmodeIndex = 0;
  palIndex = prefs.getUChar("pal", 0);      if (palIndex < 0 || palIndex >= NPALSETS) palIndex = 0;

  DisplayController.begin(GPIO_NUM_25);
  txtClearAll();
  gfx.be = &fabGfx;
  applyVideoMode();
  gfxInitPal();       // ПОСЛЕ applyVideoMode: она заполняет PAL (applyPaletteHw); раньше цвета тайлов и спрайтов брались из пустой PAL = чёрный экран игры после включения, пока не нажмёшь F5/F8
  gfxSetGrid();       // разрешение, палитра, буква закрашивает свою клетку фоном

  delay(200);
  ps2Controller.begin(PS2Preset::KeyboardPort0);

  // Заставка (D1 сотрёт её первой командой очистки)
  penR = 255; penG = 255; penB = 255;
  redrawAll();
}

// ============================================================================
// 5. LOOP
// ============================================================================
static bool f5Down = false, f6Down = false, f7Down = false, f8Down = false;
static uint32_t lastPing = 0;

void loop() {
  if (brActive) { bridgeStep(); return; }          // мост ПК<->D1: больше ничего не делаем
  uint32_t now = millis();
  static bool startOk = false;
  if (!startOk && now > 3000) { startOk = true; prefs.putUChar("start", 0); }   // дожили до 3 с: запуск удался

  // ---------- Пинг D1, пока он не ответит (D1 ждёт 0xF5 при старте) ----------
  if (!d1_handshake && now - lastPing > 300) {
    Serial2.write(PING_BYTE);
    lastPing = now;
  }

  // ---------- Keep-alive: D1 молчит (оболочка ждёт клавишу) -> пингуем, D1 отвечает эхом ----------
  // Без этого красная надпись "D1 CORE DISCONNECTED" появлялась, когда D1 просто ждал нажатия.
  if (d1_handshake && now - lastD1Activity > 1000 && now - lastPing > 1000) {
    Serial2.write(PING_BYTE);
    lastPing = now;
  }

  // ---------- Команды от D1 ----------
  uint32_t t0 = millis();
  while (Serial2.available() && millis() - t0 < 5) {      // разбираем всё, что пришло (до 5 мс за проход)
    uint8_t cmd = Serial2.read();
    GfxTextTimer gfxTT(!(gfx.busy() || GfxEngine::isCmd(cmd)));      // замер: текст, пока идёт режим тайлов
    now = millis();
    lastD1Activity = now;
    d1_handshake = true;
    if (!d1_connected) { d1_connected = true; redrawAll(); }   // связь вернулась: убрать красную надпись

    if (gfx.busy() || GfxEngine::isCmd(cmd)) {          // тайлы и спрайты (0x30..0x4B): байты команды и её параметры
      if (!gfx.busy() && gfx.on && GfxEngine::startsFrame(cmd)) gfxFrameBegin();   // первая команда рисования кадра: дождаться прошлого, заморозить очередь
      gfx.feed(cmd);
    }
    else if (cmd == 0x50) {                    // включить мост ПК<->D1 (параметр: номер скорости)
      bridgeEnter();
      if (brActive) break;
    }
    else if (cmd == 0x0A || cmd == 0x0D || cmd == 0x00 || cmd == 0x20 || cmd == PING_BYTE) {
      // шум / эхо рукопожатия
    }
    else if (cmd == 0x01) {                    // очистить экран (графика + текст)
      if (gfx.on) {                                         // очистка экрана выключает режим тайлов
        gfxRelease();                                       // отпустить очередь (без привязанных спрайтов gfxDetachSprites этого не делает)
        gfx.on = false;
        gfx.freeSpriteBank();
        DisplayController.enableBackgroundPrimitiveTimeout(true);
        gfxStatsPrint();
        gfxDetachSprites();
        gfxFreeSprites();
        Canvas.setClippingRect(fabgl::Rect(0, 0, Canvas.getWidth() - 1, Canvas.getHeight() - 1));
      }
      shadowReset();
      txtClearAll();
      applyBg();
      Canvas.clear();
      ackD1();
      if (linkIdx != 0) linkApply(0);                       // очистка экрана: быстрый линк заканчивается (D1 вернёт скорость после ACK)
    }
    else if (cmd == 0x02) {                    // цвет пера
      while (Serial2.available() < 3);
      penR = Serial2.read(); penG = Serial2.read(); penB = Serial2.read();
      Canvas.setPenColor(RGB888(penR, penG, penB));
      ackD1();
    }
    else if (cmd == 0x03) {                    // текст
      while (Serial2.available() < 4);
      uint16_t x = (Serial2.read() << 8) | Serial2.read();
      uint16_t y = (Serial2.read() << 8) | Serial2.read();
      String text = Serial2.readStringUntil('\n');
      Canvas.drawText(x, y, text.c_str());
      shadowAddText(x, y, text.c_str());
      ackD1();
    }
    else if (cmd == 0x10) {                    // TXT_PUTS: col, row, color, len, bytes
      while (Serial2.available() < 4);
      int col = Serial2.read(), row = Serial2.read(), color = Serial2.read() & 15, len = Serial2.read();
      for (int i = 0; i < len; i++) {
        while (!Serial2.available());
        char ch = Serial2.read();
        if (row < TXT_MAXR && col + i < TXT_MAXC) { txtCh[row][col + i] = ch; txtCl[row][col + i] = color; }
      }
      txtDrawRun(row, col, len, color);
      ackD1();
    }
    else if (cmd == 0x11) {                    // TXT_SCROLL: top, bottom, n  (строки [top,bottom) вверх на n)
      while (Serial2.available() < 3);
      int top = Serial2.read(), bottom = Serial2.read(), n = Serial2.read();
      if (bottom > TXT_MAXR) bottom = TXT_MAXR;
      if (top >= 0 && top < bottom && n > 0) {
        for (int r = top; r < bottom; r++) {
          if (r + n < bottom) { memcpy(txtCh[r], txtCh[r + n], TXT_MAXC); memcpy(txtCl[r], txtCl[r + n], TXT_MAXC); }
          else { for (int c = 0; c < TXT_MAXC; c++) { txtCh[r][c] = ' '; txtCl[r][c] = 14; } }
        }
        int rows = txtRows();
        int y1 = top * fontH(), y2 = (bottom > rows ? rows : bottom) * fontH() - 1;
        applyBg();
        Canvas.fillRectangle(0, y1, Canvas.getWidth() - 1, y2);
        for (int r = top; r < bottom && r < rows; r++) txtDrawRow(r);
        Canvas.setPenColor(RGB888(penR, penG, penB));
      }
      ackD1();
    }
    else if (cmd == 0x12) {                    // TXT_CLEAR: row0, count
      while (Serial2.available() < 2);
      int r0 = Serial2.read(), cnt = Serial2.read();
      int rows = txtRows();
      for (int r = r0; r < r0 + cnt && r < TXT_MAXR; r++)
        for (int c = 0; c < TXT_MAXC; c++) { txtCh[r][c] = ' '; txtCl[r][c] = 14; }
      if (r0 < rows) {
        int last = (r0 + cnt > rows) ? rows : r0 + cnt;
        applyBg();
        Canvas.fillRectangle(0, r0 * fontH(), Canvas.getWidth() - 1, last * fontH() - 1);
      }
      ackD1();
    }
    else if (cmd == 0x13) {                    // TXT_QUERY: ответить размерами и ACK
      sendDims();
      ackD1();
    }
    else if (cmd == 0x04) {                    // прямоугольник (контур)
      while (Serial2.available() < 8);
      uint16_t x1 = (Serial2.read() << 8) | Serial2.read();
      uint16_t y1 = (Serial2.read() << 8) | Serial2.read();
      uint16_t x2 = (Serial2.read() << 8) | Serial2.read();
      uint16_t y2 = (Serial2.read() << 8) | Serial2.read();
      Canvas.drawRectangle(x1, y1, x2, y2);
      shadowAddRect(x1, y1, x2, y2);
      ackD1();
    }
  }

  // ---------- Быстрый линк: подтверждение не пришло / D1 пропал -> назад на 115200 ----------
  if (linkIdx != 0) {
    if (linkTentative && millis() - linkTentAt > 400) { linkRevert(); Serial.println("[LINK] no confirm, back to 115200"); }
    else if (!linkTentative && millis() - lastD1Activity > 2500) { linkRevert(); Serial.println("[LINK] D1 silent, back to 115200"); }
  }

  // ---------- Сторожок связи с D1 ----------
  if (d1_connected && (now - lastD1Activity > 4000)) {
    d1_connected = false;
    Serial.println("[ESP32 ALERT]: D1 link lost");
    gfxRelease();
    drawAlert();
    Canvas.setPenColor(RGB888(penR, penG, penB));
  }

  // ---------- Клавиатура ----------
  auto keyboard = ps2Controller.keyboard();
  if (keyboard && keyboard->virtualKeyAvailable() > 0) {
    fabgl::VirtualKeyItem item;
    if (keyboard->getNextVirtualKey(&item, 0)) {
      if (item.down) {
        if (item.vk == fabgl::VirtualKey::VK_F5) {            // служебная: фон (D1 не видит)
          if (!f5Down) { f5Down = true; bgIndex = (bgIndex + 1) % 3; prefs.putUChar("bg", bgIndex); if (palIndex != 0) { gfxRelease(); applyPaletteHw(); gfxInitPal(); gfxFlushTileCache(); gfx.sprRecompose = ~0ull; } redrawAll(); }
        }
        else if (item.vk == fabgl::VirtualKey::VK_F6) {       // служебная: шрифт (D1 не видит)
          if (!f6Down) { f6Down = true; fontIndex = (fontIndex + 1) % 3; prefs.putUChar("font", fontIndex); redrawAll(); sendDims(); }
        }
        else if (item.vk == fabgl::VirtualKey::VK_F7) {       // служебная: видеорежим (D1 не видит)
          if (!f7Down) {
            f7Down = true;
            vmodeIndex = (vmodeIndex + 1) % NVMODES;
            prefs.putUChar("vmode", vmodeIndex);
            applyVideoMode();
            gfxInitPal(); gfxFlushTileCache(); gfx.sprRecompose = ~0ull;      // смена режима сбрасывает палитру контроллера: цвета тайлов и спрайтов пересчитать
            redrawAll();
            sendDims();
          }
        }
        else if (item.vk == fabgl::VirtualKey::VK_F8) {       // служебная: набор цветов (D1 не видит)
          if (!f8Down) { f8Down = true; setPalette((palIndex + 1) % NPALSETS, true); }
        }
        else if (item.vk == fabgl::VirtualKey::VK_ESCAPE) { Serial2.write(0x1B); Serial2.flush(); }
        else if (item.vk == fabgl::VirtualKey::VK_SPACE)  { Serial2.write(0x20); Serial2.flush(); }
        // F1..F4 -> 0x11..0x14 (SIB_KEY_F1..F4); F5..F8 служебные
        else if (item.vk == fabgl::VirtualKey::VK_F1) { Serial2.write(0x11); Serial2.flush(); }
        else if (item.vk == fabgl::VirtualKey::VK_F2) { Serial2.write(0x12); Serial2.flush(); }
        else if (item.vk == fabgl::VirtualKey::VK_F3) { Serial2.write(0x13); Serial2.flush(); }
        else if (item.vk == fabgl::VirtualKey::VK_F4) { Serial2.write(0x14); Serial2.flush(); }
        // стрелки -> служебные коды 0x1C..0x1F (SIB_KEY_* в siberian_api.h)
        else if (item.vk == fabgl::VirtualKey::VK_RIGHT || item.vk == fabgl::VirtualKey::VK_KP_RIGHT) { Serial2.write(0x1C); Serial2.flush(); }
        else if (item.vk == fabgl::VirtualKey::VK_LEFT  || item.vk == fabgl::VirtualKey::VK_KP_LEFT)  { Serial2.write(0x1D); Serial2.flush(); }
        else if (item.vk == fabgl::VirtualKey::VK_UP    || item.vk == fabgl::VirtualKey::VK_KP_UP)    { Serial2.write(0x1E); Serial2.flush(); }
        else if (item.vk == fabgl::VirtualKey::VK_DOWN  || item.vk == fabgl::VirtualKey::VK_KP_DOWN)  { Serial2.write(0x1F); Serial2.flush(); }
        // Delete/Home/End/PgUp/PgDn -> 0x7F/0x81..0x84 (для редактора)
        else if (item.vk == fabgl::VirtualKey::VK_DELETE   || item.vk == fabgl::VirtualKey::VK_KP_DELETE)   { Serial2.write(0x7F); Serial2.flush(); }
        else if (item.vk == fabgl::VirtualKey::VK_HOME     || item.vk == fabgl::VirtualKey::VK_KP_HOME)     { Serial2.write(0x81); Serial2.flush(); }
        else if (item.vk == fabgl::VirtualKey::VK_END      || item.vk == fabgl::VirtualKey::VK_KP_END)      { Serial2.write(0x82); Serial2.flush(); }
        else if (item.vk == fabgl::VirtualKey::VK_PAGEUP   || item.vk == fabgl::VirtualKey::VK_KP_PAGEUP)   { Serial2.write(0x83); Serial2.flush(); }
        else if (item.vk == fabgl::VirtualKey::VK_PAGEDOWN || item.vk == fabgl::VirtualKey::VK_KP_PAGEDOWN) { Serial2.write(0x84); Serial2.flush(); }
        else if (item.ASCII > 0) { Serial2.write((char)item.ASCII); Serial2.flush(); }
      } else {
        if (gfx.on) {                                         // режим тайлов: сообщаем и об отпускании (код | 0x80)
          int rc = 0;
          if (item.vk == fabgl::VirtualKey::VK_RIGHT || item.vk == fabgl::VirtualKey::VK_KP_RIGHT) rc = 0x1C;
          else if (item.vk == fabgl::VirtualKey::VK_LEFT  || item.vk == fabgl::VirtualKey::VK_KP_LEFT)  rc = 0x1D;
          else if (item.vk == fabgl::VirtualKey::VK_UP    || item.vk == fabgl::VirtualKey::VK_KP_UP)    rc = 0x1E;
          else if (item.vk == fabgl::VirtualKey::VK_DOWN  || item.vk == fabgl::VirtualKey::VK_KP_DOWN)  rc = 0x1F;
          else if (item.vk == fabgl::VirtualKey::VK_SPACE) rc = 0x20;
          if (rc) { Serial2.write(0x80 | rc); Serial2.flush(); }
        }
        if (item.vk == fabgl::VirtualKey::VK_F5) f5Down = false;
        else if (item.vk == fabgl::VirtualKey::VK_F6) f6Down = false;
        else if (item.vk == fabgl::VirtualKey::VK_F7) f7Down = false;
        else if (item.vk == fabgl::VirtualKey::VK_F8) f8Down = false;
      }
    }
  }
  if (gfxFrameOpen && millis() - gfxFrameOpenAt > 200) gfxFrameEnd();   // кадр не закрыт (D1 завис): показываем, что есть
  if (gfxPending) gfxShow();                                           // принятый кадр - на экран в ближайший полукадр
  if (gfxFrameOpen) taskYIELD(); else vTaskDelay(2 / portTICK_PERIOD_MS);
}
