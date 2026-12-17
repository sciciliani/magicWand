# Wand driver board v4 — as ordered

42.0 × 17.8 mm, 2 layers, all parts on top, solid ground pour on the bottom. Wired to the XIAO MG24, not stacked. Solder pads for every wire, no connectors.

## What it does

| Block | Parts | Driven by |
|---|---|---|
| Reverse-battery protection | Q1 AO3401A (P-FET, gate to GND) | — |
| On/off button (latching, 8 s hard off) | U1 MAX16150AUT+T, C2, R1 100k + C3 100n (CLR follows OUT), R2 1k | button pads SW/SW, D9 = button events, D5 LOW = power off |
| Main switch | Q2 AO3401A, R3 1M, C4 22n (soft start), R4 47k, Q3 2N7002 | U1 OUT |
| Charging while off | U2 LM66100 ideal diode, XIAO BAT → battery | automatic |
| Bulk | C1 10µ (battery side), C6 47µ (switched side) | — |
| IR LED, 280 mA constant current (v3 circuit) | Q4 AO3400A, Q5 MMBT3904, R5 220R, R6 100k, R7 1k, R8 2.2R 1206 | D6 |
| IR receiver supply filter | R9 100R, C7 4.7µ | D7 |
| Vibration motor | Q6 AO3400A, R10 100R, R11 100k, D1 1N4148WS flyback, C8 100n | D2 |
| Speaker amp | U3 PAM8302, C9 1µ + C10 10µ, C11/C12 100n, R12/R13 150k (lower gain), R14 1k + R15 100k (off by default) | D0 audio, D4 enable |
| LED ring power switch + data | Q7 AO3401A, R16 100k, C13 22n, R17 47k, Q8 2N7002, R18 1k, R19 100k, C14 47µ 1206 + C15 100n, R20 330R | D10 power, D8 data |

46 placed parts, 24 BOM lines. JP1 (solder jumper, not populated) bypasses U2. Leave it open: bridging it ties the XIAO straight to the battery and defeats the button.

## Changes since the draft

- Added reverse-battery FET Q1.
- IR LED uses the proven v3 constant-current circuit.
- Dropped the optional charge-sense divider (5V/CHG pads): no free pin and no room.
- LM66100 status pin (ST) left unconnected on purpose (open-drain, unused).
- Motor flyback diode is the smaller 1N4148WS (SOD-323) instead of B5819W.
- VSYS traces are 0.4 mm (rated well over 1 A).

## Wire pads

- XIAO side: BAT, GND (×4), D0, D2–D10.
- End cap: OUT/G/VS (IR receiver), SW/SW (button).
- Speaker: S+/S−.
- LED ring: LV/DI.
- Battery: B+/B−.
- Motor: M+/M−.
- IR LED: L+/L−.

## Checks run on the final files

- DRC on the Gerbers themselves: every net is one connected piece; closest copper gap 0.175 mm (fab limit 0.152 mm).
- Copper at least 0.5 mm from the board edge.
- No via hole inside a pad's solder-mask opening.
- Ground pour is one piece, with all floating islands removed.
- MAX16150 CLR wiring matches the datasheet: CLR pulled up through OUT, ignored while off and for 64 ms after turn-on.

## Firmware needed for this board

- D4 HIGH only while sound plays (amp off otherwise).
- D5 LOW = power off (replaces deep sleep as "off").
- D9: count MAX16150 INT pulses (pull-up on). Five presses = factory reset. Tap/hold logic on the old D9 switch goes away.
- First battery connection: state is random, so if the board comes up on, firmware decides.

## Still to verify at order time

- Stock and part numbers for MAX16150AUT+T (C3688042, ~$6.5, low stock), LM66100DCKR (C2869734) and the 2.2 Ω 1206 (C844225).
- Equivalent passives are fine.
