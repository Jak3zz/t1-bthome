#!/usr/bin/env python3
"""Config-mode client for the T1-BTHome GATT service (docs/gatt.md).

Usage:
  cfgtool.py show                       read status + config
  cfgtool.py set key=value ... [--save] write config (and save to flash)
  cfgtool.py save | reboot | factory | exit
  cfgtool.py raw-config HEX             write raw bytes (validation test)
  cfgtool.py watch [SECONDS]            print status notifications (default 25 s)
  cfgtool.py ota FILE.uf2 [--with-response]  firmware update
  cfgtool.py diag                       battery investigation readout (diag build)
Option --wait=SECONDS: how long to look for the device (default 30).

The device must be in config mode (power-on or button): it advertises
"TH-xxxx-CFG" for config_window_s (default 60 s).
"""
import asyncio
import struct
import sys
import time
import zlib

from bleak import BleakClient, BleakScanner

BASE = "-b997-426e-8595-240fe98ec31a"
SVC = "21eb0001" + BASE
CONFIG = "21eb0002" + BASE
STATUS = "21eb0003" + BASE
COMMAND = "21eb0004" + BASE
OTA = "21eb0005" + BASE
DIAG = "21eb0006" + BASE

CFG_FMT = "<HBHbhhBB"
CFG_KEYS = ["wake_interval_s", "adv_count", "adv_interval_ms", "tx_power_dbm",
            "temp_offset_cC", "hum_offset_cP", "config_window_s", "flags"]
ST_FMT = "<3s6sHhHBHBIB"
WAKE = {0: "power-on", 1: "reboot", 2: "watchdog", 3: "button", 4: "timer"}
RESULT = {0: "ok", 0x40: "bad length", 0x80: "save failed", 0x81: "unknown command",
          0x82: "saved", 0x83: "factory reset", 0x90: "ota started", 0x91: "ota failed",
          0x93: "ota done", 0x94: "ota aborted"}
CMDS = {"save": 1, "reboot": 2, "factory": 3, "exit": 4}


def parse_status(b):
    return struct.unpack(ST_FMT, bytes(b)[:struct.calcsize(ST_FMT)])


def fmt_status(b):
    ver, mac, mv, t, h, wake, wms, res, ota_rx, ota_err = parse_status(b)
    r = RESULT.get(res, f"field {res} out of range" if 1 <= res <= 8 else hex(res))
    return (f"fw {ver[0]}.{ver[1]}.{ver[2]}  mac {':'.join(f'{x:02X}' for x in mac)}  "
            f"bat {mv} mV  T {'-' if t == 0x7FFF else t / 100}  RH {'-' if h == 0xFFFF else h / 100}  "
            f"wake {WAKE.get(wake, wake)} {wms} ms  last_result {r}"
            + (f"  ota {ota_rx} B err 0x{ota_err:02x}" if ota_rx or ota_err else ""))


