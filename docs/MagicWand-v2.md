# MagicWand v2 — firmware specification

Clean rewrite. v1 (`firmware/MagicWand`) is reference only: copy proven register-level code, never its structure.
Rules: no experiments, no dead options, no verbose logs, one way to do each thing. Every module small and testable.

## 1. Hardware

| Part | Pin | Notes |
|---|---|---|
| Board | Seeed XIAO MG24 Sense (EFR32MG24, 39 MHz HFXO, 256 KB RAM) | Arduino core "Silicon Labs", Protocol stack: **BLE (Silabs)** |
| IMU LSM6DS3TR-C | I2C 0x6A, power PD5 | INT1/INT2 are **not wired** to the MCU (Seeed schematic): no IMU interrupt wake |
| IR LED TSAL6100 (940 nm) | D6 (PC6) → driver board (IR driver PCB v3) | HIGH = LED on. Never left HIGH. |
| IR receiver TSMP98000 | out D3 (PC3), power D7 (PC7) | Carrier-out type: one output pulse per carrier cycle (not demodulated). Powered only while learning. |
| Passive buzzer | D0 (PC0) | Square wave from a hardware TIMER. LOW when silent. |
| LED ring, 8 × WS2812B | power D10 (PA5), data D8 (PA3) | Ring powered from the pin: on only during an effect. Max 2 LEDs lit (0 and 4), channel cap 16/255. Lights only for wake, ready and cast. |
| Vibration motor | D2 (PC2) via transistor | HIGH = on. |
| Microswitch | D9 (PA4) to GND, internal pull-up | PA4 can wake EM2. |
| Battery | divider on PD4, enable PD3 | v = raw × 2 × 3.3 / 4095. Enable only while reading (settle ≥ 30 ms). |
| Never use | D1 (PC1) | An LED on D1 stops the board booting. |
| Antenna | PB5 HIGH = RF switch powered, PB4 LOW = onboard antenna; set first thing in setup() on every start. Unpowered, the radio only leaks through the switch (about -95 dBm at a metre) and links drop at once | |
| Off while asleep | PC8 mic enable, PB5 RF switch power, PA6 SPI-flash CS (flash in deep power-down 0xB9), PA7 yellow LED | |

## 2. Modules (one .h/.cpp each, `firmware/MagicWand-v2/`)

- `config.h` — pins, defaults, version. Nothing else.
- `imu` — begin (104 Hz, ±4 g, ±2000 dps), `read(acc g, gyro dps)`, gyro bias learned while still, `sleepMode()` (accel-only low power + latched wake-up flag), `pollSleep()`.
- `spells` — pure C++ (host-testable): rest pose, 2D trace, spell classification (§4).
- `ir` — `send(code)` (hardware-timer carrier, DWT-timed edges, IRQs off per frame), `learn` (TSMP98000 bursts → marks/spaces + measured kHz), factory encoders NEC / Samsung32 / Sony12 / RCA (only for defaults).
- `fx` — buzzer tones, LED ring effects, motor pulses. All non-blocking, `update()` every loop.
- `ble` — Nordic UART Service on the native Silabs stack, plus USB Serial with the same text protocol.
- `store` — NVM3: one object for settings, one per IR code.
- `power` — sleep/wake, battery.
- `MagicWand-v2.ino` — loop: sample at 100 Hz, spells, protocol, fx, sleep decision.

## 3. Behaviour

- Boot → wake fx (blue breath + short buzz) → `BOOT` line → advertise as `Wand-XXXX` (or the saved name).
- Always reading spells (no app needed). Cast = send the bound IR code (or chain) → cast fx → `CAST` line. Cooldown 700 ms.
- `PRACTICE 1` (app open on a training screen): spells reported, never fired.
- Rest: the wand moved, then held still 0.6 s → new rest pose → **ready** fx (one soft gold blink) + `READY`. Not repeated while it lies still.
- Sleep: not BLE-connected and no movement for `sleep` seconds (default 60) → sleep. While connected: never sleep.
- Asleep: everything off except the IMU (low-power watch) and the microswitch. Wake on movement or switch press (§6).
- Microswitch while awake: tap = restart; hold 5 s = factory reset (3 countdown buzzes, then learned fx, restart).
- Low battery (< 3.4 V): low-battery fx at wake; below 3.3 V the wand sleeps and only the switch wakes it.

## 4. Spell recognition (`spells`)

Inputs per sample: acc (g), gyro (dps, bias removed), dt. `A` = wand axis (handle→tip) in sensor axes, from `SET axis` (calibration page).

