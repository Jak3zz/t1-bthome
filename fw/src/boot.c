/* Start-up fix (linked with -Wl,--wrap=bk_misc_init_start_type, all builds).
 *
 * The BDK's own entry code calls bk_init_deep_wakeup_gpio_status() before
 * bk_misc_init_start_type(): it copies the GPIO wake status that was saved in
 * the LA backup register into the variable sctrl_get_deep_sleep_wake_soure()
 * checks. LibreTiny's replacement entry_main() leaves that call out, so a
 * button wake was reported as POWERON.
 *
 * Adding the call alone did not help (button wake still POWERON), so the live
 * wake status register is read too, before bk_init_deep_wakeup_gpio_status()
 * clears it, and the raw values are kept for the diag build. */
#include <libretiny.h>
#include <sdk_private.h>

#include "boot.h"
#include "ts.h"

#define REG32(a) (*(volatile uint32_t *)(a))
#define GPIO_WAKE_STATUS_BAK 0x00808004u /* REG_LA_BASE_ADDR + 4 (BK7238) */
#define GPIO_WAKE_STATUS 0x00800128u     /* SCTRL_GPIO_WAKEUP_INT_STATUS */
#define ROSC_TIMER 0x0080011Cu           /* SCTRL_ROSC_TIMER, bit 8 = RTC wake */
#define GPIO_CFG(n) (0x00802800u + (n) * 4u)

extern int bk_init_deep_wakeup_gpio_status(void);
extern void bk_save_deep_set_wakeup_gpio_status(uint32_t wakeup_gpio_num);
extern RESET_SOURCE_STATUS __real_bk_misc_init_start_type(void);

th_boot_regs_t g_boot_regs;

RESET_SOURCE_STATUS __wrap_bk_misc_init_start_type(void) {
#if TH_TIMING_EARLY
    /* first call in entry_main(), right after the C runtime start-up */
    ts_init();
    ts_mark("entry_main");
#endif
    g_boot_regs.gpio_wake_bak = REG32(GPIO_WAKE_STATUS_BAK);
    g_boot_regs.gpio_wake = REG32(GPIO_WAKE_STATUS);
    g_boot_regs.rosc_timer = REG32(ROSC_TIMER);
    g_boot_regs.p23_cfg = REG32(GPIO_CFG(23));

    bk_init_deep_wakeup_gpio_status();
    if (!g_boot_regs.gpio_wake_bak && g_boot_regs.gpio_wake && !(g_boot_regs.rosc_timer & (1u << 8)))
        /* no backup, but the live register says which pin woke us */
        bk_save_deep_set_wakeup_gpio_status(__builtin_ctz(g_boot_regs.gpio_wake));
    return __real_bk_misc_init_start_type();
}
