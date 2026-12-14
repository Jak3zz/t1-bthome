# Power log

All currents are measured on the **battery side** (multimeter in series with 2×AAA, ~3.2 V), so the boost converter losses are included.

| Date | FW | Change | t_wake | I_wake | I_sleep | Estimate |
|---|---|---|---|---|---|---|
| 2026-12-13 | probe3 (debug, LibreTiny base) | 1st sleep current: deep sleep 3600 s, GPIOs as they were (probe left 13 pins floating), P6 not set, FTDI GND+RXI connected | – | – | **133–141 µA** (multimeter, 400 µA range, batteries 3.197 V) | sleep only: 700 mAh / 0.137 mA ≈ 210 days |
| 2026-12-13 | sleeponly (LT sleep path) | P6 driven low and held (stay_lo), LED no longer glows | – | – | 133–141 µA (no change) | → the LED was not the main cause |
| 2026-12-13 | sleeponly (**BDK sleep path**, `sctrl_enter_rtos_deep_sleep`) | BDK's BK7238 branch instead of LibreTiny's `_fix` copy (BLE/MAC/modem power-down, no BK7231 analog constants, ROSC calibration) | – | – | **1–23 µA fluctuating, average roughly 15–20 µA** (400 µA range) | sleep only: 700 mAh / 0.018 mA ≈ 4.4 years |

## Wake time (phase 6), `timing` build, 2026-12-13

Times from main to sleep (TIMER1, µs). Boot from deep sleep before main ≈ 75 ms (calculated from cycle periods, see decisions.md).

| Step | at start (debug) | first quiet build | now |
|---|---|---|---|
| main → RTOS task | – | 0.7 ms | 0.8 ms |
| loading settings from flash (v0.7.0) | – | – | 0.18 ms |
| sensor read (measurement started before sleep) | ~5 ms | 1.0 ms | 1.0 ms |
| ADC (battery) | 6–9 ms | 6.9 ms | 0.7 ms |
| RF calibration | 126 ms | 117 ms | 7.4 ms |
| TX tables | 18.5 ms | 1.0 ms | 1.0 ms |
| BLE stack | 68 ms | 4.5 ms | 4.8 ms |
| advertising create/start | 15 ms | 2.3 ms | 0.7 ms |
| advertising window 3 × 30 ms | 90 ms | 89 ms | 74–78 ms (controller stops by itself, CPU in WFI) |
| advertising stop | 4–9 ms | 6 ms | 0 (not needed) |
| **main → sleep** | ~370 ms | 230 ms | **~90 ms** |
| **total wake (boot + main)** | ~0.55 s | ~0.31 s | **~0.165 s** |

Most of the advertising window is waiting (CPU in WFI, radio on for only ~3 × 1.5 ms). The currents (I_wake) are measured with the `hold` build.

## I_wake measurement with the `hold` build, 2026-12-13

Multimeter in series with the batteries, mA range (batteries ~3.2 V). 15 s phases.

| Phase | State | Current |
|---|---|---|
| 1 | CPU at full 120 MHz, radio off | 20.75 mA |
| 2 | CPU WFI (idle), radio off | 9.95 mA |
| 3 | RF calibrated + BLE stack on, no TX | 8.55 mA |
| 4 | continuous advertising every 30 ms (TX 0 dBm) | 15–25 mA, avg ~20 mA |
| 6 | deep sleep (FTDI TXO disconnected) | 15–25 µA |

Phase 4 lasted only 9 s (max_adv_evt is 8-bit, 255 events). Phase 5 (advertising every 1 s) did not run, because the BDK allows only one advertising activity. Both were fixed and the measurement was repeated (below).

### Estimate (release, 120 s interval)

| Part | time | current | charge |
|---|---|---|---|
| boot (bootloader + SDK) | ~75 ms | ~15 mA (assumed, between phases 1 and 2) | 1.13 mAs |
| main → advertising starts (sensor, ADC, RF, BLE) | ~15 ms | ~21 mA | 0.32 mAs |
| advertising window 3 × 30 ms | ~76 ms | ~20 mA | 1.52 mAs |
| **Q_wake** | ~165 ms | | **~3.0 mAs** |

