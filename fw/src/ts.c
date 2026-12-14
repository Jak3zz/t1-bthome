#include "ts.h"

#include <libretiny.h>
#include <sdk_private.h>

#include "bk_timer.h"
#include "icu_pub.h"
#include "uart_pub.h"

static uint32_t s_base, s_last; /* continue counting if the SDK resets TIMER1 */

void ts_init(void) {
    if (REG_READ(TIMER0_2_CTL) & (1 << 1)) return; /* already running (early init) */
    s_base = s_last;
    UINT32 v = PWD_TIMER_26M_CLK_BIT;
    icu_ctrl(CMD_CLK_PWR_UP, &v);
    /* TIMER0 is the FreeRTOS tick (LibreTiny clock_rtos.c); use TIMER1. */
    REG_WRITE(REG_TIMERCTLA_PERIOD_ADDR(1), 0xFFFFFFFF);
    v = REG_READ(TIMER0_2_CTL);
    v &= ~(TIMERCTLA_CLKDIV_MASK << TIMERCTLA_CLKDIV_POSI); /* div = 1 (shared by timers 0-2) */
    v |= (1 << 1);                                          /* enable timer 1 */
    REG_WRITE(TIMER0_2_CTL, v);
}

uint32_t ts_us(void) {
    REG_WRITE(TIMER0_2_READ_CTL, (1 << 2) | 1);
    for (int i = 0; i < 10000 && (REG_READ(TIMER0_2_READ_CTL) & 1); i++) {}
    s_last = s_base + REG_READ(TIMER0_2_READ_VALUE) / 26;
    return s_last;
}

void ts_uart_flush(void) {
    uart_wait_tx_over();
}

#define TS_MAX_MARKS 24
static struct { const char *name; uint32_t us; } s_marks[TS_MAX_MARKS];
static int s_nmarks;

void ts_mark(const char *name) {
    if (s_nmarks < TS_MAX_MARKS) {
        s_marks[s_nmarks].name = name;
        s_marks[s_nmarks].us = ts_us();
        s_nmarks++;
    }
}

void ts_dump(void) {
    uint32_t prev = 0;
    for (int i = 0; i < s_nmarks; i++) {
        printf("T %7lu %+7ld %s\r\n", (unsigned long)s_marks[i].us,
               (long)(s_marks[i].us - prev), s_marks[i].name);
        prev = s_marks[i].us;
    }
    s_nmarks = 0;
}

#if TH_TIMING_EARLY
/* entry_main mark: see boot.c (__wrap_bk_misc_init_start_type) */
extern void __real_driver_init(void);
void __wrap_driver_init(void) {
    ts_mark("driver_init");
    __real_driver_init();
    ts_init();
    ts_mark("driver_init done");
}
extern void __real_lt_main(void);
void __wrap_lt_main(void) {
    ts_init();
    ts_mark("lt_main");
    __real_lt_main();
}
#endif

