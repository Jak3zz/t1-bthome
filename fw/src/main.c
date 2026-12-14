/* T1-BTHome: BTHome v2 T/RH sensor on a Tuya T1 (BK7238) module.
 * Timer wake: measure, broadcast, deep sleep. Power-on / button wake: also
 * config mode (cfgmode.c). */
#include <libretiny.h>
#include <sdk_private.h>

#include <string.h>
#include <rtos_pub.h>
#include <sys_rtos.h>

#include "adc.h"
#include "gpio_pub.h"
#include "sys_ctrl_pub.h"
#include "ble_adv.h"
#include "boot.h"
#include "bthome.h"
#include "cfgmode.h"
#include "settings.h"
#include "cht8320.h"
#include "i2c_sw.h"
#include "ts.h"

#define PIN_SDA 24
#define PIN_SCL 9
#define BAT_ADC_CH 3          /* P20 */
#define PIN_BAT_EN 21         /* high = battery divider on P20 connected (Q2/Q3), found 2026-12-14 */
#define BAT_DIV_PERMILLE 497  /* P20 / battery with P21 high: 1554 mV at 3125 mV, 2026-12-14 */
#ifndef TH_BAT_SETTLE_US
#define TH_BAT_SETTLE_US 300 /* P21 high -> P20 settled: 99.5 % after 0.64 ms incl. one conversion */
#endif

#define PIN_BUTTON 23 /* module pin 3, active low, wakes from deep sleep */
#define TH_FW_VERSION {0, 8, 1} /* keep in step with custom_fw_version (platformio.ini) */

/* Config mode on power-on / button wake (docs/gatt.md). 0 for measurement builds. */
#ifndef TH_CONFIG_MODE
#define TH_CONFIG_MODE 1
#endif

/* 2xAAA alkaline: 3.0 V = 100 %, 2.0 V = 0 % (linear; refine later). */
extern int bk_rand(void);

static uint8_t battery_pct(int mv) {
    if (mv >= 3000) return 100;
    if (mv <= 2000) return 0;
    return (uint8_t)((mv - 2000) / 10);
}

/* Build-time override of the wake interval (debug/test builds); 0 = use the
 * stored setting (default 120 s). */
#ifndef TH_WAKE_INTERVAL_S
#define TH_WAKE_INTERVAL_S 0
#endif

/* Needed by LibreTiny's sctrl_enter_rtos_deep_sleep_fix() (normally Arduino). */
void delayMilliseconds(unsigned long ms) {
    uint32_t t = ts_us();
    while (ts_us() - t < ms * 1000) {}
}

#define PIN_LED 6 /* drives Q1 base; must be held LOW in sleep or LED leaks */

/* Deep sleep via the BDK's own BK7238-aware sctrl_enter_rtos_deep_sleep()
 * (sys_ctrl.c), NOT LibreTiny's sctrl_enter_rtos_deep_sleep_fix(): the LT copy
 * lacks the BK7238 branch (writes BK7231 analog constants, no BLE power-down,
 * no ROSC calibration). Tick rate 32000/s as in BDK bk_enter_deep_sleep_mode().
 * TH_SLEEP_IMPL=0 selects the LibreTiny path for A/B comparison. */
#ifndef TH_SLEEP_IMPL
#define TH_SLEEP_IMPL 1
#endif

