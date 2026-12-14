/* Minimal open-drain bit-banged I2C master (never drives lines high). */
#pragma once
#include <stdint.h>

void i2c_sw_init(uint8_t sda, uint8_t scl);
void i2c_sw_release(void); /* both lines to plain input (for sleep) */
/* Returns 0 on success, -1 on NACK. */
int i2c_sw_write(uint8_t addr7, const uint8_t *buf, int len);
int i2c_sw_read(uint8_t addr7, uint8_t *buf, int len);
