// Хост-проверка PARLVL (слои параллакса из файлов, прыжок, пол): сделано из host_bgview.cpp.
// Хост-проверка BGVIEW (v8 фон + 2D прокрутка): приложение BGVIEW (настоящий код) -> sibgfx8.h -> ядро (настоящий gfx.c) -> байты UART ->
// модель ESP32 (настоящий gfx_engine.h + модель линка с теми же правилами, что в скетче) -> программный экран.
// Модель считает время: байт = 10 бит на текущей скорости, кадр = 20 мс. Рассогласование скоростей роняет байты, как в железе.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include <algorithm>
extern "C" {
#include "../../v3_out/apps/siberian_api.h"
int app_main(const siberian_api_t *, const char *);
void siberian_gfx_open(void), siberian_gfx_close(void), siberian_gfx_tile_def(int, const uint8_t *);
void siberian_gfx_set(int, int, int), siberian_gfx_row(int, int, const uint8_t *, int), siberian_gfx_col(int, int, const uint8_t *, int);
void siberian_gfx_fill(int, int, int, int, int), siberian_gfx_scroll(int, int);
void siberian_gfx_sprite(int, int, int, int, int), siberian_gfx_sprite_move(int, int, int), siberian_gfx_sync(void);
void siberian_gfx_scroll_px(int, int), siberian_gfx_split(int);
void uart2_putchar(char c);
int siberian_wait_ack_fast(void);
int siberian_link_cur = 13;
void siberian_link_div(int d);
void siberian_delay_ms(int ms);
}
#include "../../v3_out/esp32/gfx_engine.h"

#ifdef PLV_W
#define W PLV_W
#else
#define W 320
#endif
#define H 240
#define X0 8
static const uint8_t PALS[3][16][3] = {
  { {0,0,0},{255,255,255},{136,0,0},{170,255,238},{204,68,204},{0,204,85},{0,0,170},{238,238,119},{221,136,85},{102,68,0},{255,119,119},{51,51,51},{119,119,119},{170,255,102},{0,136,255},{187,187,187} },
  { {0,0,0},{255,255,255},{0x68,0x37,0x2B},{0x70,0xA4,0xB2},{0x6F,0x3D,0x86},{0x58,0x8D,0x43},{0x35,0x28,0x79},{0xB8,0xC7,0x6F},{0x6F,0x4F,0x25},{0x43,0x39,0x00},{0x9A,0x67,0x59},{0x44,0x44,0x44},{0x6C,0x6C,0x6C},{0x9A,0xD2,0x84},{0x6C,0x5E,0xB5},{0x95,0x95,0x95} },
  { {0,0,0},{255,255,255},{0x81,0x33,0x38},{0x75,0xCE,0xC8},{0x8E,0x3C,0x97},{0x56,0xAC,0x4D},{0x2E,0x2C,0x9B},{0xED,0xF1,0x71},{0x8E,0x50,0x29},{0x55,0x38,0x00},{0xC4,0x6C,0x71},{0x4A,0x4A,0x4A},{0x7B,0x7B,0x7B},{0xA9,0xFF,0x9F},{0x70,0x6D,0xEB},{0xB2,0xB2,0xB2} }
};
static int palSet = 0;
static uint8_t bgc[3] = { 0, 90, 90 };
static uint8_t fb[H][W][3];
static GfxEngine eng;
static double clk = 0;                         // модельное время, мкс
static double execDone = 0;
static long frames = 0, ackSent = 0, bytesSent = 0, bytesLost = 0;

// ---- модель линка ----
static const int DIVS[5] = { 13, 6, 3, 2, 1 };
static int d1Div = 13;                          // делитель на стороне D1
static int espIdx = 0;                          // скорость ESP32 (индекс)
static bool tentative = false; static double tentAt = 0;
static bool revertAfterAck = false;
static int pendingAcks = 0;
static int maxGood = 4;                         // выше этой скорости линк "шумит": ESP32 ничего не слышит
static std::string log_;
static bool rateOk() { return d1Div == DIVS[espIdx] && espIdx <= maxGood; }
static double byteUs() { return 10.0 * 16.0 * d1Div / 24.0; }       // 10 бит * 16 * div / 24 МГц
static void espTick() { if (tentative && clk - tentAt > 400000.0) { tentative = false; espIdx = 0; log_ += "[esp: no confirm -> 115200] "; } }

