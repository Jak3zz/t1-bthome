/* Sensylink CHT8310 T/RH sensor (16-bit registers, no CRC), I2C 0x40.
 * One-shot T+RH measurement takes ~11 ms (datasheet tCON). */
#pragma once
#include <stdint.h>

#define CHT8310_ADDR 0x40 /* AD0 = GND or open */

int cht8310_read_id(uint16_t *manuf); /* expect 0x5959 */
int cht8310_start(void);              /* standby mode, one-shot T+RH */
/* Read result: temperature in 0.01 degC, humidity in 0.01 %RH.
 * Returns 0 ok, -1 no result (NACK, busy, or not started by us). */
int cht8310_fetch(int16_t *t_cC, uint16_t *h_cP);
