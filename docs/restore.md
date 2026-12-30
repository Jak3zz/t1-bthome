# Restoring the original firmware

Verified copy: `backups/t1-u-hl_2026-12-13_verified.bin`
SHA256 `07bc8cfa82eb00b97ba80ff1eb1084652035ad5f7a90024012462522decaf0a5` (see `backups/SHA256SUMS`).

**The file contains the device's Tuya keys (gw_ai: key, lckey etc.). Do not share it and do not add it to version control.** (`backups/` is in `.gitignore`.)

The bootloader area 0x000000–0x010FFF is never written. Only 0x011000 → end is restored:

```sh
# in the project root
.venv/bin/python tools/bk.py write_flash -d /dev/ttyUSB0 -b 921600 --timeout 20 \
    -s 0x11000 -S 0x11000 backups/t1-u-hl_2026-12-13_verified.bin
```

If neither DTR nor RTS is wired to CEN (`CEN_PIN` in the README), reset the chip by hand when the tool says it is waiting for the bootloader
(touch CEN to GND for a moment, or reinsert a battery), as in the README.

Check after restoring: run `tools/dump_verified.py` into a new file and `cmp` it against the original
(the KV area 0x1E4000– may differ as soon as the device has started).

Since firmware 0.8.0 the BLE firmware update also writes the `download` and `diff2ya` partitions. The restore above covers them as well (everything from 0x011000 to the end).
