#include "cfgmode.h"

#include <string.h>

#include <libretiny.h>
#include <sdk_private.h>
#include <rtos_pub.h>

#include "ble_api_5_x.h"
#include "app_ble.h"
#include "gatt.h"
#include "gpio_pub.h"

#include "ble_adv.h"
#include "board.h"
#include "ota.h"
#include "ts.h"

#define CFG_ADV_INTERVAL_MS 100     /* connectable advertising */
#define CFG_BTHOME_PERIOD_MS 10000  /* BTHome broadcast while in config mode */
#define CFG_MAX_CONN_MS (5 * 60 * 1000)

/* UUIDs (docs/gatt.md), LSB first as the BDK wants them.
 * service 21eb0001-b997-426e-8595-240fe98ec31a, config ...0002, status ...0003,
 * command ...0004, ota ...0005 */
#define TH_UUID(b0) {0x1a, 0xc3, 0x8e, 0xe9, 0x0f, 0x24, 0x95, 0x85, 0x6e, 0x42, 0x97, 0xb9, b0, 0x00, 0xeb, 0x21}
static const uint8_t SVC_UUID128[16] = TH_UUID(0x01);

#define DECL_PRIMARY_SERVICE {0x00, 0x28, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0}
#define DECL_CHARACTERISTIC  {0x03, 0x28, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0}
#define DESC_CCC             {0x02, 0x29, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0}

enum {
    IDX_SVC,
    IDX_CONFIG_CHAR,
    IDX_CONFIG_VAL,
    IDX_STATUS_CHAR,
    IDX_STATUS_VAL,
    IDX_STATUS_CCC,
    IDX_COMMAND_CHAR,
    IDX_COMMAND_VAL,
    IDX_OTA_CHAR,
    IDX_OTA_VAL,
#if TH_DIAG
    IDX_DIAG_CHAR,
    IDX_DIAG_VAL,
#endif
    IDX_NB,
};

static bk_attm_desc_t s_db[IDX_NB] = {
    [IDX_SVC] = {DECL_PRIMARY_SERVICE, PROP(RD), 0},
    [IDX_CONFIG_CHAR] = {DECL_CHARACTERISTIC, PROP(RD), 0},
    [IDX_CONFIG_VAL] = {TH_UUID(0x02), PROP(RD) | PROP(WR) | ATT_UUID(128), 32 | OPT(NO_OFFSET)},
    [IDX_STATUS_CHAR] = {DECL_CHARACTERISTIC, PROP(RD), 0},
    [IDX_STATUS_VAL] = {TH_UUID(0x03), PROP(RD) | PROP(N) | ATT_UUID(128), 32 | OPT(NO_OFFSET)},
    [IDX_STATUS_CCC] = {DESC_CCC, PROP(RD) | PROP(WR), OPT(NO_OFFSET)},
    [IDX_COMMAND_CHAR] = {DECL_CHARACTERISTIC, PROP(RD), 0},
    [IDX_COMMAND_VAL] = {TH_UUID(0x04), PROP(WR) | ATT_UUID(128), 16 | OPT(NO_OFFSET)},
    [IDX_OTA_CHAR] = {DECL_CHARACTERISTIC, PROP(RD), 0},
    [IDX_OTA_VAL] = {TH_UUID(0x05), PROP(WR) | PROP(WC) | ATT_UUID(128), 512 | OPT(NO_OFFSET)},
#if TH_DIAG
    [IDX_DIAG_CHAR] = {DECL_CHARACTERISTIC, PROP(RD), 0},
    [IDX_DIAG_VAL] = {TH_UUID(0x06), PROP(RD) | ATT_UUID(128), 128},
#endif
};

#if TH_DIAG
static const void *s_diag;
static uint16_t s_diag_len;
void cfgmode_set_diag(const void *p, uint16_t len) {
    s_diag = p;
    s_diag_len = len;
}
#endif

