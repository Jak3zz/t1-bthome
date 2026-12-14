#pragma once
#include <stdint.h>

/* Raw wake registers captured at the very start of boot (boot.c). */
typedef struct __attribute__((packed)) {
    uint32_t gpio_wake_bak; /* LA backup of the GPIO wake status */
    uint32_t gpio_wake;     /* live SCTRL GPIO wake status */
    uint32_t rosc_timer;    /* SCTRL_ROSC_TIMER (bit 8: RTC wake) */
    uint32_t p23_cfg;       /* GPIO 23 config register (bit 0: input level) */
} th_boot_regs_t;

extern th_boot_regs_t g_boot_regs;
