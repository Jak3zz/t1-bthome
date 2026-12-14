/* Persistent settings in our own flash sector (docs/gatt.md). */
#pragma once
#include <stdint.h>

/* Wire/flash format of the settings (little-endian, packed, 12 bytes).
 * This exact layout is also the GATT `config` characteristic value
 * (docs/gatt.md). Append new fields at the end and bump SETTINGS_VERSION. */
typedef struct __attribute__((packed)) {
    uint16_t wake_interval_s; /* 10..3600 */
    uint8_t adv_count;        /* 1..20 */
    uint16_t adv_interval_ms; /* 20..1000 */
    int8_t tx_power_dbm;      /* -6..10 */
    int16_t temp_offset_cC;   /* +-1000 (0.01 degC) */
    int16_t hum_offset_cP;    /* +-2000 (0.01 %RH) */
    uint8_t config_window_s;  /* 10..255 */
    uint8_t flags;            /* bit0: LED blinks in config mode */
} th_config_t;

#define SETTINGS_VERSION 1
#define TH_FLAG_LED_BLINK 0x01

/* Flash sector for the settings: first 4 KiB of the "userdata" partition
 * (0x1EC000..0x1F4FFF). Empty in the original Tuya firmware (backup
 * 2026-12-13: 0x1EC000-0x1F0FFF all FF), not read by the bootloader. */
#define SETTINGS_FLASH_ADDR 0x1EC000
#define SETTINGS_FLASH_SIZE 0x1000

void settings_defaults(th_config_t *c);
/* 0 = valid, otherwise the 1-based index of the first field out of range */
int settings_validate(const th_config_t *c);
/* Loads the newest valid record; defaults if none (returns 1) or 0 if loaded. */
int settings_load(th_config_t *c);
/* Appends a record (erases the sector only when full). 0 = ok. */
int settings_save(const th_config_t *c);
/* Erases the sector: next load returns defaults. 0 = ok. */
int settings_erase(void);
