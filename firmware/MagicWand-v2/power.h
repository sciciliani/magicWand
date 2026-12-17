// power.h — battery and sleep (docs/MagicWand-v2.md §6).
#pragma once

namespace power {
const char* wakeReason();       // "reset", "moved", "button" (call once, early in setup)
float volts();                  // battery voltage (divider on only while reading)
int percent(float v);
[[noreturn]] void sleep(const float axis[3], int sens);   // returns only by restarting the chip
}  // namespace power
