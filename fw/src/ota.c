#include "ota.h"

#include <string.h>

#include <libretiny.h>
#include <fal.h>
#include <uf2ota/uf2ota.h>

#include "board.h"
#include "ts.h"

/* What a valid package must contain (LibreTiny board t1-u, beken-7238-tuya).
 * The firmware name (board.h) tells apart the boards that use this module. */
#define OTA_BOARD "t1-u"
static const struct {
    const char *name;
    uint32_t offset, len;
} ALLOWED[] = {
    {"download", 0x12C000, 0xB5000},
    {"diff2ya", 0x1E1000, 0x1000},
};

static lt_ota_ctx_t s_ota;
static uint8_t s_buf[UF2_BLOCK_SIZE]; /* block being assembled */
static size_t s_fill;
static uint8_t s_last[UF2_BLOCK_SIZE]; /* final block, held back until verified */
static int s_have_last;
static uint32_t s_count; /* block count from the header */
static uint32_t s_rx, s_crc;
static uint8_t s_err;
static int s_active;

static uint32_t crc32_update(uint32_t crc, const uint8_t *p, size_t n) {
    crc = ~crc;
    while (n--) {
        crc ^= *p++;
        for (int k = 0; k < 8; k++) crc = (crc >> 1) ^ (0xEDB88320u & -(crc & 1));
    }
    return ~crc;
}

static int allowed_name(const char *name, size_t len) {
    for (unsigned i = 0; i < sizeof(ALLOWED) / sizeof(ALLOWED[0]); i++)
        if (strlen(ALLOWED[i].name) == len && !memcmp(ALLOWED[i].name, name, len)) return 1;
    return 0;
}

/* Checks the tags of a block before uf2ota sees it: no partition table except
 * in the header, and partition switches only to download/diff2ya (for the
 * scheme this device uses). uf2ota's own write protection does not catch a
 * write that lies entirely inside a protected range, hence this. */
static int scan_tags(const uf2_block_t *b, int header) {
    if (!b->has_tags) return 0;
    if (b->len > 476 - 8) return OTA_ERR_TAG;
    const uint8_t *p = b->data + b->len, *end = b->data + 476;
    if (b->has_md5) end -= 24;
    while (p + 4 <= end) {
        uint8_t len = p[0];
        uint32_t type = p[1] | (p[2] << 8) | ((uint32_t)p[3] << 16);
        if (!len || !type) break;
        if (len < 4 || p + len > end) return OTA_ERR_TAG;
        const uint8_t *t = p + 4;
        uint8_t tl = len - 4;
        if (type == UF2_TAG_FAL_PTABLE && !header) return OTA_ERR_PTABLE;
        if (type == UF2_TAG_OTA_PART_INFO) {
            if (tl < 3) return OTA_ERR_TAG;
            uint8_t idx = (t[s_ota.uf2.scheme_byte] >> s_ota.uf2.scheme_shift) & 0xF;
            if (idx) {
                const char *name = (const char *)t + 3, *tend = (const char *)t + tl;
                for (uint8_t i = 1;; i++) {
                    const char *z = memchr(name, 0, tend - name);
                    if (!z) z = tend;
                    if (name >= tend) return OTA_ERR_TAG;
                    if (i == idx) {
                        if (!allowed_name(name, z - name)) return OTA_ERR_PARTITION;
                        break;
                    }
                    name = z + 1;
                }
            }
        }
        p += ((len - 1) / 4 + 1) * 4;
    }
    return 0;
}

/* After the header: the file's partition table must place download/diff2ya
 * exactly where this device has them, and the file must be our firmware. */
static int check_header(void) {
    if (!s_ota.info.fw_name || strcmp(s_ota.info.fw_name, BOARD_FW_NAME) ||
        !s_ota.info.board || strcmp(s_ota.info.board, OTA_BOARD))
        return OTA_ERR_FIRMWARE;
    for (uint32_t i = 0; i < s_ota.uf2.part_table_len; i++) {
        const struct fal_partition *p = &s_ota.uf2.part_table[i];
        for (unsigned k = 0; k < sizeof(ALLOWED) / sizeof(ALLOWED[0]); k++) {
            if (strncmp(p->name, ALLOWED[k].name, FAL_DEV_NAME_MAX)) continue;
            if ((uint32_t)p->offset != ALLOWED[k].offset || p->len != ALLOWED[k].len) return OTA_ERR_PTABLE;
        }
    }
    return 0;
}

