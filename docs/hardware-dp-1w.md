# Hardware: DP-1W / Tuya T1-U-HL (BK7238)

Board definition: `fw/src/boards/dp-1w.h`. Build and flash with `make ... BOARD=dp-1w`.

The pins below were read from the original firmware (disassembly of a flash backup), not measured on the board. Tuya's GPIO numbers are the chip's P numbers: the pin table in the firmware maps 0–39 one to one.

## Original firmware
- Tuya application `WIFI_THS_T1U`, version 1.0.3, built 2025-10-12, TuyaOS 3.11.25. Source files: `app_led.c`, `app_key.c`, `app_adc.c`, `app_sensor.c`, `app_deep_sleep.c`, `tdd_sensor_cht8305.c`, `tdd_sensor_i2c.c`.
- The app image in flash is not encrypted (only the CRC after every 32 bytes).
- It sleeps until the button, the sensor's ALERT output or a 55 min timer wakes it.

## Pins
| Function | GPIO | Module pin | In the original firmware |
|---|---|---|---|
| I2C SCL | P23 | 3 | software I2C, driven push-pull |
| I2C SDA | P22 | 4 | software I2C, internal pull-up while reading |
| Sensor ALERT | P9 | 9 | input with pull-up, wakes from deep sleep on a change |
| Button | P14 | 1 | active low, internal pull-up, wakes from deep sleep; 5 s press = pairing |
| LED | P16 | 2 | output, set low before deep sleep, i.e. active high |
| Battery divider on/off | P24 | 8 | output, high while measuring, set low before deep sleep |
| Battery voltage | P20 / ADC3 | 5 | pin voltage × 2 = battery voltage; 2.4 V = 0 %, 3.0 V = 100 % |

ALERT and the LED polarity are conclusions from how the code uses the pins, the others are explicit.

## Sensor: Sensylink CHT8310, I2C 0x40
The original driver is named CHT8305, but it uses the registers and number formats of the CHT8310 (the CHT8305 has no limit registers at 0x05–0x08).

- 16-bit registers, MSB first, no CRC: 0x00 temperature, 0x01 humidity, 0x02 status (bit 15 = busy), 0x03 configuration (default 0x0880), 0x0F one-shot, 0xFE manufacturer ID = 0x5959.
- T = raw / 256 °C (two's complement, 0.03125 °C steps). RH = 100·raw / 2^15 %, bit 15 set = 100 %.
- One measurement takes 11 ms (typical). Standby current 55 nA, 2 µA when measuring every second (the power-on default).
- `cht8310.c` keeps the sensor in standby (SD) and starts single measurements, so as with the CHT8320 a measurement started before deep sleep is read on the next wake.
- ALERT is masked. The limits set by the original firmware stay in the sensor until it loses power, and a violated limit would hold ALERT low during sleep, with current through its pull-up.

## Open questions
- Settling time of the battery divider. `TH_BAT_SETTLE_US` is 5 ms, long on purpose (0.3 ms on the FL-S275-V2.1).
- Sleep current.
