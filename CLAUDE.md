# CLAUDE.md — handoff notes for the Magic Wand project

Owner: Santiago. DIY wizard-style wand in a 3D-printed body with a LiPo and an IR LED in the tip.
Moves are recognized in any grip → IR codes (TV/AC), configured from a Web Bluetooth page.
He works in VS Code + Arduino IDE on a MacBook, with Chrome for the app.
Explain hardware and power topics with concrete examples, not dense theory. He asked for that.

**Target board: Seeed XIAO MG24 Sense** (`firmware/MagicWand`). The first version was written for
the XIAO nRF52840 Sense (`firmware/MagicWand_nRF52840`). It's kept for reference but isn't the focus.

## Status

| Area | State | Verified how |
|---|---|---|
| Gesture engine (`firmware/common/gesture.*`) | Done | `make test`: hand simulator, 12 grips × 3 IMU mountings, ~99.9% recognized / 0.1% misfire; raw-axis baseline 26% upside down |
| IR preset encoders (`app/ir-presets.js`) | Done | `make test`: Samsung/LG decode to published hex, Sony timing |
| Web app (`app/`) | Done | Playwright in `?demo` mode (MockWand), desktop + 390 px, no console errors |
| Setup / Spells / Devices / Knight / backups (branch `ui-setup`) | Draft, demo-tested | Playwright in `?demo`: setup with rename + reconnect, LG detect, spell trainer, knight pairing, factory reset → restore. Not tried on a real wand yet |
| MG24 firmware | Written, **never compiled for ARM, never run** | `make check-fw` only (host syntax check against hand-written stubs in `test/stubs_mg24/`) |
| nRF52840 firmware | Same status | `make check-fw` against `test/stubs_nrf52840/` |

**First job in a new session: install the Silicon Labs core, compile, fix what the real core disagrees with.**

## MG24 architecture

```
firmware/MagicWand/
  MagicWand.ino  100 Hz loop, modes (normal/recording/learning/calibrating), command handler
  gesture.*      copy of firmware/common (make sync). Pure C++, also built on the host
  imu.*          LSM6DS3TR-C via "Seeed Arduino LSM6DS3", power pin PD5, quickGravity() for the sleep poller
  power.*        EM4 deep sleep via ArduinoLowPower; WAKE_POLL (tilt check from backup RAM) or WAKE_IMU_INT
  ir.*           TX (0.5.0): carrier from a hardware TIMER (PWM, routed to the LED pin, probed at boot),
                 edges timed with the DWT cycle counter, IRQs off per frame; bit-banged fallback (IRMODE sw)
                 RX: TSOP edge ISR -> raw durations
  storage.*      NVM3 key/value (one object per item, chunked at 700 B) or EEPROM fallback (STORAGE_NVM3 0)
  comm.*         NUS on the native Silicon Labs BLE stack (Protocol stack: BLE (Silabs)) + USB Serial, same text protocol; notifications sized to the MTU
  haptics.*      non-blocking vibration patterns
  sound.*        passive buzzer on D0 (0.6.3): tables in sounds_data.h, tone from a free TIMER (not the IR one);
                 volume/pitch/cast sound/event switches saved under their own NVM3 key (kKeySound)
  light.*        WS2812B ring (0.7.0): power from D10 (a pin), data bit-banged on D8 (swappable in config.h) with the DWT counter;
                 show() enforces LIGHT_MAX_LIT (3) lit, LIGHT_MAX_LEVEL and LIGHT_BUDGET whatever an effect asks
  config.h       all pins and knobs
```

