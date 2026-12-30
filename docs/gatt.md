# GATT configuration service

Implementation: `fw/src/cfgmode.c`, structures in `fw/src/settings.h` and `fw/src/cfgmode.h`.
Clients: `web/config.html` (Web Bluetooth) and `tools/cfgtool.py` (bleak, for testing). Firmware update: `fw/src/ota.c`.

## UUIDs

| Name | UUID | Properties |
|---|---|---|
| service | `21eb0001-b997-426e-8595-240fe98ec31a` | primary |
| `config` | `21eb0002-b997-426e-8595-240fe98ec31a` | read, write (with response) |
| `status` | `21eb0003-b997-426e-8595-240fe98ec31a` | read, notify (CCC) |
| `command` | `21eb0004-b997-426e-8595-240fe98ec31a` | write (with response), up to 16 bytes |
| `ota` | `21eb0005-b997-426e-8595-240fe98ec31a` | write, write without response, up to 512 bytes |

All multi-byte fields are little-endian, and the structures are packed (no padding).

## `config`, 12 bytes

The same byte layout is also the payload of the record stored in flash.

| Offset | Field | Type | Unit | Default | Valid range | Index |
|---|---|---|---|---|---|---|
| 0 | `wake_interval_s` | uint16 | s | 120 (DP-1W: 30) | 10–3600 | 1 |
| 2 | `adv_count` | uint8 | count | 3 | 1–20 | 2 |
| 3 | `adv_interval_ms` | uint16 | ms | 30 | 20–1000 | 3 |
| 5 | `tx_power_dbm` | int8 | dBm | 0 | −6…+10 | 4 |
| 6 | `temp_offset_cC` | int16 | 0.01 °C | 0 | ±1000 | 5 |
| 8 | `hum_offset_cP` | int16 | 0.01 %RH | 0 | ±2000 | 6 |
| 10 | `config_window_s` | uint8 | s | 60 | 10–255 | 7 |
| 11 | `flags` | uint8 | bits | 0 | bit0 only | 8 |

`flags` bit0: the LED (Q1, P6) blinks in config mode, 60 ms once per second.

`adv_interval_ms` is the spacing of the advertising events in one BTHome burst. The stack minimum is 20 ms, and the controller adds a random 0–10 ms delay to every event.

**Writing.** The firmware validates the written value and applies it in RAM. It is stored in flash only by command `0x01`. The stack always acknowledges the write as OK (BDK 5.2 does not let the application reject a write), so the result is read from `status.last_result`:

- `0x00`: accepted
- `0x01`–`0x08`: rejected, because the field with that index in the table above is out of range. The first invalid field is reported, and `config` does not change.
- `0x40`: wrong length (anything other than 12 bytes). `config` does not change.

The result is available right away (the firmware handles a write within ≤ 20 ms). If notifications are on, it is also sent as a notification. A client should wait about 100–300 ms and then read `status`.

## `status`, 24 bytes

| Offset | Field | Type | Description |
|---|---|---|---|
| 0 | `fw_version` | 3 × uint8 | major, minor, patch |
| 3 | `mac` | 6 × uint8 | BLE address in display order (MSB first) |
| 9 | `battery_mV` | uint16 | battery voltage measured at the start of this wake |
| 11 | `temp_cC` | int16 | 0.01 °C, offset included. `0x7FFF` = no reading |
| 13 | `hum_cP` | uint16 | 0.01 %RH, offset included. `0xFFFF` = no reading |
| 15 | `wake_reason` | uint8 | BDK `RESET_SOURCE_*`: 0 = power-on, 3 = button (GPIO) |
| 16 | `wake_ms` | uint16 | this wake: `main()` → first BTHome burst done, ms |
| 18 | `last_result` | uint8 | result of the last write or command |
| 19 | `ota_received` | uint32 | firmware update: bytes received in this session |
| 23 | `ota_error` | uint8 | firmware update: 0 or an error code (see below) |

Firmware before 0.8.0 sends only the first 19 bytes; clients accept both.

`last_result` codes:

| Code | Meaning |
|---|---|
| `0x00` | ok (config accepted) |
| `0x01`–`0x08` | config field n out of range |
| `0x40` | config has the wrong length |
| `0x80` | writing to flash failed |
| `0x81` | unknown command |
| `0x82` | saved to flash |
| `0x83` | factory defaults restored (sector erased) |
| `0x90` | firmware update started |
| `0x91` | firmware update failed, reason in `ota_error` |
| `0x93` | firmware update stored, the device restarts into the bootloader |
| `0x94` | firmware update aborted |

In config mode the temperature and humidity are updated every 10 s. If the CCC is enabled, `status` is then sent as a notification, and also after every write and command. The battery is not measured again in config mode: with the BLE stack running, the BDK shares the same SARADC and the readings jump (measured 31715 / 3379 / 3250 mV while the correct value was 2908 mV).

`wake_ms` is about 88 ms after power-on in the release build (debug logging makes it ~210 ms). A normal timer wake takes about 90 ms from main to sleep (`docs/power-log.md`). RAM is not retained over deep sleep, so information about earlier wakes is not available.

## `command`, 1 byte

| Value | Action |
|---|---|
| `0x01` | save the current `config` to flash → `last_result` `0x82` or `0x80` |
| `0x02` | reboot after about 300 ms. The wake reason is then "reboot", so the device runs a normal cycle and does not open config mode. |
| `0x03` | factory defaults: the sector is erased and the defaults applied → `0x83` |
| `0x04` | leave config mode: the connection is closed, advertising stops and the device goes to sleep |
| `0x10` | firmware update: begin (resets any previous session) → `0x90` |
| `0x11` + 12 bytes | firmware update: finish. uint32 stream length, uint32 CRC32 of the stream, uint32 bytes written to flash → `0x93` or `0x91` |
| `0x12` | firmware update: abort → `0x94` |