struct SimCanvas : GfxCanvas {
  int cx0 = 0, cy0 = 0, cx1 = W - 1, cy1 = H - 1;
  void put(int x, int y, const uint8_t *c) { if (x >= cx0 && x <= cx1 && y >= cy0 && y <= cy1 && x >= 0 && x < W && y >= 0 && y < H) memcpy(fb[y][x], c, 3); }
  void setClip(int a, int b, int c, int d) override { cx0 = a; cy0 = b; cx1 = c; cy1 = d; }
  void fillBg(int x0, int y0, int x1, int y1) override { for (int y = y0; y <= y1; y++) for (int x = x0; x <= x1; x++) put(x, y, bgc); }
  void drawTile(int x, int y, uint16_t t) override {
    for (int py = 0; py < 8; py++) for (int px = 0; px < 8; px++) { int i = t ? gfxPix(eng.tile(t), px, py) : 0; put(x + px, y + py, i == 0 ? bgc : PALS[palSet][i]); }
  }
  void scrollRegion(int x0, int y0, int x1, int y1, int dx, int dy) override {
    static uint8_t tmp[H][W][3]; memcpy(tmp, fb, sizeof fb);
    for (int y = y0; y <= y1; y++) for (int x = x0; x <= x1; x++) {
      int sx = x - dx, sy = y - dy;
      if (sx >= x0 && sx <= x1 && sy >= y0 && sy <= y1) memcpy(fb[y][x], tmp[sy][sx], 3);
      else { fb[y][x][0] = 255; fb[y][x][1] = 0; fb[y][x][2] = 255; }     // мусор: обязан быть перерисован
    }
  }
};
static SimCanvas simCv;
static GfxRenderer rend(eng, simCv, X0);

struct Host : GfxBackend {
  void mode(bool on) override {
    for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) memcpy(fb[y][x], bgc, 3);
    simCv.setClip(0, 0, W - 1, H - 1); rend.begin();
    if (!on && espIdx != 0) revertAfterAck = true;
  }
  void tileChanged(int) override {}
  void cell(int c, int r, uint16_t t) override { rend.cell(c, r, t); }
  void fill(int c, int r, int w, int h, uint16_t t) override { rend.fill(c, r, w, h, t); }
  void scroll(int dx, int dy) override { rend.scroll(dx, dy); }
  void scrollBand(int id, int dx) override { rend.scrollBand(id, dx); }
  void sprite(int) override {}
  void sync() override {
    frames++;
    double t = clk > execDone ? clk : execDone;
    double nextV = (double)((long)(t / 20000.0) + 1) * 20000.0;
    execDone = nextV + 1500.0;
    clk = t;
  }
  void ack() override {
    ackSent++;
    if (d1Div == DIVS[espIdx]) pendingAcks++;       // D1 слышит ACK, только если скорости совпали
    if (revertAfterAck) { revertAfterAck = false; espIdx = 0; tentative = false; }
  }
  void palette(int s) override { palSet = s; }
  void linkSet(int idx) override {
    ack();                                           // на старой скорости
    espIdx = idx; tentative = idx != 0; tentAt = clk;
    log_ += "[esp: LINK " + std::to_string(idx) + "] ";
  }
  void linkConfirm() override { if (espIdx != 0) tentative = false; ack(); log_ += "[esp: CONFIRM] "; }
};
static Host host;

extern "C" void uart2_putchar(char c) {
  uint8_t b = (uint8_t)c; bytesSent++; clk += byteUs(); espTick();
  if (!rateOk()) { bytesLost++; return; }
  if (eng.busy() || GfxEngine::isCmd(b)) eng.feed(b);
}
extern "C" int siberian_wait_ack_fast(void) {
  espTick();
  if (pendingAcks > 0) { pendingAcks--; return 1; }
  clk += 2000000.0; espTick(); return 0;           // как в железе: ждали и не дождались
}
extern "C" void siberian_link_div(int d) { d1Div = d; siberian_link_cur = d; }
extern "C" void siberian_delay_ms(int ms) { clk += ms * 1000.0; espTick(); }

