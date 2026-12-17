# Wand protocol

Plain text lines ending in `\n`, UTF-8. Same protocol on:

- **Bluetooth LE**, Nordic UART Service `6e400001-b5a3-f393-e0a9-e50e24dcca9e`
  (write to RX `…0002`, subscribe to TX `…0003`). The wand advertises as `Wand-XXXX`.
- **USB serial**, 115200 baud (`make monitor`).

Names never contain spaces. The app sends `Living_room_TV` and shows underscores as spaces.
Only `A–Z a–z 0–9 - _` survive; anything else becomes `_`. Max 15 characters.

## App → wand

| Command | Meaning | Reply |
|---|---|---|
| `HELLO` / `INFO` | Full state | `INFO {json}` (below) |
| `PING` | Liveness | `PONG` |
| `STREAM 1\|2\|3\|0` | Live motion features at 25 Hz. `2` (0.7.6) adds the raw sensor for the grip lab. `3` (0.7.7): raw sensor only, 50 Hz, for the pointer (`pointer.html`) | `OK STREAM n`, then `F …` lines (and `R …` with 2; only `R …` with 3) |
| `PRACTICE 1\|0` | Training: moves are still reported (`SEG`, `MATCH`) but no spell fires: no buzz, no IR. Turns off on disconnect | `OK PRACTICE n` |
| `REC <g> [name]` | Record one training sample into gesture slot g (0–7). The wand ticks twice and buzzes "go", then waits up to 5 s for a move | `REC g armed`, then `REC g ok <count> <threshold> near <g2> <dist> <thr2>` or `REC g timeout`. `near`: the closest OTHER trained spell to this sample (−1 = none), its DTW distance and its threshold; dist < thr2 means the two spells may be confused |
| `GNAME <g> <name>` | Rename gesture | `OK GNAME g` |
| `GCLR <g>` | Forget gesture samples | `OK GCLR g` |
| `GUNDO <g>` | Forget the newest sample of g (the app judged that attempt a wrong move) | `OK GUNDO g <count>` |
| `GTHR <g> <0.1–2>` | Set one spell's acceptance distance (higher = recognised more easily). Recomputed by the next `REC` or `SET thr` | `OK GTHR g v` |
| `DUMPG <g>` | Read a spell back as hex (name, count, threshold and its samples: the firmware's GestureSlot, 24 + 128 × count bytes) | `GDATA g <hex>` |
| `GLOAD <g> <hex>` | Restore a spell from `DUMPG` (app backups) | `OK GLOAD g <count>` / `ERR GLOAD …` |
| `LEARN <c> [name]` | Capture a button from a remote into IR slot c (0–11). Countdown first (a buzz tick per second, long buzz on go), then a 10 s window. The capture is decoded (see below) | `LEARN c count 3`, `count 2`, `count 1`, `LEARN c go`, `LEARN c waiting`, then `LEARN c ok <bits> <hex> <repeats> <kHz>` (e.g. `LEARN 0 ok 24 F2A0D5 3 56`) / `timeout` / `unsupported`. After `ok` and `unsupported` (0.7.3): `IRRAW <n> durations, <kHz> kHz: <first 24 durations µs>`: what the receiver saw. kHz is measured with a carrier-out receiver (`IR_RECV_CARRIER 1`), 0 otherwise |
| `CODE <c> <khz> <name\|-> <d1,d2,…>` | Upload a raw code: µs durations, mark first. Decoded on arrival | `OK CODE c <durations>` + `IRCODE …`, or `ERR CODE can't decode` |
| `HEX <c> <nec\|samsung\|coolix\|sony\|rca> <name> <hex> [repeats]` | Store a code from its hex value (as IrDump prints it) and a protocol's timings | `OK CODE c <durations>` + `IRCODE …` |
| `KHZ <c> <khz>` | Change a stored code's carrier (20–60 kHz), e.g. a learned RCA code for a 38 kHz TV | `OK KHZ c khz` + `IRCODE …` |
| `IRMODE [hw\|sw]` | Carrier source (0.5.0): `hw` = hardware timer (default when the boot check found one), `sw` = bit-banged like 0.4.x. Not saved: a reboot goes back to `hw`. For A/B range tests | `OK IRMODE hw HW TIMER1 …` / `ERR IRMODE …` |
| `IRTEST <khz> [ms]` | Continuous carrier on the IR LED for `ms` (default 3000, max 5000): meter across R3 (≈ 0.33 × 0.62 V), logic analyzer, phone camera | `OK IRTEST khz ms <carrier>` |
| `DUMPC <c>` | Read a code back (backup) | `CODE c khz name d1,d2,…` + `IRCODE …` |
| `IRDUMP [c]` | Print the last learned code (or slot c) to the USB Serial Monitor only: hex, repeats, carrier. Also printed after every LEARN when `IR_DEBUG` is 1 | `IRDUMP 0xF2A0D5 x3 56kHz` |
| `CNAME <c> <name>` | Rename code | `OK CNAME c` |
| `CCLR <c>` | Delete code (and unbind it) | `OK CCLR c` |
| `SEND <c>` | Fire a code now (and the codes chained after it) | `OK SEND c` |
| `CHAIN <c> <next\|->` | 0.7.5: send code `next` right after code `c` (60 ms apart), on a cast and on `SEND`. Chains follow on (a → b → c), each slot at most once. The **master code** (works with most TVs) is one TV-power code per brand, chained. `CODE`/`HEX`/`LEARN` into `c` clear its link; `CCLR` of a slot also unlinks whatever pointed to it. `DUMPC` prints a `CHAIN c n` line after the code | `OK CHAIN c n` (n = −1: unlinked) |
| `TRY <khz> <d1,d2,…>` | Send a raw code once without storing it (the app's Remotes tab uses it to test library codes) | `OK TRY` / `ERR TRY can't decode` |
| `BIND <g> <c\|->` | Gesture g sends code c (`-` = nothing) | `OK BIND g c` |
| `CAL` | Calibrate wand axis: hold the tip straight up, still, for 1 s | `CAL ok x y z` / `CAL fail` |
| `SET axis <x> <y> <z>` | 0.7.6: the wand's long axis (handle → tip) in sensor axes, normalised and saved (the grip lab measures it). Same as `CAL` without holding the tip up | `OK SET axis x y z` / `ERR SET axis …` |
| `SET thr <0.1–2>` | Global recognition threshold (lower = stricter) | `OK SET …` |
| `SET sleep <5–3600>` | Seconds without motion before deep sleep | `OK SET …` |
| `SET wake <1–63>` | Wake-on-motion threshold (×31 mg) | `OK SET …` |
| `SET haptics 0\|1` | Vibration feedback | `OK SET …` |
| `SET name <name\|->` | Rename the wand (max 11 chars, `-` = factory name). The wand restarts and comes back as `Wand-<name>` | `OK SET name Wand-<name> (restarting)`, then the link drops |
| `BUZZ <ms>` | Test the motor | `OK BUZZ` |
| `SOUND` | Buzzer state (0.6.3) | `SOUND {"hw":1,"on":1,"vol":100,"pitch":0,"cast":"cast","events":121,"info":"TIMER4 on D0, …"}` |
| `SOUND <cast\|lightning\|glow\|error\|learned\|wake\|lowbat>` | Play a sound now, even when muted (sound lab) | `OK SOUND name` |
| `SOUND on\|off` | Mute / unmute the wand's own event sounds. Saved | `OK SOUND on` |
| `SOUND vol <0–100>` | Volume. Scales the wave's loudness, not the length; 0 = silent. Saved | `OK SOUND vol n` |
| `SOUND pitch <−12…12>` | Moves every sound up or down by semitones (to sit on the buzzer's loud range). Saved | `OK SOUND pitch n` |
| `SOUND castsound <cast\|lightning\|glow\|random>` | What a spell cast plays. Saved | `OK SOUND castsound x` |
| `SOUND events <mask>` | Which events make a sound: bit 0 cast, 3 error, 4 learned, 5 wake, 6 low battery (121 = all). Saved | `OK SOUND events n` |
| `SOUND tone <hz> [ms] [duty 1–50]` | One tone, 100–12000 Hz, up to 5 s (default 500 ms, duty 50 = loudest). Volume and pitch apply | `OK SOUND tone hz` |
| `SOUND sweep <fromHz> <toHz> [ms]` | Glide from one pitch to another (default 2 s): find where the buzzer is loudest | `OK SOUND sweep from` |
| `SOUND stop` | Silence | `OK SOUND stop` |
| `LIGHT` | Light ring state (0.7.0) | `LIGHT {"hw":1,"on":1,"bright":60,"events":121,"leds":8,"chip":"grb","maxlit":3,"info":"8 LEDs grb, max 3 lit, power D10, data D8"}` |
| `LIGHT <cast\|lightning\|glow\|error\|learned\|wake\|lowbat\|walk>` | Show a blink now, even when off. `walk` lights each LED in turn (wiring check) | `OK LIGHT name` |
| `LIGHT on\|off` | Event blinks on/off. Saved | `OK LIGHT on` |
| `LIGHT bright <0–100>` | Brightness, as a share of the firmware's cap (`LIGHT_MAX_LEVEL`). Saved | `OK LIGHT bright n` |
| `LIGHT events <mask>` | Which events blink: same bits as `SOUND events` (121 = all). A cast shows the same choice as its sound. Saved | `OK LIGHT events n` |
| `LIGHT leds <1–16>` | *Prototype, may be removed.* How many LEDs are on the strip/ring (0.7.2; default `LIGHT_LEDS`). Saved | `OK LIGHT leds n` |
| `LIGHT chip grb\|grbw\|grb16` | *Prototype, may be removed.* Bytes per LED on the wire (0.7.2): `grb` WS2812B (3), `grbw` RGBW parts (4), `grb16` 16-bit-per-colour parts such as WS2816 (6). Saved | `OK LIGHT chip name` |
| `LIGHT px <0–leds-1> <rrggbb> [ms]` | Light one LED in one colour (default 1500 ms, max 5000) | `OK LIGHT px i` |
| `LIGHT stop` | Off now | `OK LIGHT stop` |
| `BAT` | Battery | `BAT <pct> <volts> <charging>` |
| `SLEEP` | Deep sleep now | `SLEEP requested` |
| `RESET yes` | Factory reset (erase flash) | `OK RESET` |
| `EXPORT` | Print all spells, IR codes and bindings as a ready-to-paste `firmware/MagicWand/default_spells.h` (loaded on first boot and factory reset) | lines between `BEGIN`/`END` markers |

## Wand → app (unsolicited)

| Line | Meaning |
|---|---|
| `BOOT <name> <fw> wake=<0\|1>` | Just booted (`wake=1`: woke from deep sleep) |
| `F <right> <up> <twist> <thrust> <energy>` | Features ×100 (grip-independent), only while `STREAM 1` |
| `R <ax> <ay> <az> <gx> <gy> <gz>` | 0.7.6, only while `STREAM 2`: raw sensor averaged over the 4 samples since the last line, sensor axes; acceleration in mg, rotation in 0.1 deg/s. Sent right after its `F` line |
| `SEG <n>` | A motion segment of n samples was detected |
| `MATCH <g> <dist> <second> <accepted>` | Classifier result (g = −1 if nothing trained) |
| `CAST <g> <c> <fired>` | A spell was recognized; `fired` = 0 while charging or if unbound |
| `BAT <pct> <volts> <charging>` | Every 30 s while connected |
| `SLEEP <why>` | About to enter deep sleep (BLE drops) |
| `IRCODE <c> <name> <bits> bits x<repeats> <hex> (timings)` | Human-readable summary of a stored code |
| `ERR <text>` | Something went wrong |

## INFO json

```json
{"name":"Wand-A1B2","fw":"0.5.0-mg24","bat":76,"volts":3.92,"chg":0,"axis":[1,0,0],"thr":0.45,"sleep":30,"wake":3,
 "haptics":1,"motor":1,"irrx":1,"buzzer":1,"light":1,"store":"nvm3","uid":"9A3F00112233A1B2",
 "g":[{"n":"Aperio","c":3,"t":0.52,"b":0}, … 8 entries],
 "c":[{"n":"Samsung_Power","k":38,"l":67,"x":-1}, … 12 entries]}
```

`uid` the chip's unique ID (16 hex digits; the factory name `Wand-XXXX` is its last 4): the app keys profiles and backups by it, so they survive renames and factory resets.
`c[].x` (0.7.5) the code chained after this one (−1 = none). `g[].c` sample count, `g[].t` acceptance threshold, `g[].b` bound code (−1 none);
`c[].k` carrier kHz (0 = empty slot), `c[].l` number of durations.


## Firmware update over Bluetooth (0.6.0+)

The XIAO MG24 ships with the Silicon Labs Gecko bootloader (`storage-internal-single-512k`).
The wand receives a `.gbl` file into the bootloader's storage slot, checks it, and the bootloader
installs it on restart. The running firmware is untouched until the very end, so a dropped link or a
bad file leaves the wand on its current version. INFO has `"ota":1` when the firmware supports this.

| App sends | Wand answers |
|---|---|
| `OTA` | `OTA INFO ok - slot=0x… len=… app=0x… nvm=0x… btl=0x… cap=0x… chunk=N` or `OTA INFO no <reason>` |
| `OTA BEGIN <size> <crc32 hex>` | `OTA READY <chunk>` or `OTA ERR <reason>` |
| file bytes, `chunk` at a time, on characteristic `6E400004-B5A3-F393-E0A9-E50E24DCCA9E` (write without response) | `OTA ACK <bytes received>` every 2 KB and at the end |
| `OTA END` | CRC of the transfer, CRC read back from flash, bootloader image check, then `OTA OK …` and a restart into the new firmware; or `OTA ERR <reason>` |
| `OTA ABORT` | `OTA ABORTED` |

Reasons the wand refuses: `no-bootloader`, `bootloader-init`, `no-slot`, `needs-signed`, `needs-encrypted`,
`slot-overlaps-app` (the running firmware reaches into the slot), `slot-overlaps-data` (the slot would erase NVM3:
spells, codes, settings), `too-big`. The app keeps at most 6 KB beyond the last ACK in flight (the wand buffers 12 KB).
While an update runs the wand doesn't sample motion and doesn't sleep; 15 s without data aborts it.

Making the file: `make ota` compiles, then `tools/make_gbl.py` makes `app/fw/wand-<version>.gbl` (with Simplicity
Commander, installed with the Silicon Labs core, or with its own GBL writer) and `app/fw/latest.json`, which the app
reads to offer the update in Settings > Firmware.

## How IR codes are stored

Codes are stored **decoded**, not as raw pulses: header mark/space, bit mark, "1"/"0" timing,
the data bits as hex (in the order they're sent) and how many times the frame repeats, with the
gap between repeats. Example, a Midea/Coolix AC at 20°C:

```
IRCODE 0 AC_20 48 bits x2 B24D1FE048B7  (hdr 4692/4692 bit 552 one 1656 zero 552 gap 5244 pulse-distance 38kHz)
```

Learning keeps the first frame with at least 8 bits plus its identical repeats (up to 4). A
different frame after that (an NEC "repeat" burst, or the next part of a multi-part AC code) ends
the code. Pulse-distance (NEC, Samsung, LG, Coolix, most ACs) and pulse-width (Sony) are supported.


## Spells as drawings (0.8.0, `RECOGNIZER_TRACE 1`)

The wand recognises spells itself, as drawings (see `firmware/MagicWand/trace.h`). It sends:

| Line | When |
|---|---|
| `READY` | The wand moved and was then held still for 0.6 s: that pose is the new centre; the ring blinks once. |
| `SPELL <name> <legs> path=<deg> turn=<deg> roll=<deg> thrust=<g> ms=<ms>` | A move ended. Names: `Circle-ccw`, `Circle-cw`, `ZigZag`, `Up-down`, `Down-up`, `Up`, `Down`, `Left`, `Right`, `Left-right`, `Right-left`, `Twist`, `Thrust`, `Pull`, `?`. |
| `MATCH <g> <dist> <second> <ok>` | Right after `SPELL`, as with the template engine: `g` = the spell slot whose name fits (Circle, ZigZag, Stroke = down-up, TipUp = up-down, SwishLeft/Right, KeyTurn = twist, Poke = thrust, CircleBack = clockwise circle if taught), `-1 9.999 9.999 0` if none. |

`CAST` follows when the spell fires (not in `PRACTICE 1`). `REC` still records templates for the old engine (`RECOGNIZER_TRACE 0`).
