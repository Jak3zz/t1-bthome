/* Boot timestamps from hardware TIMER1 (26 MHz, free-running, wraps after ~165 s).
 * Counts from ts_init() (= start of main), not from the bootloader. */
#pragma once
#include <stdint.h>
#include <stdio.h>

void ts_init(void);
uint32_t ts_us(void);
void ts_uart_flush(void);

/* Timing marks: stored in RAM, printed in one go by ts_dump() before sleep,
 * so UART output (blocking, 115200 baud) does not distort the measurement. */
void ts_mark(const char *name);
void ts_dump(void);
#if TH_TIMING
#define TMARK(name) ts_mark(name)
#else
#define TMARK(name) do {} while (0)
#endif

#if TH_DEBUG
#define TLOG(fmt, ...) printf("[%7lu] " fmt "\r\n", (unsigned long)ts_us(), ##__VA_ARGS__)
#else
#define TLOG(fmt, ...) do {} while (0)
#endif
