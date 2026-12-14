# Hardware: FL-S275-V2.1 / Tuya T1-U-HL (BK7238)

## Verified (2026-12-13)
- Chip: **BK7238** (chip ID 0x7238), bootloader `BK7238_T1_2_0_0` ("2.0.0 (T1)"), protocol FULL.
- Flash ID `85 20 15` (Puya P25Q16), **2 MB**.
- Module pins 13 = GND and 14 = 3V3, confirmed with a continuity test.
- **U3** (3 holes): GND, 3V3, module pin 10 (ADC). No UART. Used for power during development.
- Battery + and − are not connected directly to 3V3 and GND. There is a boost converter on the positive side, and probably reverse-polarity protection (one of Q1–Q3) on the negative side.
- UART1 (P10/P11) = bootloader download UART. The original firmware prints nothing on UART1 at 115200/921600 baud during the first 3 s after reset.

## Original firmware
- Tuya `tuyaos_s275_8320_mf_version`, version **1.0.17**. Source files: `app_cht8320.c`, `app_battery.c`, `dp_process.c`, `app_early_register.c`, `app_product_test.c`.
- **Sensor: CHT8320** (Sensylink, CHT83xx family). I2C address and pins were found in phase 4. CHT8305/8310 use addresses 0x40–0x43.
- The firmware has its own low-power path: "MIN-BOOT" reads the sensor before initializing the radio and reports over WiFi only when a threshold is crossed or every 8 h. Sampling every 240 s. Log messages `[LP-TIME]`, `[MIN-BOOT]`, `BAT: ref_voltage/mv`.
- Battery voltage is measured with the ADC (`saradc`, `BAT: ref_voltage=… mv=…`). The likely channel was U3 pin 10 (ADC), not verified (it turned out to be P20, see below).
- Button: `key_task`, `key_still_low`, i.e. active low. A long press enters pairing mode.

## Tuya user_param_key (does NOT match this device)
`module: T1-U-HL`, but the content is a generic 3-channel switch definition
(rl1/2/3 = P28/P21/P17, bt1/2/3 = P26/P6/P8, led1/2/3 = P23/P14/P15, netled = P24).
The application uses hard-coded pins. These values are **hints only** and were verified by measurement.

## Phase 4 findings (2026-12-13)
### GPIO mapping (internal pull-down / pull-up, 3V3 from the adapter, batteries out)
| Pin | Result | Interpretation |
|---|---|---|
| P9 | externally high | **I2C SCL** |
| P24 | externally high | **I2C SDA** |
| P6 | externally low | transistor base or LED? (resolved below: LED) |
| P20 | externally low, ADC3 = 1.33 V | **probably the battery voltage divider** (confirmed below with batteries) |
| P23 | externally low | transistor base or LED? (not an ADC pin on BK7238; resolved below: button) |
| P0, P1, P8, P14–P17, P21, P22, P26, P28 | floating | – (P21 turned out to switch the battery divider, see below) |

### Sensor: Sensylink CHT8320A, I2C 0x44 (SDA P24, SCL P9)
- SHT3x-style commands: `0x2400` one-shot T+RH without clock stretching, `0x3781` manufacturer ID = 0x5959, `0x30A2` soft reset, `0x3093` break.
- Data: T MSB, T LSB, CRC, RH MSB, RH LSB, CRC. CRC-8 poly 0x31, init 0xFF.
- T = −45 + 175·raw/65535 °C, RH = 100·raw/65535 %.
- Datasheet: tMEAS 60 ms (T+RH), measured ~40 ms. Sleep current 0.36 µA, measuring current 90 µA.
- The sensor supply is permanent (no GPIO switch found). **A measurement can be started before deep sleep and read on the next wake** (tested, works). The result is not cleared on read: a new `0x2400` followed immediately by a read returns the previous result.
- On the very first start (sensor just powered) the read gives a CRC error, and the firmware then measures and waits.

### ADC (BK7238, its own driver `saradc_bk7238.c`)
- Channels: 0 = internal VBAT (chip supply), 1 = P26, 2 = P24, 3 = P20, 4 = P28, 5 = P1, 6 = P10.
- The driver needs interrupts, so FreeRTOS must be running. FIFO mode stops after a few samples, so the device is opened and closed per sample. One sample took ~6.4 ms with the BDK defaults (reduced to 0.3 ms in phase 6).
- ch0 = 3.32 V (adapter supply). ch3/P20 = 1.33 V without batteries.

### Button, LED and battery (confirmed 2026-12-13)
- **Button = P23** (module pin 3), active low, the other contact on GND. No external pull-up → internal pull-up. The line apparently has a capacitor: after enabling the internal pull-up, wait ≥ ~10 ms before reading (0.2–0.5 ms always read 0).
- **LED1 = P6** (module pin 11) → Q1. Active high. Turning the LED on caused a reset while an ammeter was in series on the mA range (voltage drop).
- **Battery voltage = P20 / ADC3** (module pin 5) through a divider that **P21** (module pin 19) switches on, presumably via Q2/Q3 (found 2026-12-14 with the diag build, see decisions.md). P21 high → P20 = 0.497 × battery (1553 mV at 3.125 V measured at the battery terminals); P21 low or floating → P20 ≈ 6 mV. P20 settles within 0.64 ms of P21 going high. The firmware drives P21 high only for the reading and keeps it low in deep sleep.
  - The first calibration (2026-12-13, "ratio 0.598", 3.06 MΩ / 3.51 MΩ) was wrong: it was made with the serial adapter wired up, and current leaking from the adapter lines half-enabled the divider. Without the adapter the old firmware read ~11 mV.
- U3's third hole = module pin 10 = **P26** (ADC1), floating.
- On BK7238 the JTAG pins are P6–P9 (BDK `gpio.c`), not P20–P23. P6 and P9 work normally as GPIOs.
- Boost converter U1 is marked TeCgb1.

### T1-U module pin → GPIO (LibreTiny `boards/_base/pcb/t1-u.json`)
1 P14, 2 P16, 3 **P23 button**, 4 P22, 5 **P20 ADC3 battery**, 6 P1, 7 P0, 8 **P24 SDA**, 9 **P9 SCL**, 10 P26 (U3), 11 **P6 LED**, 12 P8, 13 GND, 14 3V3, 15 P11 TX1, 16 P10 RX1, 17 P28, 18 CEN, 19 P21, 20 P17, 21 P15.

### Serial adapter must not stay wired without USB power (2026-12-13)
With the FT232R adapter wired to the board (GND/TX/RX/DTR→CEN) but **unplugged from USB**, the device does not start on batteries: the unpowered adapter clamps DTR (and so CEN) low through its I/O protection diodes and holds the chip in reset. It started as soon as the adapter was plugged into USB (DTR idles high). For battery operation, either keep the adapter powered or remove the wires.

## Open questions
- What Q2 and Q3 control (reverse-polarity protection? divider?)
- Boost converter efficiency

## Measured (phase 3, 2026-12-13, debug build, LibreTiny base)
- Reset (CEN high) → first UART line from `main()`: **~175 ms** (includes the bootloader, LT init, banner, FTDI latency ≤ 16 ms).
- `main()` → deep sleep call: 2.5 ms (almost all of it log output).
- Deep sleep of 10 000 ms requested → period 11.57 s, i.e. ~11.39 s of sleep: **32 kHz RC clock ~14 % slow** (uncalibrated). Fixed later by the BDK sleep path with ROSC calibration (error < 1 %).
- Wake reason: `bk_misc_get_start_type()` = 0 power-on, 4 RTC wake.
