#include "ble_adv.h"

#include <string.h>

#include <libretiny.h>
#include <sdk_private.h>
#include <rtos_pub.h>

#include "ble_api_5_x.h"
#include "app_ble.h"
#include "kernel_msg.h"
#include "gapm_msg.h"
#include "bk7011_cal_pub.h"
#include "rf_cal.h"
#include "ts.h"

extern void ble_entry(void);
extern struct bd_addr common_default_bdaddr;

static beken_semaphore_t s_sem;
static volatile int s_status;
static volatile int s_cmd;

static ble_adv_event_fn s_evt_fn;

void ble_adv_set_event_handler(ble_adv_event_fn fn) { s_evt_fn = fn; }

/* Runs in the BLE task. STACK_OK / CREATE_DB complete our own waits; GATT
 * and connection events go to the registered handler (config mode). */
static void notice_cb(ble_notice_t notice, void *param) {
    if (notice == BLE_5_STACK_OK) {
        s_status = 0;
        rtos_set_semaphore(&s_sem);
        return;
    }
    if (notice == BLE_5_CREATE_DB) {
        s_status = param ? *(uint8_t *)param : 0;
        rtos_set_semaphore(&s_sem);
        return;
    }
    if (s_evt_fn) s_evt_fn((int)notice, param);
}

static void cmd_cb(ble_cmd_t cmd, ble_cmd_param_t *param) {
    s_cmd = cmd;
    s_status = param ? param->status : -1;
    rtos_set_semaphore(&s_sem);
}

static int wait_sem(uint32_t ms) {
    return rtos_get_semaphore(&s_sem, ms) == kNoErr ? 0 : -1;
}

/* RF part of the BDK's func_init_extended() (func.c), without the WiFi MAC
 * (rwnxl_init). BK7238 shares one transceiver between WiFi and BLE, and the
 * TX power table / xtal trim / IQ calibration are normally loaded here from
 * the calibration sector (0x1E3000). Read-only: the BDK's "save to flash"
 * branch is disabled (if (0)). */
static void rf_init(void) {
    uint32_t t = ts_us();
/* 0 = no calibration (BLE then does not work), 1 = libcal calibration_main(),
 * 2 = own copy (rf_cal.c) with steps skipped per TH_CAL_SKIP. */
#ifndef TH_CAL_MAIN
#define TH_CAL_MAIN 2
#endif
/* Default: skip all WiFi-oriented measurements (TX DC/IQ/power/filter, RX DC):
 * 119 ms -> 7 ms, no measurable difference in BLE reception (docs/decisions.md). */
#ifndef TH_CAL_SKIP
#define TH_CAL_SKIP 0x7F
#endif
#if TH_CAL_MAIN == 2
    int cr = rf_cal_init();
    if (cr == 0) {
        rf_cal_run(TH_CAL_SKIP);
    } else {
        TLOG("rf_cal_init %d: libcal differs, using calibration_main", cr);
        calibration_main();
    }
    TMARK("calibration_main");
#elif TH_CAL_MAIN
    calibration_main();
    TMARK("calibration_main");
    TLOG("rf: calibration_main %lu us", (unsigned long)(ts_us() - t)); t = ts_us();
#endif
    UINT32 in_flash = manual_cal_load_txpwr_tab_flash();
    manual_cal_load_default_txpwr_tab(in_flash);
    manual_cal_load_adc_cali_flash();
    manual_cal_load_lpf_iq_tag_flash();
    manual_cal_load_xtal_tag_flash();
    TMARK("rf tables");
    TLOG("rf: tables loaded (txpwr in flash=%lu) %lu us", (unsigned long)in_flash,
         (unsigned long)(ts_us() - t)); t = ts_us();
    rwnx_cal_initial_calibration();
    TMARK("rf init cal");
    TLOG("rf: initial calibration %lu us", (unsigned long)(ts_us() - t));
}

/* BLE TX power: ble_entry() picks tx_pwr_idx = gtxpwr_tab_ble[19] (calibrated
 * table in flash, = target_pwr_ble 6 dBm) + 4 * g_power_shift[0] (0.25 dB per
 * index, clamped at 0); manual_cal_set_tx_power(0 = BLE, dBm) sets
 * g_power_shift[0] = dBm - target_pwr_ble. Must run before ble_entry(). */