- **Ground / rest**: still = |gyro| < 6 dps and | |acc| − 1 | < 0.05 g. Armed by ≥ 25° of movement above 40 dps. Armed + still 0.6 s → rest:
  `U` = mean acc (up); screen-up = U ⊥ A (if |U ⊥ A| < 0.35, wand near vertical: use the screen-up carried by the gyro); screen-right = A × up; rotation `M` = identity.
- **Tracking**: `M ← M·R(gyro·dt)`; tip `d = M·A`; azimuthal map centred on the rest direction: `θ = angle(d, A)`, `x = θ·(d·right)/|d⊥A|`, `y = θ·(d·up)/|d⊥A|` (degrees; = yaw/pitch for small moves, smooth through the zenith for an arch, same at a wall, the floor or the ceiling, in any grip).
  Per sample also: roll = gyro·A (dps), tip speed = |gyro − roll·A|, thrust = (acc − Mᵀ·U)·A (g).
- **Move**: starts when tip speed > 60 dps or |roll| > 120 dps or |thrust| > 0.5 g; ends after 0.2 s with tip < 25, |roll| < 40, |thrust| < 0.25; max 3 s. Record x,y path, total roll (deg), peak and first sign of thrust, turning angle, legs.
- **Legs**: path steps grouped by main direction U/D/L/R (also the 8-way angle for diagonals); legs < max(5°, 12 % of path) merged away; small first/last legs (< 40 % of the largest) dropped.
- **Spells** (checked in this order; `S` = sensitivity 1–10, default 5, scales every size/speed threshold by `1.5 − S/10`):

| Spell | Gesture | Rule |
|---|---|---|
| Lunge | wrist twist + push forward (sword) | roll ≥ 40° and thrust peak ≥ 0.5 g, first sign forward |
| Arch | semicircle over the head with a wrist twist | turning 140–260°, path rises ≥ 35° above its start, roll ≥ 60° |
| CircleCW / CircleCCW | full circle | turning ≥ 300° (sign = direction as seen by the user), min/max of width/height ≥ 0.4 |
| ZigZag | left-right-left (or right-left-right) | ≥ 3 alternating horizontal legs, height < 0.6 × width |
| Strike | tip up, then hit down at the target | U leg ≥ 25°, then D leg ≥ 25° ending within 15° of the start height |
| Hook | up-left, then point down at the target | first leg up-left (angle 100–170°) ≥ 20°, then D leg ending within 15° of the start height |
| (none) | anything else | reported as `SPELL ? <legs>`, never fires |

- Twist alone (roll ≥ 90°, roll > 1.5 × tip path) is not a spell: ignored (so a wrist turn never reads as a circle or zigzag).
- Host test `test/v2_spells.cpp`: simulated hand, 7 aim directions (front, side walls, floor, feet, ceiling, behind) × 8 grip rolls × 4 board mountings × every spell + twist-only + still + small bumps. Must pass 100 % / zero false casts.

### 4.1 Drawings are matched by shape (test build 2.0.12, to move to the clean build once proven)

- Since the axis is set, the tip's trace is clean enough to draw with, so a drawing is named only if it looks like the spell. Not a near-miss: a 2/3 circle is not a circle, a single swipe is not a zigzag.
- The trace and each spell's shape are resampled to 32 points evenly along the path, centred, and scaled so the larger side is 1 (proportions kept). Score = mean distance between matching points, best over a ±12° tilt. Direction counts (no mirroring), so CW ≠ CCW and Hook (up-left) ≠ Strike (straight up).
- Shapes: circles (a full turn from 8 starting points, 330° and 420° too, each way); zigzag (three strokes, flat or stepping down, starting either way); strike (straight up, back down to or past the start); hook (up-left and back down, straight or curved); arch (half an oval over the top, 4 heights, to either side) and it must end level with the start.
- Named only if score ≤ 0.09 + 0.01 × sensitivity (sens 5: 0.14) and clearly closer than the next spell (≤ 0.6 × its score); a circle must also end near where it started.
- ZigZag is read by its legs, not its shape: three or more sideways legs and flat (height < 0.45 × width), however it starts.
- **Core spells** (on by default): CircleCW, CircleCCW, Strike, ZigZag, Attack. **Extras** (Hook, Lunge): off unless `SET extra 1` (test build, not saved yet); when off they aren't even candidates. The over-the-head Arch is gone (Dec 12): Attack took its place (same slot/enum value).
- **Attack** (fencing): from pointing at the target, the tip is wound back across the chest and snapped back. To the wand it looks like his Strike (both go 110–145° away and come back) but it crosses sideways at the far end, so its path is 2.6–3.4× its reach (Strikes 2.1–2.2×). Rule, checked after the circles: reach ≥ 80° (×k), ends within 30 % of the reach, back home in ≤ 0.6 s, and path ≥ 2.45× reach — or the move starts far out (a pause at the far end split the wind-up off). Recorded Dec 12 (`test/recordings/wand-moves-2026-12-12-attack.json`): every full attack recognised; his Strikes, circles, zigzags and Nothing moves unchanged. The simulator's attack is only a rough imitation (≈60 % there); the recordings are the reference.
- Tested on real casts: `test/recordings/*.json` (record.html) replayed by `make test-v2-spells`, which fails unless every core spell is ≥ 90 % right and no "Nothing" move casts. Dec 12 recording at sens 5: CircleCW 7/7, CircleCCW 9/9, Strike 6/6, ZigZag 6/6, Nothing 6/6 quiet (the live wand, then at sens 2 on the old rules, got 5/28).
- The `SPELL` line ends with `shape=<closest> <score> next=<next> <score>`, so a miss shows how far off it was.
- Simulator (`test/v2_spells.cpp`): all 7 spells right in every pose and grip; a 2/3 circle, a swipe, an S and a V all rejected. Worst right spell 0.074, closest non-spell 0.134 at sens 5.

