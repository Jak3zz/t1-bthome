/* Sensylink CHT8320 T/RH sensor (SHT3x-like command set), I2C 0x44.
 * One-shot T+RH measurement takes ~60 ms (datasheet tMEAS). */
#pragma once
#include <stdint.h>

#define CHT8320_ADDR 0x44

int cht8320_read_id(uint16_t *manuf);   /* expect 0x5959 */
int cht8320_start(void);                 /* one-shot T+RH, no clock stretching */
/* Read result: temperature in 0.01 degC, humidity in 0.01 %RH.
 * Returns 0 ok, -1 not ready (NACK), -2 CRC error. */
int cht8320_fetch(int16_t *t_cC, uint16_t *h_cP);