- I_avg = 0.020 mA + 3.0 mAs / 120 s = 0.020 + 0.025 = **~0.045 mA**
- Sleep accounts for 45 % and wakes for 55 %. Of the wake, the advertising window is 51 % and boot 38 %.
- Lifetime: 2×AAA alkaline, ~1000 mAh usable measured from the battery side → 1000 / 0.045 ≈ 22 000 h ≈ **2.5 years**. A conservative C_eff = 700 mAh (for currents on the 3.3 V side) would give 1.8 years. Since the current is measured on the battery side, 700 mAh is too conservative.
- 60 s interval: 0.020 + 0.050 = 0.070 mA → ~1.6 years. 300 s interval: 0.030 mA → ~3.8 years.

## Repeat measurement, `hold` build (phase 5 fixed), 2026-12-13

| Phase | State | Current |
|---|---|---|
| 1 | CPU at full 120 MHz, radio off | 17.3 mA |
| 2 | CPU WFI, radio off | 7.0 mA |
| 3 | RF + BLE stack on, no TX | 5.6 mA |
| 4 | advertising every 30 ms (0 dBm) | ~15 mA average |
| 5 | advertising every 1 s | 5.6 mA, briefly ~15 mA at each transmission |
| 6 | deep sleep | 15 µA |

Phases 1–3 read ~3 mA lower than in the first run. The cause is unclear: the FTDI connection (TXO/DTR can back-feed the chip) or the meter connection. The estimate uses this run.

- Phase 5 = phase 3 between transmissions: **nothing stays on between transmissions**. The consumption is per event: (15 − 5.6) mA × 34.7 ms ≈ **0.33 mAs per advertising event** (3 channels).
- The CPU is busy for only ~0.9 ms per event in the advertising window (the `timing` build measures WFI time in the idle hook); the rest is WFI. The per-event consumption therefore comes from the radio or the BLE core waking up, not from the CPU.

## Sleep current without ROSC auto-calibration, `sleeptest`, 2026-12-13

The BDK's `sctrl_enter_rtos_deep_sleep()` leaves a ROSC calibration running every 2 s during sleep (26 MHz crystal on) if the wake-up mode is RTC only. `wake_up_way = RTC | GPIO` (empty pin map) turns it off, and the RTC wake still works (cycle with 10 s sleep ~10.24 s, as before).

| FW | I_sleep |
|---|---|
| before (auto-calibration on) | 1–23 µA fluctuating, avg ~15–20 µA |
| auto-calibration off | **~15.6 µA steady** (occasionally 10–20 µA) |

The average barely changed, but the fluctuation decreased. The remaining ~15 µA probably comes from the quiescent current of the boost converter U1 (TeCgb1), the chip's deep sleep, the sensor and the divider (~0.5 µA). Software can no longer do much about it.

## Estimate at the end of phase 6 (release, defaults 120 s / 3 × 30 ms / 0 dBm)

| Part | time | current | charge |
|---|---|---|---|
| boot (bootloader + SDK) | ~75 ms | ~12 mA (assumed, between phases 1 and 2) | 0.90 mAs |
| main → advertising starts | ~15 ms | ~17 mA | 0.26 mAs |
| advertising window | ~76 ms | ~15 mA | 1.14 mAs |
| **Q_wake** | **~165 ms** | | **~2.3 mAs** |

- **I_avg = 0.0156 + 2.3 / 120 ≈ 0.035 mA**
- Lifetime (battery-side currents, 2×AAA usable ~1000 mAh): **~3.3 years**. With a conservative C_eff of 700 mAh: ~2.3 years.
- Effect of the wake interval: 60 s → 0.054 mA (~2.1 years), 300 s → 0.023 mA (~5 years).
- Effect of the advertisement count: each extra event ~0.33 mAs (adv_count 3 → 1 would save ~0.6 mAs, ~25 % of the wake, but would reduce reception reliability).

## Phase 7 (v0.7.0), 2026-12-13
- Loading settings from flash: 0.18 ms. Main → sleep unchanged (~91.7 ms, timing build).
- Release: power-on → first burst done 88 ms (`status.wake_ms`).
- Config mode (at most `config_window_s`, default 60 s, or at most 5 min while connected) is awake the whole time: RF+BLE idle ~5.6 mA plus a connectable advertisement every 100 ms. Estimated ~6.5 mA, so a 60 s window ≈ 390 mAs ≈ 0.11 mAh, which equals about 3 hours of normal operation (35 µA). Negligible with occasional use. Not measured separately.
