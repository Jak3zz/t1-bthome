# Decisions

Development log, oldest first. "Phase n" refers to the development plan: 0 environment, 1 backup, 2 toolchain, 3 hello world and deep sleep, 4 hardware discovery and sensor, 5 BTHome advertising, 6 power optimisation, 7 config mode and Web Bluetooth page (later also OTA).

## 2026-12-13: Power during development
The adapter's separate 3.3 V regulator (≥ 3 A) → U3 3V3/GND, batteries out. The FT232RL's own 3V3 pin (~50 mA) is never used: it is not enough for the radio peaks.
Battery voltage measurement does not work in this setup. When testing it, batteries are used and only GND/TX/RX/DTR are connected from the adapter.
Current measurements (phase 6) were postponed because there is no lab power supply.

## 2026-12-13: DTR → CEN without a series resistor
No 1 kΩ resistor was available. The FT232R's DTR is a 3.3 V output, and the only conflict risk is the pinhole button if it is on CEN. The button was not pressed with the adapter connected until this was cleared up (the button turned out to be on P23).

## 2026-12-13: Flashing tool = bk7231tools 2.1.2 + own wrapper `tools/bk.py`
- bk7231tools knows the BK7238 and the bootloader `BK7238_T1_2_0_0`. Writing the bootloader area is blocked by default (needs `-B`).
- The stock `hw_reset()` waits ~200 ms after the reset before the link check, which is too late. The wrapper does a 50 ms DTR reset, starts sending link-check messages immediately and repeats the reset every 0.6 s until the link is up (usually on attempt 2–5).
- DTR polarity verified: `ser.dtr=True` = CEN low = reset.

## 2026-12-13: The backup is read twice in the same bootloader session
Two separate reads (in different sessions) differed in the KV area 0x1E4000–0x1FFFFF, because the Tuya application managed to start between failed link attempts and write to flash. `tools/dump_verified.py` reads the 2 MB twice without a reset in between and saves only if both reads are identical.

