/* Config mode (docs/gatt.md): connectable "TH-xxxx-CFG", GATT config service. */
#pragma once
#include <stdint.h>

#include "settings.h"

/* GATT `status` characteristic value (little-endian, packed, 24 bytes). */
typedef struct __attribute__((packed)) {
    uint8_t fw_version[3];  /* major, minor, patch */
    uint8_t mac[6];         /* as displayed, most significant byte first */
    uint16_t battery_mV;
    int16_t temp_cC;        /* 0.01 degC, 0x7FFF = no reading */
    uint16_t hum_cP;        /* 0.01 %RH, 0xFFFF = no reading */
    uint8_t wake_reason;    /* RESET_SOURCE_*: 0 power-on, 3 button (GPIO); config mode only opens on these */
    uint16_t wake_ms;       /* this boot: main() -> first BTHome burst done, ms */
    uint8_t last_result;    /* result of the last config write / command, see docs/gatt.md */
    uint32_t ota_received;  /* firmware update: bytes received in this session */
    uint8_t ota_error;      /* firmware update: 0 or an OTA_ERR_* / uf2 error code (ota.h) */
} th_status_t;

#define CFG_RESULT_OK 0x00
/* 0x01..0x08: config write rejected, field n out of range */
#define CFG_RESULT_BAD_LENGTH 0x40
#define CFG_RESULT_SAVE_FAILED 0x80
#define CFG_RESULT_UNKNOWN_CMD 0x81
#define CFG_RESULT_SAVED 0x82
#define CFG_RESULT_FACTORY 0x83
#define CFG_RESULT_OTA_STARTED 0x90
#define CFG_RESULT_OTA_FAILED 0x91 /* reason in ota_error */
#define CFG_RESULT_OTA_DONE 0x93   /* update stored, rebooting into the bootloader */
#define CFG_RESULT_OTA_ABORTED 0x94

/* Takes a fresh sensor + battery reading, updates *st and builds the
 * BTHome advertisement in adv[31]. Returns its length. */
typedef int (*cfgmode_measure_fn)(th_status_t *st, uint8_t *adv);

/* Runs config mode until it ends (window timeout, exit command, disconnect
 * after save). *cfg is the active configuration (updated by writes).
 * The BLE stack must already be up. */
void cfgmode_run(th_config_t *cfg, th_status_t *st, cfgmode_measure_fn measure);

#if TH_DIAG
/* Diagnostic block served on characteristic ...0006 (diag builds only). */
void cfgmode_set_diag(const void *p, uint16_t len);
#endif
