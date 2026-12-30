/* Firmware update over BLE (docs/gatt.md): a filtered UF2 stream is written
 * through LibreTiny's uf2ota into the "download" partition and the Tuya
 * bootloader installs it on the next boot ("diff2ya" info sector).
 * All functions run in the BLE task (GATT write callbacks), one at a time. */
#pragma once
#include <stddef.h>
#include <stdint.h>

/* ota_error() values: 1..16 = uf2_err_t from uf2ota, plus these */
#define OTA_ERR_GAP 0x20       /* blocks skipped where the device needs data */
#define OTA_ERR_PARTITION 0x21 /* block targets a partition other than download/diff2ya */
#define OTA_ERR_PTABLE 0x22    /* partition table in the file does not match this device */
#define OTA_ERR_FIRMWARE 0x23  /* file is not this board's firmware (board.h) for module t1-u */
#define OTA_ERR_TAG 0x24       /* malformed UF2 tag */
#define OTA_ERR_TRAILING 0x25  /* data after the last block */
#define OTA_ERR_VERIFY 0x26    /* finish: length, CRC32 or written byte count differ */
#define OTA_ERR_ACTIVATE 0x27  /* finish: no valid image in "download" */
#define OTA_ERR_NOT_ACTIVE 0x28

void ota_begin(void);
void ota_data(const uint8_t *p, size_t n);
/* Verifies the stream (length, CRC32, bytes written to flash), writes the
 * last block (which arms the bootloader) and activates. 0 = ok. */
int ota_finish(uint32_t len, uint32_t crc, uint32_t flash_bytes);
void ota_abort(void);

int ota_active(void);
uint32_t ota_received(void);
uint8_t ota_error(void);
