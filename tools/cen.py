"""Which control line of the serial adapter drives CEN (module pin 18).

CEN_PIN=dtr (default) or CEN_PIN=rts, from the environment or "make ...
CEN_PIN=rts". Asserting the line (True) pulls CEN low = reset. The other line
is always kept released."""
import os
import sys

PIN = os.environ.get("CEN_PIN", "dtr").lower()
if PIN not in ("dtr", "rts"):
    sys.exit(f"CEN_PIN must be dtr or rts, not {PIN!r}")


def release(ser):
    """Both lines released: CEN high, the chip runs."""
    ser.dtr = False
    ser.rts = False


def reset(ser, on=True):
    """Hold the chip in reset (on=True) or let it start (on=False)."""
    setattr(ser, PIN, on)
