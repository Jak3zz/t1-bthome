#!/usr/bin/env python3
"""Reset via DTR (DTR asserted = CEN low) and dump UART output."""
import sys, time, serial
port = sys.argv[1] if len(sys.argv) > 1 else "/dev/ttyUSB0"
baud = int(sys.argv[2]) if len(sys.argv) > 2 else 115200
secs = float(sys.argv[3]) if len(sys.argv) > 3 else 4
ser = serial.Serial()
ser.port, ser.baudrate, ser.timeout = port, baud, 0.1
ser.dtr = False; ser.rts = False
ser.open()
time.sleep(0.2); ser.reset_input_buffer()
ser.dtr = True; time.sleep(0.05); ser.dtr = False   # reset pulse
t0 = time.time(); buf = b""
while time.time() - t0 < secs:
    buf += ser.read(4096)
ser.close()
print(f"[{baud} baud, {len(buf)} bytes]")
print(buf.decode("latin-1", "replace"))
