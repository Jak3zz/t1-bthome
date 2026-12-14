#include "bthome.h"

static const char HEX[] = "0123456789ABCDEF";

int bthome_build(uint8_t *out, const bthome_data_t *d, const uint8_t mac_lo2[2]) {
    int n = 0;
    /* Flags: LE General Discoverable, BR/EDR not supported */
    out[n++] = 0x02; out[n++] = 0x01; out[n++] = 0x06;

    /* Service Data - 16-bit UUID 0xFCD2 (BTHome) */
    int len_pos = n;
    out[n++] = 0;     /* length, patched below */
    out[n++] = 0x16;
    out[n++] = 0xD2; out[n++] = 0xFC;
    out[n++] = 0x40;  /* device info: v2, no encryption, regular interval */
    /* objects in ascending object-id order */
    out[n++] = 0x00; out[n++] = d->packet_id;
    out[n++] = 0x01; out[n++] = d->battery_pct;
    if (d->has_th) {
        out[n++] = 0x02; out[n++] = (uint8_t)d->temp_cC; out[n++] = (uint8_t)((uint16_t)d->temp_cC >> 8);
        out[n++] = 0x03; out[n++] = (uint8_t)d->hum_cP;  out[n++] = (uint8_t)(d->hum_cP >> 8);
    }
    out[n++] = 0x0C; out[n++] = (uint8_t)d->battery_mV; out[n++] = (uint8_t)(d->battery_mV >> 8);
    out[len_pos] = (uint8_t)(n - len_pos - 1);

#if TH_NAME_WITH_ADDR
    /* Complete Local Name "TH-xxxx" */
    out[n++] = 0x08; out[n++] = 0x09;
    out[n++] = 'T'; out[n++] = 'H'; out[n++] = '-';
    out[n++] = HEX[mac_lo2[0] >> 4]; out[n++] = HEX[mac_lo2[0] & 0xF];
    out[n++] = HEX[mac_lo2[1] >> 4]; out[n++] = HEX[mac_lo2[1] & 0xF];
#else
    /* Complete Local Name "TH": Home Assistant's BTHome integration appends
     * the last 4 address digits itself ("TH BF21"). */
    (void)mac_lo2; (void)HEX;
    out[n++] = 0x03; out[n++] = 0x09;
    out[n++] = 'T'; out[n++] = 'H';
#endif
    return n; /* 25 with T/RH (30 with the address in the name) */
}
