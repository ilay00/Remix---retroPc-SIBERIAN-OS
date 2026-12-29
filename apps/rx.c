/* RX: приём файлов с компьютера на SD-карту БЕЗ извлечения карты.
 *
 * Путь данных: ПК --USB-кабель ESP32--> ESP32 (мост) --UART2--> D1 (эта программа) --> SD.
 * На D1:   RX            (скорость 115200)        или   RX 500000   (250000, 500000, 750000, 1500000)
 * На ПК:   python sibsend.py COM5 FILE1 FILE2 ... [--baud 500000]     (закрой монитор порта Arduino!)
 * Скорости на D1 и на ПК должны совпадать. Файлы попадают в корень карты (имена 8.3), существующие перезаписываются,
 * так можно обновлять BOOT.BIN и программы прямо на плате. Пока идёт передача, экран D1 не меняется
 * (по тому же каналу идут данные); итог печатается в конце. Ядро менять не нужно: программа сама говорит с UART2.
 *
 * Протокол кадров (одинаков в обе стороны):  A5  тип  длина(2, мл. первым)  данные...  CRC16(2, мл. первым)
 * CRC16-CCITT (поли 0x1021, начало FFFF) считается по типу, длине и данным.
 *   ПК -> D1:  'H' привет   'F' файл: размер(4) + имя + 0   'D' блок: номер(2) + до 4096 байт
 *              'E' конец файла: CRC32(4)   'Q' конец сеанса
 *   D1 -> ПК:  'R' готов (версия, макс. блок(2))   'K' принято: тип [+номер блока(2)]
 *              'N' повтори: ожидаемый номер блока(2)   'Z' файл обработан: код(4), 0 = записан на SD   'X' ошибка: код(4)
 */
#include "siberian_api.h"

#define SCRATCH_BASE 0x41000000u          /* принимаемый файл копится здесь (до 16 МБ), потом пишется на карту */
#define FILE_MAX     0x01000000u
#define BLOCK_MAX    4096
#define FR_MAX       (BLOCK_MAX + 2)

#ifdef RX_HOST
/* ---- хост-тест: "железо" подставляет тест (rx_host.c) ---- */
extern void     hw_tx(uint8_t b);
extern int      hw_rx_ready(void);
extern uint8_t  hw_rx(void);
extern void     hw_tx_wait_idle(void);
extern void     hw_set_div(uint32_t div);
extern void     hw_pause_ms(uint32_t ms);
extern uint8_t *rx_scratch;
#define SCRATCH_PTR (rx_scratch)
#else
#define SCRATCH_PTR ((uint8_t *)(uintptr_t)SCRATCH_BASE)
#define U2_BASE 0x02500800u
#define U2(off) (*(volatile uint32_t *)(U2_BASE + (off)))
static void hw_tx(uint8_t b)       { while (!(U2(0x14) & 0x20)) { } U2(0x00) = b; }
static int  hw_rx_ready(void)      { return U2(0x14) & 1; }
static uint8_t hw_rx(void)         { return (uint8_t)U2(0x00); }
static void hw_tx_wait_idle(void)  { while (!(U2(0x14) & 0x40)) { } }
static void hw_set_div(uint32_t d)
{
    hw_tx_wait_idle();
    U2(0x0C) = 0x83; U2(0x00) = d & 0xFF; U2(0x04) = (d >> 8) & 0xFF; U2(0x0C) = 0x03;
    U2(0x08) = 0x07;                                   /* FIFO: сбросить */
}
#endif

static const siberian_api_t *A;

static void pause_ms(uint32_t ms)
{
#ifdef RX_HOST
    hw_pause_ms(ms);
#else
    uint32_t t = A->ticks_ms();
    while ((uint32_t)(A->ticks_ms() - t) < ms) { }
#endif
}

/* ---------- CRC ---------- */
static uint16_t crc16t[256];
static uint32_t crc32t[256];