// ---- фальшивое API ----
static uint32_t t_ticks(void) { clk += 2.0; espTick(); return (uint32_t)(clk / 1000.0); }
static std::string hud;
static std::vector<std::string> huds;
static void t_print_at(int c, int r, int col, const char *s) { (void)c; (void)col; if (r == 0) { hud = s; huds.push_back(std::string("t=") + std::to_string((int)(clk / 1000000.0)) + "s " + s); } }
struct Ev { double t; int key; };
static std::vector<Ev> script;
static int spos = 0;
// ---- автопилот (для карты свойств): держит вправо, прыгает перед стеной, ступенью и ямой; на шипы не обращает внимания ----
static bool botOn = false; static int botJump = 0, botStart = 0, botDone = 0;
static std::vector<uint8_t> atd; static int atW = 0, atH = 0, atMtop = 0;
static int hAt(int x, int y) { if (x < 0) return 1; int c = x >> 3; if (c >= atW) return 1; if (y < atMtop) return 0; int r = (y - atMtop) >> 3; if (r >= atH) return 0; return atd[r * atW + c]; }
static bool hBox(int hx, int hy, int kind) { for (int y = (hy + 2) & ~7; y <= hy + 23; y += 8) for (int x = (hx + 3) & ~7; x <= hx + 12; x += 8) if (hAt(x, y) == kind) return true; return false; }
static int t_getkey(void) {
  clk += 5.0; espTick();
  if (botOn) {
    if (!botStart && clk / 1000.0 >= 300) { botStart = 1; return SIB_KEY_RIGHT; }
    if (botJump) { botJump = 0; return ' '; }
    if (botDone == 1) { botDone = 2; return 0x1B; }
  }
  if (spos < (int)script.size() && clk / 1000.0 >= script[spos].t) return script[spos++].key;
  return -1;
}
static void t_puts(const char *s) { printf("[puts] %s", s); }
static int t_cols(void) { const char *e = getenv("PLV_COLS"); return e ? atoi(e) : 38; }
static int t_rows(void) { return 30; }
static void t_raw(const uint8_t *b, int n) { while (n-- > 0) uart2_putchar((char)*b++); }
static int t_wait_ack(int ms) {
  espTick();
  if (pendingAcks > 0) { pendingAcks--; return 0; }
  clk += ms * 1000.0; espTick();
  if (pendingAcks > 0) { pendingAcks--; return 0; }
  return -1;
}
static void t_link_reset(void) {}
static std::string dataDir = ".";
static int32_t t_fat_load(const char *path, void *dst, uint32_t max) {
  std::string fn = dataDir + "/" + path;
  FILE *f = fopen(fn.c_str(), "rb"); if (!f) return -3;
  size_t n = fread(dst, 1, max, f); fclose(f); return (int32_t)n;
}
static void t_con_open(int) {}

static void dump(const char *name) {
  static uint8_t out[H][W][3];
  memcpy(out, fb, sizeof fb);
  for (int id = 0; id < eng.sprCount; id++) {
    GfxSprite &s = eng.spr[id];
    if (!(s.flags & GFX_F_VISIBLE)) continue;
    int sw = eng.slotW[id] * 8, sh = eng.slotH[id] * 8;
    static uint32_t px[32 * 32], gp[16];
    gp[0] = 0; for (int i = 1; i < 16; i++) gp[i] = (uint32_t)PALS[palSet][i][0] | ((uint32_t)PALS[palSet][i][1] << 8) | ((uint32_t)PALS[palSet][i][2] << 16) | 0xFF000000u;
    gfxComposeSprite(eng, id, gp, px, sw, sh);
    for (int y = 0; y < sh; y++) for (int x = 0; x < sw; x++) {
      uint32_t v = px[y * sw + x]; if (!(v >> 24)) continue;
      int X = X0 + s.x + x, Y = s.y + y;
      if (X >= 0 && X < W && Y >= 0 && Y < H) { out[Y][X][0] = v & 255; out[Y][X][1] = (v >> 8) & 255; out[Y][X][2] = (v >> 16) & 255; }
    }
  }
  FILE *f = fopen(name, "wb"); fprintf(f, "P6\n%d %d\n255\n", W, H); fwrite(out, 1, sizeof out, f); fclose(f);
}

