// SleepTest — prove the v2 sleep before using it (docs/MagicWand-v2.md §6).
// Board: XIAO MG24 (Sense), Protocol stack: BLE (Silabs) (same as the firmware: the stack must be present).
// Serial Monitor 115200. It counts wake-ups in backup RAM:
//   1. "awake" 10 s (yellow LED on), then "sleeping" (LED off, buzzer D0 held LOW: must stay silent).
//   2. Pick it up -> it restarts and prints "woke: moved, n=..."; press the switch (D9) -> "woke: button".
//   3. Leave it for minutes: no clicks, no restarts (n stays). Measure the battery current: target < 50 uA.
#include <Arduino.h>
#include <ArduinoLowPower.h>
#include <LSM6DS3.h>
#include <Wire.h>
#include <em_gpio.h>

static LSM6DS3 imu(I2C_MODE, 0x6A);
static volatile bool pressed = false;
static void onSwitch() { pressed = true; }

static uint8_t reg(uint8_t r) { uint8_t v = 0; imu.readRegister(&v, r); return v; }

[[noreturn]] static void wake(int why) {
  LowPower.deepSleepMemoryWrite(9, why);
  LowPower.deepSleepMemoryWrite(10, LowPower.deepSleepMemoryRead(10) + 1);
  LowPower.deepSleepMemoryWrite(8, 0x57414B45);
  GPIO_PinModeSet(gpioPortB, 5, gpioModeDisabled, 0);
  systemReset();
  while (true) {}
}

void setup() {
  Serial.begin(115200);
  delay(1500);
  if (LowPower.deepSleepMemoryRead(8) == 0x57414B45) {
    LowPower.deepSleepMemoryWrite(8, 0);
    Serial.printf("woke: %s, n=%lu\n", LowPower.deepSleepMemoryRead(9) == 2 ? "button" : "moved", LowPower.deepSleepMemoryRead(10));
  } else {
    Serial.println("start (reset)");
  }
  pinMode(PA7, OUTPUT); digitalWrite(PA7, LOW);   // yellow LED on while awake
  pinMode(PD5, OUTPUT); digitalWrite(PD5, HIGH); delay(20);
  if (imu.begin() != 0) Serial.println("IMU not answering");
  pinMode(D9, INPUT_PULLUP);
}

void loop() {
  delay(10000);
  Serial.println("sleeping");
  Serial.flush();
  Serial.end();
  imu.writeRegister(0x11, 0x00);   // gyro off
  imu.writeRegister(0x15, 0x10);   // accel low power
  imu.writeRegister(0x10, 0x10);   // 12.5 Hz, 2 g
  imu.writeRegister(0x5C, 0x00);
  imu.writeRegister(0x5B, 0x03);   // wake-up threshold 3 x 31 mg
  imu.writeRegister(0x58, 0x91);   // interrupts, slope, latched
  imu.writeRegister(0x5E, 0x20);
  delay(400);
  reg(0x1B);
  static const struct { GPIO_Port_TypeDef p; uint8_t pin, lv; } hold[] = {
      {gpioPortC, 0, 0}, {gpioPortC, 2, 0}, {gpioPortC, 6, 0}, {gpioPortC, 7, 0}, {gpioPortA, 5, 0}, {gpioPortA, 3, 0},
      {gpioPortC, 8, 0}, {gpioPortD, 3, 0}, {gpioPortB, 5, 0}, {gpioPortA, 7, 1}};
  for (auto& h : hold) GPIO_PinModeSet(h.p, h.pin, gpioModePushPull, h.lv);
  attachInterrupt(digitalPinToInterrupt(D9), onSwitch, FALLING);
  uint32_t asleep = 0;
  while (true) {
    LowPower.sleep(250);
    asleep += 250;
    if (pressed || digitalRead(D9) == LOW) wake(2);
    if ((reg(0x1B) & 0x08) && asleep > 1000) wake(1);
  }
}