static void crc_init(void)
{
    int i, k;
    for (i = 0; i < 256; i++) {
        uint16_t c = (uint16_t)(i << 8);
        uint32_t d = (uint32_t)i;
        for (k = 0; k < 8; k++) {
            c = (c & 0x8000) ? (uint16_t)((c << 1) ^ 0x1021) : (uint16_t)(c << 1);
            d = (d & 1) ? (d >> 1) ^ 0xEDB88320u : d >> 1;
        }
        crc16t[i] = c; crc32t[i] = d;
    }
}
static uint16_t crc16u(uint16_t c, uint8_t b) { return (uint16_t)((c << 8) ^ crc16t[(c >> 8) ^ b]); }

/* ---------- приём байтов с таймаутом ---------- */
static int rx_byte(uint32_t tmo)
{
    uint32_t t0 = 0, n = 0;
    if (hw_rx_ready()) return hw_rx();
    if (tmo == 0) return -1;
    t0 = A->ticks_ms();
    for (;;) {
        if (hw_rx_ready()) return hw_rx();
        if (((++n) & 63) == 0 && (uint32_t)(A->ticks_ms() - t0) >= tmo) return -1;
    }
}

static void drain(void) { while (rx_byte(30) >= 0) { } }          /* ждём тишину: хвост испорченного кадра */

static uint8_t fr[FR_MAX + 8];                                     /* данные принятого кадра */
static int fr_len;

/* >=0: тип кадра, -1: время вышло, -2: кадр испорчен */
static int rx_frame(uint32_t tmo)
{
    int c, type, lo, hi, i;
    uint16_t crc;
    do { c = rx_byte(tmo); if (c < 0) return -1; } while (c != 0xA5);
    type = rx_byte(300); lo = rx_byte(300); hi = rx_byte(300);
    if (type < 0 || lo < 0 || hi < 0) { drain(); return -2; }
    fr_len = lo | (hi << 8);
    if (fr_len > FR_MAX) { drain(); return -2; }
    crc = 0xFFFF;
    crc = crc16u(crc, (uint8_t)type); crc = crc16u(crc, (uint8_t)lo); crc = crc16u(crc, (uint8_t)hi);
    for (i = 0; i < fr_len; i++) {
        c = rx_byte(300);
        if (c < 0) { drain(); return -2; }
        fr[i] = (uint8_t)c; crc = crc16u(crc, (uint8_t)c);
    }
    lo = rx_byte(300); hi = rx_byte(300);
    if (lo < 0 || hi < 0 || crc != (uint16_t)(lo | (hi << 8))) { drain(); return -2; }
    return type;
}

static void tx_frame(int type, const uint8_t *p, int n)
{
    uint16_t crc = 0xFFFF;
    int i;
    hw_tx(0xA5); hw_tx((uint8_t)type); hw_tx((uint8_t)n); hw_tx((uint8_t)(n >> 8));
    crc = crc16u(crc, (uint8_t)type); crc = crc16u(crc, (uint8_t)n); crc = crc16u(crc, (uint8_t)(n >> 8));
    for (i = 0; i < n; i++) { hw_tx(p[i]); crc = crc16u(crc, p[i]); }
    hw_tx((uint8_t)crc); hw_tx((uint8_t)(crc >> 8));
}

static void tx_k(int what, int seq)                                /* 'K': принято */
{
    uint8_t p[3]; p[0] = (uint8_t)what; p[1] = (uint8_t)seq; p[2] = (uint8_t)(seq >> 8);
    tx_frame('K', p, what == 'D' ? 3 : 1);
}
static void tx_n(int expect)                                       /* 'N': повтори */
{
    uint8_t p[2]; p[0] = (uint8_t)expect; p[1] = (uint8_t)(expect >> 8);
    tx_frame('N', p, 2);
}
static void tx_code(int type, int32_t code)                        /* 'Z' / 'X' */
{
    uint8_t p[4]; p[0] = (uint8_t)code; p[1] = (uint8_t)(code >> 8); p[2] = (uint8_t)(code >> 16); p[3] = (uint8_t)(code >> 24);
    tx_frame(type, p, 4);
}