/* Put pins in their sleep state and enter deep sleep. Never returns. */
static void board_sleep(uint32_t seconds) {
    gpio_config(PIN_LED, GMODE_OUTPUT);
    gpio_output(PIN_LED, 0);
    TMARK("sleep");
#if TH_TIMING
    ts_dump();
#endif
    TLOG("sleep %lu s (impl %d)", (unsigned long)seconds, TH_SLEEP_IMPL);
    ts_uart_flush();
    /* bk_reboot() (reboot command, firmware update) leaves RESET_SOURCE_REBOOT
     * in the SW retention register, and bk_misc_init_start_type() writes it
     * back instead of clearing it, so every later timer wake would report
     * "reboot". Clear the reset-reason fields; a watchdog sets them again. */
    uint32_t ret;
    sctrl_ctrl(CMD_GET_SCTRL_RETETION, &ret);
    ret &= ~(SW_RETENTION_WDT_FLAG | SW_RETENTION_VAL_MASK);
    sctrl_ctrl(CMD_SET_SCTRL_RETETION, &ret);
#if TH_SLEEP_IMPL == 1
    static PS_DEEP_CTRL_PARAM p;
    memset(&p, 0, sizeof(p));
    /* Timer + button (P23 falling edge, internal pull-up in sleep). Side
     * effect wanted: with any wake source besides RTC the BDK does not keep
     * the ROSC auto-calibration running every 2 s during sleep (it powers the
     * 26 MHz crystal); the ROSC is still calibrated once when entering sleep. */
    p.wake_up_way = PS_DEEP_WAKEUP_RTC | PS_DEEP_WAKEUP_GPIO;
    p.gpio_index_map = 1u << PIN_BUTTON;
    p.gpio_edge_map = 1u << PIN_BUTTON; /* 1 = low level / falling edge */
    p.sleep_time = seconds * 32000;
    p.lpo_32k_src = LPO_SELECT_ROSC;
    /* "stay" = keep this pin's config (don't switch to high-Z) in deep sleep */
    p.gpio_stay_lo_map = (1u << PIN_LED) | (1u << PIN_BAT_EN);
    GLOBAL_INT_DECLARATION();
    GLOBAL_INT_DISABLE();
    sddev_control(SCTRL_DEV_NAME, CMD_SCTRL_RTOS_DEEP_SLEEP, &p);
    delay(5);
    GLOBAL_INT_RESTORE();
#else
    lt_deep_sleep_keep_floating_gpio(1u << PIN_LED, true);
    lt_deep_sleep_config_timer(seconds * 1000);
    lt_deep_sleep_enter();
#endif
    while (1) {}
}

/* FreeRTOS idle hook (linked with -Wl,--wrap=vApplicationIdleHook; LT's own
 * version is empty, so the CPU would spin at 120 MHz while e.g. waiting for
 * the advertising window). WFI() = CP15 "wait for interrupt" (BDK
 * boot_handlers.S); the RTOS tick or any BLE/peripheral IRQ wakes it. */
#ifndef TH_IDLE_WFI
#define TH_IDLE_WFI 1
#endif
extern void WFI(void);
#if TH_TIMING
uint32_t th_idle_us; /* time spent in WFI, for CPU duty measurement */
#endif
void __wrap_vApplicationIdleHook(void) {
#if TH_IDLE_WFI
#if TH_TIMING
    uint32_t t = ts_us();
    WFI();
    th_idle_us += ts_us() - t;
#else
    WFI();
#endif
#endif
}

static const char *wake_name(RESET_SOURCE_STATUS s) {
    switch (s) {
        case RESET_SOURCE_POWERON: return "power-on";
        case RESET_SOURCE_REBOOT: return "reboot";
        case RESET_SOURCE_WATCHDOG: return "watchdog";
        case RESET_SOURCE_DEEPPS_GPIO: return "gpio";
        case RESET_SOURCE_DEEPPS_RTC: return "timer";
        default: return "other";
    }
}

#if TH_HOLD
/* Current-measurement build (docs/power-log.md): each phase lasts TH_HOLD_S seconds so
 * a multimeter settles; "PHASE n" is printed on UART1 at the start of each.
 * Afterwards the normal cycle runs once and the device sleeps
 * TH_WAKE_INTERVAL_S (sleep current). */
#ifndef TH_HOLD_S
#define TH_HOLD_S 15
#endif
static void phase(int n, const char *what) {
    printf("PHASE %d %s\r\n", n, what);
    ts_uart_flush();
}