## 5. Protocol (text lines, `\n`; NUS and USB Serial 115200 identical)

Nordic UART Service: service `6e400001-b5a3-f393-e0a9-e50e24dcca9e`, RX (write) `…0002…`, TX (notify) `…0003…`. Notifications sized to the MTU (max 244 bytes). The wand never blocks on a full queue: drops the line.

Commands (app → wand), reply `OK <cmd> …` or `ERR <reason>`:

| Command | Effect |
|---|---|
| `HELLO` | reply `INFO {json}` |
| `STREAM 0\|1` | 1 = `R ax ay az gx gy gz` at 50 Hz (mg, 0.1 dps, sensor axes) for the calibration page |
| `PRACTICE 0\|1` | 1 = recognise, never fire |
| `SET axis x y z` | wand axis, saved |
| `SET sens 1-10` | spell sensitivity, saved |
| `SET sleep <s>` | idle seconds before sleep (20–600), saved |
| `SET poll <ms>` | test build only: asleep, ms between motion checks (100–2000, default 250) |
| `SET name <A-Za-z0-9->` | saved; wand restarts to advertise it |
| `SET volume 0-100` / `SET light 0-100` / `SET motor 0\|1` | fx levels, saved |
| `BIND <spell> <slot\|->` | spell → IR code slot, saved |
| `CODE <slot> <khz> <name> <d1,d2,…>` | store raw marks/spaces (µs), saved |
| `CHAIN <slot> <next\|->` | send `next` right after `slot` (master TV code) |
| `CCLR <slot>` | clear a code slot |
| `DUMPC <slot>` | reply `CODE …` |
| `SEND <slot>` | send now (with its chain) |
| `TRY <khz> <d1,d2,…>` | send once, not stored |
| `LEARN <slot> [name]` | receiver on, wait 10 s: `LEARN <slot> ok <khz> <n>` (stored) or `LEARN <slot> timeout` |
| `TEST <fx>` | `cast`, `ready`, `wake`, `error`, `learned`, `lowbat`, `buzz` |
| `BAT` | `BAT <pct> <volts>` |
| `SLEEP` | sleep now |
| `RESET yes` | factory reset |

Events (wand → app): `BOOT <name> <fw> <wake reason>`, `READY`, `SPELL <name> <legs> path=<deg> turn=<deg> roll=<deg> thrust=<g>`, `CAST <spell> <slot> <sent 0|1>`, `SLEEP <reason>`, `BAT …` (every 60 s while connected).

`INFO` json: `{"name","fw","uid","bat","volts","axis":[x,y,z],"sens","sleep","volume","light","motor","bind":{"ZigZag":slot,…},"codes":[{"n":name,"k":khz,"l":len,"x":next},…]}`.

Limits: 12 code slots, 600 durations per code, names 15 chars.

## 6. Sleep (the one part to validate on hardware first)

