// fx.h — buzzer, LED ring and motor. Non-blocking: play() starts, update() runs it.
#pragma once
#include <stdint.h>

namespace fx {
enum Fx : uint8_t { kWake, kReady, kCast, kError, kLearned, kLowBat, kBuzz, kSleep, kNum };
void begin(int irTimer);           // the buzzer avoids the IR carrier's timer
void set(uint8_t volume, uint8_t light, bool motor);
void play(Fx f, bool motor = true);   // motor=false: same effect, no tick
void tick();                         // one short motor tick on its own (same guards; skipped while a tone plays)
bool busy();
void update();                     // every loop
void setBattery(float volts);   // the motor stays still below 3.5 V
void off();                        // everything off now (before sleep / IR send)
int fromName(const char* s);       // -1 if unknown
void pixel(int i, uint32_t rgb, uint16_t ms);   // test build: light LED i alone for ms
// test build: what the ring expects. 0 = grb (WS2812B, 3 bytes/LED), 1 = grbw (SK6812 RGBW, 4), 2 = grb16 (WS2816, 6)
void setRing(uint8_t chip, uint8_t leds);
uint8_t ringChip();
uint8_t ringLeds();
const char* chipName(uint8_t c);
int chipFromName(const char* s);
// The LED facing up (towards the eyes of whoever holds the wand): effects light that one.
void setAxis(float x, float y, float z);       // the wand's axis (settings)
void setGravity(float x, float y, float z);    // every sample (g), smoothed inside
void setRingCal(const float* led0, int8_t dir, bool ok);
int calibrateUp(int k, float* led0, int8_t& dir);   // RINGCAL k: LED k faces up now (0 first). 0 = ok
int upLed();                                   // -1 = unknown (not calibrated / wand upright)
void followUp(uint32_t rgb, uint16_t ms);      // test: light whichever LED faces up, for ms
}  // namespace fx