/* ---------- вывод ---------- */
static void put_uint(uint32_t v)
{
    char t[11], o[12]; int n = 0, k = 0;
    do { t[n++] = (char)('0' + v % 10); v /= 10; } while (v);
    while (n) o[k++] = t[--n];
    o[k] = 0;
    A->con_puts(o);
}
static void put_int(int32_t v) { if (v < 0) { A->con_puts("-"); v = -v; } put_uint((uint32_t)v); }

/* ---------- итоги по файлам ---------- */
#define RES_MAX 12
static char     res_name[RES_MAX][14];
static int32_t  res_code[RES_MAX];
static uint32_t res_size[RES_MAX];
static int      res_n;

static const uint32_t DIVS[5]  = { 13, 6, 3, 2, 1 };               /* делители UART: 24 МГц / 16 / d */
static const uint32_t BAUDS[5] = { 115200, 250000, 500000, 750000, 1500000 };

/* ---------- сеанс приема ---------- */
static int session(void)
{
    uint8_t *buf = SCRATCH_PTR;
    int have = 0, expect = 0, t, i;
    uint32_t size = 0, got = 0;
    char name[14];
    uint32_t idle = 90000;                                          /* до первого кадра ждём долго, потом - 20 с между кадрами */

    for (;;) {
        t = rx_frame(idle);
        if (t == -1) return -1;                                      /* ПК молчит */
        idle = 20000;
        if (t == -2) { tx_n(have ? expect : 0); continue; }
        if (t == 'H') {
            uint8_t p[3]; p[0] = 1; p[1] = (uint8_t)BLOCK_MAX; p[2] = (uint8_t)(BLOCK_MAX >> 8);
            tx_frame('R', p, 3);
        } else if (t == 'F') {
            int ok = fr_len >= 6 && fr_len <= 4 + 14;
            if (ok) {
                size = (uint32_t)fr[0] | ((uint32_t)fr[1] << 8) | ((uint32_t)fr[2] << 16) | ((uint32_t)fr[3] << 24);
                for (i = 0; i + 4 < fr_len && i < 13; i++) {
                    char c = (char)fr[4 + i];
                    if (c == 0) break;
                    if (c >= 'a' && c <= 'z') c = (char)(c - 32);
                    name[i] = c;
                }
                name[i] = 0;
                if (i == 0 || size > FILE_MAX) ok = 0;
            }
            if (!ok) { tx_code('X', 1); continue; }
            have = 1; expect = 0; got = 0;
            tx_k('F', 0);
        } else if (t == 'D') {
            int seq;
            if (!have || fr_len < 2) { tx_code('X', 2); continue; }
            seq = fr[0] | (fr[1] << 8);
            if (seq == expect) {
                uint32_t n = (uint32_t)(fr_len - 2);
                if (got + n > size) { tx_code('X', 3); continue; }
                for (i = 0; i < (int)n; i++) buf[got + (uint32_t)i] = fr[2 + i];
                got += n; expect++;
                tx_k('D', seq);
            } else if (seq == ((expect - 1) & 0xFFFF)) {
                tx_k('D', seq);                                       /* повтор уже принятого: подтверждение потерялось */
            } else {
                tx_n(expect);
            }
        } else if (t == 'E') {
            int32_t code = 0;
            if (!have || fr_len < 4) { tx_code('X', 4); continue; }
            if (got != size) code = 1001;
            else {
                uint32_t want = (uint32_t)fr[0] | ((uint32_t)fr[1] << 8) | ((uint32_t)fr[2] << 16) | ((uint32_t)fr[3] << 24);
                uint32_t c = 0xFFFFFFFFu, k;
                for (k = 0; k < size; k++) c = (c >> 8) ^ crc32t[(c ^ buf[k]) & 0xFF];
                c = ~c;
                if (c != want) code = 1000;
            }
            if (code == 0) code = A->fat_save(name, buf, size);
            if (res_n < RES_MAX) {
                for (i = 0; name[i] && i < 13; i++) res_name[res_n][i] = name[i];
                res_name[res_n][i] = 0; res_code[res_n] = code; res_size[res_n] = size; res_n++;
            }
            have = 0;
            tx_code('Z', code);
            idle = 20000;
        } else if (t == 'Q') {
            tx_k('Q', 0);
            return 0;
        }
    }
}