/* State shared with the BLE task (event handler). */
static th_config_t *s_cfg;
static th_status_t *s_st;
static volatile int s_connected;
static volatile uint8_t s_conn_idx;
static volatile uint16_t s_ccc;
static volatile int s_cfg_written; /* new value in s_cfg_in */
static th_config_t s_cfg_in;
static volatile int s_cfg_badlen;
static volatile int s_cmd; /* 0 = none */
static volatile int s_status_dirty;
static volatile int s_ota_reboot; /* update stored: reboot from the main loop */
static volatile int s_ota_fast;   /* update started: ask for a short connection interval */

static uint32_t le32(const uint8_t *p) { return p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t)p[3] << 24); }

static void sync_ota_status(void) {
    s_st->ota_received = ota_received();
    s_st->ota_error = ota_error();
}

/* Firmware update commands run in the BLE task, in order with the data
 * writes (docs/gatt.md). */
static void ota_command(const uint8_t *v, uint16_t len) {
    switch (v[0]) {
        case 0x10:
            ota_begin();
            s_ota_fast = 1;
            s_st->last_result = CFG_RESULT_OTA_STARTED;
            break;
        case 0x11:
            if (len < 13) {
                s_st->last_result = CFG_RESULT_BAD_LENGTH;
            } else if (ota_finish(le32(v + 1), le32(v + 5), le32(v + 9)) == 0) {
                s_st->last_result = CFG_RESULT_OTA_DONE;
                s_ota_reboot = 1;
            } else {
                s_st->last_result = CFG_RESULT_OTA_FAILED;
            }
            break;
        case 0x12:
            ota_abort();
            s_st->last_result = CFG_RESULT_OTA_ABORTED;
            break;
    }
    sync_ota_status();
    s_status_dirty = 1;
}

static void read_reply(read_req_t *r, const void *val, uint16_t len) {
    app_gatts_rsp_t rsp;
    memset(&rsp, 0, sizeof(rsp));
    rsp.token = r->token;
    rsp.con_idx = r->conn_idx;
    rsp.attr_handle = r->hdl;
    if (r->offset > len) {
        rsp.status = ATT_ERR_INVALID_OFFSET;
    } else {
        uint16_t n = len - r->offset;
        if (n > r->max_length) n = r->max_length;
        rsp.status = GAP_ERR_NO_ERROR;
        rsp.att_length = len;
        rsp.value_length = n;
        rsp.value = (uint8_t *)val + r->offset;
    }
    bk_ble_gatts_read_response(&rsp);
}

/* BLE task context. */
static void on_event(int notice, void *param) {
#if TH_DEBUG
    /* every stack event, for diagnosing clients (debug builds only) */
    if (notice == BLE_5_READ_EVENT)
        TLOG("ev read att %u off %u", ((read_req_t *)param)->att_idx, ((read_req_t *)param)->offset);
    else if (notice == BLE_5_WRITE_EVENT) {
        if (((write_req_t *)param)->att_idx != IDX_OTA_VAL)
            TLOG("ev write att %u len %u", ((write_req_t *)param)->att_idx, ((write_req_t *)param)->len);
    }
    else if (notice == BLE_5_MTU_CHANGE)
        TLOG("ev mtu %u", ((mtu_change_t *)param)->mtu_size);
    else
        TLOG("ev %d", notice);
#endif
    switch (notice) {
        case BLE_5_CONNECT_EVENT: {
            conn_ind_t *c = param;
            s_conn_idx = c->conn_idx;
            s_ccc = 0;
            s_connected = 1;
            break;
        }
        case BLE_5_DISCONNECT_EVENT:
            if (ota_active()) {
                ota_abort();
                s_st->last_result = CFG_RESULT_OTA_ABORTED;
            }
            s_connected = 0;
            s_ccc = 0;
            break;
        case BLE_5_READ_EVENT: {
            read_req_t *r = param;
            static uint8_t ccc[2];
            switch (r->att_idx) {
                case IDX_CONFIG_VAL: read_reply(r, s_cfg, sizeof(*s_cfg)); break;
                case IDX_STATUS_VAL:
                    sync_ota_status();
                    read_reply(r, s_st, sizeof(*s_st));
                    break;
                case IDX_STATUS_CCC:
                    ccc[0] = s_ccc & 0xFF;
                    ccc[1] = s_ccc >> 8;
                    read_reply(r, ccc, 2);
                    break;
#if TH_DIAG
                case IDX_DIAG_VAL: read_reply(r, s_diag, s_diag ? s_diag_len : 0); break;
#endif
                default: read_reply(r, NULL, 0); break;
            }
            break;
        }
        case BLE_5_WRITE_EVENT: {
            write_req_t *w = param;
            if (w->att_idx == IDX_CONFIG_VAL) {
                if (w->len == sizeof(th_config_t)) {
                    memcpy(&s_cfg_in, w->value, sizeof(th_config_t));
                    s_cfg_written = 1;
                } else {
                    s_cfg_badlen = 1;
                }
            } else if (w->att_idx == IDX_OTA_VAL) {
                ota_data(w->value, w->len);
            } else if (w->att_idx == IDX_COMMAND_VAL && w->len >= 1 && w->value[0] >= 0x10) {
                ota_command(w->value, w->len);
            } else if (w->att_idx == IDX_COMMAND_VAL && w->len >= 1) {
                s_cmd = w->value[0];
            } else if (w->att_idx == IDX_STATUS_CCC && w->len >= 2) {
                s_ccc = w->value[0] | (w->value[1] << 8);
            }
            break;
        }
        default:
            break;
    }
}

