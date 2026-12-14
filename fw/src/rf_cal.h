#pragma once
#include <stdint.h>

#define RF_CAL_SKIP_TX_DC (1u << 0)
#define RF_CAL_SKIP_TX_PWR (1u << 1)
#define RF_CAL_SKIP_TX_IQ (1u << 2)
#define RF_CAL_SKIP_RX_DLYM (1u << 3)
#define RF_CAL_SKIP_TX_FILT (1u << 4)
#define RF_CAL_SKIP_AUTO_PWR (1u << 5)
#define RF_CAL_SKIP_RX_DC (1u << 6)

/* 0 = ok; <0 = libcal differs from the version this was translated from */
int rf_cal_init(void);
void rf_cal_run(uint32_t skip);
