/* The T/RH sensor of the selected board (board.h).
 *
 * sensor_start: trigger one measurement; it completes on its own, also while
 *   the MCU is in deep sleep. 0 = ok.
 * sensor_fetch: read the result, temperature in 0.01 degC and humidity in
 *   0.01 %RH. 0 = ok, -1 = no result (yet), other = bad data. */
#pragma once
#include <stdint.h>

#include "board.h"

#if BOARD_SENSOR_CHT8320
#include "cht8320.h"
#define sensor_start cht8320_start
#define sensor_fetch cht8320_fetch
#elif BOARD_SENSOR_CHT8310
#include "cht8310.h"
#define sensor_start cht8310_start
#define sensor_fetch cht8310_fetch
#else
#error "board.h: no sensor defined for this board"
#endif
