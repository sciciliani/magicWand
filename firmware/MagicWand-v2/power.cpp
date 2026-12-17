// power.cpp — see power.h.
// Asleep = EM2 (LowPower.sleep), never rebooting, every pin holding its level: no clicks. The IMU watches in its own
// low-power mode; the chip looks every 250 ms (~1 ms awake). Picked up or switch pressed -> flag in backup RAM ->
// systemReset() -> a normal start that says why.
#include "power.h"

#include <Arduino.h>
#include <ArduinoLowPower.h>
#include <WatchdogTimer.h>
#include <em_gpio.h>
#include <math.h>

#include "ble.h"
#include "config.h"
#include "fx.h"
#include "imu.h"
#include "ir.h"

namespace power {

static const uint32_t kFlagAddr = 8, kMagic = 0x57414B45;   // "WAKE"; word 9 = reason
static const char* const kWhy[] = {"reset", "moved", "button"};

const char* wakeReason() {
  int why = 0;
  if (LowPower.deepSleepMemoryRead(kFlagAddr) == kMagic) {
    uint32_t w = LowPower.deepSleepMemoryRead(kFlagAddr + 1);
    why = w < 3 ? (int)w : 0;
    LowPower.deepSleepMemoryWrite(kFlagAddr, 0);
  }
  return kWhy[why];
}

float volts() {
  pinMode(PIN_VBAT_EN, OUTPUT);
  digitalWrite(PIN_VBAT_EN, HIGH);
  delay(30);
  analogReadResolution(12);
  uint32_t sum = 0;
  for (int i = 0; i < 8; i++) sum += analogRead(PIN_VBAT);
  digitalWrite(PIN_VBAT_EN, LOW);
  return sum / 8.0f * (2.0f * 3.3f / 4095.0f);
}

int percent(float v) {
  static const float V[] = {3.30f, 3.60f, 3.70f, 3.80f, 3.90f, 4.00f, 4.20f};
  static const uint8_t P[] = {0, 10, 25, 45, 65, 80, 100};
  if (v <= V[0]) return 0;
  for (int i = 1; i < 7; i++) if (v < V[i]) return P[i - 1] + (int)((v - V[i - 1]) / (V[i] - V[i - 1]) * (P[i] - P[i - 1]));
  return 100;
}

static volatile bool pressed = false;
static void onSwitch() { pressed = true; }

[[noreturn]] static void wake(int reason) {
  LowPower.deepSleepMemoryWrite(kFlagAddr + 1, reason);
  LowPower.deepSleepMemoryWrite(kFlagAddr, kMagic);
  GPIO_PinModeSet(gpioPortB, 5, gpioModeDisabled, 0);   // RF switch back to its power-on state
  systemReset();
  while (true) {}
}

static void flashSleep() {   // SPI flash deep power-down (0xB9): CS PA6, CLK PA0, DI PB0
  GPIO_PinModeSet(gpioPortA, 6, gpioModePushPull, 1);
  GPIO_PinModeSet(gpioPortA, 0, gpioModePushPull, 0);
  GPIO_PinModeSet(gpioPortB, 0, gpioModePushPull, 0);
  GPIO_PinOutClear(gpioPortA, 6);
  for (int i = 7; i >= 0; i--) {
    if ((0xB9 >> i) & 1) GPIO_PinOutSet(gpioPortB, 0); else GPIO_PinOutClear(gpioPortB, 0);
    GPIO_PinOutSet(gpioPortA, 0);
    GPIO_PinOutClear(gpioPortA, 0);
  }
  GPIO_PinOutSet(gpioPortA, 6);
  GPIO_PinOutClear(gpioPortB, 0);
}

void sleep(const float axis[3], int sens) {
  // The watchdog keeps running (end() can't be trusted to stop it, and it may run on in EM2): every
  // check below feeds it, so it only fires if the sleep loop itself freezes (then: restart = awake).
  WatchdogTimer.feed();
  fx::off();
  ir::off();
  ble::end();
  // Switch OR accelerometer -> boot, always: the battery never turns the movement watch off (a wand that ignores
  // being picked up looks dead). Only a motion sensor that doesn't answer leaves the switch as the way out.
  spells::V3 ref = {0, 0, 1};
  bool jolt;
  uint8_t ths = (uint8_t)(1 + (10 - sens) / 2);   // sensitivity 10 -> 1 (31 mg) ... 1 -> 5 (155 mg)
  bool watch = imu::sleepMode(ths) && imu::pollSleep(ref, jolt);
  if (!watch) imu::off();
  flashSleep();
  static const struct { GPIO_Port_TypeDef p; uint8_t pin, level; } kHold[] = {
      {gpioPortC, 0, 0}, {gpioPortC, 2, 0}, {gpioPortC, 6, 0}, {gpioPortC, 7, 0},   // buzzer, motor, IR LED, receiver power
      {gpioPortA, 5, 0}, {gpioPortA, 3, 0},                                          // ring power, ring data
      {gpioPortC, 8, 0}, {gpioPortD, 3, 0}, {gpioPortB, 5, 0}, {gpioPortA, 7, 1}};   // mic, battery divider, RF switch, yellow LED
  for (const auto& h : kHold) GPIO_PinModeSet(h.p, h.pin, gpioModePushPull, h.level);
  pinMode(PIN_SWITCH, INPUT_PULLUP);
  attachInterrupt(digitalPinToInterrupt(PIN_SWITCH), onSwitch, FALLING);   // PA4 wakes EM2
  (void)axis;
  uint32_t failsInRow = 0;
  while (true) {
    LowPower.sleep(watch ? POLL_MS : 1000);
    WatchdogTimer.feed();
    if (pressed || digitalRead(PIN_SWITCH) == LOW) wake(2);
    if (!watch) continue;   // (the switch is the only way out)
    spells::V3 g;
    if (!imu::pollSleep(g, jolt)) { if (++failsInRow >= 3) wake(1); continue; }   // one bad read can happen
    failsInRow = 0;
    // The sensor's own wake-up alarm fired with the wand lying still (Dec 16 test build): not used. What wakes:
    //   tilt  = gravity moved > 0.2 g (~12 deg) in ANY direction from how it lay down (tip up/down or rolled)
    //   shake = the reading is > 0.25 g away from 1 g (being moved hard right now)
    float dx = g.x - ref.x, dy = g.y - ref.y, dz = g.z - ref.z;
    float mag = sqrtf(g.x * g.x + g.y * g.y + g.z * g.z);
    if (dx * dx + dy * dy + dz * dz > 0.04f || fabsf(mag - 1.0f) > 0.25f) wake(1);
  }
}

}  // namespace power
