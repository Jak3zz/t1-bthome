#include "settings.h"

#include <string.h>

#include <libretiny.h>
#include <sdk_private.h>

/* Log-structured sector: 32-byte records written one after another; the
 * newest record with a valid CRC wins. The sector is erased only when it is
 * full (128 saves), so a power cut during a save loses at most that save. */
typedef struct __attribute__((packed)) {
    uint32_t magic; /* RECORD_MAGIC */
    uint8_t version;
    uint8_t len; /* sizeof(th_config_t) when written */
    uint16_t seq;
    th_config_t cfg;
    uint8_t pad[32 - 4 - 1 - 1 - 2 - sizeof(th_config_t) - 4];
    uint32_t crc; /* CRC32 of all bytes before it */
} record_t;

_Static_assert(sizeof(record_t) == 32, "record size");

#define RECORD_MAGIC 0x46434854u /* "THCF" */
#define NREC (SETTINGS_FLASH_SIZE / sizeof(record_t))

extern PROTECT_TYPE get_flash_protect(void);
extern void flash_protection_op(uint8_t mode, PROTECT_TYPE type);

static uint32_t crc32(const uint8_t *p, size_t n) {
    uint32_t c = 0xFFFFFFFFu;
    while (n--) {
        c ^= *p++;
        for (int k = 0; k < 8; k++) c = (c >> 1) ^ (0xEDB88320u & -(c & 1));
    }
    return ~c;
}

/* Interval until another one is saved in config mode; a build may set its own. */
#ifndef TH_DEFAULT_INTERVAL_S
#define TH_DEFAULT_INTERVAL_S 120
#endif

void settings_defaults(th_config_t *c) {
    c->wake_interval_s = TH_DEFAULT_INTERVAL_S;
    c->adv_count = 3;
    c->adv_interval_ms = 30;
    c->tx_power_dbm = 0;
    c->temp_offset_cC = 0;
    c->hum_offset_cP = 0;
    c->config_window_s = 60;
    c->flags = 0;
}

int settings_validate(const th_config_t *c) {
    if (c->wake_interval_s < 10 || c->wake_interval_s > 3600) return 1;
    if (c->adv_count < 1 || c->adv_count > 20) return 2;
    if (c->adv_interval_ms < 20 || c->adv_interval_ms > 1000) return 3;
    if (c->tx_power_dbm < -6 || c->tx_power_dbm > 10) return 4;
    if (c->temp_offset_cC < -1000 || c->temp_offset_cC > 1000) return 5;
    if (c->hum_offset_cP < -2000 || c->hum_offset_cP > 2000) return 6;
    if (c->config_window_s < 10) return 7;
    if (c->flags & ~TH_FLAG_LED_BLINK) return 8;
    return 0;
}

static void read_rec(unsigned i, record_t *r) {
    lt_flash_read(SETTINGS_FLASH_ADDR + i * sizeof(record_t), (uint8_t *)r, sizeof(*r));
}

static int rec_blank(const record_t *r) {
    const uint8_t *p = (const uint8_t *)r;
    for (unsigned i = 0; i < sizeof(*r); i++)
        if (p[i] != 0xFF) return 0;
    return 1;
}

static int rec_valid(const record_t *r) {
    return r->magic == RECORD_MAGIC && r->version == SETTINGS_VERSION &&
           r->len == sizeof(th_config_t) && r->crc == crc32((const uint8_t *)r, offsetof(record_t, crc)) &&
           settings_validate(&r->cfg) == 0;
}

/* Index of the first blank slot (records are appended in order, so binary
 * search: 7 reads instead of up to 128). NREC if the sector is full. */
static unsigned first_blank(void) {
    unsigned lo = 0, hi = NREC;
    record_t r;
    while (lo < hi) {
        unsigned mid = (lo + hi) / 2;
        read_rec(mid, &r);
        if (rec_blank(&r)) hi = mid;
        else lo = mid + 1;
    }
    return lo;
}

int settings_load(th_config_t *c) {
    record_t r;
    /* newest valid record at or before the first blank slot */
    for (int i = (int)first_blank() - 1; i >= 0; i--) {
        read_rec(i, &r);
        if (rec_valid(&r)) {
            *c = r.cfg;
            return 0;
        }
    }
    settings_defaults(c);
    return 1;
}

/* Erase/write with the flash protection the SDK had at boot restored
 * afterwards (LibreTiny's FAL port unprotects and leaves it unprotected). */
static int flash_op(int erase, unsigned slot, const record_t *r) {
    PROTECT_TYPE prot = get_flash_protect();
    int ok;
    if (erase) {
        ok = lt_flash_erase_block(SETTINGS_FLASH_ADDR);
    } else {
        ok = lt_flash_write(SETTINGS_FLASH_ADDR + slot * sizeof(record_t), (const uint8_t *)r,
                            sizeof(*r)) == sizeof(*r);
    }
    if (get_flash_protect() != prot) flash_protection_op(0, prot);
    return ok ? 0 : -1;
}

int settings_erase(void) {
    return flash_op(1, 0, NULL);
}

int settings_save(const th_config_t *c) {
    if (settings_validate(c)) return -2;
    record_t r, last;
    memset(&r, 0xFF, sizeof(r));
    r.magic = RECORD_MAGIC;
    r.version = SETTINGS_VERSION;
    r.len = sizeof(th_config_t);
    r.cfg = *c;
    unsigned slot = first_blank();
    r.seq = 0;
    if (slot > 0) {
        read_rec(slot - 1, &last);
        if (rec_valid(&last)) {
            if (memcmp(&last.cfg, c, sizeof(*c)) == 0) return 0; /* unchanged: no write */
            r.seq = last.seq + 1;
        }
    }
    if (slot >= NREC) {
        if (flash_op(1, 0, NULL)) return -1;
        slot = 0;
    }
    r.crc = crc32((const uint8_t *)&r, offsetof(record_t, crc));
    if (flash_op(0, slot, &r)) return -1;
    /* verify */
    read_rec(slot, &last);
    return memcmp(&last, &r, sizeof(r)) == 0 ? 0 : -1;
}