Key decisions (agreed with Santiago, don't undo without asking):
- **No power switch.** Deep sleep + wake on motion. Battery pads are also the charge path.
- **Grip invariance by physics, not ML.** Tip-right / tip-up / twist / thrust in a gravity frame. TFLite dropped.
- **On-device training = storing templates** (DTW). Users add moves from the app, no reflashing.
- **Config over BLE from Chrome** (Web Bluetooth). iOS unsupported; accepted.
- **IR stored raw.** Presets are encoded in the app.
- **D1 (PC01) stays empty**: an IR LED on D1 kept the wand from booting (solid yellow, no BLE). IR LED driver is on D6, buzzer on D0, light ring on D10 (power) + D8 (data).

## To verify on the real MG24 (rough order)

1. `arduino-cli board listall | grep -i xiao` → real FQBN (Makefile guesses `SiliconLabs:silabs:xiao_mg24`);
   `arduino-cli board details -b <fqbn>` → real protocol-stack option key (guess `protocol_stack=ble_arduino`).
2. Core API names used: `getCPUCycleCount`, `getCPUClock`, `getDeviceUniqueId`, `LowPower.deepSleepMemoryRead/Write`,
   `LowPower.wokeUpFromDeepSleep`, ArduinoBLE `BLE.setEventHandler`/`txChar.subscribed()`,
   `nvm3_default.h` reachable from a sketch (else `STORAGE_NVM3 0`), pin names `PD5 PD4 PD3 PA7`.
3. **Sleep poller**: boot-to-setup time from EM4 decides the average current. Measure. If the BLE
   stack starts before setup(), polling costs more: consider Protocol stack None for a poll build,
   or switch to WAKE_IMU_INT.
4. **IMU INT1 pin**: find it on the XIAO MG24 Sense schematic. If it's EM4-wake-capable, set
   `PIN_IMU_INT` + `WAKE_MODE WAKE_IMU_INT`. That path also needs EM4 GPIO retention so PD5 keeps
   the IMU powered (EMU->EM4CTRL EM4IORETMODE, set in power.cpp).
5. **IR TX (0.5.0, hardware carrier)**: BOOT line `IR timing:` must say `carrier HW TIMERn`. If it says
   `carrier SW (no timer reached the LED pin)`, no TIMER1..4 output reached PC6 (or the pin read-back
   doesn't work): sending still works, bit-banged. Check with a logic analyzer on D6: `IRTEST 38` = steady
   38.0 kHz at 33 % duty; `IRMODE sw` vs `IRMODE hw` for A/B. Compiled against the real core headers
   (arm-none-eabi-g++, ble_silabs flags) but not linked or run yet.
6. `PIN_VBAT_EN PD3` is a guess. The battery formula is from the Seeed wiki; check it with a meter.
7. Serial left open blocks EM4 wake-up (Seeed forum): comm::end() calls Serial.end() before sleep.
8. BLE writes from Chrome: app tries 180-byte chunks, falls back to 20 on error. Check that CODE uploads work.
9. Gesture thresholds with real data: `tools/wand_log.py --csv` + the app's Live tab.

10. **IR pin in deep sleep**: the core's `LowPower.deepSleep(ms)` releases every pin in EM4, so the IR
   driver input floated. `power.cpp` now enters EM4 itself (`em4SleepIrHeldLow`, same BURTC steps) with
   pin retention: IR pins held LOW, all other pins set to disabled first (= what EM4 gave them before).
   `setup()` starts with `ir::forceOff()`. Check: D6 reads 0 V while asleep, and sleep current didn't rise.

11. **Buzzer timer (0.6.4)**: not every TIMER can be routed to every port; 0.6.3 used TIMER4 on D0 (PC0) and was
   silent. `sound::begin()` now probes TIMER3, 1, 2, 4 (skipping the IR one) by reading the pin back. BOOT prints
   `Sound: TIMERn on D0, …` or `Sound: SILENT: no timer reaches D0 (tried …)`.

12. **Light ring (0.7.0; 0.7.2 adds `LIGHT leds <n>` and `LIGHT chip grb|grbw|grb16`, saved)**: BOOT prints `Light: 8 LEDs grb, max 3 lit, power D10, data D8`. `LIGHT walk` must light
   LEDs 0..7 in turn. Wrong colours = the WS2812B timing (light.cpp: 0.35/0.8/1.3 µs from SystemCoreClock) or the
   pin can't power the ring (flicker): then move the ring's 5V to BAT+ through a spare IR driver board on the power pin.

13. **Strip prototype (0.7.2), removable**: `LIGHT chip` / `LIGHT leds` and the God mode LEDs/Chip settings exist only to try
   the 2.7 mm strip (its LEDs take 6 bytes each = `grb16`). The 8-LED WS2812B ring is the real target. If the strip is dropped,
   remove chip/leds from light.* Prefs, storage lightValid, the .ino handler, MockWand, index.html, god-mode.js and PROTOCOL.md.

## Next steps / ideas (not started)

- Gesture template export/import (`DUMPG` / upload).
- Multiple IR codes per gesture; repeat count for volume.
- Use the XIAO MG24's on-board SPI flash if NVM3 space is tight.
- BLE Battery Service.

## Commands

```
make sync       # after editing firmware/common/gesture.*
make test       # host tests: must stay green (also checks the sketch copies are in sync)
make check-fw   # host syntax check vs test/stubs_* (update stubs if you use new core APIs)
make setup      # arduino-cli: Silicon Labs core + LSM6DS3 lib
make compile / make upload / make monitor
make app        # http://localhost:8000  (?demo = no hardware, ?god_mode = hidden developer tab: sound + light lab)
```

Conventions: `gesture.*` has no Arduino headers. A protocol change goes in three places:
the `MagicWand.ino` handler, `MockWand` in `app/wand-link.js`, `docs/PROTOCOL.md`.

## Open questions for Santiago

1. ~~IR LED pin~~ D0 (answered; D1 broke booting).
2. Does he have a TSOP38238 and a coin motor?
3. TV and AC brands.

- UI/naming: no trademarked franchise names (spell suggestions use original Latin-ish names: Aperio, Lux, Umbra…).
