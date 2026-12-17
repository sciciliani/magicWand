# Magic Wand — common tasks. Run `make help`.
#
# Primary board: Seeed XIAO MG24 Sense (firmware/MagicWand)
# Previous board: XIAO nRF52840 Sense (firmware/MagicWand_nRF52840)
# The gesture engine lives in firmware/common and is copied into each sketch
# (Arduino only compiles files inside the sketch folder): run `make sync`.

SKETCH    := firmware/MagicWand
SKETCH_NRF:= firmware/MagicWand_nRF52840
# VERIFY with: arduino-cli board listall | grep -i xiao
FQBN      ?= SiliconLabs:silabs:xiao_mg24
# VERIFY with: arduino-cli board details -b $(FQBN)   (look for the protocol stack option)
BOARD_OPTS?= --board-options "protocol_stack=ble_silabs"
FQBN_NRF  ?= Seeeduino:nrf52:xiaonRF52840Sense
PORT      ?= $(shell ls /dev/cu.usbmodem* /dev/ttyACM* 2>/dev/null | head -1)
SILABS_URL:= https://siliconlabs.github.io/arduino/package_arduinosilabs_index.json
SEEED_URL := https://files.seeedstudio.com/arduino/package_seeeduino_boards_index.json
CXX       ?= g++
CHECK     := $(CXX) -std=gnu++17 -fsyntax-only -Wall -Wextra -Wno-unused-parameter -x c++ -include Arduino.h

.PHONY: help sync test test-gesture test-ir test-training test-i18n check-fw setup compile upload ota monitor app clean

help:
	@echo "make sync       copy firmware/common/gesture.* into both sketches"
	@echo "make test       host tests: gesture engine (grip invariance) + IR encoders"
	@echo "make check-fw   host compile-check of both firmwares against stub headers"
	@echo "make setup      install the Silicon Labs core + LSM6DS3 library (arduino-cli)"
	@echo "make compile    build for the XIAO MG24 Sense"
	@echo "make upload     build + flash (PORT=$(PORT))"
	@echo "make ota        build + make app/fw/wand-<version>.gbl for updates over Bluetooth"
	@echo "make ota-v2     v2 test firmware -> ../magicarts.store/sites/app/wand/fw (wand-<version>.gbl + latest.json)"
	@echo "make monitor    serial monitor at 115200 (type protocol commands, e.g. HELLO)"
	@echo "make app        serve the web app at http://localhost:8000 (open in Chrome)"

sync:
	cp firmware/common/gesture.h firmware/common/gesture.cpp $(SKETCH)/
	cp firmware/common/gesture.h firmware/common/gesture.cpp $(SKETCH_NRF)/

test: test-gesture test-ir test-ir-codec test-training test-i18n test-v2-spells

# v2 spells: the simulator, then Santiago's real casts (test/recordings) through the same spells.cpp
test-v2-spells:
	mkdir -p build && g++ -O2 -std=c++17 -Ifirmware/MagicWand-v2-test test/v2_spells.cpp firmware/MagicWand-v2-test/spells.cpp -o build/v2_spells && ./build/v2_spells | tail -1
	for f in test/recordings/*.json; do python3 test/v2_replay.py $$f --sens 5 --check | tail -1 || exit 1; done
	@for s in $(SKETCH) $(SKETCH_NRF); do \
	  cmp -s firmware/common/gesture.cpp $$s/gesture.cpp && cmp -s firmware/common/gesture.h $$s/gesture.h \
	  || { echo "$$s/gesture.* differs from firmware/common: run 'make sync'"; exit 1; }; done

build/test_gesture: test/test_gesture.cpp firmware/common/gesture.cpp firmware/common/gesture.h
	@mkdir -p build
	$(CXX) -O2 -Wall -Wextra -std=c++17 test/test_gesture.cpp firmware/common/gesture.cpp -o $@

test-gesture: build/test_gesture
	./build/test_gesture

build/gen_training_motions: test/gen_training_motions.cpp test/test_gesture.cpp firmware/common/gesture.cpp firmware/common/gesture.h
	@mkdir -p build
	$(CXX) -O2 -w -std=c++17 test/gen_training_motions.cpp firmware/common/gesture.cpp -o $@

# Training tab move checker (app/training-moves.js) vs simulated wand data
test-training: build/gen_training_motions
	./build/gen_training_motions > build/training_motions.json
	node test/test_training.mjs build/training_motions.json

# Every text in the app has es/pt/it/de translations (app/lang/*.js)
test-i18n:
	node test/test_i18n.mjs

test-ir:
	node test/test_ir.mjs

build/test_ir_codec: test/test_ir_codec.cpp $(SKETCH)/ir.cpp $(SKETCH)/ir.h $(SKETCH)/config.h
	@mkdir -p build
	$(CXX) -O1 -Wall -std=c++17 -Itest/stubs_mg24 -I$(SKETCH) test/test_ir_codec.cpp -o $@

test-ir-codec: build/test_ir_codec
	node test/dump_presets.mjs > build/presets.txt
	./build/test_ir_codec build/presets.txt

# Catches typos/type errors without the ARM toolchain. NOT a substitute for `make compile`.
check-fw:
	@set -e; for f in $(SKETCH)/*.cpp $(SKETCH)/*.ino; do echo "  mg24  $$f"; $(CHECK) -Itest/stubs_mg24 $$f; done
	@set -e; for f in $(SKETCH_NRF)/*.cpp $(SKETCH_NRF)/*.ino; do echo "  nrf52 $$f"; $(CHECK) -Itest/stubs_nrf52840 $$f; done
	@echo "firmware syntax OK"

setup:
	arduino-cli config init --overwrite --additional-urls $(SILABS_URL),$(SEEED_URL)
	arduino-cli core update-index
	arduino-cli core install SiliconLabs:silabs
	arduino-cli lib install "Seeed Arduino LSM6DS3"

compile:
	arduino-cli compile --fqbn $(FQBN) $(BOARD_OPTS) $(SKETCH)

upload: compile
	arduino-cli upload --fqbn $(FQBN) $(BOARD_OPTS) -p $(PORT) $(SKETCH)

monitor:
	arduino-cli monitor -p $(PORT) -c baudrate=115200

app:
	@echo "Open http://localhost:8000 in Chrome (or http://localhost:8000/?demo without a wand)"
	python3 -m http.server 8000

clean:
	rm -rf build

# Firmware update file for the app (Settings > Firmware). Commit app/fw/ with the
# app so the published page offers the update to every wand.
# v2 test firmware -> the customer app (Settings > Firmware) and the iOS app (it bundles sites/app)
MAGICARTS ?= ../magicarts.store
ota-v2:
	arduino-cli compile --fqbn $(FQBN) $(BOARD_OPTS) --output-dir build/fw-v2 firmware/MagicWand-v2-test
	python3 tools/make_gbl.py build/fw-v2/MagicWand-v2-test.ino.hex --config firmware/MagicWand-v2-test/config.h --out $(MAGICARTS)/sites/app/wand/fw

ota:
	arduino-cli compile --fqbn $(FQBN) $(BOARD_OPTS) --output-dir build/fw $(SKETCH)
	python3 tools/make_gbl.py build/fw/MagicWand.ino.hex