static void fail(uint8_t e) {
    if (!s_err) {
        s_err = e;
        TLOG("ota: error 0x%02x at %u bytes", e, (unsigned)s_rx);
    }
}

static int write_block(uf2_block_t *b) {
    if (!lt_ota_write_block(&s_ota, b)) return s_ota.error ? s_ota.error : UF2_ERR_WRITE_FAILED;
    /* belt and braces: whatever uf2ota picked must be an allowed partition */
    const struct fal_partition *p = s_ota.uf2.part;
    if (p && !allowed_name(p->name, strnlen(p->name, FAL_DEV_NAME_MAX))) return OTA_ERR_PARTITION;
    return 0;
}

static void process_block(void) {
    uf2_block_t *b = (uf2_block_t *)s_buf;
    int header = s_ota.bytes_written == 0;
    int e;

    if (s_have_last) {
        fail(OTA_ERR_TRAILING);
        return;
    }
    if (header) {
        s_count = b->block_count;
    } else if (b->block_seq != s_ota.uf2.seq) {
        /* The client leaves out blocks that only the UART flasher needs. That is
         * fine only while no partition of this device is selected. */
        if (b->block_seq < s_ota.uf2.seq || s_ota.uf2.part) {
            fail(OTA_ERR_GAP);
            return;
        }
        s_ota.uf2.seq = b->block_seq;
    }
    if ((e = scan_tags(b, header))) {
        fail(e);
        return;
    }
    if (!header && b->block_seq == s_count - 1) {
        /* the last block (diff2ya: arms the bootloader) waits for ota_finish */
        memcpy(s_last, s_buf, sizeof(s_last));
        s_have_last = 1;
        return;
    }
    if ((e = write_block(b))) {
        fail(e);
        return;
    }
    if (header && (e = check_header())) fail(e);
}

void ota_begin(void) {
    if (s_active) ota_abort();
    lt_ota_begin(&s_ota, 0);
    s_fill = 0;
    s_have_last = 0;
    s_count = 0;
    s_rx = 0;
    s_crc = 0;
    s_err = 0;
    s_active = 1;
    TLOG("ota: begin");
}

void ota_data(const uint8_t *p, size_t n) {
    if (!s_active) {
        fail(OTA_ERR_NOT_ACTIVE);
        return;
    }
    s_rx += n;
    s_crc = crc32_update(s_crc, p, n);
    while (n && !s_err) {
        size_t k = sizeof(s_buf) - s_fill;
        if (k > n) k = n;
        memcpy(s_buf + s_fill, p, k);
        s_fill += k;
        p += k;
        n -= k;
        if (s_fill == sizeof(s_buf)) {
            s_fill = 0;
            process_block();
        }
    }
}

static void release(void) {
    uf2_ctx_free(&s_ota.uf2);
    uf2_info_free(&s_ota.info);
    s_ota.running = false;
    s_active = 0;
}

int ota_finish(uint32_t len, uint32_t crc, uint32_t flash_bytes) {
    if (!s_active) return OTA_ERR_NOT_ACTIVE;
    if (s_err) return s_err;
    uint32_t last_len = s_have_last ? ((uf2_block_t *)s_last)->len : 0;
    if (s_fill || !s_have_last || len != s_rx || crc != s_crc || s_ota.uf2.written + last_len != flash_bytes) {
        TLOG("ota: verify failed: rx %u/%u crc %08x/%08x flash %u+%u/%u fill %u last %d", (unsigned)s_rx,
             (unsigned)len, (unsigned)s_crc, (unsigned)crc, (unsigned)s_ota.uf2.written, (unsigned)last_len,
             (unsigned)flash_bytes, (unsigned)s_fill, s_have_last);
        fail(OTA_ERR_VERIFY);
        return s_err;
    }
    int e = write_block((uf2_block_t *)s_last);
    if (e) {
        fail(e);
        return s_err;
    }
    release();
    if (!lt_ota_switch(false)) {
        fail(OTA_ERR_ACTIVATE);
        return s_err;
    }
    TLOG("ota: done, %u bytes, %u to flash", (unsigned)s_rx, (unsigned)flash_bytes);
    return 0;
}

void ota_abort(void) {
    if (!s_active) return;
    release();
    /* The final (diff2ya) block was never written, so the bootloader ignores
     * "download"; erasing its first sector just makes that obvious. */
    lt_ota_switch(true);
    TLOG("ota: aborted at %u bytes", (unsigned)s_rx);
}

int ota_active(void) { return s_active; }
uint32_t ota_received(void) { return s_rx; }
uint8_t ota_error(void) { return s_err; }