## 2026-12-13: Toolchain (phase 2) = PlatformIO + LibreTiny, `framework = base`, board `t1-u`
The application calls Beken BDK 3.0.78 APIs directly (LibreTiny's `framework-beken-bdk`, based on Sparkleiot/7238SDK).

| Criterion | OpenBeken | ESPHome/LibreTiny Arduino | **LibreTiny base + BDK API** |
|---|---|---|---|
| 1. BK7238 | yes | yes | yes (board `t1-u`, `generic-bk7238-tuya`) |
| 2. BLE advertising only, no WiFi | no: BLE is only a scan proxy (`hal_bt_proxy_bk7231.c`), the app always starts WiFi, HTTP etc. | no: `bk72xx_ble` is a scan-only tracker, WiFi is part of the core start-up | yes: legacy `app_ble_create_advertising()`, `adv_param.prop` free → ADV_NONCONN_IND |
| 3. Deep sleep with timer + GPIO | yes | yes | yes: `PS_DEEP_CTRL_PARAM` (RTC + GPIO mask), wake reason `bk_misc_get_start_type()` → POWERON / DEEPPS_RTC / DEEPPS_GPIO |
| 4. Time to first advertisement | long (whole app) | long (Arduino + ESPHome + WiFi) | shortest: `entry_main()` → `driver_init` → own `main()`, no WiFi |
| 5. GATT server | no | no (no ble_server on BK72xx) | yes: `bk_ble_create_db()`, `bk_ble_send_ntf_value()` |

Reasoning:
- The same BDK is underneath every option. Only direct use gives control over the init order and lets WiFi (rwnx, calibration, supplicant) be left out.
- LibreTiny handles toolchain installation, linking, the BK7238/T1 partition table and the correct image formats. There is no need to touch the BDK makefiles.
- Risk: the base framework does not start FreeRTOS; we start it ourselves. The BLE stack (RW kernel) needs it. If BLE had not worked in base mode, the fallback was LibreTiny's Arduino layer without WiFi, or the BDK's own build.
- Source references: libretiny `cores/beken-72xx/base/fixups/arch_main.c` (entry_main), `api/lt_sleep.c`; BDK `driver/ble/ble_5_2/ble_pub/app/api/app_ble.h`, `func/include/start_type_pub.h`, `func/include/manual_ps_pub.h`.

## 2026-12-13: Deep sleep via the BDK's `sctrl_enter_rtos_deep_sleep()`, not LibreTiny's `lt_deep_sleep_enter()`
LibreTiny's `sctrl_enter_rtos_deep_sleep_fix()` (cores/beken-72xx/base/fixups/sys_ctrl.c) is an old copy without the BK7238 branch:
the condition `#if BK7231U || BK7231N` sends the BK7238 to the `#else` branch, which writes BK7231 analog constants. BLE power-down and ROSC calibration are also missing.
Result: sleep current 137 µA → about 15–20 µA, and the 32 kHz timer error 14 % → under 1 %.
Parameters as in the BDK's `bk_enter_deep_sleep_mode()`: `sleep_time = s * 32000`, `lpo_32k_src = LPO_SELECT_ROSC`, the LED pin in `gpio_stay_lo_map` (otherwise it is set to high-Z and Q1 leaks).
Open (phase 6): during sleep the BDK starts ROSC auto-calibration every 2 s (`rosc_calib_auto_trigger(4)`, comment: "will make average current higher"). Worth trying to turn it off and compensate the clock drift ourselves. (Done, see below.)

## 2026-12-13: BLE advertising (phase 5) works
- Stack: BDK BLE 5.2 (RW), `ble_entry()` without WiFi. `BLE_STACK_OK` after about 64–68 ms.
- **RF init is mandatory**: without the RF part of the BDK's `func_init_extended()` (`calibration_main()`, the TX power table and the xtal/IQ values from the calibration sector 0x1E3000, `rwnx_cal_initial_calibration()`), advertising "succeeds" according to the stack but nothing is transmitted (`tx_pwr_idx:0`). The WiFi MAC (`rwnxl_init`) is not needed.
- Non-connectable: `bk_ble_adv_start()` hard-codes connectable+scannable and always sets a scan response (0x43 if not scannable). Own chain `app_ble_run(BLE_INIT_ADV, CREATE|SET_ADV_DATA|START)` + `app_ble_create_advertising()` + `prop = 0`.
- The stack adds the Flags AD itself (`disc_mode = GEN_DISC`). Including Flags in our own data gives `GAPM_SET_ADV_DATA` 0x40. The data is passed to the stack without the Flags field (27 bytes); on air the packet is 30 bytes.
- Address = WiFi STA MAC + 1 (`bdaddr_env_init`), persistent; the last two bytes give the config-mode name `TH-xxxx-CFG`.
- Timing (debug): `calibration_main` **~126 ms**, tables 18.5 ms, BLE stack 68 ms, advertising start 15 ms + 3 × 30 ms, stop 4–9 ms. Optimized in phase 6.

## 2026-12-13: Phase 6, shortening the wake time
Method: the `timing` build (release behaviour, no UART output) stores TIMER1 timestamps in RAM and prints them all just before sleep. It also prints `M` at the start of main for host-side timing.

**UART output distorted the debug timings.** `bk_send_byte` blocks (115200 baud, ~11 bytes/ms), and the BLE stack prints ~1.5 kB. In a quiet build the BLE stack starts in 4.5 ms (68 ms in debug) and loading the tables takes 1 ms (18.5 ms in debug).

**RF calibration 119 ms → 7 ms.** `calibration_main()` (closed-source `libcal_bk7238.a`) was translated from the disassembly into C in `fw/src/rf_cal.c`. The library's local variables (`BK7238_TRX_RAM` etc.) are fetched at run time from the function's literal pool, and checked against known constants. If the library is a different version, the original function is used.
Step durations: tx_dc 35 ms, tx_phase_imbalance 30 ms, rx_dc 24 ms, tx_filter_corner 13 ms, tx_output_power 6 ms, tx_gain_imbalance 3 ms. The basics (bias, dpll, pll, registers) take ~5 ms in total.
- Without any calibration (`TH_CAL_MAIN=0`) no advertisements are heard at all.
- All WiFi measurements skipped (`TH_CAL_SKIP=0x7F`), 120 s comparison: full calibration heard 7/12 wakes, mean RSSI −52.5 dBm; minimal heard 5/12, mean RSSI −53.8 dBm. The spread on neighbouring BTH01 sensors is of the same order (the PC's BT hears only part of the wakes, see below), so no difference was found. GFSK (constant envelope) is not sensitive to TX DC or IQ errors, and a non-connectable advertisement receives nothing.
- If range gets worse later, build with `TH_CAL_SKIP=0` (same as the original). Config mode (GATT, receiving) could run the full calibration if needed.

**ADC 6.6 ms → 0.3 ms.** BDK defaults `pre_div 0x10`, `samp_rate 0x20`. All tried combinations (pre_div 1–16, samp_rate 4–32) gave the same reading, 1909 ± 5 mV. Chosen: 4/4.

**Advertising burst: the controller stops by itself.** The BDK's `app_ble_start_advertising()` always sends `max_adv_evt = 0`. Our own `GAPM_ACTIVITY_START_CMD` is sent with `max_adv_evt = adv_count`. After exactly N events the controller sends `GAPM_ACTIVITY_STOPPED_IND`, which we wait for. A separate stop command (6 ms) is no longer needed. Window 3 × 30 ms: 88 + 6 ms → 74–78 ms.

**The CPU sleeps through the waits.** LibreTiny's FreeRTOS idle hook is empty, so the CPU spun at the full 120 MHz through the whole advertising window. `-Wl,--wrap=vApplicationIdleHook` → the BDK's `WFI()` (CP15 wait-for-interrupt).

**TX power.** `ble_entry()` computes `tx_pwr_idx = gtxpwr_tab_ble[19] + 4 × g_power_shift[0]` (0.25 dB/step). Table value 50 corresponds to `target_pwr_ble = 6 dBm`. `manual_cal_set_tx_power(0, dBm)` before `ble_entry()` → default 0 dBm = index 26. RSSI on the PC dropped from ~−52 to −62 dBm.

**Boot before main.** `entry_main()` → `main()` takes only 2.1 ms (driver_init, flash, LT). The rest is the bootloader. It does not depend on the image size (+300 kB padding: same 180 ms). From a CEN reset to main takes ~180 ms. **When waking from deep sleep, boot takes only ~75 ms.** Estimated from cycle periods: 10 s sleep → 10 265 ms, 20 s sleep → 20 289 ms, so 10 s = 10 024 ms (ROSC +0.24 %) and the fixed part 241 ms = boot + main→sleep 119 ms + timestamp dump printed before sleep ~47 ms. The bootloader is never touched.

**The PC's BLE scanner** (bleak/BlueZ, `tools/scan.py --stats`) hears only about half of the wakes, also for the neighbouring sensors. The `DuplicateData` filter did not help. Comparisons are therefore done with long (60–120 s) runs.

## 2026-12-13: ROSC auto-calibration off during sleep
`wake_up_way = PS_DEEP_WAKEUP_RTC | PS_DEEP_WAKEUP_GPIO`. The BDK disables auto-calibration only if the wake-up mode is something other than RTC alone, and this mask qualifies. The GPIO bit is needed anyway for the button wake in phase 7 (P23). Calibration is done once at the start of sleep. Period accuracy was kept (10 s → 10.24 s, including the wake time). The sleep current fluctuation got smaller (1–23 µA → 10–20 µA), with an average of ~15.6 µA. Switch: `TH_ROSC_AUTOCAL=1` restores the BDK default.

The current in the advertising window is per-event radio consumption, not the CPU (CPU busy ~0.9 ms per event). Lowering the clock frequency would therefore barely help, and it was not done.

## 2026-12-13: Advertised name "TH" (not "TH-xxxx")
Home Assistant's BTHome integration appends the last 4 characters of the address to the device name itself. With the name "TH-BF21" the result was "TH-BF21 BF21", now it is "TH BF21". The packet got shorter, 30 → 25 bytes, so the airtime per channel dropped by ~40 µs. The old form is restored with `-DTH_NAME_WITH_ADDR=1`. The config-mode name `TH-xxxx-CFG` (phase 7) is separate.

## 2026-12-13: Settings in flash sector 0x1EC000, log-structured (phase 7)
- Sector 0x1EC000–0x1ECFFF is the start of the userdata partition. In the backup the range 0x1EC000–0x1F0FFF is all FF, and the bootloader does not read it. Tuya's 0x1F1000–0x1F3FFF, the KVS, the RF calibration and the bootloader are left untouched.
- 32-byte records (magic "THCF", version, length, seq, 12-byte config, CRC32) are written one after another. The newest valid record wins, and the free slot is found by binary search (7 reads). The sector is erased only when all 128 slots are used, so there is one erase per 128 saves, and a power loss in the middle of a write leaves the previous record in effect.
- Flash is written only when the user saves (command 0x01), and an unchanged value is not written. Flash protection is opened for the write and restored after.
- Loading takes 0.18 ms (timing build), and the wake time did not change (main → sleep ~91.7 ms).

## 2026-12-13: Config mode implementation (phase 7)
- A rejected write is reported in `status.last_result`, because BDK 5.2 always acknowledges the write as OK inside the stack. Codes and structures: `docs/gatt.md`.
- Only one advertising slot (`CFG_BLE_ADV_NUM 1`): the connectable advertisement is stopped and deleted for the BTHome burst sent every 10 s, and created again after it.
- Config mode opens on the wake reasons POWERON and DEEPPS_GPIO (BDK codes 0 and 3). Command 0x02 (reboot) gives the reason REBOOT, so it runs a normal cycle.
- The battery is not measured again in config mode: with the BLE stack running the SARADC readings jump (31715 / 3379 / 3250 mV while the correct value was 2908 mV). The reading from the start of the wake is used.
- After a save, the end of the connection ends config mode immediately. Without a save, the window restarts after a disconnect.

## 2026-12-13: Web Bluetooth on Linux needs a Chrome flag
Chrome/Edge on Linux keep Web Bluetooth behind `chrome://flags/#enable-experimental-web-platform-features` (`navigator.bluetooth` is undefined without it). The Flatpak build of Chrome already has `org.bluez=talk` on the system bus. `web/config.html` detects Linux and shows the flag instead of the generic "not supported" message.

## 2026-12-14: Firmware update over BLE (OTA)
- The user approved writing the `download` (0x12C000–0x1E0FFF) and `diff2ya` (0x1E1000) partitions for this, which were left untouched until then. The bootloader, the RF calibration and the Tuya areas are still never written. The worst case of a failed update is reflashing over UART.
- LibreTiny already builds the right package for this board (`firmware.uf2`, OTA format "diff2ya", installed by the Tuya bootloader) and has the writer (`lt_ota_*` + uf2ota). We only feed it over GATT. Protocol and checks: `docs/gatt.md`.
- Only the blocks the device needs are sent (about 560 kB instead of 1.5 MB). uf2ota requires consecutive block numbers, so `ota.c` moves the sequence counter over a gap, but only where no partition of the device is selected.
- Our own checks in addition to uf2ota: firmware name and board, partition table offsets, allowed target partitions. uf2ota's write protection (`uf2_wp_add`) checks only whether a protected range starts or ends inside a write, not whether the write lies entirely inside one.
- The final block (diff2ya info) is held back until the finish command has verified the length, the CRC32 and the flash byte count. An interrupted or corrupted transfer therefore never arms the bootloader.
- The data is written to flash in the GATT write callback (BLE task). The BDK sends the write confirmation only after the callback returns, so the client cannot outrun the flash. The flash driver disables interrupts during erase, but a 4 kB erase takes a few ms, which the connection survives (supervision timeout 4 s). Write-without-response with a status read every 16 chunks: no data was lost in the tests.
- Firmware name and version come from `custom_fw_name` / `custom_fw_version` in `platformio.ini` (UF2 header); `TH_FW_VERSION` in `main.c` must match.
- Tested (debug and release): update 0.8.0 → 0.8.1 → 0.8.0; wrong firmware name (0x23), missing block (0x20), wrong CRC (0x26), disconnect halfway: all rejected, and the device kept running the old firmware across later resets. After an install the bootloader does not repeat it (cycle period unchanged).

## 2026-12-14: Clear the reboot reason before deep sleep
After `bk_reboot()` (reboot command or firmware update), every later timer wake reported "reboot": `bk_misc_init_start_type()` turns an RTC wake into REBOOT when the SW retention register holds the REBOOT value, and then writes the value back instead of clearing it. `board_sleep()` now clears the reset-reason fields (`SW_RETENTION_WDT_FLAG | SW_RETENTION_VAL_MASK`) before sleeping. Only the wake label was affected: GPIO wakes were reported correctly, so the button still opened config mode.

## 2026-12-14: Battery divider is switched by P21
With the serial adapter removed, the battery read 11 mV (in HA 0.01 V, and later no value at all) while the battery measured 3.125 V. A diag build (`env:diag`, installed over BLE, results read over GATT characteristic `...0006`) read every ADC channel and drove each free pin high and low while reading P20: only P21 high gives a reading (1554 mV), all other pins and states ~6 mV. The earlier readings with the adapter wired (2.86–2.9 V, calibration 0.598) came from leakage through the adapter lines partly enabling the divider.
`read_battery_mv()` now drives P21 high, waits 0.3 ms, reads, and drives it low; P21 is in `gpio_stay_lo_map` for deep sleep. Ratio 0.497 (1553 mV at 3.125 V). The settling curve (diag v2): 1546 mV at 0.64 ms (first conversion), 1552 mV from 0.9 ms on.

## 2026-12-14: Button wake was reported as power-on
The BDK decides DEEPPS_GPIO from a GPIO wake status that its own entry code copies from a backup register (LA block, 0x00808004) with `bk_init_deep_wakeup_gpio_status()`. LibreTiny's `entry_main()` does not call it, and adding the call was not enough: the Tuya T1 bootloader leaves the backup register at 0. The live register `SCTRL_GPIO_WAKEUP_INT_STATUS` (0x00800128) still holds the wake bit at that point (0x00800000 = P23, read by diag v2), so `boot.c` (`-Wl,--wrap=bk_misc_init_start_type`) uses it when the backup is empty and the RTC did not fire. Config mode opened anyway (POWERON also opens it), so only the reported reason was wrong.
