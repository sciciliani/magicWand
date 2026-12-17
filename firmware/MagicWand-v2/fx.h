// fx.h — buzzer, LED ring and motor. Non-blocking: play() starts, update() runs it.
#pragma once
#include <stdint.h>

namespace fx {
enum Fx : uint8_t { kWake, kReady, kCast, kError, kLearned, kLowBat, kBuzz, kSleep, kNum };
void begin(int irTimer);           // the buzzer avoids the IR carrier's timer
void set(uint8_t volume, uint8_t light, bool motor);
void play(Fx f);
bool busy();
void update();                     // every loop
void off();                        // everything off now (before sleep / IR send)
int fromName(const char* s);       // -1 if unknown
}  // namespace fx
