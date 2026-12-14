#include "cht8320.h"

#include "i2c_sw.h"

/* CRC-8, poly 0x31, init 0xFF (datasheet Table 4: CRC of 0xABCD = 0x6F). */
static uint8_t crc8(const uint8_t *d, int n) {
    uint8_t c = 0xFF;
    while (n--) {
        c ^= *d++;
        for (int i = 0; i < 8; i++) c = (c & 0x80) ? (uint8_t)((c << 1) ^ 0x31) : (uint8_t)(c << 1);
    }
    return c;
}

static int cmd(uint16_t c) {
    uint8_t b[2] = {c >> 8, c & 0xFF};
    return i2c_sw_write(CHT8320_ADDR, b, 2);
}

int cht8320_read_id(uint16_t *manuf) {
    uint8_t b[3];
    if (cmd(0x3781)) return -1;
    if (i2c_sw_read(CHT8320_ADDR, b, 3)) return -1;
    if (crc8(b, 2) != b[2]) return -2;
    *manuf = (b[0] << 8) | b[1];
    return 0;
}

int cht8320_start(void) {
    return cmd(0x2400);
}

int cht8320_fetch(int16_t *t_cC, uint16_t *h_cP) {
    uint8_t b[6];
    if (i2c_sw_read(CHT8320_ADDR, b, 6)) return -1;
    if (crc8(b, 2) != b[2] || crc8(b + 3, 2) != b[5]) return -2;
    uint32_t rt = (b[0] << 8) | b[1];
    uint32_t rh = (b[3] << 8) | b[4];
    /* T = -45 + 175 * raw / 65535 ; RH = 100 * raw / 65535 (in hundredths) */
    *t_cC = (int16_t)(-4500 + (int32_t)((17500u * rt + 32767u) / 65535u));
    *h_cP = (uint16_t)((10000u * rh + 32767u) / 65535u);
    return 0;
}