def uf2_stream(data):
    """UF2 -> (stream, bytes the device writes to flash, header info).
    Keeps the header, every block with tags and every block that lands in a
    partition of the device's single-image OTA scheme (download / diff2ya);
    drops the blocks only the UART flasher needs (docs/gatt.md)."""
    if len(data) % 512:
        sys.exit("not a UF2 file")
    out, flash, part, info = [], 0, None, {}
    for i in range(0, len(data), 512):
        b = data[i:i + 512]
        m1, m2, flags, addr, ln, seq, cnt, fam = struct.unpack("<8I", b[:32])
        if m1 != 0x0A324655 or m2 != 0x9E5D5157:
            sys.exit(f"bad UF2 magic in block {i // 512}")
        tags = []
        if flags & 0x8000:
            p, end = (ln + 3) & ~3, 476 - (24 if flags & 0x4000 else 0)
            d = b[32:32 + 476]
            while p + 4 <= end and d[p]:
                tl, typ = d[p], int.from_bytes(d[p + 1:p + 4], "little")
                tags.append((typ, d[p + 4:p + tl]))
                p += ((tl - 1) // 4 + 1) * 4
        for typ, val in tags:
            if typ == 0xC0EE0C:
                idx = val[0] >> 4
                part = val[3:].split(b"\0")[idx - 1].decode() if idx else None
            elif i == 0 and typ in (0x00DE43, 0x9FC7BC, 0xCA25C8):
                info[{0x00DE43: "name", 0x9FC7BC: "version", 0xCA25C8: "board"}[typ]] = val.decode()
        if i == 0 or tags or part:
            out.append(b)
            if i and part and not flags & 1 and ln:
                flash += ln
    return b"".join(out), flash, info


async def ota(c, path, with_response, test=None):
    stream, flash, info = uf2_stream(open(path, "rb").read())
    # failure injection for testing the firmware's checks
    if test == "badname":
        stream = stream.replace(b"t1-bthome", b"t1-bthomX", 1)
    elif test == "gap":
        stream = stream[:600 * 512] + stream[601 * 512:]
    crc = zlib.crc32(stream)
    print(f"{path}: {info}, stream {len(stream)} B ({len(stream) // 512} blocks), "
          f"{flash} B to flash, crc {crc:08x}")
    await c.write_gatt_char(COMMAND, bytes([0x10]), response=True)
    st = parse_status(await c.read_gatt_char(STATUS))
    if st[7] != 0x90:
        sys.exit("begin failed: " + fmt_status(await c.read_gatt_char(STATUS)))
    if hasattr(c._backend, "_acquire_mtu"):  # BlueZ reports 23 until asked
        await c._backend._acquire_mtu()
    chunk = min(509, c.mtu_size - 3)
    t0, sent, n = time.time(), 0, 0
    while sent < len(stream):
        part = stream[sent:sent + chunk]
        await c.write_gatt_char(OTA, part, response=with_response)
        sent += len(part)
        n += 1
        if test == "stop" and sent > len(stream) // 2:
            print("test: disconnecting halfway")
            return
        if n % 16 == 0 or sent == len(stream):
            st = parse_status(await c.read_gatt_char(STATUS))
            if st[8] != sent or st[9]:
                await c.write_gatt_char(COMMAND, bytes([0x12]), response=True)
                sys.exit(f"device has {st[8]} B (sent {sent}), error 0x{st[9]:02x}: aborted")
            dt = time.time() - t0
            if n % 256 == 0:
                print(f"{sent * 100 // len(stream):3d}%  {sent / 1024 / dt:5.1f} kB/s", flush=True)
    print(f"\nsent in {time.time() - t0:.1f} s, chunk {chunk}")
    if test == "badcrc":
        crc ^= 1
    await c.write_gatt_char(COMMAND, struct.pack("<BIII", 0x11, len(stream), crc, flash), response=True)
    print("after finish:", fmt_status(await c.read_gatt_char(STATUS)))


def parse_cfg(b):
    return dict(zip(CFG_KEYS, struct.unpack(CFG_FMT, b)))


def show_diag(b):
    b = bytes(b)
    if b[0] != 2:
        sys.exit(f"diag version {b[0]} not supported")
    st = b[1]
    bak, live, rosc, p23 = struct.unpack_from("<4I", b, 2)
    n = 16
    t = struct.unpack_from(f"<{n}H", b, 18)
    mv = struct.unpack_from(f"<{n}h", b, 18 + 2 * n)
    slow, off, bat = struct.unpack_from("<3h", b, 18 + 4 * n)
    print(f"diag v2  start_type {st} ({WAKE.get(st, '?')})")
    print(f"  gpio wake backup 0x{bak:08x}  live 0x{live:08x}  rosc_timer 0x{rosc:08x}  P23 cfg 0x{p23:08x}")
    print("  P20 after P21 high:")
    for ti, v in zip(t, mv):
        print(f"    {ti:6d} us  {v:5d} mV")
    print(f"  +5 ms slow ADC {slow} mV, 1 ms after P21 low {off} mV, read_battery_mv {bat} mV")


async def find():
    wait = next((float(a[7:]) for a in sys.argv if a.startswith("--wait=")), 30)
    print(f"scanning for TH-*-CFG ({wait:.0f} s) ...", flush=True)
    dev = await BleakScanner.find_device_by_filter(
        lambda d, ad: (ad.local_name or d.name or "").startswith("TH-") and
        (ad.local_name or d.name or "").endswith("-CFG"), timeout=wait)
    if not dev:
        sys.exit("not found (is the device in config mode?)")
    print("found", dev.address, dev.name)
    return dev


async def main(argv):
    argv = [a for a in argv if not a.startswith("--wait=")]
    if not argv:
        sys.exit(__doc__)
    dev = await find()
    async with BleakClient(dev) as c:
        st = await c.read_gatt_char(STATUS)
        print("status:", fmt_status(st))
        cfg = parse_cfg(await c.read_gatt_char(CONFIG))
        print("config:", cfg)
        op = argv[0]
        if op == "set":
            for kv in argv[1:]:
                if kv.startswith("--"):
                    continue
                k, v = kv.split("=")
                if k not in cfg:
                    sys.exit(f"unknown key {k}")
                cfg[k] = int(v, 0)
            await c.write_gatt_char(CONFIG, struct.pack(CFG_FMT, *[cfg[k] for k in CFG_KEYS]), response=True)
            await asyncio.sleep(0.3)
            print("after write:", fmt_status(await c.read_gatt_char(STATUS)))
            print("config now:", parse_cfg(await c.read_gatt_char(CONFIG)))
            if "--save" in argv:
                await c.write_gatt_char(COMMAND, bytes([1]), response=True)
                await asyncio.sleep(0.5)
                print("after save:", fmt_status(await c.read_gatt_char(STATUS)))
        elif op == "raw-config":
            await c.write_gatt_char(CONFIG, bytes.fromhex(argv[1]), response=True)
            await asyncio.sleep(0.3)
            print("after write:", fmt_status(await c.read_gatt_char(STATUS)))
            print("config now:", parse_cfg(await c.read_gatt_char(CONFIG)))
        elif op in CMDS:
            await c.write_gatt_char(COMMAND, bytes([CMDS[op]]), response=True)
            await asyncio.sleep(0.5)
            if op in ("save", "factory"):
                print("after:", fmt_status(await c.read_gatt_char(STATUS)))
                print("config now:", parse_cfg(await c.read_gatt_char(CONFIG)))
        elif op == "ota":
            test = next((a[7:] for a in argv if a.startswith("--test=")), None)
            await ota(c, argv[1], "--with-response" in argv, test)
        elif op == "diag":
            show_diag(await c.read_gatt_char(DIAG))
        elif op == "watch":
            secs = float(argv[1]) if len(argv) > 1 else 25
            await c.start_notify(STATUS, lambda _h, d: print("notify:", fmt_status(bytes(d))))
            await asyncio.sleep(secs)
            await c.stop_notify(STATUS)
        elif op != "show":
            sys.exit(f"unknown op {op}")


asyncio.run(main(sys.argv[1:]))
