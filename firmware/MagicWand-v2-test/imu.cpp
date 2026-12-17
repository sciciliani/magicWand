// imu.cpp — see imu.h.
#include "imu.h"

#include <Arduino.h>
#include <LSM6DS3.h>   // "Seeed Arduino LSM6DS3"
#include <Wire.h>
#include <math.h>

#include "config.h"

namespace imu {

enum : uint8_t { WAKE_UP_SRC = 0x1B, CTRL1_XL = 0x10, CTRL2_G = 0x11, CTRL3_C = 0x12, CTRL6_C = 0x15,
                 OUTX_L_G = 0x22, OUTX_L_XL = 0x28, TAP_CFG = 0x58, WAKE_UP_THS = 0x5B, WAKE_UP_DUR = 0x5C, MD1_CFG = 0x5E };

static LSM6DS3 dev(I2C_MODE, 0x6A);
static spells::V3 bias = {0, 0, 0};
static int still = 0;
static bool powered = false;

static bool powerUp() {
  if (!powered) { pinMode(PIN_IMU_PWR, OUTPUT); digitalWrite(PIN_IMU_PWR, HIGH); delay(15); powered = true; }
  return dev.begin() == 0;
}

// Dec 16: after a wake from sleep the wand never got READY: the sensor can come back still in its sleep setup
// (gyro off, accel low power at another scale) if the writes below land while it's still starting. So: wait out
// its start-up, reset it to factory state, configure, and read the setup back. Wrong = not started (setup retries).
static uint8_t rx(uint8_t reg) { uint8_t v = 0xEE; dev.readRegister(&v, reg); return v; }
bool begin() {
  if (!powerUp()) return false;
  delay(40);                          // turn-on time (datasheet: 35 ms)
  dev.writeRegister(CTRL3_C, 0x01);   // software reset: undo whatever sleep left
  delay(20);
  dev.writeRegister(MD1_CFG, 0x00);
  dev.writeRegister(TAP_CFG, 0x00);
  dev.writeRegister(CTRL6_C, 0x00);
  dev.writeRegister(CTRL3_C, 0x44);   // BDU + auto-increment
  dev.writeRegister(CTRL1_XL, 0x48);  // 104 Hz, ±4 g
  dev.writeRegister(CTRL2_G, 0x4C);   // 104 Hz, ±2000 dps
  delay(50);
  return rx(CTRL1_XL) == 0x48 && rx(CTRL2_G) == 0x4C && rx(CTRL6_C) == 0x00 && rx(TAP_CFG) == 0x00;
}

void regs(uint8_t& xl, uint8_t& g, uint8_t& c6, uint8_t& tap) { xl = rx(CTRL1_XL); g = rx(CTRL2_G); c6 = rx(CTRL6_C); tap = rx(TAP_CFG); }

bool read(spells::V3& acc, spells::V3& gyro) {
  uint8_t b[12];
  if (dev.readRegisterRegion(b, OUTX_L_G, 12) != 0) return false;
  auto s16 = [&](int i) { return (int16_t)(b[i] | (b[i + 1] << 8)); };
  const float kg = 0.070f, ka = 0.000122f;
  spells::V3 g = {s16(0) * kg, s16(2) * kg, s16(4) * kg};
  acc = {s16(6) * ka, s16(8) * ka, s16(10) * ka};
  // learn the gyro's zero while still (0.5 s of < 4 dps around the current bias)
  float dx = g.x - bias.x, dy = g.y - bias.y, dz = g.z - bias.z;
  still = (dx * dx + dy * dy + dz * dz < 16.0f) ? still + 1 : 0;
  if (still > SAMPLE_HZ / 2) { bias.x += 0.01f * dx; bias.y += 0.01f * dy; bias.z += 0.01f * dz; }
  gyro = {dx, dy, dz};
  return true;
}

bool sleepMode(uint8_t threshold) {
  if (!powerUp()) return false;
  dev.writeRegister(CTRL2_G, 0x00);   // gyro off
  dev.writeRegister(CTRL6_C, 0x10);   // accel low power
  dev.writeRegister(CTRL1_XL, 0x10);  // 12.5 Hz, ±2 g
  dev.writeRegister(WAKE_UP_DUR, 0x00);
  dev.writeRegister(WAKE_UP_THS, threshold & 0x3F);   // × 31 mg
  dev.writeRegister(TAP_CFG, 0x91);   // interrupts on, slope filter, latched
  dev.writeRegister(MD1_CFG, 0x20);
  delay(400);
  uint8_t src;
  dev.readRegister(&src, WAKE_UP_SRC);   // clear what settling latched
  return true;
}

static uint8_t srcSeen = 0;
uint8_t lastSrc() { return srcSeen; }

bool pollSleep(spells::V3& acc, bool& jolt) {
  uint8_t src = 0, b[6];
  if (dev.readRegister(&src, WAKE_UP_SRC) != 0 || dev.readRegisterRegion(b, OUTX_L_XL, 6) != 0) return false;
  srcSeen = src;
  jolt = src & 0x08;
  auto s16 = [&](int i) { return (int16_t)(b[i] | (b[i + 1] << 8)); };
  acc = {s16(0) * 0.000061f, s16(2) * 0.000061f, s16(4) * 0.000061f};
  return true;
}

void off() { digitalWrite(PIN_IMU_PWR, LOW); powered = false; }

}  // namespace imu
