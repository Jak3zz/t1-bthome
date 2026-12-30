# Dev cycle: make flash-monitor  (ENV=debug|release, SECS=0 = run forever)
# Options:   BOARD=fl-s275-v2.1|dp-1w  CEN_PIN=dtr|rts
ENV   ?= debug
PORT  ?= /dev/ttyUSB0
# Target board. Others than the default have their own environments: ENV-BOARD
BOARD ?= fl-s275-v2.1
PIOENV := $(ENV)$(if $(filter-out fl-s275-v2.1,$(BOARD)),-$(BOARD))
# Serial adapter output wired to CEN: dtr or rts (tools/cen.py)
CEN_PIN ?= dtr
export CEN_PIN
PY    := .venv/bin/python
PIO   := .venv/bin/pio
IMG   := fw/.pio/build/$(PIOENV)/image_bk7238_app.0x011000.rbl
SECS  ?= 0
# Seconds to wait for the bootloader per try (time for a manual reset if the adapter does not drive CEN)
LINK_TIMEOUT ?= 20
RESET_HINT := Waiting for the bootloader: if the adapter does not drive CEN, reset the chip now (touch CEN to GND for a moment, or reinsert a battery).
STAMP := $(shell date +%F_%H%M)

.PHONY: build flash monitor flash-monitor backup chipinfo

build:
	cd fw && ../$(PIO) run -e $(PIOENV)

# Writes ONLY the app partition 0x011000..0x129F70 (bootloader 0x0-0x10FFF is never touched).
# Retries: the bootloader link occasionally drops ("No response received").
# The full output of the flasher is in .flash.log.
flash: build
	@for i in 1 2 3; do \
	  echo "$(RESET_HINT)"; \
	  $(PY) -u tools/bk.py write_flash -d $(PORT) -b 921600 --timeout $(LINK_TIMEOUT) -s 0x11000 $(IMG) 2>&1 \
	    | tee .flash.log | $(PY) tools/progress.py; \
	  if grep -q "OK!" .flash.log; then echo "flash OK (try $$i)"; exit 0; fi; \
	  echo "flash try $$i failed: $$(grep -E 'Error' .flash.log | tail -1)"; \
	done; cat .flash.log; exit 1

monitor:
	$(PY) tools/monitor.py --port $(PORT) --reset --secs $(SECS)

flash-monitor: flash monitor

chipinfo:
	$(PY) tools/bk.py chip_info -d $(PORT) --timeout $(LINK_TIMEOUT)

backup:
	@mkdir -p backups
	$(PY) tools/dump_verified.py backups/t1-u-hl_$(STAMP)_verified.bin $(PORT)
