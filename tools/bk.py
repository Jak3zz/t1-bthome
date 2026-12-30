#!/usr/bin/env python3
"""bk7231tools CLI with a fast CEN reset suited to this board.

Wiring: FT232R DTR (or RTS, see cen.py) -> CEN. Asserted, it pulls CEN low = reset.
It is optional: without it, reset the chip by hand while the link attempts
run (touch CEN to GND for a moment, or reinsert a battery).
The stock hw_reset() waits ~200 ms after releasing reset before the first
link-check; the BK7238 bootloader window on this board is shorter than that.
Here we release reset and return immediately so wait_for_link() starts spamming.
"""
import sys, time
import cen
from bk7231tools.serial.protocol import BK7231SerialProtocol
from bk7231tools.__main__ import cli

def fast_reset(self):
    cen.release(self.serial)
    cen.reset(self.serial)
    time.sleep(0.05)
    self.serial.reset_input_buffer()
    cen.release(self.serial)

BK7231SerialProtocol.hw_reset = fast_reset

# Retry: reset + short link window, repeated until the overall timeout.
from serial import Timeout
from bk7231tools.serial.linking import BK7231SerialLinking
_orig_wait = BK7231SerialLinking.wait_for_link
_hinted = False

def wait_with_retry(self, timeout):
    tm = Timeout(timeout)
    attempt = 0
    global _hinted
    if not _hinted:
        _hinted = True
        print(f"Waiting up to {timeout:.0f} s for the bootloader. If the adapter does not drive CEN, "
              "reset the chip now (touch CEN to GND for a moment, or reinsert a battery).",
              file=sys.stderr, flush=True)
    while not tm.expired():
        attempt += 1
        self.serial.baudrate = 115200
        self.hw_reset()
        if _orig_wait(self, 0.6):
            if attempt > 1:
                print(f"(linked on attempt {attempt})")
            return True
    return False

BK7231SerialLinking.wait_for_link = wait_with_retry

if __name__ == "__main__":
    sys.exit(cli())