// ---- STARSHOT: сценарий клавиш, дампы кадров ----
static long frameNo = 0;
static int dumpAt[32] = { 60, 140, 260, 380, 520, 700 };
static int dumpN = 6;
static int dumpIdx = 0;
static void sync_hook() {
  siberian_gfx_sync();
  frameNo++;
  if (dumpIdx < dumpN && frameNo >= dumpAt[dumpIdx]) {
    char n[64]; snprintf(n, sizeof n, "ss_%d.ppm", dumpIdx); dump(n); dumpIdx++;
    int vis = 0; for (int id = 0; id < eng.sprCount; id++) if (eng.spr[id].flags & GFX_F_VISIBLE) vis++;
    printf("dump %s frame %ld t=%.2fs visible sprites %d\n", n, frameNo, clk / 1e6, vis);
  }
}
int main(int argc, char **argv) {
  maxGood = 4; if (argc > 1) dataDir = argv[1];
  int seconds = argc > 2 ? atoi(argv[2]) : 16;
  auto K = [&](double t, int k) { script.push_back({ t, k }); };
  { const char *e = getenv("SS_DUMPS"); if (e) { dumpN = 0; char *c = strdup(e); for (char *t = strtok(c, ","); t && dumpN < 32; t = strtok(NULL, ",")) dumpAt[dumpN++] = atoi(t); } }
  bool nofire = getenv("SS_NOFIRE") != nullptr;
  if (!nofire) K(200, ' ');
  if (getenv("SS_SWEEP")) {                          // корабль качается вверх-вниз и стреляет без остановки
    int up = 1; for (double t = 500; t < seconds * 1000.0; t += 1100) { if (((long)t / 1100) % 8 == 0) { K(t + 50, ' '); if (nofire) K(t + 120, ' ' | SIB_KEY_RELEASE); } K(t, up ? SIB_KEY_UP : SIB_KEY_DOWN); K(t + 1000, (up ? SIB_KEY_UP : SIB_KEY_DOWN) | SIB_KEY_RELEASE); up = !up; }
  } else {
    K(500, SIB_KEY_UP); K(1200, SIB_KEY_UP | SIB_KEY_RELEASE); K(1300, SIB_KEY_DOWN); K(2600, SIB_KEY_DOWN | SIB_KEY_RELEASE);
    K(3000, SIB_KEY_RIGHT); K(3600, SIB_KEY_RIGHT | SIB_KEY_RELEASE); K(4000, SIB_KEY_UP); K(5000, SIB_KEY_UP | SIB_KEY_RELEASE);
    K(5200, SIB_KEY_DOWN); K(6200, SIB_KEY_DOWN | SIB_KEY_RELEASE); K(6500, SIB_KEY_LEFT); K(7000, SIB_KEY_LEFT | SIB_KEY_RELEASE);
  }
  K(seconds * 1000.0, 0x1B);
  std::stable_sort(script.begin(), script.end(), [](const Ev &a, const Ev &b) { return a.t < b.t; });
  eng.be = &host;
  siberian_api_t api; memset(&api, 0, sizeof api);
  api.version = 8; api.getkey = t_getkey; api.ticks_ms = t_ticks; api.con_print_at = t_print_at; api.con_puts = t_puts; api.con_cols = t_cols; api.con_rows = t_rows;
  api.gfx_open = siberian_gfx_open; api.gfx_close = siberian_gfx_close; api.gfx_tile_def = siberian_gfx_tile_def; api.gfx_set = siberian_gfx_set;
  api.gfx_row = siberian_gfx_row; api.gfx_col = siberian_gfx_col; api.gfx_fill = siberian_gfx_fill; api.gfx_scroll = siberian_gfx_scroll;
  api.gfx_sprite = siberian_gfx_sprite; api.gfx_sprite_move = siberian_gfx_sprite_move; api.gfx_sync = sync_hook; api.gfx_scroll_px = siberian_gfx_scroll_px; api.gfx_split = siberian_gfx_split;
  api.fat_load = t_fat_load; api.con_open = t_con_open; api.gfx_raw = t_raw; api.gfx_wait_ack = t_wait_ack; api.link_div = siberian_link_div; api.link_reset = t_link_reset; api.delay_ms = siberian_delay_ms;
  int r = app_main(&api, "");
  { std::string last; for (auto &x : huds) { std::string body = x.substr(x.find(' ') + 1); if (body != last) printf("%s\n", x.c_str()); last = body; } }
  printf("%s\n", log_.c_str());
  printf("app returned %d; frames=%ld bytes=%ld lost=%ld; final d1div=%d esp=%d on=%d; sim %.1f s; link bad=%u ok=%u\n", r, frames, bytesSent, bytesLost, d1Div, espIdx, (int)eng.on, clk / 1e6, eng.statLinkBad, eng.statLinkOk);
  return (r == 1 && d1Div == 13 && espIdx == 0 && !eng.on && bytesLost == 0) ? 0 : 1;
}
