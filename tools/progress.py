#!/usr/bin/env python3
"""Condenses the output of "bk.py write_flash" (stdin) for the terminal:
the connection, then the progress on one line. Used by "make flash"."""
import re
import sys

tty = sys.stdout.isatty()
shown = -1  # last percentage printed
try:
    for line in sys.stdin:
        pct = re.search(r"\((\d+)\.\d+%\)", line)
        if pct:
            p = int(pct[1])
            if tty and p != shown:
                print(f"\rWriting: {p:3d} %", end="", flush=True)
                shown = p
            elif not tty and p // 10 != shown // 10:
                print(f"Writing: {p:3d} %", flush=True)
                shown = p
        elif " connected - " in line:
            chip = re.search(r"chip: (\w+)", line)
            print(f"Connected{' to ' + chip[1] if chip else ''}, do not reset the chip now.", flush=True)
        elif line.startswith("OK!") and tty:
            print("\rWriting: 100 %", end="", flush=True)
except KeyboardInterrupt:
    pass
if tty and shown >= 0:
    print()
