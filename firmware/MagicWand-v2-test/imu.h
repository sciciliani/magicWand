// imu.h — LSM6DS3TR-C (I2C 0x6A, powered from PD5).
#pragma once
#include "spells.h"

namespace imu {
bool begin();                                  // 104 Hz, ±4 g, ±2000 dps
bool read(spells::V3& acc, spells::V3& gyro);  // g, deg/s with the learned bias removed
bool sleepMode(uint8_t threshold);             // accel only, low power 12.5 Hz, wake-up flag latched
bool pollSleep(spells::V3& acc, bool& jolt);   // latest accel (g) + jolt since last call
void off();
void regs(uint8_t& xl, uint8_t& g, uint8_t& c6, uint8_t& tap);   // test build: awake setup is 48 4C 00 00
uint8_t lastSrc();                              // WAKE_UP_SRC read by the last pollSleep (test build: why it woke)
}  // namespace imu
