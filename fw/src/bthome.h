/* BTHome v2 advertisement builder (unencrypted, regular interval). */
#pragma once
#include <stdint.h>

typedef struct {
    uint8_t packet_id;
    int has_th;          /* 0: sensor read failed -> battery only */
    int16_t temp_cC;     /* 0.01 degC */
    uint16_t hum_cP;     /* 0.01 %RH */
    uint8_t battery_pct;
    uint16_t battery_mV;
} bthome_data_t;

/* Builds the full legacy advertising payload (flags + service data + name).
 * Name "TH" (HA adds the address suffix); with TH_NAME_WITH_ADDR=1 "TH-xxxx",
 * where mac_lo2 = last two bytes of the device address.
 * Returns length (<= 31). */
int bthome_build(uint8_t *out, const bthome_data_t *d, const uint8_t mac_lo2[2]);
