// config.h — every knob for the wand in one place.
//
// Board:  Seeed Studio XIAO MG24 Sense (Silicon Labs EFR32MG24)
// Core:   "Silicon Labs" boards package
//         URL: https://siliconlabs.github.io/arduino/package_arduinosilabs_index.json
// IDE:    Tools > Board > Silicon Labs > Seeed Studio XIAO MG24 (Sense)
//         Tools > Protocol stack > BLE (Arduino)     <-- required (ArduinoBLE API)
#pragma once

#define FW_VERSION "0.8.0-mg24"
#define BLE_NAME_PREFIX "Wand"  // advertised as "Wand-XXXX"

// ------------------------------------------------------------------ pins
// Everything is wired straight to the XIAO (no transistors):
//
//   IR LED       through a 2N2222A (flat face toward you: E B C):
//                D6 -> 200R -> base; base -> 2k -> GND (keeps it off when idle)
//                3V3 -> 10R (or 2x 22R in parallel) -> LED long leg
//                LED short leg -> collector; emitter -> GND   (~150 mA pulses)
//   Vibration    D2 -> motor; other wire -> GND
//   IR receiver  OUT -> D3, VCC -> D7, GND -> GND   (VS1838B/TSOP, or TSMP98000/TSMP96000: see IR_RECV_CARRIER)
//   Button       D9 -> microswitch -> GND
//   Buzzer       D0 -> buzzer driver (see PIN_BUZZER)
//   Light ring   D10 -> ring 5V (the pin powers it), D8 -> ring DIN, GND (see HAS_LIGHT)
//   Free         D4, D5
//   D1           must stay FREE (see below)
//
// !! D1 (PC01): if it reads LOW at reset the MG24 bootloader waits for an
// !! upload instead of running the sketch. An LED on D1 pulls it LOW: the
// !! wand showed a solid yellow LED and never started. Keep D1 empty.
// IR LED driver input (one pin; the driver board's transistor carries the
// LED current, not the pin). Must be a port-C pin, D0 or D2..D7, never D1.
#define PIN_IR_LED D6  // PC6 (Serial1 TX, unused; USB Serial is on other pins)
#define PIN_MOTOR D2
#define PIN_IR_RECV D3
// Receiver VCC on D7: the firmware powers it only while learning a code
// (clean supply, no motor at the same time, ~0 mA while the wand sleeps).
// If VCC is on 3V3 instead, this still works (D7 just isn't used).
#define PIN_IR_RECV_PWR D7
#define PIN_DOCK_SENSE D8   // unused (HAS_DOCK_SENSE 0)

#define HAS_IR_RECEIVER 1
// Which kind of receiver is on PIN_IR_RECV:
//   0 = demodulating (VS1838B, TSOP382xx): the output goes LOW for each burst, one 38 kHz family only.
//   1 = carrier-out "code learning" receiver (Vishay TSMP98000, TSMP96000): one short pulse per carrier
//       cycle, any carrier 20-60 kHz. The firmware joins the pulses back into bursts and measures the
//       real carrier, so codes learned this way are sent at the remote's own frequency (56 kHz boxes too).
//       With a demodulating receiver's code this setting turns everything into "noise", and vice versa.
#define IR_RECV_CARRIER 1
#define IR_CARRIER_JOIN_US 120  // carrier pulses closer than this belong to the same burst (> 1 period at 20 kHz)
#define HAS_MOTOR 1
// Optional microswitch between PIN_BUTTON and GND:
//   short press (< BUTTON_FACTORY_MS)  -> restart the wand (also wakes it up)
//   hold BUTTON_FACTORY_MS             -> factory reset (restores default_spells.h)
// Button legs: C (common) -> GND, NO (normally open) -> PIN_BUTTON.
#define PIN_BUTTON D9
#define HAS_BUTTON 1
#define BUTTON_FACTORY_MS 5000
#define HAS_DOCK_SENSE 0

// Passive buzzer (sounds: cast, lightning, glow, error, learned, wake, low battery).
// D0 -> driver input (transistor/MOSFET for a magnetic buzzer; a piezo can go direct).
// Must be a port-C pin, D0 or D2..D7, never D1, and not PIN_IR_LED.
#define HAS_BUZZER 1
#define PIN_BUZZER D0   // the MG24 can't see USB/5V by itself; see README

