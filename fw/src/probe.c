/* Phase 4 hardware probing: GPIO pull survey + bit-banged I2C scan.
 * Built only with -DTH_PROBE=1. Never drives a pin high; I2C lines are
 * emulated open-drain (output low / input). */
#if TH_PROBE
#include <rtos_pub.h>
#include <libretiny.h>
#include <sdk_private.h>

#include "gpio_pub.h"
#include "ts.h"

/* T1-U pins that are bonded out, minus UART1 (P10/P11). */
static const uint8_t pins[] = {0, 1, 6, 8, 9, 14, 15, 16, 17, 20, 21, 22, 23, 24, 26, 28};
#define NPINS (sizeof(pins) / sizeof(pins[0]))

static void udelay(uint32_t us) {
    uint32_t t = ts_us();
    while (ts_us() - t < us) {}
}

/* ---- open-drain bit-bang I2C ---- */
static uint8_t SDA, SCL;
static void rel(uint8_t p) { gpio_config(p, GMODE_INPUT_PULLUP); }
static void low(uint8_t p) { gpio_config(p, GMODE_OUTPUT); gpio_output(p, 0); }
static int rd(uint8_t p) { return gpio_input(p) ? 1 : 0; }
#define HD 10

static void i2c_start(void) { rel(SDA); rel(SCL); udelay(HD); low(SDA); udelay(HD); low(SCL); udelay(HD); }
static void i2c_stop(void) { low(SDA); udelay(HD); rel(SCL); udelay(HD); rel(SDA); udelay(HD); }
static int i2c_write(uint8_t b) {
    for (int i = 7; i >= 0; i--) {
        if (b & (1 << i)) rel(SDA); else low(SDA);
        udelay(HD); rel(SCL); udelay(HD); low(SCL);
    }
    rel(SDA); udelay(HD); rel(SCL); udelay(HD);
    int nack = rd(SDA);
    low(SCL); udelay(HD);
    return !nack;
}

static int scan_pair(uint8_t sda, uint8_t scl) {
    SDA = sda; SCL = scl;
    rel(SDA); rel(SCL); udelay(50);
    if (!rd(SDA) || !rd(SCL)) return 0; /* bus not idle-high */
    int found = 0;
    for (uint8_t a = 0x08; a < 0x78; a++) {
        i2c_start();
        int ack = i2c_write(a << 1);
        i2c_stop();
        if (ack) {
            TLOG("  I2C ACK sda=P%d scl=P%d addr=0x%02X", sda, scl, a);
            found++;
        }
    }
    rel(SDA); rel(SCL);
    return found;
}

void probe_run(void) {
    uint8_t ext_high[NPINS];
    int nh = 0;
    TLOG("== GPIO survey (pd = internal pull-down, pu = internal pull-up)");
    for (unsigned i = 0; i < NPINS; i++) {
        uint8_t p = pins[i];
        gpio_config(p, GMODE_INPUT_PULLDOWN); udelay(500);
        int pd = rd(p);
        gpio_config(p, GMODE_INPUT_PULLUP); udelay(500);
        int pu = rd(p);
        gpio_config(p, GMODE_INPUT); udelay(500);
        int hz = rd(p);
        const char *cls = (pd && pu) ? "EXT-HIGH" : (!pd && !pu) ? "EXT-LOW" : (!pd && pu) ? "floating" : "odd";
        TLOG("P%-2d pd=%d pu=%d hz=%d  %s", p, pd, pu, hz, cls);
        if (pd && pu) ext_high[nh++] = p;
    }
    TLOG("== I2C scan over %d externally-high pins", nh);
    int total = 0;
    for (int i = 0; i < nh; i++)
        for (int j = 0; j < nh; j++)
            if (i != j) total += scan_pair(ext_high[i], ext_high[j]);
    TLOG("== I2C scan done, %d ACKs", total);
    for (unsigned i = 0; i < NPINS; i++) gpio_config(pins[i], GMODE_INPUT);
}

/* Watch ALL bonded pins (internal pull-up, except P6 = LED drive and the
 * I2C lines) for 30 s and log every change: finds the button GPIO. */
void probe_all_pins_watch(void) {
    static const uint8_t wp[] = {0, 1, 8, 14, 15, 16, 17, 20, 21, 22, 23, 26, 28};
    uint32_t last = 0xFFFFFFFF;
    for (unsigned i = 0; i < sizeof(wp); i++) gpio_config(wp[i], GMODE_INPUT_PULLUP);
    TLOG("== Watching pins 30 s: PRESS THE BUTTON several times now");
    uint32_t t0 = ts_us();
    while (ts_us() - t0 < 30000000) {
        uint32_t m = 0;
        for (unsigned i = 0; i < sizeof(wp); i++)
            if (rd(wp[i])) m |= 1u << wp[i];
        if (m != last) {
            char s[128]; int n = 0;
            for (unsigned i = 0; i < sizeof(wp); i++)
                n += snprintf(s + n, sizeof(s) - n, "P%d=%d ", wp[i], (int)((m >> wp[i]) & 1));
            TLOG("%s", s);
            last = m;
        }
        rtos_delay_milliseconds(20);
    }
    for (unsigned i = 0; i < sizeof(wp); i++) gpio_config(wp[i], GMODE_INPUT);
    TLOG("== watch done");
}

/* Button (P23) + LED (P6 via Q1) test. Runs ~40 s, then sleeps. */
void probe_button_led(void) {
    TLOG("== LED test: P6 HIGH for 3 s x3 (watch LED1)");
    for (int k = 0; k < 3; k++) {
        gpio_config(6, GMODE_OUTPUT);
        gpio_output(6, 1);
        TLOG("P6 = 1 (LED should be ON)");
        rtos_delay_milliseconds(3000);
        gpio_output(6, 0);
        TLOG("P6 = 0 (LED should be OFF)");
        rtos_delay_milliseconds(2000);
    }
    gpio_config(6, GMODE_INPUT_PULLDOWN);

    TLOG("== Button test 25 s: P23 levels with pull-up / no pull / pull-down every 250 ms; PRESS NOW");
    int last = -1;
    for (int i = 0; i < 100; i++) {
        gpio_config(23, GMODE_INPUT_PULLUP);
        udelay(200);
        int pu = rd(23);
        gpio_config(23, GMODE_INPUT);
        udelay(200);
        int hz = rd(23);
        gpio_config(23, GMODE_INPUT_PULLDOWN);
        udelay(200);
        int pd = rd(23);
        int v = (pu << 2) | (hz << 1) | pd;
        if (v != last) TLOG("P23 pu=%d hz=%d pd=%d", pu, hz, pd);
        last = v;
        rtos_delay_milliseconds(250);
    }
    gpio_config(23, GMODE_INPUT_PULLUP);
    TLOG("== probe done");
}
#endif
