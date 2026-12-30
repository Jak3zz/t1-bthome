#!/usr/bin/env python3
"""Spam BK bootloader link-check right after a CEN reset (cen.py); try both polarities."""
import sys, time, serial
import cen
LINK = bytes.fromhex("01E0FC0100")
RESP = bytes.fromhex("040E0501E0FC0100")
port = sys.argv[1] if len(sys.argv) > 1 else "/dev/ttyUSB0"
ser = serial.Serial()
ser.port, ser.baudrate, ser.timeout = port, 115200, 0
cen.release(ser)
ser.open(); time.sleep(0.3); ser.reset_input_buffer()
for inverted in (False, True):
    for attempt in range(5):
        cen.reset(ser, not inverted)    # hold reset
        time.sleep(0.1)
        ser.reset_input_buffer()
        cen.reset(ser, inverted)        # release
        t0 = time.time(); buf = b""
        while time.time() - t0 < 0.5:
            ser.write(LINK); time.sleep(0.002)
            buf += ser.read(256)
            if RESP in buf:
                print(f"LINK OK (inverted={inverted}, attempt={attempt}, {1000*(time.time()-t0):.0f} ms)")
                cen.release(ser); ser.close(); sys.exit(0)
        print(f"inverted={inverted} attempt={attempt}: {len(buf)} bytes rx: {buf[:32].hex()}")
cen.release(ser); ser.close(); sys.exit(1)