static void hold_phases(void) {
    static const uint8_t adv[] = {0x02, 0x01, 0x06, 0x08, 0x09, 'T', 'H', '-', 'H', 'O', 'L', 'D'};
    phase(1, "CPU busy 120 MHz, RF off");
    uint32_t t0 = ts_us();
    while (ts_us() - t0 < TH_HOLD_S * 1000000u) {}
    phase(2, "CPU idle (WFI), RF off");
    rtos_delay_milliseconds(TH_HOLD_S * 1000);
    ble_adv_init(0);
    phase(3, "RF + BLE stack up, idle");
    rtos_delay_milliseconds(TH_HOLD_S * 1000);
    phase(4, "advertising every 30 ms");
    /* max_adv_evt is 8 bits: repeat bursts of 200 events to fill the phase */
    t0 = ts_us();
    while (ts_us() - t0 < TH_HOLD_S * 1000000u)
        ble_adv_burst(adv, sizeof(adv), 200 < TH_HOLD_S * 1000 / 30 ? 200 : TH_HOLD_S * 1000 / 30, 30);
    phase(5, "advertising every 1000 ms");
    ble_adv_burst(adv, sizeof(adv), TH_HOLD_S, 1000);
    phase(6, "normal cycle, then deep sleep");
}
#endif

static th_config_t s_cfg;
static uint8_t s_pid;
static uint8_t s_lo2[2];

/* Sensor (pre-triggered result, else a fresh measurement), offsets applied. */
static int read_sensor(int16_t *t, uint16_t *h) {
    int r = cht8320_fetch(t, h);
    if (r != 0) {
        /* first boot / no pending result: measure now (~40-60 ms) */
        uint32_t t0 = ts_us();
        cht8320_start();
        do {
            rtos_delay_milliseconds(5);
            r = cht8320_fetch(t, h);
        } while (r == -1 && ts_us() - t0 < 120000);
        TLOG("sensor: fresh measure r=%d (%lu us)", r, (unsigned long)(ts_us() - t0));
    }
    if (r == 0) {
        int tt = *t + s_cfg.temp_offset_cC;
        int hh = (int)*h + s_cfg.hum_offset_cP;
        *t = (int16_t)tt;
        *h = (uint16_t)(hh < 0 ? 0 : hh > 10000 ? 10000 : hh);
    }
    return r;
}

/* Battery: P20 / ADC3 through a divider that P21 switches on (Q2/Q3). It is
 * on only for the reading; P21 is driven low again and kept low in sleep. */
static void busy_wait_us(uint32_t us) {
    uint32_t t0 = ts_us();
    while (ts_us() - t0 < us) {}
}

static int read_battery_mv(void) {
    gpio_config(PIN_BAT_EN, GMODE_OUTPUT);
    gpio_output(PIN_BAT_EN, 1);
    busy_wait_us(TH_BAT_SETTLE_US);
    int pin_mv = adc_raw_to_mv(adc_read_raw(BAT_ADC_CH, 1));
    gpio_output(PIN_BAT_EN, 0);
    return pin_mv > 0 ? (int)(pin_mv * 1000L / BAT_DIV_PERMILLE) : 0;
}

static int build_adv(const bthome_data_t *d, uint8_t *adv) {
    return bthome_build(adv, d, s_lo2);
}

/* cfgmode callback: fresh T/H reading -> status + BTHome advert (next packet
 * id). The next measurement is triggered right away, so the following call
 * (10 s later) just fetches it. The battery is not re-read: with the BLE stack
 * running the SARADC is shared with the BDK and readings jump (31715, 3379,
 * 3250 mV vs 2908 mV measured at boot), and it does not change in minutes. */
static int cfg_measure(th_status_t *st, uint8_t *adv) {
    bthome_data_t d = {0};
    int16_t t = 0; uint16_t h = 0;
    int r = read_sensor(&t, &h);
    cht8320_start();
    d.has_th = (r == 0);
    d.temp_cC = t;
    d.hum_cP = h;
    d.battery_mV = st->battery_mV; /* boot reading */
    d.battery_pct = battery_pct(d.battery_mV);
    d.packet_id = ++s_pid;
    st->temp_cC = d.has_th ? t : 0x7FFF;
    st->hum_cP = d.has_th ? h : 0xFFFF;
    return build_adv(&d, adv);
}