extern int manual_cal_set_tx_power(int standard, float dbm);

int ble_adv_init(int8_t tx_dbm) {
    static int done;
    if (done) return 0;
    done = 1;
    rtos_init_semaphore(&s_sem, 1);
    ble_set_notice_cb(notice_cb);
#if TH_RF_INIT
    rf_init();
#endif
    manual_cal_set_tx_power(0, (float)tx_dbm);
    uint32_t t0 = ts_us();
    ble_entry(); /* creates the "ble" thread, waits for the controller */
    TMARK("ble_entry");
    TLOG("ble_entry returned (%lu us)", (unsigned long)(ts_us() - t0));
    if (app_ble_env_state_get() == APP_BLE_READY) return 0;
    if (wait_sem(1000)) return -1;
    TMARK("ble stack ok");
    TLOG("ble stack ok (%lu us)", (unsigned long)(ts_us() - t0));
    return 0;
}

void ble_adv_get_addr(uint8_t addr[6]) {
    memcpy(addr, common_default_bdaddr.addr, 6);
}

/* GAPM_ACTIVITY_START_CMD with max_adv_evt (the BDK's
 * app_ble_start_advertising() always sends 0 = unlimited). The controller stops
 * by itself after `count` advertising events and sends GAPM_ACTIVITY_STOPPED_IND,
 * whose app handler sets the activity back to ACTV_ADV_CREATED. */
static int start_adv_n(uint8_t idx, uint8_t count) {
    struct gapm_activity_start_cmd *p = KERNEL_MSG_ALLOC(GAPM_ACTIVITY_START_CMD, TASK_BLE_GAPM,
                                                         TASK_BLE_APP, gapm_activity_start_cmd);
    if (!p) return -1;
    p->operation = GAPM_START_ACTIVITY;
    p->actv_idx = app_ble_env.actvs[idx].gap_advt_idx;
    p->u_param.adv_add_param.duration = 0;
    p->u_param.adv_add_param.max_adv_evt = count;
    /* app_ble_env.cmd is idle, so the GAPM_CMP_EVT handler will not touch the
     * state: mark it started here, STOPPED_IND marks it created again. */
    app_ble_env.actvs[idx].actv_status = ACTV_ADV_STARTED;
    kernel_msg_send(p);
    return 0;
}

/* The BDK has one advertising activity slot (CFG_BLE_ADV_NUM 1). It is left
 * "created" after a burst or when a connection ends connectable advertising;
 * release it before creating a different advertiser. */
static int s_adv_idx = -1;

static void adv_release(void) {
    if (s_adv_idx < 0) return;
    if (app_ble_actv_state_get(s_adv_idx) == ACTV_ADV_STARTED) {
        s_status = -99;
        if (bk_ble_stop_advertising(s_adv_idx, cmd_cb) == 0) wait_sem(500);
    }
    if (app_ble_actv_state_get(s_adv_idx) == ACTV_ADV_CREATED) {
        s_status = -99;
        if (bk_ble_delete_advertising(s_adv_idx, cmd_cb) == 0) wait_sem(500);
    }
    s_adv_idx = -1;
}

/* Create (and optionally start) a legacy advertiser through the BDK op chain. */
static int adv_create(struct adv_param *a, uint32_t op_mask) {
    adv_release();
    uint8_t idx = app_ble_get_idle_actv_idx_handle(ADV_ACTV);
    if (idx >= BLE_ACTIVITY_MAX) { TLOG("no adv slot"); return -1; }
    s_adv_idx = idx;
    s_status = -99;
    int r = -1;
    if (app_ble_env_state_get() == APP_BLE_READY) {
        app_ble_run(idx, BLE_INIT_ADV, op_mask, cmd_cb);
        memcpy(&app_ble_env.actvs[idx].param.adv, a, sizeof(*a));
        r = app_ble_create_advertising(idx, a);
        if (r != 0) app_ble_reset();
    }
    if (r != 0) { TLOG("adv create err %d", r); return -1; }
    if (wait_sem(500)) { TLOG("adv create timeout"); return -2; }
    if (s_status != 0) { TLOG("adv create status %d", s_status); return -3; }
    return idx;
}

