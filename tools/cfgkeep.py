#!/usr/bin/env python3
"""Keep the device in config mode for testing (debug build, UART1 + DTR on CEN).

Prints the UART log and resets the device through DTR whenever config mode
ends, so it re-enters config mode (a CEN reset counts as power-on).
Usage: cfgkeep.py [--port P] [--secs S]   (S = 0: until Ctrl-C)"""
import argparse
import time

import serial

ap = argparse.ArgumentParser()
ap.add_argument("--port", default="/dev/ttyUSB0")
ap.add_argument("--secs", type=float, default=0)
a = ap.parse_args()

ser = serial.Serial()
ser.port, ser.baudrate, ser.timeout = a.port, 115200, 0.05
ser.dtr = False  # DTR asserted = CEN low = reset
ser.rts = False
ser.open()


def reset():
    ser.dtr = True
    time.sleep(0.05)
    ser.reset_input_buffer()
    ser.dtr = False
    print(f"[{time.time() - t0:8.1f}] --- reset (config mode again)", flush=True)


t0 = time.time()
reset()
buf = b""
try:
    while not a.secs or time.time() - t0 < a.secs:
        buf += ser.read(1024)
        while b"\n" in buf:
            raw, buf = buf.split(b"\n", 1)
            text = raw.replace(b"\r", b"").replace(b"\0", b"").decode("utf-8", "replace")
            print(f"[{time.time() - t0:8.1f}] {text}", flush=True)
            if "cfg: end" in text:
                time.sleep(0.5)
                reset()
except KeyboardInterrupt:
    pass
finally:
    ser.dtr = False
    ser.close()
