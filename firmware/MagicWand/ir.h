// ir.h — infrared codes: learn from a remote, store compactly, send.
//
// A code is stored DECODED, not as raw pulses: the bit timings of its
// protocol plus the data bits (as hex, in the order they are sent) and how
// many times the frame is repeated. Example, a Midea/Coolix AC:
//   header 4692/4692 us, bit mark 552, "1" space 1656, "0" space 552,
//   48 bits B24D1FE048B7, sent 2x with a 5244 us gap.
// This covers NEC/LG, Samsung, Coolix/Midea and most single-frame ACs
// (pulse-distance) and Sony (pulse-width). Codes whose frames all differ
// (e.g. some 3-part Daikin frames) aren't supported: only the first frame
// and its identical repeats are kept.
#pragma once
#include <stddef.h>
#include <stdint.h>

#include "config.h"

constexpr int IR_MAX_BYTES = 32;   // up to 256 bits per frame
constexpr int IR_MAX_REPEATS = 4;

struct IrCode {
  char name[16];
  uint16_t khz;        // carrier, 0 = empty slot
  uint16_t hdrMark;    // 0 = no header
  uint16_t hdrSpace;
  uint16_t bitMark;    // pulse-distance: mark of every bit; pulse-width: space of every bit
  uint16_t one;        // pulse-distance: space of a "1"; pulse-width: mark of a "1"
  uint16_t zero;       // same for "0"
  uint16_t gap;        // space between repeated frames
  uint8_t pw;          // 0 = pulse-distance (NEC, Coolix...), 1 = pulse-width (Sony)
  uint8_t nbits;       // data bits per frame (1..255)
  uint8_t repeats;     // frames sent per press (1..IR_MAX_REPEATS)
  uint8_t next;        // 0.7.5: chained code sent right after this one = slot + 1 (0 = none); was padding (0)
  uint8_t data[IR_MAX_BYTES];  // bits MSB-first, in the order they are sent
};

namespace ir {

void begin();
void ledOff();                   // all IR LED pins low
// IR LED pins as strong push-pull outputs, LOW. Works before begin() too:
// it's the first line of setup(), so the LED driver's input never floats,
// not even while the sleep poller decides to go straight back to sleep.
void forceOff();
int timerIndex();               // TIMERn used for the IR carrier, -1 = none (the buzzer avoids it)
uint32_t pinMask();              // port C bits of the IR LED pins (power.cpp keeps them LOW in EM4)
void send(const IrCode& code);   // blocking; the frame x repeats, as the remote sent it
const char* timingInfo();        // IR timing method (for the BOOT line)
// Carrier source: a hardware TIMER (default when one can reach the LED pin)
// or the bit-banged software loop. setHwCarrier(false) = IRMODE sw, for A/B
// tests; returns whether the hardware carrier is now in use.
bool setHwCarrier(bool on);
bool hwCarrier();
const char* carrierInfo();       // e.g. "HW TIMER1 39000000 Hz clock, 1026 ticks/cycle"
void carrierTest(uint16_t khz, uint32_t ms);  // continuous carrier (IRTEST), max 5 s

// Raw pulses (µs: mark, space, mark, ...) <-> decoded code.
bool decode(const uint16_t* d, int n, uint16_t khz, IrCode& out);  // keeps out.name
int rawLength(const IrCode& c);                                    // number of durations
int toRaw(const IrCode& c, uint16_t* out, int max);                // returns count
void hex(const IrCode& c, char* out, size_t cap);                  // "B24D1FE048B7"
bool fromHex(const char* hex, IrCode& c);                          // sets data + nbits
// Protocol presets for the HEX command: nec, samsung, coolix, sony, rca
bool setProtocol(const char* name, IrCode& c);

// Learning (non-blocking), the IrDump way: receiverOn() early so it settles,
// startLearn() listens, pollLearn() from loop() returns kDone once the remote
// has been silent for IR_END_GAP_US.
enum LearnState { kIdle, kWaiting, kCapturing, kDone, kTimeout, kUnsupported };
void receiverOn();
void startLearn();
LearnState pollLearn(IrCode& out);  // fills `out` (keeps its name) when kDone
void stopLearn();                   // also powers the receiver down
uint16_t measuredKhz();             // carrier of the last capture (carrier-out receiver), 0 = unknown
const char* receiverInfo();         // which receiver kind the firmware expects (BOOT line)
const char* lastCaptureInfo();      // the last capture's first durations (LEARN diagnostics)


}  // namespace ir