Commands `0x10`–`0x12` are handled in the BLE task in order with the `ota` writes, so their result can be read right after the write response.

## Config mode

- **Opens** only after power-on (batteries inserted, power-on reset) or a button press (P23, GPIO wake from deep sleep), never on a timer wake. A normal BTHome burst is sent first, then config mode starts.
- **Advertising:** connectable (ADV_IND) every 100 ms. The advertisement holds the name `TH-xxxx-CFG` (xxxx = the last two address bytes), and the scan response holds the 128-bit service UUID. The GAP device name is the same.
- **BTHome** continues every 10 s (`adv_count` × `adv_interval_ms`, the packet id increases). The device has only one advertising slot (`CFG_BLE_ADV_NUM 1`), so the connectable advertisement is stopped for the burst and restarted after it. While connected, the burst is sent alongside the connection.
- **Ends:**
  - when `config_window_s` passes without a connection. The timer restarts after every disconnect.
  - when the connection ends after a save (`0x01`) or factory reset (`0x03`)
  - on command `0x04`
  - A connection is limited to 5 minutes, after which the device disconnects. The window does not run while connected.
- Afterwards the device goes to normal sleep according to `wake_interval_s` (a newly written value takes effect immediately, even if it was not saved).

## Firmware update (OTA)

The package is the `firmware.uf2` that LibreTiny builds (`fw/.pio/build/release/firmware.uf2`). For this board its single-image OTA scheme writes the update image to the `download` partition (0x12C000, 0xB5000 bytes) and a 64-byte info block to `diff2ya` (0x1E1000). On the next boot the Tuya bootloader installs the image into the app partition (about 15 s) and clears the request. The bootloader itself is never written.

**Stream.** The client sends a filtered UF2: the header block, every block that has tags, and every block that lands in a partition of the device scheme. The blocks that only the UART flasher needs (the raw app image) are left out, so about 560 kB is sent instead of 1.5 MB. The same filter is in `uf2_stream()` (`tools/cfgtool.py`) and `uf2Stream()` (`web/config.html`).

**Protocol.**
1. `command` `0x10`, then read `status`: `last_result` must be `0x90`.
2. Write the stream to `ota` in chunks of at most ATT MTU − 3 bytes (509 with a 512-byte MTU), without response. The device processes each write before it takes the next one (the flash write happens in the write callback).
3. Every 16 chunks, read `status`: `ota_received` must equal the bytes sent and `ota_error` must be 0. This is also the flow control.
4. `command` `0x11` with the length, CRC32 and flash byte count, then read `status`: `0x93` means the update is stored, and the device restarts about 0.5 s later.

On abort, disconnect or any error the update is dropped, and the current firmware stays in place.

**Checks in the firmware** (`fw/src/ota.c`):
- the UF2 family ID is the chip's (uf2ota)
- the header names this board's firmware (`BOARD_FW_NAME` in `fw/src/boards/`: `t1-bthome` for the FL-S275-V2.1, `t1-bthome-dp-1w` for the DP-1W; `custom_fw_name` in `platformio.ini`) for module `t1-u`
- the partition table in the header puts `download` and `diff2ya` exactly at the offsets above, and no later block may carry a partition table
- a block may select only the `download` or `diff2ya` partition (uf2ota's own write protection misses a write that lies entirely inside a protected range)
- left-out blocks are accepted only where no partition of the device is selected
- the final block (the `diff2ya` info that arms the bootloader) is held back until `0x11` has verified the length, the CRC32 and the number of bytes written to flash; if any check fails, the bootloader never sees a pending update

| `ota_error` | Meaning |
|---|---|
| 1–16 | uf2ota `uf2_err_t` (2 magic, 3 family, 4 not a header, 5 format, 6 no data for this device, 7 partition not found, 8 partition info, 9 partition unset, 10 data too long, 11 sequence, 12 erase, 13 write, 14 write length, 15 write protect, 16 memory) |
| `0x20` | blocks missing where the device needs data |
| `0x21` | a block targets a partition other than `download` / `diff2ya` |
| `0x22` | the partition table in the file differs from this device |
| `0x23` | not the firmware of this board, or not for module `t1-u` |
| `0x24` | malformed UF2 tag |
| `0x25` | data after the last block |
| `0x26` | verification failed at finish (length, CRC32 or flash byte count) |
| `0x27` | no valid image in `download` after writing |
| `0x28` | data or finish without a running update |

During an update, config mode sends no BTHome bursts and the 5-minute connection limit does not apply. At begin the device asks for a 7.5–15 ms connection interval. Measured with BlueZ: 22 kB/s, 25 s for the transfer and about 15.6 s for the bootloader install. After the install, the device boots with wake reason "reboot" and runs a normal cycle (config mode does not open).

## Flash storage

Sector `0x1EC000`–`0x1ECFFF` is the start of the userdata partition, empty in the original backup. Records are 32 bytes and log-structured:

| Offset | Field | Type | Description |
|---|---|---|---|
| 0 | magic | 4 bytes | `"THCF"` |
| 4 | version | uint8 | 1 |
| 5 | len | uint8 | 12 |
| 6 | seq | uint16 | — |
| 8 | config | 12 bytes | — |
| 20 | padding | 8 bytes | — |
| 28 | CRC32 | uint32 | over bytes 0–27 |

On load the newest valid record wins, and the first free slot is found by binary search. The sector is erased only when all 128 slots are used. An unchanged value is not written again. If there is no valid record, the defaults are used.
