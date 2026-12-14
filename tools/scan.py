#!/usr/bin/env python3
"""Scan for BTHome v2 (UUID 0xFCD2) adverts / "TH-" names and decode them.
Usage: scan.py [seconds] [--stats]
--stats: no de-duplication; at the end print per-device packet count and RSSI
(min/mean/max), and the number of distinct BTHome packet ids (= wakes heard)."""
import asyncio
import sys
import time

from bleak import BleakScanner

UUID = "0000fcd2-0000-1000-8000-00805f9b34fb"
# object id -> (name, size, signed, factor)
OBJ = {
    0x00: ("pid", 1, False, 1),
    0x01: ("battery_%", 1, False, 1),
    0x02: ("temp_C", 2, True, 0.01),
    0x03: ("hum_%", 2, False, 0.01),
    0x0C: ("volt_V", 2, False, 0.001),
}


def decode(sd: bytes):
    if not sd:
        return "empty"
    info = sd[0]
    out = [f"info=0x{info:02X}"]
    i = 1
    while i < len(sd):
        oid = sd[i]
        if oid not in OBJ:
            out.append(f"?0x{oid:02X}")
            break
        name, size, signed, f = OBJ[oid]
        v = int.from_bytes(sd[i + 1:i + 1 + size], "little", signed=signed)
        out.append(f"{name}={v * f:g}")
        i += 1 + size
    return " ".join(out)


async def main(secs: float, stats: bool):
    t0 = time.time()
    seen = {}
    st = {}  # addr -> [rssi list, set of pids]

    def cb(dev, adv):
        name = adv.local_name or dev.name or ""
        sd = adv.service_data.get(UUID)
        if sd is None and not name.startswith("TH-"):
            return
        if stats:
            e = st.setdefault((dev.address, name), [[], set()])
            e[0].append(adv.rssi)
            if sd and len(sd) > 2 and sd[1] == 0x00:
                e[1].add(sd[2])
        key = (dev.address, bytes(sd or b""))
        if key in seen:
            return
        seen[key] = 1
        print(f"[{time.time() - t0:7.2f}] {dev.address} rssi={adv.rssi} name={name!r} "
              f"{decode(bytes(sd)) if sd is not None else 'no BTHome data'}", flush=True)

    # DuplicateData: BlueZ then disables the controller duplicate filter, so
    # every advert is reported (otherwise ~1 report per device per scan).
    async with BleakScanner(cb, scanning_mode="active", bluez={"filters": {"DuplicateData": True}}):
        await asyncio.sleep(secs)
    print(f"done, {len(seen)} unique adverts")
    for (addr, name), (r, pids) in sorted(st.items()):
        print(f"STATS {addr} {name:14s} reports={len(r):3d} pids={len(pids):3d} "
              f"rssi min/mean/max={min(r)}/{sum(r) / len(r):.1f}/{max(r)}")


args = [a for a in sys.argv[1:] if not a.startswith("--")]
asyncio.run(main(float(args[0]) if args else 30, "--stats" in sys.argv))