int app_main(const siberian_api_t *api, const char *args)
{
    int idx = 0, i, got_ack = 0;
    uint32_t v = 0, t0;
    int r;
    A = api;
    if (A->version < 4) { A->con_puts("?NEED API V4\n"); return 0; }

    while (*args == ' ') args++;                                   /* скорость: номер 0..4 или сама скорость */
    while (*args >= '0' && *args <= '9') v = v * 10 + (uint32_t)(*args++ - '0');
    if (v) {
        idx = -1;
        if (v <= 4) idx = (int)v;
        else for (i = 0; i < 5; i++) if (BAUDS[i] == v) idx = i;
        if (idx < 0) { A->con_puts("?SPEEDS: 115200 250000 500000 750000 1500000\n"); return 0; }
    }

    crc_init();
    res_n = 0;
    A->con_puts("RX: FILES FROM PC TO SD\n");
    A->con_puts("ON PC: SIBSEND.PY PORT FILE");
    if (idx) { A->con_puts(" --BAUD "); put_uint(BAUDS[idx]); }
    A->con_puts("\nWAITING UP TO 90 S, SCREEN IS FROZEN\nWHILE FILES ARE TRANSFERRED...\n");

    /* мост: команда 0x50 + номер скорости; ESP32 отвечает ACK (0x06) и переключает оба порта */
    while (hw_rx_ready()) hw_rx();
    hw_tx(0x50); hw_tx((uint8_t)idx);
    t0 = A->ticks_ms();
    while ((uint32_t)(A->ticks_ms() - t0) < 600 && !got_ack) if (hw_rx_ready() && hw_rx() == 0x06) got_ack = 1;
    if (!got_ack) { A->con_puts("?ESP32 DID NOT ANSWER (FLASH THE NEW SKETCH)\n"); return 0; }
    pause_ms(30);
    hw_set_div(DIVS[idx]);
    pause_ms(10);
    while (hw_rx_ready()) hw_rx();

    r = session();

    /* выход из моста: FE FD FC FB; затем обычная скорость и ACK от ESP32 */
    hw_tx(0xFE); hw_tx(0xFD); hw_tx(0xFC); hw_tx(0xFB);
    hw_tx_wait_idle();
    pause_ms(3);
    hw_set_div(13);
    pause_ms(15);
    while (hw_rx_ready()) hw_rx();
    t0 = A->ticks_ms();
    got_ack = 0;
    while ((uint32_t)(A->ticks_ms() - t0) < 1500 && !got_ack) if (hw_rx_ready() && hw_rx() == 0x06) got_ack = 1;
    while (hw_rx_ready()) hw_rx();

    if (r < 0) A->con_puts("?PC DID NOT ANSWER (TIMEOUT)\n");
    for (i = 0; i < res_n; i++) {
        if (res_code[i] == 0) { A->con_puts("OK    "); A->con_puts(res_name[i]); A->con_puts("  "); put_uint(res_size[i]); A->con_puts(" BYTES\n"); }
        else {
            A->con_puts("FAIL  "); A->con_puts(res_name[i]);
            if (res_code[i] == 1000) A->con_puts("  CHECKSUM ERROR\n");
            else if (res_code[i] == 1001) A->con_puts("  SIZE MISMATCH\n");
            else { A->con_puts("  SD/FAT ERROR "); put_int(res_code[i]); A->con_puts("\n"); }
        }
    }
    if (r == 0 && res_n == 0) A->con_puts("NOTHING RECEIVED\n");
    if (!got_ack) A->con_puts("(ESP32 LINK NOT CONFIRMED - IF SCREEN STALLS, PRESS RESET)\n");
    A->con_puts("RX DONE\n");
    return 0;
}
