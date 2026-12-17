// power.h — battery and sleep (docs/MagicWand-v2.md §6).
#pragma once
#include <stdint.h>

namespace power {

// test build: why the firmware restarted itself, shown on the next BOOT line
enum { kRestartNone, kRestartTap, kRestartHold, kRestartCmd, kRestartName };
void restart(uint8_t why);
const char* wakeReason();       // "reset", "moved", "button" (call once, early in setup)
float volts();                  // battery voltage (divider on only while reading)
int percent(float v);
// Waking from sleep is a chip restart, but the IMU and the SPI flash keep the state sleep left them in
// (low-power IMU with latched interrupts, flash in deep power-down). Call first thing in setup().
void wakeChips();
void setupReached();
void early(uint8_t step);       // test build: start-up step reached (1..5), kept in backup RAM            // test build: first line of setup() (start-up breadcrumb)
// test build: how far setup() got, kept in backup RAM; a start that froze shows on the next BOOT line
enum { kStageStart = 1, kStageStore, kStageFx, kStageImu, kStageBle, kStageDone };
void stage(uint8_t s);
const char* lastStuck();        // "" or " (last start froze at imu)"; call once, before the first stage()
// Battery guard. A nearly flat battery browns out as soon as the radio and the motor start; the chip restarts and
// tries again (the clicking), until the cell's protection cuts it and the wand looks dead. Call before anything
// draws current: true = don't start, sleep with the switch as the only way out (the user's tap always gets one try).
bool tooWeakToStart(float* volts = nullptr);
void startedOk();               // the wand has run a while: clear the brownout count
// Switch or accelerometer wakes it, always. lowBat: checks every 2 s and only a shake wakes it (no tilt), so a
// nearly flat wand being carried doesn't restart every second. Returns only by restarting the chip.
[[noreturn]] void sleep(const float axis[3], int sens, int pollMs, bool lowBat = false);
}  // namespace power
