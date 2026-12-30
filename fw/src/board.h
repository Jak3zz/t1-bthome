/* Board selection: pins, sensor and firmware name of the target board.
 *
 * The board is chosen by a TH_BOARD_* flag in platformio.ini
 * ("make ... BOARD=<name>"). Without a flag it is the FL-S275-V2.1.
 *
 * To add a board: copy a file in boards/, add it below, and add its
 * environments to platformio.ini. Every board needs its own BOARD_FW_NAME,
 * equal to its custom_fw_name in platformio.ini: the update over BLE accepts
 * only a file with the same name, so a build for another board is rejected. */
#pragma once

#if TH_BOARD_DP_1W
#include "boards/dp-1w.h"
#else
#include "boards/fl-s275-v2.1.h"
#endif
