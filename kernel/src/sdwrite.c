/* Siberian OS: запись секторов на SD-карту (SMHC0, PIO, CMD24). Дополняет sdcard.c (инициализация и чтение).
 * Порядок команд - по руководству D1 (7.2.4.2, запись одного блока) и U-Boot sunxi: CMD 0x80002758,
 * данные в FIFO по AHB (CTRL[31]=1, как и при чтении), ждём CC, DTC и конец занятости карты (STATUS[9]). */
#include <stdint.h>

#define SMHC0_BASE   0x04020000u
#define R32(a)       (*(volatile uint32_t *)(a))
#define SD_CTRL      R32(SMHC0_BASE + 0x00)
#define SD_BLKSIZ    R32(SMHC0_BASE + 0x10)
#define SD_BYTCNT    R32(SMHC0_BASE + 0x14)
#define SD_CMD       R32(SMHC0_BASE + 0x18)
#define SD_CMDARG    R32(SMHC0_BASE + 0x1C)
#define SD_RESP0     R32(SMHC0_BASE + 0x20)
#define SD_RINTSTS   R32(SMHC0_BASE + 0x38)
#define SD_STATUS    R32(SMHC0_BASE + 0x3C)
#define SD_FIFO      R32(SMHC0_BASE + 0x200)

#define ST_FIFO_FULL  (1u << 3)
#define ST_CARD_BUSY  (1u << 9)
#define INT_CC   (1u << 2)
#define INT_DTC  (1u << 3)
#define INT_CMD_ERR (0x2u | 0x40u | 0x100u)           /* RE, RCE, RTO */
#define INT_ERR  0x0000ABC2u                          /* как в sdcard.c: RE,RCE,DCE,RTO,DTO,FU/FO,... */
#define CMD24    0x80002758u                          /* START|WAIT_PRE|WRITE|DATA|CRC|RESP|24 */

extern int siberian_sd_read_sectors(uint32_t lba, uint32_t count, uint8_t *buf);
extern uint32_t siberian_sd_ocr __attribute__((weak));     /* из sdcard.c: бит 30 = SDHC (адрес в блоках) */

#define SD_VERIFY_WRITES 1                            /* после записи читаем сектор обратно и сравниваем */

/* один сектор. 0 = ок, <0: -1 карта занята, -2 команда, -3 FIFO, -4 данные, -5 конец записи, -6 ошибка статуса карты */
static int write_sector(uint32_t lba, const uint8_t *src)
{
    uint32_t t, r, i;
    int sdhc = &siberian_sd_ocr ? (int)((siberian_sd_ocr >> 30) & 1) : 1;

    for (t = 0; (SD_STATUS & ST_CARD_BUSY); ) if (++t > 40000000u) return -1;

    SD_CTRL |= (1u << 31);                            /* FIFO по AHB (PIO) */
    SD_CTRL |= (1u << 1);                             /* сброс FIFO */
    for (t = 0; (SD_CTRL & (1u << 1)) && t < 100000; t++) { }
    SD_BLKSIZ = 512;
    SD_BYTCNT = 512;
    SD_RINTSTS = 0xFFFFFFFFu;
    SD_CMDARG = sdhc ? lba : lba * 512u;
    SD_CMD = CMD24;

    for (i = 0; i < 128; i++) {
        uint32_t w = (uint32_t)src[i * 4] | ((uint32_t)src[i * 4 + 1] << 8) |
                     ((uint32_t)src[i * 4 + 2] << 16) | ((uint32_t)src[i * 4 + 3] << 24);
        for (t = 0; (SD_STATUS & ST_FIFO_FULL); ) {
            if (SD_RINTSTS & INT_ERR) return -3;
            if (++t > 4000000u) return -3;
        }
        SD_FIFO = w;
    }

    for (t = 0; ; ) {                                 /* команда принята и ответ получен */
        r = SD_RINTSTS;
        if (r & INT_CC) break;
        if (r & INT_CMD_ERR) return -2;
        if (++t > 4000000u) return -2;
    }
    if (SD_RESP0 & 0xFFF80000u) return -6;            /* R1: ошибки карты (диапазон, адрес, CRC, защита...) */

    for (t = 0; ; ) {                                 /* данные переданы */
        r = SD_RINTSTS;
        if (r & INT_DTC) break;
        if (r & INT_ERR) return -4;
        if (++t > 40000000u) return -4;
    }
    for (t = 0; (SD_STATUS & ST_CARD_BUSY); ) if (++t > 80000000u) return -5;   /* карта программирует */
    SD_RINTSTS = 0xFFFFFFFFu;
    return 0;
}

int siberian_sd_write_sectors(uint32_t lba, uint32_t count, const uint8_t *buf)
{
    static uint8_t vb[512];
    uint32_t s, k, j;
    for (s = 0; s < count; s++) {
        int rc = -99;
        for (k = 0; k < 3 && rc; k++) {               /* до 3 попыток: повторная запись того же сектора безопасна */
            rc = write_sector(lba + s, buf + s * 512);
#if SD_VERIFY_WRITES
            if (!rc) {
                if (siberian_sd_read_sectors(lba + s, 1, vb)) rc = -10;
                else for (j = 0; j < 512; j++) if (vb[j] != buf[s * 512 + j]) { rc = -11; break; }
            }
#endif
        }
        if (rc) return rc;
    }
    return 0;
}

/* Самотест записи: сектор 1000 (сырая область между MBR и разделом, не используется) -> запись, чтение, сравнение.
 * 0 = всё хорошо; иначе код ошибки записи/чтения (-10 чтение, -11 данные не совпали). */
int siberian_sd_selftest(void)
{
    static uint8_t a[512];
    uint32_t i, round;
    for (round = 0; round < 2; round++) {
        for (i = 0; i < 512; i++) a[i] = (uint8_t)((i * 7u + 13u) ^ (round ? 0xFFu : 0x5Au));
        int rc = siberian_sd_write_sectors(1000, 1, a);   /* сравнение с чтением уже внутри */
        if (rc) return rc;
    }
    return 0;
}
