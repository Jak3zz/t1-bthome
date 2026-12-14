#!/usr/bin/env python3
"""Read the whole flash twice in ONE bootloader session (no reset in between,
so the Tuya app cannot run and modify its KV area) and save only if identical.
Usage: dump_verified.py OUTFILE [PORT]"""
import sys, os, hashlib
sys.path.insert(0, os.path.dirname(__file__))
import bk  # noqa: F401  (applies fast DTR reset + link retry patches)
from bk7231tools.__main__ import connect_device

out = sys.argv[1]
port = sys.argv[2] if len(sys.argv) > 2 else "/dev/ttyUSB0"
dev = connect_device(port, 921600, 20.0, False)
dev.info = lambda *a, **k: None
size = dev.flash_size
reads = []
for n in (1, 2):
    data = b"".join(dev.flash_read(0, size, True))
    h = hashlib.sha256(data).hexdigest()
    print(f"read {n}: {len(data)} bytes sha256={h}")
    reads.append(data)
dev.close()
if reads[0] != reads[1]:
    sys.exit("MISMATCH - nothing saved")
open(out, "wb").write(reads[0])
print(f"OK, identical, saved {out}")
