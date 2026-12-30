/* DP-1W, Tuya T1-U-HL. Pins read from the original firmware, docs/hardware-dp-1w.md */
#pragma once

#define BOARD_FW_NAME "t1-bthome-dp-1w" /* = custom_fw_name (platformio.ini) */

#define BOARD_SENSOR_CHT8310 1 /* I2C 0x40; its ALERT output is on P9 (not used) */
#define PIN_SDA 22
#define PIN_SCL 23

#define BAT_ADC_CH 3         /* P20 */
#define PIN_BAT_EN 24        /* high = battery divider on P20 connected */
#define BAT_DIV_PERMILLE 500 /* the original firmware doubles the P20 voltage */
#ifndef TH_BAT_SETTLE_US
#define TH_BAT_SETTLE_US 5000 /* settling time of the divider not measured: long on purpose */
#endif

#define PIN_BUTTON 14 /* module pin 1, active low, wakes from deep sleep */
#define PIN_LED 16    /* module pin 2, active high; held low in sleep */
