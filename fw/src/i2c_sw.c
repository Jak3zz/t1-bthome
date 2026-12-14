#include "i2c_sw.h"

#include <libretiny.h>
#include <sdk_private.h>

#include "gpio_pub.h"
#include "ts.h"

/* Half-period in microseconds (~100 kHz with GPIO overhead). */
#ifndef I2C_SW_HALF_US
#define I2C_SW_HALF_US 4
#endif

static uint8_t SDA, SCL;

static void udelay(uint32_t us) {
    uint32_t t = ts_us();
    while (ts_us() - t < us) {}
}
#define D() udelay(I2C_SW_HALF_US)

/* Board has external pull-ups on SDA/SCL; internal pull-up as a backup. */
static void rel(uint8_t p) { gpio_config(p, GMODE_INPUT_PULLUP); }
static void low(uint8_t p) { gpio_config(p, GMODE_OUTPUT); gpio_output(p, 0); }
static int rd(uint8_t p) { return gpio_input(p) ? 1 : 0; }

static void scl_high(void) {
    rel(SCL);
    /* honour clock stretching, max ~1 ms */
    for (int i = 0; i < 250 && !rd(SCL); i++) udelay(4);
}

static void start(void) { rel(SDA); scl_high(); D(); low(SDA); D(); low(SCL); D(); }
static void stop(void) { low(SDA); D(); scl_high(); D(); rel(SDA); D(); }

static int wbyte(uint8_t b) {
    for (int i = 7; i >= 0; i--) {
        if (b & (1 << i)) rel(SDA); else low(SDA);
        D(); scl_high(); D(); low(SCL);
    }
    rel(SDA); D(); scl_high(); D();
    int ack = !rd(SDA);
    low(SCL); D();
    return ack;
}

static uint8_t rbyte(int ack) {
    uint8_t b = 0;
    rel(SDA);
    for (int i = 7; i >= 0; i--) {
        D(); scl_high(); D();
        if (rd(SDA)) b |= (1 << i);
        low(SCL);
    }
    if (ack) low(SDA); else rel(SDA);
    D(); scl_high(); D(); low(SCL); rel(SDA);
    return b;
}

void i2c_sw_init(uint8_t sda, uint8_t scl) {
    SDA = sda; SCL = scl;
    rel(SDA); rel(SCL);
}

void i2c_sw_release(void) {
    gpio_config(SDA, GMODE_INPUT);
    gpio_config(SCL, GMODE_INPUT);
}

int i2c_sw_write(uint8_t addr7, const uint8_t *buf, int len) {
    start();
    int ok = wbyte(addr7 << 1);
    for (int i = 0; ok && i < len; i++) ok = wbyte(buf[i]);
    stop();
    return ok ? 0 : -1;
}

int i2c_sw_read(uint8_t addr7, uint8_t *buf, int len) {
    start();
    if (!wbyte((addr7 << 1) | 1)) { stop(); return -1; }
    for (int i = 0; i < len; i++) buf[i] = rbyte(i < len - 1);
    stop();
    return 0;
}