// WS2812B ring (8 LEDs) for short blinks. Powered FROM A PIN, so the limits
// below keep the current small: the 8 LEDs alone draw ~5-8 mA just being
// powered; lit LEDs add LIGHT_BUDGET/255 x ~12 mA at most.
#define HAS_LIGHT 1
// Either way round works: swap these two to match the wires (data: D4, D5, D8 or D10).
#define PIN_LIGHT_PWR D10   // PA5 -> ring 5V/VCC: on only during a blink
#define PIN_LIGHT_DATA D8   // PA3 -> ring DIN (330 R in series if you have one)
#define LIGHT_LEDS 8
#define LIGHT_MAX_LIT 3     // never more than this many lit at once (1-3)
#define LIGHT_MAX_LEVEL 40  // brightest any colour channel gets (of 255), at 100 % brightness
#define LIGHT_BUDGET 90     // sum of all channels of a frame (of 255 each) after the cap

// On-board (XIAO MG24 Sense)
#define PIN_IMU_PWR PD5    // IMU is powered from this GPIO (Seeed wiki)
#define PIN_VBAT PD4       // battery / 2 (Seeed wiki: v = raw * 2 * 3.3 / 4095)
#define PIN_VBAT_EN PD3    // VERIFY on the schematic; harmless if unused
#define PIN_USER_LED PA7   // yellow, active LOW
#define HAS_STATUS_LED 1   // yellow LED shows wand state (see status.h)
#define LOW_BATTERY_PCT 15 // below this: 3 quick blinks every 4 s

// ------------------------------------------------------------------ IMU
#define IMU_I2C_ADDR 0x6A
#define SAMPLE_HZ 100
#define WAND_AXIS_X 1.0f   // IMU axis pointing handle -> tip (app: Calibrate)
#define WAND_AXIS_Y 0.0f
#define WAND_AXIS_Z 0.0f

// ------------------------------------------------------------------ power
// Deep sleep = EM4 (~2 uA). Waking from EM4 is a full reboot.
#define IDLE_SLEEP_MS 30000UL
// While the app is connected the wand stays awake as long as it is used
// (moved, or sent a command). Left alone with the app open (a tab left on the
// desk, or the app reconnecting by itself after a bump woke the wand) it still
// sleeps after this long. Before 0.5.1 it never slept while connected.
#define CONNECTED_IDLE_MS 180000UL
// Bluetooth range (0.7.8): max TX power in 0.1 dBm (100 = +10 dBm; the stack clamps it to the
// board's limit) and the supervision timeout asked of the computer: how long the link may go
// without hearing it (a body between wand and computer) before it counts as lost.
#define BLE_TX_POWER_DBM10 100
#define BLE_SUPERVISION_MS 4000
#define BLE_ASK_PARAMS 0   // 1 = ask for BLE_SUPERVISION_MS. Asking at connect broke HELLO on the Mac (0.7.8 test)
#define STILL_ENERGY 25.0f
// How spells are recognised:
//   1 (0.8.0) = drawings (trace.h): hold still -> "ready" blink -> draw; the drawing is named
//       (circle, zigzag, up-down, down-up, twist, thrust...) and fires the spell with that name.
//       No training needed; works in any grip, pointing anywhere.
//   0 = the template engine (gesture.h, DTW): spells are taught with REC.
#define RECOGNIZER_TRACE 1

// How the wand notices it was picked up:
//   WAKE_EM2     (default, 0.7.9): light sleep (EM2) that never reboots. The IMU stays on in its
//                own low-power mode (accel only, 12.5 Hz, ~10 uA) watching for a jolt; the chip
//                wakes every WAKE_EM2_POLL_MS for ~1 ms, reads it (jolt or tilt change) and goes
//                back. Every pin keeps its level the whole time: no buzzer clicks.
//                Estimated ~20-40 uA asleep (vs ~1.5 mA for WAKE_POLL); wakes within ~0.25 s.
//                Picked up = one restart into the normal awake firmware.
//   WAKE_POLL    (before 0.7.9): sleep 1 s (3 s after 10 min) in EM4, each check is a full
//                chip start (~0.25 s awake, pins let go = buzzer click).
//                Measured (0.6.1 STATS): ~1.5 mA average at 1 s, ~0.5 mA at 3 s.
//   WAKE_IMU_INT (~2-5 uA): IMU wake-up interrupt on PIN_IMU_INT. NOT POSSIBLE on the XIAO MG24
//                Sense as built: the IMU's INT1/INT2 aren't connected to the chip (Seeed schematic).
#define WAKE_POLL 0
#define WAKE_IMU_INT 1
#define WAKE_EM2 2
#define WAKE_MODE WAKE_EM2
#define WAKE_EM2_POLL_MS 250      // WAKE_EM2: how often the chip looks at the IMU
#define WAKE_EM2_SLOW_MS 500      // WAKE_EM2: after WAKE_SLOW_AFTER_S asleep
#define WAKE_POLL_MS 1000
#define WAKE_POLL_SLOW_MS 3000   // after WAKE_SLOW_AFTER_S asleep, check only this often
#define WAKE_SLOW_AFTER_S 600     // 10 min
// Hold motor / IR receiver power / mic / IMU power / battery divider OFF and the flash
// chip deselected while asleep (0 = let them float, as before 0.6.1)
#define SLEEP_HOLD_PINS 1
#define WAKE_TILT_DEG 12.0f      // change of pointing angle that counts as "picked up" at wake sensitivity 3 (scales with SET wake); rolling is ignored
#define WAKE_SHAKE_G 0.12f       // or this much acceleration while checking
// A movement must still be there on a second check this much later (a desk
// bump is over by then; a hand picking the wand up is not). Adds ~0.3 s to waking.
#define WAKE_CONFIRM_MS 0       // 0 = off: wake on the first check that sees a move (300 = second check, ignores desk bumps)
// Low battery: below LOW_BAT_SLEEP_V when going to sleep, the wand stops its
// 1 s movement checks and only looks at the battery every LOW_BAT_POLL_MS
// (the button still wakes it). Normal again above LOW_BAT_RESUME_V (charged).
#define LOW_BAT_SLEEP_V 3.30f
#define LOW_BAT_RESUME_V 3.60f
#define LOW_BAT_POLL_MS 30000
// #define PIN_IMU_INT PA5       // only for WAKE_IMU_INT, VERIFY first
#define WAKE_THRESHOLD 3         // IMU wake-up threshold (x31 mg), WAKE_IMU_INT only (WAKE_EM2 uses the SET wake setting)
#define CAST_WHILE_CHARGING 0    // only meaningful with HAS_DOCK_SENSE

