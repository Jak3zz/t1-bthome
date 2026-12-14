#pragma once
#include <stdint.h>

/* BK7238 SARADC channels: 0 = internal VBAT, 1 = P26, 2 = P24, 3 = P20,
 * 4 = P28, 5 = P1, 6 = P10. */
int adc_read_raw(uint8_t channel, int samples);
int adc_raw_to_mv(int raw);
