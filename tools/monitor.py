#!/usr/bin/env python3
"""UART1 monitor. Optional DTR reset first. Prefixes each line with host time
(ms since monitor start) so wake cycles are visible even across deep sleep.
Usage: monitor.py [--reset] [--port P] [--baud B] [--secs S]"""
import argparse
import time

import serial

ap = argparse.ArgumentParser()
ap.add_argument("--port", default="/dev/ttyUSB0")
ap.add_argument("--baud", type=int, default=115200)
ap.add_argument("--reset", action="store_true")
ap.add_argument("--secs", type=float, default=0, help="stop after S seconds (0 = forever)")
a = ap.parse_args()

ser = serial.Serial()
ser.port, ser.baudrate, ser.timeout = a.port, a.baud, 0.002
ser.dtr = False  # DTR asserted = CEN low = reset; keep released
ser.rts = False
ser.open()
if a.reset:
    ser.dtr = True
    time.sleep(0.05)
    ser.reset_input_buffer()
    ser.dtr = False

t0 = time.time()  # = reset release when --reset
line = b""
t_line = None  # host time of the first byte of the current line
try:
    while not a.secs or time.time() - t0 < a.secs:
        chunk = ser.read(1024)
        now = time.time()
        for ch in chunk:
            if ch in (0x0D, 0x00):
                continue
            if t_line is None:
                t_line = now
            if ch == 0x0A:
                ts = (t_line - t0) * 1000
                print(f"[{ts:9.1f}] {line.decode('utf-8', 'replace').rstrip()}", flush=True)
                line = b""
                t_line = None
            else:
                line += bytes([ch])
except KeyboardInterrupt:
    pass
finally:
    ser.dtr = False
    ser.close()