// ------------------------------------------------------------------ IR
#define IR_CARRIER_KHZ 38
// Carrier for RCA-format codes (4+4 ms header, 24 bits). The RCA standard says
// 56 kHz, but many RCA-branded TVs use a common 38 kHz receiver: Santiago's TV
// only reacted from 1-2 m at 56 kHz and works across the room at 38 (carrier
// sweep, Oct 2026). Used by the "rca" preset of HEX and by LEARN's guess.
// A single code can still be changed with KHZ <c> <khz>.
#define IR_RCA_KHZ 38
#define IR_DUTY_PERCENT 33   // LED on-time per carrier cycle (33% = gentler on a resistor-less LED)
#define IR_CAPTURE_EDGES 1000  // learning buffer; a held button's extra repeats are ignored
#define IR_RAW_MAX 600         // longest raw list accepted by the CODE command
#define IR_MAX_CODES 12
// Each send acts like a remote button held ~this long (ms): NEC adds repeat
// bursts, Samsung resends the frame, every 108 ms (220 = frame + 2 more).
// 0 = send only the frames as captured (old behaviour).
#define IR_HOLD_MS 330
#define IR_LEARN_TIMEOUT_MS 10000
#define IR_END_GAP_US 200000   // capture ends after this much silence (as IrDump)
#define IR_MARK_EXCESS_US 50
// Send each IR frame with interrupts off, so nothing (Bluetooth) can stretch
// a pulse. Set 0 if the Bluetooth link drops while sending (less exact codes).
#define IR_SEND_IRQ_OFF 1
// 0.5.0: the carrier comes from a hardware TIMER (exact frequency and duty,
// immune to interrupts). 0 = always the bit-banged carrier of 0.4.x.
// At run time: IRMODE hw|sw.
#define IR_HW_CARRIER 1
// After every LEARN, print the code to the Serial Monitor the way IrDump does:
// "IRDUMP 0xB24D7B84E01F x2 38kHz". IRDUMP [slot] prints it again.
#define IR_DEBUG 1

// ------------------------------------------------------------------ BLE
#define BLE_NOTIFY_CHUNK 20      // bytes per notification (safe for MTU 23)
// Print to / read from the USB Serial Monitor (1) or stay quiet (0).
// The UART itself is ALWAYS started at boot (see setup() in MagicWand.ino):
// the app's Bluetooth link only worked when it was.
#define USE_SERIAL 1
// Log Bluetooth events and every line the app sends to the Serial Monitor.
#define BLE_DEBUG 1
// Boot trace: blink + print each setup() step (adds ~2 s to each full boot).
#define BOOT_TRACE 0

// ------------------------------------------------------------------ storage
// NVM3 (the MG24's flash key-value store) is the default. If it doesn't
// compile with your core version, set 0 to use the EEPROM library instead
// (smaller, check the capacity the app shows under Settings > Device).
#define STORAGE_NVM3 0

// ------------------------------------------------------------------ gestures
#define GLOBAL_THRESHOLD 0.45f
#define COOLDOWN_MS 700
#define CHAIN_GAP_MS 60   // pause between chained codes (CHAIN, the master code): TVs need a gap between frames
