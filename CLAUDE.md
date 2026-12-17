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

14. **Carrier-out receiver (0.7.3)**: `IR_RECV_CARRIER 1` in config.h = a Vishay TSMP98000/TSMP96000 on D3 (one pulse per
   carrier cycle). ir.cpp joins pulses closer than `IR_CARRIER_JOIN_US` into bursts and measures the carrier; a learned code keeps
   the remote's real kHz. Set 0 for a VS1838B/TSOP (demodulating). BOOT prints `IR receiver: …`; LEARN prints `IRRAW …` after
   `ok`/`unsupported`. Not run on hardware yet.

15. **Light effects in thirds (0.7.4)**: every effect lights one LED in each third of the ring (`third()` in light.cpp, 8 LEDs:
   0, 2, 5), because the wand can be held in any grip. Cast = three gold sparks running round together. The saved light settings
   reset once (magic LGT3) so every wand is back to the default: 8 LEDs, WS2812B (`grb`). The customer site shows no LED count
   or chip setting; only this test bench's God mode does.

16. **Chained codes / master code (0.7.5)**: `CHAIN <c> <next|->` stores the next slot in IrCode's old padding byte (`next` = slot + 1,
   0 = none, so codes saved by older firmware have no chain and the storage layout is unchanged). A cast or `SEND` sends the whole
   chain with `CHAIN_GAP_MS` (60) between codes. The customer site's factory set uses it for the "master code (works with most TVs)":
   RCA → Samsung → LG → Sony TV power (~0.55 s). INFO reports `x` per code. Check on hardware: one cast powers Santiago's RCA (and a Samsung, LG, Sony).

17. **Grip lab (0.7.6)**: `grip.html` (+ `app/grip.js`, `grip-math.js`, `grip-sim.js`). Santiago saw moves change with the grip
   (up-down became left-right when the wand was rolled): the gesture engine is roll-invariant only if `WAND_AXIS_*` / the saved
   axis really is the sensor axis along the wand, and the default `+X` was never checked. Firmware 0.7.6 adds `STREAM 2` (raw
   sensor `R` lines) and `SET axis x y z`. The page shows the wand's own features next to features recomputed from the raw
   sensor with a candidate axis (tip-up gravity, or the least-rotated direction over many moves), a four-grip test, and saves
   the axis. `grip-math.js` FeatureFrame must stay a copy of `firmware/common/gesture.cpp`. `?demo` = a physics demo wand
   whose sensor is mounted `+Y` (reproduces the bug with the factory `+X`). Next: measure the real axis, put it in config.h,
   re-record the factory spells, then EXPORT.

18. **Pointer = the spell recogniser to be (Dec 2026)**: `pointer.html` (+ `app/pointer.js`) uses STREAM 3 (raw, 50 Hz, 0.7.7).
   The wand's axis is measured once (hold still / top mark / twist) and saved on the wand (`SET axis`); later sessions only
   "hold still". Every time the wand moves and is then still for 0.6 s, that pose becomes the screen's centre (`setRest`):
   the gyro alone measures the turn from the rest pose, so pointing at a wall, the ceiling or the floor, in any grip, you
   draw on the same screen. Moves are named from the 2D path (`classify`: Circle, ZigZag, Up-down, Down-up, …).
   **Goal agreed with Santiago:** this is the test bench for the final product. The firmware should do the same thing
   itself (rest pose + 2D path + names), detect "Circle" etc., fire the spell's task and report the name to the UI
   (replacing the DTW templates). Port it once it proves reliable on his real wand.

19. **Sleep without reboots (0.7.9, `WAKE_MODE WAKE_EM2`)**: the IMU's INT1/INT2 are NOT wired on the XIAO MG24 Sense
   (Seeed schematic), so `WAKE_IMU_INT` is impossible. Instead the wand sleeps in EM2 (`LowPower.sleep`), never rebooting:
   IMU stays powered in accel low-power 12.5 Hz with its wake-up (jolt) detector latched (`imu::armLowPower`), the chip
   wakes every 250 ms (500 ms after 10 min), reads WAKE_UP_SRC + accel (~1 ms) and compares the tilt with the rest pose.
   Jolt or tilt -> BURAM flag + `systemReset()` into the normal firmware (BOOT says `moved (jolt|tilt)`). Every pin keeps
   its level (the EM4 poller let go of the pins at each 1 s check: the buzzer clicked). Asleep: buzzer/motor/IR/receiver/
   light/mic/VBAT/RF switch (PB5) held off, SPI flash in deep power-down (0xB9; 0xAB at boot), button PA4 wakes EM2.
   Also 0.7.9: the battery divider (PD3) is on only while reading; the buzzer timer only runs while a sound plays.
   Estimate ~20-40 uA asleep (WAKE_POLL was ~1.5 mA). Verify with STATS and a meter; `WAKE_MODE WAKE_POLL` is the fallback.

20. **Spells as drawings (0.8.0, `RECOGNIZER_TRACE 1`, `trace.h/.cpp`)**: the pointer test bench's idea moved into the
   firmware. Rest 0.6 s after a move -> `READY` + one soft gold blink (`light::ready()`); the gyro turns the rest pose,
   the tip's direction is a 2D point; a move (fast -> calm 0.2 s) is named from its legs/turn; twist (roll about the
   wand >1.5x the tip path) and thrust/pull (>0.7 g along the wand, tip path <30 deg) are measured separately.
   `SPELL ...` + a compatible `MATCH g` (slot found by name: Circle, ZigZag, Stroke=down-up, TipUp=up-down, KeyTurn=twist,
   Poke=thrust...) then `castSpell(g)`. Host test: `g++ -O2 -std=c++17 -Ifirmware/MagicWand test/test_trace.cpp
   firmware/MagicWand/trace.cpp -o build/test_trace` (7 places incl. floor/ceiling/behind x 8 grips x 4 mountings x 6 moves:
   100% in the simulator). Not yet on hardware. `app/pointer.js` mirrors the rules and shows the wand's own `SPELL`.
   The app's spell slots still come from its setup flow (REC); with no slot named for a drawing, nothing fires.

21. **v2 (Dec 2026): clean rewrite.** Spec: `docs/MagicWand-v2.md` (the source of truth for v2). Code: `firmware/MagicWand-v2`
   (~1,300 lines: ble, imu, spells, ir, fx, store, power, .ino), sleep bring-up sketch `firmware/v2-tests/SleepTest`,
   test site at the repo root (`index.html` test bench + `calibrate.html`, `make app`), spell host test `test/v2_spells.cpp` (100 % in the simulator). v1 above is reference
   only. `firmware/MagicWand-v2-test` = the same firmware plus diagnostics (reset cause and sleep breadcrumbs in BOOT, `SET poll`,
   `boot` in INFO), version `x.y.z-test`: experiments go there, never into `MagicWand-v2` (kept clean; only proven fixes move over).
   The v1 test site (index, grip, pointer, app/) moved to `_old/web-v1/` (make test still uses it). Not yet compiled with the real core or run on hardware: follow the spec's bring-up order (§10).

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
- End users never calibrate anything: they pick up the wand and use it, so every detection must work live. One-time settings that depend only on how a wand is built (sensor axis inside the handle, which LED is LED 0) are measured once by Santiago and baked into the firmware defaults (config.h), so a factory reset keeps them.