#if TH_DIAG
/* Investigation build (docs/decisions.md), read over GATT (cfgmode.c, ...0006):
 * raw wake registers and the P20 settling curve after P21 goes high. */
#define DIAG_N 16
static struct __attribute__((packed)) {
    uint8_t version, start_type;
    th_boot_regs_t regs;
    uint16_t t_us[DIAG_N]; /* time after P21 high */
    int16_t mv[DIAG_N];    /* P20 at that time, fast ADC (4/4) */
    int16_t slow_mv;       /* P20 after 5 ms more, BDK default ADC (0x10/0x20) */
    int16_t off_mv;        /* P20 1 ms after P21 low again */
    int16_t bat_mv;        /* read_battery_mv() */
} s_diag;

static void diag_run(RESET_SOURCE_STATUS st) {
    extern uint8_t adc_pre_div, adc_samp_rate;
    s_diag.version = 2;
    s_diag.start_type = (uint8_t)st;
    s_diag.regs = g_boot_regs;
    gpio_config(PIN_BAT_EN, GMODE_OUTPUT);
    gpio_output(PIN_BAT_EN, 0);
    busy_wait_us(2000);
    uint32_t t0 = ts_us();
    gpio_output(PIN_BAT_EN, 1);
    for (int i = 0; i < DIAG_N; i++) {
        s_diag.mv[i] = (int16_t)adc_raw_to_mv(adc_read_raw(BAT_ADC_CH, 1));
        s_diag.t_us[i] = (uint16_t)(ts_us() - t0);
        if (i >= 8) busy_wait_us(250 << (i - 8)); /* stretch the later points */
    }
    busy_wait_us(5000);
    adc_pre_div = 0x10;
    adc_samp_rate = 0x20;
    s_diag.slow_mv = (int16_t)adc_raw_to_mv(adc_read_raw(BAT_ADC_CH, 1));
    adc_pre_div = 4;
    adc_samp_rate = 4;
    gpio_output(PIN_BAT_EN, 0);
    busy_wait_us(1000);
    s_diag.off_mv = (int16_t)adc_raw_to_mv(adc_read_raw(BAT_ADC_CH, 1));
    s_diag.bat_mv = (int16_t)read_battery_mv();
}
#endif