static void set_result(uint8_t r) {
    s_st->last_result = r;
    s_status_dirty = 1;
}

static void notify_status(void) {
    sync_ota_status();
    if (s_connected && (s_ccc & 1)) {
        bk_ble_send_ntf_value(sizeof(*s_st), (uint8_t *)s_st, 0, IDX_STATUS_VAL);
    }
    s_status_dirty = 0;
}

static const char HEX[] = "0123456789ABCDEF";

void cfgmode_run(th_config_t *cfg, th_status_t *st, cfgmode_measure_fn measure) {
    s_cfg = cfg;
    s_st = st;
    s_connected = 0;
    s_cfg_written = s_cfg_badlen = s_cmd = 0;
    s_ota_reboot = s_ota_fast = 0;
    ble_adv_set_event_handler(on_event);

    static int db_done;
    if (!db_done) {
        struct bk_ble_db_cfg db;
        memset(&db, 0, sizeof(db));
        db.prf_task_id = 0;
        memcpy(db.uuid, SVC_UUID128, 16);
        db.att_db_nb = IDX_NB;
        db.start_hdl = 0;
        db.att_db = s_db;
        db.svc_perm = SVC_UUID(128);
        int r = ble_gatt_create_db(&db);
        TLOG("cfg: create db %d", r);
        if (r != 0) return;
        db_done = 1;
    }

    /* "TH-xxxx-CFG": xxxx = last two address bytes (st->mac is MSB first) */
    char name[12] = "TH-xxxx-CFG";
    name[3] = HEX[st->mac[4] >> 4]; name[4] = HEX[st->mac[4] & 15];
    name[5] = HEX[st->mac[5] >> 4]; name[6] = HEX[st->mac[5] & 15];
    ble_appm_set_dev_name(11, (uint8_t *)name);
    uint8_t adv[2 + 11], rsp[2 + 16];
    adv[0] = 12; adv[1] = 0x09; /* Complete Local Name */
    memcpy(adv + 2, name, 11);
    rsp[0] = 17; rsp[1] = 0x07; /* Complete List of 128-bit Service UUIDs */
    memcpy(rsp + 2, SVC_UUID128, 16);

    uint32_t now = ts_us() / 1000;
    uint32_t t_window = now, t_conn = 0, t_bthome = now + CFG_BTHOME_PERIOD_MS, t_led = now;
    int was_connected = 0, saved = 0, done = 0, led = 0;
    TLOG("cfg: %s, window %u s", name, cfg->config_window_s);

    while (!done) {
        now = ts_us() / 1000; /* ts wraps after ~165 s: use differences only */

        if (s_cfg_badlen) {
            s_cfg_badlen = 0;
            set_result(CFG_RESULT_BAD_LENGTH);
        }
        if (s_cfg_written) {
            th_config_t c = s_cfg_in;
            s_cfg_written = 0;
            int bad = settings_validate(&c);
            if (!bad) *cfg = c;
            set_result((uint8_t)bad);
            TLOG("cfg: config write -> %d", bad);
        }
        if (s_cmd) {
            int cmd = s_cmd;
            s_cmd = 0;
            TLOG("cfg: command 0x%02x", cmd);
            switch (cmd) {
                case 0x01:
                    if (settings_save(cfg) == 0) {
                        saved = 1;
                        set_result(CFG_RESULT_SAVED);
                    } else {
                        set_result(CFG_RESULT_SAVE_FAILED);
                    }
                    break;
                case 0x02:
                    notify_status();
                    rtos_delay_milliseconds(300); /* let the write response go out */
                    bk_reboot();
                    break;
                case 0x03:
                    if (settings_erase() == 0) {
                        settings_defaults(cfg);
                        saved = 1;
                        set_result(CFG_RESULT_FACTORY);
                    } else {
                        set_result(CFG_RESULT_SAVE_FAILED);
                    }
                    break;
                case 0x04: done = 1; break;
                default: set_result(CFG_RESULT_UNKNOWN_CMD); break;
            }
        }

        if (s_ota_reboot) {
            /* let the command response and the notification go out, then the
             * bootloader installs the update */
            notify_status();
            rtos_delay_milliseconds(500);
            if (s_connected) bk_ble_disconnect(s_conn_idx);
            rtos_delay_milliseconds(200);
            TLOG("cfg: rebooting into the update");
            bk_reboot();
        }
        if (s_ota_fast) {
            s_ota_fast = 0;
            /* 7.5-15 ms, no latency, 4 s supervision timeout */
            if (s_connected) TLOG("cfg: conn param update %d", bk_ble_update_param(s_conn_idx, 6, 12, 0, 400));
        }
        if (ota_active()) t_conn = now; /* no time limit during an update */

        if (s_connected) {
            if (!was_connected) {
                was_connected = 1;
                t_conn = now;
                TLOG("cfg: connected");
            }
            if (now - t_conn > CFG_MAX_CONN_MS) {
                TLOG("cfg: connection time limit");
                bk_ble_disconnect(s_conn_idx);
            }
        } else {
            if (was_connected) {
                was_connected = 0;
                TLOG("cfg: disconnected (saved=%d)", saved);
                if (saved) break;
                t_window = now; /* window restarts after a connection */
            }
            if (now - t_window > (uint32_t)cfg->config_window_s * 1000) {
                TLOG("cfg: window over");
                break;
            }
            if (!ble_adv_connectable_active()) {
                int r = ble_adv_connectable_start(adv, sizeof(adv), rsp, sizeof(rsp), CFG_ADV_INTERVAL_MS);
                if (r) TLOG("cfg: adv start %d", r);
            }
        }

        if ((int32_t)(now - t_bthome) >= 0 && !ota_active()) {
            t_bthome = now + CFG_BTHOME_PERIOD_MS;
            uint8_t bt[31];
            int n = measure(st, bt);
            /* single advertising slot: the connectable advertiser restarts
             * on the next round if still needed */
            ble_adv_burst(bt, n, cfg->adv_count, cfg->adv_interval_ms);
            s_status_dirty = 1;
        }
        if (s_status_dirty) notify_status();

        if (cfg->flags & TH_FLAG_LED_BLINK) {
            uint32_t ph = (now - t_led) % 1000;
            int on = ph < 60;
            if (on != led) {
                led = on;
                gpio_output(PIN_LED, on);
            }
        }
        rtos_delay_milliseconds(20);
    }

    if (s_connected) {
        bk_ble_disconnect(s_conn_idx);
        for (int i = 0; i < 50 && s_connected; i++) rtos_delay_milliseconds(10);
    }
    ota_abort();
    ble_adv_stop_all();
    gpio_output(PIN_LED, 0);
    ble_adv_set_event_handler(NULL);
    TLOG("cfg: end");
}
