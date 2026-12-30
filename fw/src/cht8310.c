#include "cht8310.h"

#include "i2c_sw.h"
#include "ts.h"

#define REG_TEMP 0x00
#define REG_HUM 0x01
#define REG_STATUS 0x02
#define REG_CONFIG 0x03
#define REG_ONESHOT 0x0F
#define REG_MANUF_ID 0xFE

#define STATUS_BUSY 0x8000
/* Power-on default 0x0880 (measures every second), plus:
 * SD: standby, measure only on a write to the one-shot register (50 nA).
 * MASK: no ALERT. The limit registers keep the values of the original firmware
 * until the sensor loses power; a violation would hold the open-drain ALERT
 * line low during sleep, and its pull-up would drain the battery. */
#define CONFIG_MASK 0x8000
#define CONFIG_SD 0x4000
#define CONFIG_ONESHOT (0x0880 | CONFIG_MASK | CONFIG_SD)

#define CONVERSION_US 20000 /* tCON 11 ms typical, no maximum given */

/* Start time of a measurement triggered since boot (RAM is lost in deep sleep,
 * where every measurement has long finished). */
static uint32_t s_t_start;
static uint8_t s_started;

static int read_reg(uint8_t reg, uint16_t *val) {
    uint8_t b[2];
    if (i2c_sw_write(CHT8310_ADDR, &reg, 1)) return -1;
    if (i2c_sw_read(CHT8310_ADDR, b, 2)) return -1;
    *val = (uint16_t)((b[0] << 8) | b[1]);
    return 0;
}

static int write_reg(uint8_t reg, uint16_t val) {
    uint8_t b[3] = {reg, val >> 8, val & 0xFF};
    return i2c_sw_write(CHT8310_ADDR, b, 3);
}

int cht8310_read_id(uint16_t *manuf) {
    return read_reg(REG_MANUF_ID, manuf);
}

int cht8310_start(void) {
    if (write_reg(REG_CONFIG, CONFIG_ONESHOT)) return -1;
    if (write_reg(REG_ONESHOT, 0)) return -1;
    s_t_start = ts_us();
    s_started = 1;
    return 0;
}

int cht8310_fetch(int16_t *t_cC, uint16_t *h_cP) {
    uint16_t cfg, status, rt, rh;
    if (s_started && ts_us() - s_t_start < CONVERSION_US) return -1;
    /* Not in our mode: the sensor has just been powered up, or still runs with
     * the settings of the original firmware. There is no result of ours. */
    if (read_reg(REG_CONFIG, &cfg)) return -1;
    if ((cfg & (CONFIG_MASK | CONFIG_SD)) != (CONFIG_MASK | CONFIG_SD)) return -1;
    /* Reading the status also releases an ALERT that is still active. */
    if (read_reg(REG_STATUS, &status) || (status & STATUS_BUSY)) return -1;
    if (read_reg(REG_TEMP, &rt) || read_reg(REG_HUM, &rh)) return -1;
    /* T = raw / 256 (two's complement, 0.03125 degC steps); RH = 100 * raw / 2^15,
     * bit 15 = 100 % reached (in hundredths) */
    int32_t t = (int32_t)(int16_t)rt * 100;
    *t_cC = (int16_t)((t + (t < 0 ? -128 : 128)) / 256);
    *h_cP = (rh & 0x8000) ? 10000 : (uint16_t)((10000u * rh + 0x4000u) >> 15);
    return 0;
}