- Enter: fx off, IR LED LOW, receiver power LOW, ring power + data LOW, motor LOW, buzzer LOW, mic/RF switch/battery divider/yellow LED off, SPI flash 0xB9, BLE advertising stopped, Serial ended, watchdog stopped.
- IMU stays powered: accel-only low power 12.5 Hz, wake-up detector latched (TAP_CFG 0x91, WAKE_UP_THS from sensitivity).
- MCU in EM2 (`LowPower.sleep`) with all pins holding their level (no reboots while asleep → no buzzer clicks). Every 250 ms: read WAKE_UP_SRC + accel (~1 ms). Ignore jolts in the first second. Wake if jolt or tilt change ≥ 12°; switch press wakes immediately (PA4 interrupt).
- Wake = flag in backup RAM + `systemReset()` → normal boot with `wake=moved|button`.
- Target: < 50 µA asleep, wake < 0.5 s. Bring-up sketch `firmware/v2-tests/SleepTest` must prove: enters, stays asleep (meter), wakes on pick-up and on the switch, 100 cycles without hanging. v1 0.8.0 hung/clicked asleep: do not integrate until SleepTest passes.
- Fallback if EM2 can't be made reliable: EM4 + 1 s tilt checks (v1 `WAKE_POLL`, ~1.5 mA, clicks).

## 7. Storage

- Settings (one NVM3 object, magic + version): name, axis[3], sens, sleep, volume, light, motor, bind[7] (slot or 255).
- Codes (one object each): name[16], khz, next (slot+1, 0 = none), n, durations[n] (uint16 µs).
- Factory defaults (first boot / reset): Circle CW+CCW → `B0CACACA` (lamp/chest), Strike → master TV chain RCA → Samsung → LG → Sony power, ZigZag → `B0CA6A70` (knight hit), Hook → `B0CAFE00` (knight heal), Arch/Lunge unbound. Toy codes are NEC 32-bit at 38 kHz.

## 8. IR details

- TX: carrier from the first TIMER1..4 that really reaches PC6 (probe by reading the pin back), 33 % duty; marks/spaces timed with the DWT cycle counter, IRQs off per frame; 60 ms gap between chained codes; LED forced LOW after.
- RX (TSMP98000): edge ISR timestamps; pulses < 120 µs apart = one burst (mark); carrier kHz = pulses / burst time; frame ends after 15 ms of silence; ≥ 8 marks to accept. Receiver powered only during `LEARN`.

## 9. Test site (repo root, `make app` → http://localhost:8000, Chrome)

- `index.html` — test bench, tabs Wand / Light / Calibrate / Record (the last two are `calibrate.html` and `record.html` in frames, sharing the bench's Bluetooth link; leaving one sends `STREAM 0`; both pages still work on their own): wand info, settings, effects, spells → codes, the 12 IR slots (send, dump, clear, learn, chain), add a code from hex, link log. `?demo` = a pretend v2 wand.
- `calibrate.html` — axis, sensitivity, live drawing, per-spell right/wrong counts:

- Connect → `HELLO` → `STREAM 1`.
- Axis: hold still → point at a mark at the top → twist like a key → axis = main twist axis (largest eigenvector of the gyro covariance) → `SET axis`.
- Live: dot on screen (same math as §4), last `SPELL` line, rest/ready flash.
- Sensitivity slider (`SET sens`), sleep seconds, per-spell test log (counts of right/wrong per spell).

- `record.html` (test build) — records real moves for tuning: `PRACTICE 1` + `STREAM 2` (every 100 Hz sample with a sample number), you pick the move you are doing, each `SPELL` line closes a take; saves one JSON (samples, wand lines, takes). `python3 test/v2_replay.py <file.json> [--sens n] [--traces]` replays it through `spells.cpp` and prints, per move, how often the replay and the live wand named it right, plus each take's legs, path, turn, roll, thrust and start → top → end points.

## 10. Clean build and test build

- `firmware/MagicWand-v2`: the product. Only proven fixes go in.
- `firmware/MagicWand-v2-test` (`x.y.z-test`): the same plus diagnostics for bring-up: BOOT line with reset cause (power-on, reset-pin, watchdog, brownout, lockup) and how many sleep checks ran, `SET poll <ms>`, `boot` in INFO. Experiments live here.

## 11. Bring-up order

1. Blink + Serial + BLE NUS echo (protocol skeleton, INFO).
2. IMU read + `STREAM` + calibration page axis.
3. Spells on the host (test) → on the wand (`SPELL` lines, `PRACTICE 1`).
4. fx: buzzer, ring, motor.
5. IR send (logic analyzer: 38 kHz 33 %) → learn (TSMP98000) → codes, bind, cast.
6. SleepTest sketch → integrate sleep.
7. Store + factory defaults + switch.
