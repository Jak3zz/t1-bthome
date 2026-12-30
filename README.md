# T1-BTHome

Custom firmware that turns a cheap Tuya WiFi temperature & humidity sensor into a
low-power **[BTHome v2](https://bthome.io/) Bluetooth LE sensor** for Home Assistant.
No WiFi, no cloud: the sensor wakes on a timer, reads the temperature, humidity and battery,
sends a short burst of BLE advertisements and goes back to deep sleep.

<img src="images/device-front.jpg" width="60%" alt="The sensor">

## Features

- BTHome v2 (unencrypted): temperature, humidity, battery % and battery voltage.
  Home Assistant discovers it automatically as **`TH xxxx`**.
- Average current about **35 µA** at the default 2-minute interval
  (estimated battery life ~3 years on 2×AAA, see [docs/power-log.md](docs/power-log.md)).
- **Config mode** over BLE GATT, opened by inserting the batteries or pressing the button.
  Settings are changed from a **Web Bluetooth page** ([open it](https://jak3zz.github.io/t1-bthome/web/config.html), source in [web/config.html](web/config.html)) or a Python tool.
- **Firmware updates over Bluetooth**: after the first flash, the serial wires are no longer needed.
- The Tuya bootloader, the RF calibration data and the Tuya configuration areas are never written.

## Supported hardware

| `BOARD` | Device | Module | Sensor | Status |
|---|---|---|---|---|
| `fl-s275-v2.1` (default) | F-SL01WB, see below | Tuya T1-U-HL | CHT8320 | tested on one device |
| `dp-1w` | DP-1W, see [docs/hardware-dp-1w.md](docs/hardware-dp-1w.md) | Tuya T1-U-HL | CHT8310 | runs on one device; battery voltage and sleep current not measured yet |

The pins and the sensor of each board are defined in [fw/src/boards/](fw/src/boards/).
A firmware for the wrong board does not find the sensor, so choose the right one with `BOARD=...`
when you build. How to add a board is described in [fw/src/board.h](fw/src/board.h).

The default board:

| | |
|---|---|
| Product | "Temperature & Humidity Sensor", Tuya WiFi, 2×AAA, sold under many brands |
| Model (label on the back) | **F-SL01WB**, Shenzhen Farylink Technology Co., Ltd |
| Board | **FL-S275-V2.1** |
| Module | **Tuya T1-U-HL** (Beken **BK7238**, 2 MB flash) |
| Sensor | Sensylink CHT8320 (I2C 0x44) |
| Original firmware | `tuyaos_s275_8320_mf_version` 1.0.17 |

Open the case and check the board marking before you start. Other boards with the same
look may use a different module or pinout. Pin details: [docs/hardware.md](docs/hardware.md).
The photos below and in the installation steps show this board.

<p>
  <img src="images/pcb.jpg" height="420" alt="FL-S275-V2.1 board with the T1-U-HL module">
  <img src="images/box-front.jpg" height="420" alt="Retail box, front">
  <img src="images/box-back.jpg" height="420" alt="Retail box, back">
</p>
<img src="images/device-back.jpg" width="60%" alt="Back label: model F-SL01WB">

## What you need

- Any 3.3 V USB serial adapter (developed with an FT232RL board). A DTR or RTS pin is handy but not required.
- A soldering iron and thin wires (the first flash is done over UART)
- Python 3.10+ on Linux (other systems are untested)
- For configuration: Chrome or Edge (desktop or Android) with Bluetooth, or Python with [bleak](https://github.com/hbldh/bleak)

## Installation

### 1. Set up the tools

```sh
git clone <this repository> t1-bthome
cd t1-bthome
python3 -m venv .venv
.venv/bin/pip install -r requirements.txt
```

The `Makefile` expects the virtual environment in `.venv/` and the adapter at `/dev/ttyUSB0`
(override with `make ... PORT=/dev/ttyUSB1`).

### 2. Wire the serial adapter

<img src="images/pcb-wiring.jpg" width="80%" alt="Programming points: CEN, RX1 and TX1 on the module's right edge, GND test point on the left edge of the board">

Solder thin wires directly to the module's castellated pads on its right edge
(counted from the top: 4th = CEN, 6th = RX1, 7th = TX1) and to the round **GND** test point
on the left edge of the board.

| Adapter | Sensor |
|---|---|
| GND | round GND test point, left edge of the board |
| TXO | module pin 16 (RX1, P10), 6th pad from the top on the right |
| RXI | module pin 15 (TX1, P11), bottom pad on the right |
| VCC | **not connected** |
| DTR or RTS (optional) | module pin 18 (CEN), 4th pad from the top on the right, optionally through a 1 kΩ resistor |

Power the board from its batteries (or from a separate 3.3 V supply on the `U3` holes, batteries removed).
The adapter's own 3V3 pin cannot supply the radio's current peaks.

If you use RTS, add `CEN_PIN=rts` to every `make` command that talks to the board
(or run `export CEN_PIN=rts` once, which also covers the scripts in `tools/`).
The default is `CEN_PIN=dtr`.

Without DTR or RTS, solder or clip a short wire to **CEN** (module pin 18) as well, so that you can reset
the chip by hand (see below).

> **Keep the adapter plugged into USB while it is wired to the board.** An unpowered adapter
> clamps its pins low; with DTR or RTS on CEN this holds the chip in reset, so the sensor looks dead.

#### Entering the bootloader

The flashing tools keep trying to reach the bootloader, which listens only for a moment after a reset.
With DTR or RTS wired to CEN they reset the chip themselves. Otherwise start the command and, when it
prints *"Waiting for the bootloader"*, **touch the CEN wire to GND for a moment and release it**
(CEN has a pull-up; you can also hold it at 3.3 V afterwards). Removing and reinserting a battery
works too. Each try waits 20 s; change it with `make ... LINK_TIMEOUT=30`.

### 3. Back up the original firmware

```sh
make backup        # reads the whole flash twice and keeps it only if both reads match
```

The dump goes to `backups/` and **contains the device's Tuya keys**: keep it private.
`backups/` is in `.gitignore`. Restoring is described in [docs/restore.md](docs/restore.md).

### 4. Build and flash

```sh
make flash ENV=release                # FL-S275-V2.1
make flash ENV=release BOARD=dp-1w    # DP-1W
```

This builds the firmware with PlatformIO and [LibreTiny](https://github.com/libretiny-eu/libretiny),
enters the bootloader (see above) and writes **only the application partition**
(from 0x011000). The bootloader (0x000000–0x010FFF) is never touched.
Retries are built in, because the bootloader link sometimes drops.

**Prebuilt firmware** (FL-S275-V2.1 only): instead of building, download `t1-bthome_<version>_app_0x011000.rbl` from
[Releases](https://github.com/Jak3zz/t1-bthome/releases) and write it to the same address:

```sh
.venv/bin/python tools/bk.py write_flash -d /dev/ttyUSB0 -b 921600 --timeout 20 -s 0x11000 t1-bthome_0.8.1_app_0x011000.rbl
```

### 5. Disconnect the adapter

Unsolder the wires (or at least unplug them from the board), close the case and insert the batteries.
The sensor starts in config mode for 60 s and then begins its normal cycle.
In Home Assistant, the BTHome integration offers the new device as **`TH xxxx`**
(xxxx = the last four hex digits of the Bluetooth address).

## Home Assistant data

| Value | BTHome object | Notes |
|---|---|---|
| Temperature | 0x02 | 0.01 °C, offset applied |
| Humidity | 0x03 | 0.01 %RH, offset applied |
| Battery | 0x01 | %, linear from 2.0 V (0 %) to 3.0 V (100 %) |
| Voltage | 0x0C | battery voltage, mV |
| Packet id | 0x00 | changes every wake, so HA can drop duplicates |

Home Assistant records a new state only when a value changes, so a steady battery voltage can
look as if it is not updating.

## Configuration

### Config mode

Config mode opens after **inserting the batteries** or **pressing the button**, never on a normal timer wake.
The device then advertises as `TH-xxxx-CFG` and accepts a connection for `config_window_s` (default 60 s).
The window restarts after each disconnect, and a connection may last up to 5 minutes.
BTHome readings continue every 10 s while config mode is open.

### Web page

**Hosted: <https://jak3zz.github.io/t1-bthome/web/config.html>** (GitHub Pages, nothing to install).

[web/config.html](web/config.html) is a single self-contained page. Web Bluetooth needs a secure context,
so to run it locally, serve it from `localhost`:

```sh
cd web && python3 -m http.server 8000 --bind 127.0.0.1
# open http://localhost:8000/config.html in Chrome or Edge
```

**Linux:** Chrome and Edge keep Web Bluetooth behind a flag.
Enable `chrome://flags/#enable-experimental-web-platform-features` and restart the browser.
The page detects this and shows the same instructions.

The page shows the firmware version, battery, temperature, humidity and wake reason, edits the
settings, saves them to flash and installs firmware updates.

### Settings

| Setting | Default | Range | Meaning |
|---|---|---|---|
| `wake_interval_s` | 120 (DP-1W: 30) | 10–3600 s | time between readings |
| `adv_count` | 3 | 1–20 | advertisements per reading |
| `adv_interval_ms` | 30 | 20–1000 ms | spacing of the advertisements |
| `tx_power_dbm` | 0 | −6…+10 dBm | transmit power |
| `temp_offset_cC` | 0 | ±10.00 °C | temperature correction (0.01 °C units) |
| `hum_offset_cP` | 0 | ±20.00 %RH | humidity correction (0.01 %RH units) |
| `config_window_s` | 60 | 10–255 s | how long config mode waits for a connection |
| `flags` bit 0 | off | | blink the LED in config mode |

A shorter interval or more advertisements cost battery life: 60 s gives about 2 years, 300 s about 5 years
(estimates in [docs/power-log.md](docs/power-log.md)).

### Command-line tool

[tools/cfgtool.py](tools/cfgtool.py) does the same over [bleak](https://github.com/hbldh/bleak):

```sh
.venv/bin/python tools/cfgtool.py show
.venv/bin/python tools/cfgtool.py set wake_interval_s=300 flags=1 --save
.venv/bin/python tools/cfgtool.py exit
```

Put the device into config mode first (press the button). The GATT protocol is documented in [docs/gatt.md](docs/gatt.md).

## Firmware updates over Bluetooth

Download `t1-bthome_<version>.uf2` from [Releases](https://github.com/Jak3zz/t1-bthome/releases), or build the update package:

```sh
make build ENV=release
# -> fw/.pio/build/release/t1-bthome_<version>_t1-u_bk7238_lt1.14.0.uf2
```

Install it from the web page ("Firmware update") or with:

```sh
.venv/bin/python tools/cfgtool.py ota fw/.pio/build/release/firmware.uf2
```

The transfer takes about 25 s. The device then restarts, and the Tuya bootloader installs the
update in about 15 s. The firmware checks the firmware name (each `BOARD` has its own), module,
partition layout and CRC before it arms the bootloader; an interrupted or rejected update leaves
the running firmware in place. Details: [docs/gatt.md](docs/gatt.md#firmware-update-ota).

Bump `custom_fw_version` in [fw/platformio.ini](fw/platformio.ini) and `TH_FW_VERSION` in
[fw/src/main.c](fw/src/main.c) together.

## Build environments

| `ENV` | Purpose |
|---|---|
| `release` | normal firmware, no UART output (with `BOARD=dp-1w`: `release-dp-1w`) |
| `debug` | UART1 logs at 115200 baud, 10 s interval (`make flash-monitor`; with `BOARD=dp-1w`: `debug-dp-1w`) |
| `timing`, `timing_early` | wake-time measurement marks |
| `hold`, `sleeptest`, `sleeponly`, `sleep1h` | current measurements |
| `diag` | battery-measurement investigation, results over GATT |
| `probe*`, `calexp`, `holddbg` | hardware discovery and RF calibration experiments |

## Repository layout

```
fw/            firmware (PlatformIO, LibreTiny framework=base)
web/           Web Bluetooth configuration page
tools/         flashing, backup, UART monitor, BLE scanner and config tools
docs/          hardware notes, design decisions, power measurements, GATT protocol, restore
images/        photos
```

## Documentation

- [docs/hardware.md](docs/hardware.md): pinout, sensor, ADC, button, LED, battery divider (FL-S275-V2.1)
- [docs/hardware-dp-1w.md](docs/hardware-dp-1w.md): the same for the DP-1W
- [docs/gatt.md](docs/gatt.md): configuration service and OTA protocol
- [docs/power-log.md](docs/power-log.md): current measurements and battery-life estimates
- [docs/decisions.md](docs/decisions.md): development log and design decisions
- [docs/restore.md](docs/restore.md): going back to the original firmware

## Credits

- [LibreTiny](https://github.com/libretiny-eu/libretiny): framework, Beken SDK and OTA writer
- [bk7231tools](https://github.com/tuya-cloudcutter/bk7231tools): UART flashing
- [BTHome](https://bthome.io/): the advertisement format

## License

[MIT](LICENSE).

## Disclaimer

This replaces the manufacturer's firmware. Keep your backup: without it the original firmware
cannot be restored. You do this at your own risk.