static void app_task(void *arg) {
    (void)arg;
    TMARK("rtos up");
    TLOG("rtos up");
    RESET_SOURCE_STATUS st = bk_misc_get_start_type();
    TLOG("boot: wake=%s (%d) cpu=%u MHz", wake_name(st), (int)st, (unsigned)lt_cpu_get_freq_mhz());
#if TH_PROBE == 1
    extern void probe_run(void);
    probe_run();
#elif TH_PROBE == 2
    extern void probe_button_led(void);
    probe_button_led();
#elif TH_PROBE == 3
    extern void probe_all_pins_watch(void);
    probe_all_pins_watch();
#endif
#if TH_HOLD
    hold_phases();
#endif
#if TH_DIAG
    if (st == RESET_SOURCE_POWERON || st == RESET_SOURCE_DEEPPS_GPIO) {
        diag_run(st);
        cfgmode_set_diag(&s_diag, sizeof(s_diag));
    }
#endif
    int r = settings_load(&s_cfg);
    TMARK("settings");
    TLOG("settings: %s, wake %u s, adv %u x %u ms, tx %d dBm, offs %d/%d, window %u s, flags %u",
         r ? "defaults" : "flash", s_cfg.wake_interval_s, s_cfg.adv_count, s_cfg.adv_interval_ms,
         s_cfg.tx_power_dbm, s_cfg.temp_offset_cC, s_cfg.hum_offset_cP, s_cfg.config_window_s, s_cfg.flags);

    bthome_data_t d = {0};
    int16_t t = 0; uint16_t h = 0;

    /* 1. Sensor: result of the measurement triggered before the last sleep. */
    i2c_sw_init(PIN_SDA, PIN_SCL);
    r = read_sensor(&t, &h);
    TMARK("sensor");
    d.has_th = (r == 0);
    d.temp_cC = t;
    d.hum_cP = h;
    TLOG("sensor r=%d T=%d.%02d RH=%u.%02u", r, t / 100, (t < 0 ? -t : t) % 100, h / 100, h % 100);

    /* 2. Battery */
    int bat_mv = read_battery_mv();
    TMARK("adc");
    d.battery_mV = (uint16_t)bat_mv;
    d.battery_pct = battery_pct(bat_mv);
    TLOG("battery %d mV %u%%", bat_mv, d.battery_pct);

    /* 3. BLE broadcast. Packet id: random (no RAM survives deep sleep). */
    s_pid = (uint8_t)bk_rand();
    d.packet_id = s_pid;
    uint8_t addr[6] = {0};
    if (ble_adv_init(s_cfg.tx_power_dbm) == 0) {
        uint8_t adv[31];
        ble_adv_get_addr(addr);
        s_lo2[0] = addr[1];
        s_lo2[1] = addr[0];
        int n = build_adv(&d, adv);
        TLOG("addr %02X:%02X:%02X:%02X:%02X:%02X, adv %d bytes, pid %u", addr[5], addr[4], addr[3],
             addr[2], addr[1], addr[0], n, d.packet_id);
        r = ble_adv_burst(adv, n, s_cfg.adv_count, s_cfg.adv_interval_ms);
        TMARK("burst done");
        TLOG("burst r=%d", r);

#if TH_CONFIG_MODE
        /* 4. Config mode: power-on (battery inserted) or button, never timer. */
        if (st == RESET_SOURCE_POWERON || st == RESET_SOURCE_DEEPPS_GPIO) {
            static th_status_t status;
            static const uint8_t ver[3] = TH_FW_VERSION;
            memcpy(status.fw_version, ver, 3);
            for (int i = 0; i < 6; i++) status.mac[i] = addr[5 - i];
            status.battery_mV = d.battery_mV;
            status.temp_cC = d.has_th ? d.temp_cC : 0x7FFF;
            status.hum_cP = d.has_th ? d.hum_cP : 0xFFFF;
            status.wake_reason = (uint8_t)st;
            status.wake_ms = (uint16_t)(ts_us() / 1000);
            status.last_result = CFG_RESULT_OK;
            gpio_config(PIN_LED, GMODE_OUTPUT);
            gpio_output(PIN_LED, 0);
            cht8320_start(); /* first config-mode reading fetches this */
            cfgmode_run(&s_cfg, &status, cfg_measure);
        }
#endif
    } else {
        TLOG("ble init failed");
    }

    /* 5. Trigger the next measurement; it completes while we sleep. */
    cht8320_start();
    i2c_sw_release();
    board_sleep(TH_WAKE_INTERVAL_S ? TH_WAKE_INTERVAL_S : s_cfg.wake_interval_s);
}

int main(void) {
    ts_init();
    TMARK("main");
#if TH_TIMING
    printf("M\r\n"); /* host-side marker: reset -> main */
#endif
#if TH_SLEEP_ONLY
    /* Sleep-current test: no RTOS, no sensor, no ADC. */
    TLOG("sleep-only test: P6 low, deep sleep %d s", TH_WAKE_INTERVAL_S);
    board_sleep(TH_WAKE_INTERVAL_S ? TH_WAKE_INTERVAL_S : 3600);
#endif
    beken_thread_t th;
    rtos_create_thread(&th, THD_APPLICATION_PRIORITY, "app", (beken_thread_function_t)app_task, 4096, NULL);
    vTaskStartScheduler();
    return 0;
}
