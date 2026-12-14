/* Broadcaster-only BLE on the BDK BLE 5.2 stack (BK7238). */
#pragma once
#include <stdint.h>

/* Starts the BLE stack (no WiFi) with the given TX power (dBm, 0.25 dB steps
 * around the calibrated 6 dBm point). Returns 0 when the stack is ready. */
int ble_adv_init(int8_t tx_dbm);
/* Device address, little-endian (addr[0] = LSB) as the stack uses it. */
void ble_adv_get_addr(uint8_t addr[6]);
/* Non-connectable, non-scannable legacy advertising on all three channels:
 * exactly `count` events at `interval_ms` (the controller stops by itself).
 * Blocks until the last event is sent. Returns 0 on success. */
int ble_adv_burst(const uint8_t *data, int len, int count, int interval_ms);

/* --- config mode (connectable advertising + GATT) --- */
/* BLE notices other than STACK_OK/CREATE_DB (ble_notice_t value, param as
 * the BDK passes it). Called in the BLE task: keep it short. */
typedef void (*ble_adv_event_fn)(int notice, void *param);
void ble_adv_set_event_handler(ble_adv_event_fn fn);
/* Legacy connectable + scannable advertising (ADV_IND), unlimited, until a
 * connection or ble_adv_stop_all(). adv without Flags (the stack adds them). */
int ble_adv_connectable_start(const uint8_t *adv, int adv_len, const uint8_t *rsp, int rsp_len,
                              int interval_ms);
int ble_adv_connectable_active(void);
/* Stop and delete whatever advertiser exists (frees the single slot). */
void ble_adv_stop_all(void);
/* bk_ble_create_db() and wait for BLE_5_CREATE_DB; 0 = ok. */
int ble_gatt_create_db(void *db_cfg);