int ble_adv_burst(const uint8_t *data, int len, int count, int interval_ms) {
    static struct adv_param a;
    memset(&a, 0, sizeof(a));
    /* The RW GAPM adds the Flags AD itself (disc_mode = GEN_DISC in
     * app_ble_create_advertising) and rejects data that already has one
     * (GAPM_SET_ADV_DATA -> GAP_ERR_INVALID_PARAM 0x40). Strip ours. */
    if (len >= 3 && data[0] == 0x02 && data[1] == 0x01) {
        data += 3;
        len -= 3;
    }
    if (count < 1) count = 1;
    if (count > 255) count = 255;
    memcpy(a.advData, data, len);
    a.advDataLen = len;
    a.respDataLen = 0;
    a.channel_map = 7; /* ch 37, 38, 39 */
    uint32_t units = (uint32_t)interval_ms * 1000 / 625;
    a.interval_min = units;
    a.interval_max = units;
    a.duration = 0;
    a.prop = 0; /* legacy, non-connectable, non-scannable = ADV_NONCONN_IND */

    uint32_t t0 = ts_us();
    /* Like bk_ble_adv_start() (ble_ui.c) but without BLE_OP_SET_RSP_DATA
     * (a non-scannable advertiser cannot have scan response data:
     * GAPM_SET_SCAN_RSP_DATA -> 0x43) and without BLE_OP_START_ADV (we start
     * it ourselves with an event limit). */
    int idx = adv_create(&a, (1 << BLE_OP_CREATE_ADV_POS) | (1 << BLE_OP_SET_ADV_DATA_POS));
    if (idx < 0) return idx;
    TMARK("adv created");
#if TH_TIMING
    extern uint32_t th_idle_us;
    uint32_t idle0 = th_idle_us, tw0 = ts_us();
#endif
    if (start_adv_n(idx, (uint8_t)count)) return -4;

    /* worst case: each event can be delayed by up to 10 ms (advDelay) */
    uint32_t limit_us = (uint32_t)count * (interval_ms + 10) * 1000 + 50000;
    while (app_ble_actv_state_get(idx) == ACTV_ADV_STARTED) {
        if (ts_us() - t0 > limit_us) { TLOG("adv end timeout"); return -5; }
        rtos_delay_milliseconds(1);
    }
    TMARK("adv done");
#if TH_TIMING
    {
        uint32_t tot = ts_us() - tw0, idle = th_idle_us - idle0;
        printf("ADV window %lu us, CPU idle %lu us, busy %lu us (%lu us/event)\r\n",
               (unsigned long)tot, (unsigned long)idle, (unsigned long)(tot - idle),
               (unsigned long)((tot - idle) / count));
    }
#endif
    TLOG("adv %d events done (%lu us)", count, (unsigned long)(ts_us() - t0));
    return 0;
}

int ble_adv_connectable_start(const uint8_t *adv, int adv_len, const uint8_t *rsp, int rsp_len,
                              int interval_ms) {
    static struct adv_param a;
    memset(&a, 0, sizeof(a));
    memcpy(a.advData, adv, adv_len);
    a.advDataLen = adv_len;
    memcpy(a.respData, rsp, rsp_len);
    a.respDataLen = rsp_len;
    a.channel_map = 7;
    a.interval_min = a.interval_max = (uint32_t)interval_ms * 1000 / 625;
    a.duration = 0;
    a.prop = ADV_PROP_CONNECTABLE_BIT | ADV_PROP_SCANNABLE_BIT; /* ADV_IND */
    int idx = adv_create(&a, (1 << BLE_OP_CREATE_ADV_POS) | (1 << BLE_OP_SET_ADV_DATA_POS) |
                                 (1 << BLE_OP_SET_RSP_DATA_POS) | (1 << BLE_OP_START_ADV_POS));
    return idx < 0 ? idx : 0;
}

int ble_adv_connectable_active(void) {
    return s_adv_idx >= 0 && app_ble_actv_state_get(s_adv_idx) == ACTV_ADV_STARTED;
}

void ble_adv_stop_all(void) { adv_release(); }

int ble_gatt_create_db(void *db_cfg) {
    s_status = -99;
    if (bk_ble_create_db((struct bk_ble_db_cfg *)db_cfg) != 0) return -1;
    if (wait_sem(1000)) return -2;
    return s_status;
}
