/* FL-S275-V2.1 (Farylink F-SL01WB), Tuya T1-U-HL. docs/hardware.md */
#pragma once

#define BOARD_FW_NAME "t1-bthome" /* = custom_fw_name (platformio.ini) */

#define BOARD_SENSOR_CHT8320 1 /* I2C 0x44 */
#define PIN_SDA 24
#define PIN_SCL 9

#define BAT_ADC_CH 3          /* P20 */
#define PIN_BAT_EN 21         /* high = battery divider on P20 connected (Q2/Q3), found 2026-12-14 */
#define BAT_DIV_PERMILLE 497  /* P20 / battery with P21 high: 1554 mV at 3125 mV, 2026-12-14 */
#ifndef TH_BAT_SETTLE_US
#define TH_BAT_SETTLE_US 300 /* P21 high -> P20 settled: 99.5 % after 0.64 ms incl. one conversion */
#endif

#define PIN_BUTTON 23 /* module pin 3, active low, wakes from deep sleep */
#define PIN_LED 6 /* drives Q1 base; must be held LOW in sleep or LED leaks */
