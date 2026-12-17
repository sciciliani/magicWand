#include "power.h"

#include <Arduino.h>
#include <ArduinoLowPower.h>  // bundled with the Silicon Labs core
#include <WatchdogTimer.h>    // Silicon Labs core library
#include <em_burtc.h>
#include <em_cmu.h>
#include <em_emu.h>
#include <em_gpio.h>
#include <math.h>
#include <string.h>

#include "comm.h"
#include "config.h"
#include "haptics.h"
#include "sound.h"
#include "light.h"
#include "imu.h"
#include "ir.h"
#include "status.h"
#include "storage.h"

namespace power {

// Backup RAM (survives EM4) layout, 32-bit words.
// Starts at word 8 in case the core keeps its own bookkeeping in the first words.
enum : uint32_t { kMagicAddr = 8, kGxAddr = 9, kGyAddr = 10, kGzAddr = 11, kPollsAddr = 12, kSensAddr = 13, kQuietAddr = 14, kWhereAddr = 15,
                  kAxAddr = 16, kAyAddr = 17, kAzAddr = 18, kPendAddr = 19, kLowBatAddr = 20,
                  kStMagicAddr = 21, kStPollsAddr = 22, kStPollMsAddr = 23, kStWakesAddr = 24, kStAwakeAddr = 25,
                  kStLowBatAddr = 26, kStSlowAddr = 27, kStBootMsAddr = 28,
                  kEm2WakeAddr = 29, kEm2WhyAddr = 30, kEm2TiltAddr = 31 };
static const uint32_t kEm2WakeMagic = 0x454D3257;  // "EM2W": restarted because WAKE_EM2 saw the wand picked up
static const uint32_t kStMagic = 0x53544154;  // "STAT": sleep statistics are valid
static const uint32_t kLowBatMagic = 0x4C4F5742;  // "LOWB": battery was low when the wand went to sleep
static const uint32_t kQuietMagic = 0x51554945;  // "QUIE"
static bool quiet = false;
static const char* const kWhere[] = {"?", "loop: before comm::poll", "comm::poll start", "inside BLE.poll()", "comm::poll after BLE.poll", "loop: readLine/handle", "loop: learn", "loop: sampling", "notify(): sending to the app", "loop: button", "loop: end (idle delay)"};
void where(uint8_t step) { LowPower.deepSleepMemoryWrite(kWhereAddr, step); }
static const uint32_t kMagic = 0x57414E44;  // "WAND"
static bool woke = false;
static char why[64] = "reset";  // why this boot happened (printed in the BOOT line)

static uint32_t f2u(float f) { uint32_t u; memcpy(&u, &f, 4); return u; }
static float u2f(uint32_t u) { float f; memcpy(&f, &u, 4); return f; }

// ---- sleep statistics (backup RAM: they survive deep sleep and the reset button,
// and start from zero when the battery is connected or with STATS 0)
static void stAdd(uint32_t addr, uint32_t v) { LowPower.deepSleepMemoryWrite(addr, LowPower.deepSleepMemoryRead(addr) + v); }
static void stInit() {
  if (LowPower.deepSleepMemoryRead(kStMagicAddr) == kStMagic) return;
  for (uint32_t a = kStPollsAddr; a <= kStBootMsAddr; a++) LowPower.deepSleepMemoryWrite(a, 0);
  LowPower.deepSleepMemoryWrite(kStMagicAddr, kStMagic);
}
void statsReset() {
  LowPower.deepSleepMemoryWrite(kStMagicAddr, 0);
  stInit();
}
void stats(Stats& st) {
  stInit();
  st.polls = LowPower.deepSleepMemoryRead(kStPollsAddr);
  st.pollMs = LowPower.deepSleepMemoryRead(kStPollMsAddr);
  st.wakes = LowPower.deepSleepMemoryRead(kStWakesAddr);
  st.awakeS = LowPower.deepSleepMemoryRead(kStAwakeAddr) + millis() / 1000;   // + this wake-up so far
  st.lowBat = LowPower.deepSleepMemoryRead(kStLowBatAddr);
  st.slow = LowPower.deepSleepMemoryRead(kStSlowAddr);
  st.bootMs = LowPower.deepSleepMemoryRead(kStBootMsAddr);
#if WAKE_MODE == WAKE_EM2
  // WAKE_EM2: ~25 uA while asleep (IMU low-power + chip in EM2), checks counted in pollMs (~4 mA)
  double sleepS = (st.polls - st.slow) * (WAKE_EM2_POLL_MS / 1000.0) + st.slow * (WAKE_EM2_SLOW_MS / 1000.0) +
                  st.lowBat * (LOW_BAT_POLL_MS / 1000.0);
  const double kSleepUa = 25, kPollUa = 4000;
#else
  // rough average current (assumed: ~6 mA during a check, ~12 mA awake, ~5 uA asleep)
  double sleepS = (st.polls - st.slow) * (WAKE_POLL_MS / 1000.0) + st.slow * (WAKE_POLL_SLOW_MS / 1000.0) +
                  st.lowBat * (LOW_BAT_POLL_MS / 1000.0);
  const double kSleepUa = 5, kPollUa = 6000;
#endif
  double totS = sleepS + st.pollMs / 1000.0 + st.awakeS;
  st.hours = totS / 3600.0;
  st.estUa = totS > 0 ? (st.pollMs / 1000.0 * kPollUa + st.awakeS * 12000.0 + sleepS * kSleepUa) / totS : 0;
}

// EM4 for `ms`, woken by the BURTC timer (waking = a reboot). Same steps as
// the core's LowPower.deepSleep(ms), with one difference: the core's version
// releases EVERY pin in EM4, so the IR LED driver's input (D6) floats for the
// whole sleep. Here the IR LED pins stay driven LOW (EM4 pin retention).
// Retention would also freeze every other pin as it is now (Serial TX high,
// VBAT_EN high, I2C...), so those are first set to exactly what EM4 gives them
// without retention: disabled, no pull. Only the IR pins behave differently.
// Retention ends by itself on wake-up; setup() then drives them LOW again
// (ir::forceOff()) before anything else.
static void em4SleepIrHeldLow(uint32_t ms) {
  const uint32_t irMask = ir::pinMask();
  for (int port = 0; port <= GPIO_PORT_MAX; port++) {
    for (unsigned pin = 0; pin < 16; pin++) {
      if (!GPIO_PORT_PIN_VALID(port, pin)) continue;
      if (port == gpioPortA && (pin == 1 || pin == 2)) continue;  // SWCLK/SWDIO: leave the debugger pins alone
      bool isIr = port == gpioPortC && (irMask & (1u << pin));
      GPIO_PinModeSet((GPIO_Port_TypeDef)port, pin, isIr ? gpioModePushPull : gpioModeDisabled, 0);
    }
  }
  // Everything that switches something on must not float while the wand sleeps:
  // a floating gate/enable can leave a part half on all night.
  static const struct { GPIO_Port_TypeDef port; uint8_t pin; uint8_t level; } kHold[] = {
      {gpioPortC, 2, 0},  // D2  motor driver: off
      {gpioPortC, 0, 0},  // D0  buzzer driver: off
      {gpioPortA, 3, 0},  // D8  light ring power: off
      {gpioPortA, 5, 0},  // D10 light ring data: low (else it feeds the ring)
      {gpioPortC, 7, 0},  // D7  IR receiver power: off
      {gpioPortC, 8, 0},  // PC8 microphone enable: off
      {gpioPortD, 5, 0},  // PD5 IMU power: off
      {gpioPortD, 3, 0},  // PD3 battery divider enable: off
      {gpioPortA, 6, 1},  // PA6 onboard SPI flash chip select: deselected (standby)
      {gpioPortA, 7, 1},  // PA7 yellow LED (active LOW): off
  };
#if SLEEP_HOLD_PINS
  for (const auto& h : kHold) GPIO_PinModeSet(h.port, h.pin, gpioModePushPull, h.level);
#else
  (void)kHold;
#endif

  CMU_ClockSelectSet(cmuClock_EM4GRPACLK, cmuSelect_ULFRCO);
  CMU_ClockEnable(cmuClock_BURTC, true);
  CMU_ClockEnable(cmuClock_BURAM, true);
  BURTC_Init_TypeDef burtcInit = BURTC_INIT_DEFAULT;
  burtcInit.compare0Top = true;  // restart the counter at the compare value
  burtcInit.em4comp = true;      // compare match wakes the chip from EM4 (reset)
  BURTC_Init(&burtcInit);
  BURTC_CounterReset();
  BURTC_CompareSet(0, ms);       // ULFRCO = 1 kHz: 1 count = 1 ms
  BURTC_IntEnable(BURTC_IEN_COMP);
  NVIC_EnableIRQ(BURTC_IRQn);    // handler lives in the core's ArduinoLowPower library
  BURTC_Enable(true);

  EMU_EM4Init_TypeDef em4 = EMU_EM4INIT_DEFAULT;
  em4.pinRetentionMode = emuPinRetentionEm4Exit;  // hold pin states in EM4, release on wake-up
  EMU_EM4Init(&em4);
  EMU_EnterEM4();
}

[[noreturn]] static void sleepFor(uint32_t ms) {
  em4SleepIrHeldLow(ms);
  while (true) {
  }
}

// Check for movement every WAKE_POLL_MS for the first WAKE_SLOW_AFTER_S seconds of
// sleep, then every WAKE_POLL_SLOW_MS: each check is a full chip start (~0.25 s awake),
// so a wand left alone overnight checks less often.
[[noreturn]] static void sleepAgain() {
  uint32_t polls = LowPower.deepSleepMemoryRead(kPollsAddr);
  bool slow = polls >= (uint32_t)WAKE_SLOW_AFTER_S * 1000u / WAKE_POLL_MS;
  if (slow) stAdd(kStSlowAddr, 1);
  sleepFor(slow ? WAKE_POLL_SLOW_MS : WAKE_POLL_MS);
}

// Battery voltage (batteryVolts() switches the divider on only while it reads: 0.7.9).
static float sleepBatteryVolts();
static float pollBatteryVolts() { return sleepBatteryVolts(); }

// The XIAO's SPI flash chip (unused by the wand) idles at several uA unless told to sleep:
// 0xB9 = deep power-down, 0xAB = wake up. Its pins: CS PA6, CLK PA0, DI PB0 (Seeed schematic).
static void flashCmd(uint8_t cmd) {
  pinMode(PA6, OUTPUT); pinMode(PA0, OUTPUT); pinMode(PB0, OUTPUT);
  digitalWrite(PA0, LOW);
  digitalWrite(PA6, LOW);
  for (int i = 7; i >= 0; i--) {
    digitalWrite(PB0, (cmd >> i) & 1);
    delayMicroseconds(1);
    digitalWrite(PA0, HIGH);
    delayMicroseconds(1);
    digitalWrite(PA0, LOW);
  }
  digitalWrite(PA6, HIGH);
  digitalWrite(PB0, LOW);
}

// Angle (deg) between the wand's long axis and "down". Rolling the wand
// around its own axis (a round wand rolling on a desk) doesn't change it.
static float axisPitchDeg(const wand::Vec3& g, const wand::Vec3& a) {
  float ng = sqrtf(g.x * g.x + g.y * g.y + g.z * g.z);
  float na = sqrtf(a.x * a.x + a.y * a.y + a.z * a.z);
  if (ng < 0.1f || na < 0.1f) return 0.0f;
  float c = (g.x * a.x + g.y * a.y + g.z * a.z) / (ng * na);
  return acosf(fminf(1.0f, fmaxf(-1.0f, c))) * 57.2958f;
}

static uint32_t bootMs = 0;   // ms from chip start to our first line (the core's own start-up)

void earlyBoot() {
  bootMs = millis();
#if WAKE_MODE == WAKE_EM2
  flashCmd(0xAB);  // flash out of deep power-down (harmless if it wasn't)
  if (LowPower.deepSleepMemoryRead(kEm2WakeAddr) == kEm2WakeMagic) {
    LowPower.deepSleepMemoryWrite(kEm2WakeAddr, 0);
    woke = true;
    uint32_t w = LowPower.deepSleepMemoryRead(kEm2WhyAddr);
    float tilt = LowPower.deepSleepMemoryRead(kEm2TiltAddr) / 10.0f;
    static const char* const kWhy[] = {"moved (jolt)", "moved (tilt)", "button", "imu-check-failed", "battery charged"};
    snprintf(why, sizeof(why), "%s tilt=%s polls=%lu", w < 5 ? kWhy[w] : "?", FX(tilt, 1).s,
             (unsigned long)LowPower.deepSleepMemoryRead(kPollsAddr));
    return;
  }
#endif
  quiet = LowPower.deepSleepMemoryRead(kQuietAddr) == kQuietMagic;
  // (Checked only when this isn't a wake-up from sleep, so a stale watchdog
  // flag can never stop the sleep checks from going back to sleep.)
  if (!LowPower.wokeUpFromDeepSleep() && WatchdogTimer.watchdogResetHappened()) {
    quiet = true;
    LowPower.deepSleepMemoryWrite(kQuietAddr, 0);
    uint32_t w = LowPower.deepSleepMemoryRead(kWhereAddr);
    snprintf(why, sizeof(why), "WATCHDOG: froze at %s", w < sizeof(kWhere) / sizeof(kWhere[0]) ? kWhere[w] : "?");
    return;
  }
  if (quiet) {
    LowPower.deepSleepMemoryWrite(kQuietAddr, 0);
    snprintf(why, sizeof(why), "bluetooth restart after disconnect");
    return;  // a plain restart, not a wake-up from sleep
  }
  woke = LowPower.wokeUpFromDeepSleep();
#if WAKE_MODE == WAKE_POLL
  if (!woke) return;
#if HAS_BUTTON
  // Button held while the wand sleeps: wake up right away.
  pinMode(PIN_BUTTON, INPUT_PULLUP);
  delayMicroseconds(50);
  if (digitalRead(PIN_BUTTON) == LOW) {
    snprintf(why, sizeof(why), "button");
    LowPower.deepSleepMemoryWrite(kMagicAddr, 0);
    return;
  }
#endif
  if (LowPower.deepSleepMemoryRead(kMagicAddr) != kMagic) {
    snprintf(why, sizeof(why), "no-saved-tilt(mem=%lu words)", (unsigned long)LowPower.deepSleepMemorySize());
    return;
  }

  // Low battery: don't keep waking up (each wake-up costs charge). Check the
  // battery every LOW_BAT_POLL_MS; carry on normally once it has been charged.
  // The button (above) still wakes the wand.
  if (LowPower.deepSleepMemoryRead(kLowBatAddr) == kLowBatMagic) {
    float v = pollBatteryVolts();
    if (v > 2.5f && v < LOW_BAT_RESUME_V) { stInit(); stAdd(kStLowBatAddr, 1); sleepFor(LOW_BAT_POLL_MS); }
    LowPower.deepSleepMemoryWrite(kLowBatAddr, 0);
  }

  wand::Vec3 g;
  float shake;
  if (!imu::quickGravity(g, shake)) {
    snprintf(why, sizeof(why), "imu-check-failed");
    return;  // IMU trouble: boot normally
  }
  wand::Vec3 ref = {u2f(LowPower.deepSleepMemoryRead(kGxAddr)), u2f(LowPower.deepSleepMemoryRead(kGyAddr)),
                    u2f(LowPower.deepSleepMemoryRead(kGzAddr))};
  // Tilt = change of the wand's pointing angle (its long axis vs. "down"),
  // so rolling on a desk doesn't count. Axis = the app's calibration.
  wand::Vec3 ax = {u2f(LowPower.deepSleepMemoryRead(kAxAddr)), u2f(LowPower.deepSleepMemoryRead(kAyAddr)),
                   u2f(LowPower.deepSleepMemoryRead(kAzAddr))};
  if (sqrtf(ax.x * ax.x + ax.y * ax.y + ax.z * ax.z) < 0.1f) ax = {WAND_AXIS_X, WAND_AXIS_Y, WAND_AXIS_Z};  // not saved yet
  float tiltDeg = fabsf(axisPitchDeg(g, ax) - axisPitchDeg(ref, ax));

  // Wake sensitivity (SET wake / app slider, 1-63, default 3): higher = needs
  // a bigger tilt or shake, so table bumps don't wake it.
  uint32_t sens = LowPower.deepSleepMemoryRead(kSensAddr);
  if (sens < 1 || sens > 63) sens = 3;
  float tiltLimit = WAKE_TILT_DEG * sens / 3.0f;
  float shakeLimit = WAKE_SHAKE_G * sens / 3.0f;
  if (tiltDeg < tiltLimit && shake < shakeLimit) {
    LowPower.deepSleepMemoryWrite(kPollsAddr, LowPower.deepSleepMemoryRead(kPollsAddr) + 1);
    LowPower.deepSleepMemoryWrite(kPendAddr, 0);
    imu::powerOff();
    stInit(); stAdd(kStPollsAddr, 1); stAdd(kStPollMsAddr, millis()); stAdd(kStBootMsAddr, bootMs);
    sleepAgain();  // still lying there: back to sleep, BLE never started
  }
  // Moved. Confirm with a second check WAKE_CONFIRM_MS later: a bump on the
  // desk is over by then, a hand picking the wand up is not.
  if (WAKE_CONFIRM_MS > 0 && LowPower.deepSleepMemoryRead(kPendAddr) == 0) {
    LowPower.deepSleepMemoryWrite(kPendAddr, 1);
    imu::powerOff();
    sleepFor(WAKE_CONFIRM_MS);
  }
  LowPower.deepSleepMemoryWrite(kPendAddr, 0);
  snprintf(why, sizeof(why), "moved tilt=%s shake=%s polls=%lu", FX(tiltDeg, 1).s, FX(shake).s,
           (unsigned long)LowPower.deepSleepMemoryRead(kPollsAddr));
  LowPower.deepSleepMemoryWrite(kMagicAddr, 0);  // picked up: full boot
#endif
}


void begin() {
  pinMode(PIN_USER_LED, OUTPUT);
  digitalWrite(PIN_USER_LED, HIGH);  // off (active LOW)
#ifdef PIN_VBAT_EN
  pinMode(PIN_VBAT_EN, OUTPUT);
  digitalWrite(PIN_VBAT_EN, HIGH);  // battery divider on while awake (0.7.9b: switching it on only to read gave
                                    // low, unsettled readings -> the sleep thought the battery was flat)
#endif
#if HAS_DOCK_SENSE
  pinMode(PIN_DOCK_SENSE, INPUT);
#endif
}

bool wokeFromSleep() { return woke; }
bool quietBoot() { return quiet; }

void quietRestart() {
  LowPower.deepSleepMemoryWrite(kQuietAddr, kQuietMagic);
  Serial.flush();
  delay(20);
  systemReset();
}
const char* wakeReason() { return why; }

float batteryVolts() {
  analogReadResolution(12);
  uint32_t sum = 0;
  for (int i = 0; i < 8; i++) sum += analogRead(PIN_VBAT);
  return (sum / 8.0f) * (2.0f * 3.3f / 4095.0f);  // Seeed wiki formula, VERIFY with a meter
}

// While asleep the divider is off; switch it on, let it settle, read, switch it off again.
static float sleepBatteryVolts() {
#ifdef PIN_VBAT_EN
  pinMode(PIN_VBAT_EN, OUTPUT);
  digitalWrite(PIN_VBAT_EN, HIGH);
  delay(30);
#endif
  float v = batteryVolts();
#ifdef PIN_VBAT_EN
  digitalWrite(PIN_VBAT_EN, LOW);
#endif
  return v;
}

uint8_t batteryPercent() {
  float v = batteryVolts();
  static const float V[] = {3.30f, 3.60f, 3.70f, 3.80f, 3.90f, 4.00f, 4.20f};
  static const uint8_t P[] = {0, 10, 25, 45, 65, 80, 100};
  if (v <= V[0]) return 0;
  for (int i = 1; i < 7; i++)
    if (v < V[i]) return P[i - 1] + (uint8_t)((v - V[i - 1]) / (V[i] - V[i - 1]) * (P[i] - P[i - 1]));
  return 100;
}

bool onCharger() {
#if HAS_DOCK_SENSE
  return digitalRead(PIN_DOCK_SENSE) == HIGH;
#else
  return false;
#endif
}

#if WAKE_MODE == WAKE_IMU_INT
static void onWake() {}
#endif

#if WAKE_MODE == WAKE_EM2
// ---- WAKE_EM2 (0.7.9): light sleep that never lets go of the pins --------------------
static volatile bool buttonHit = false;
static void onButton() { buttonHit = true; }

[[noreturn]] static void em2Wake(uint32_t reason, float tiltDeg, uint32_t pollUs) {
  stAdd(kStPollMsAddr, pollUs / 1000);
  LowPower.deepSleepMemoryWrite(kEm2WhyAddr, reason);
  LowPower.deepSleepMemoryWrite(kEm2TiltAddr, (uint32_t)(tiltDeg * 10));
  LowPower.deepSleepMemoryWrite(kEm2WakeAddr, kEm2WakeMagic);
  // Give the RF antenna switch back exactly as a power-on leaves it: a soft reset may not
  // reset the pins, and held LOW it would leave the radio half deaf after waking (0.7.9e).
  GPIO_PinModeSet(gpioPortB, 5, gpioModeDisabled, 0);
  systemReset();  // one clean start into the awake firmware (the wake sound covers it)
  while (true) {
  }
}

// Every part that switches something on is held off (the IMU is the one exception: it watches).
static void em2HoldPins() {
  static const struct { GPIO_Port_TypeDef port; uint8_t pin; uint8_t level; } kHold[] = {
      {gpioPortC, 0, 0},  // D0  buzzer: LOW = silent
      {gpioPortC, 2, 0},  // D2  motor driver: off
      {gpioPortC, 6, 0},  // D6  IR LED driver: off
      {gpioPortC, 7, 0},  // D7  IR receiver power: off
      {gpioPortA, 5, 0},  // D10 light ring power: off
      {gpioPortA, 3, 0},  // D8  light ring data: LOW (else it feeds the ring)
      {gpioPortC, 8, 0},  // PC8 microphone enable: off
      {gpioPortD, 3, 0},  // PD3 battery divider: off
      {gpioPortB, 5, 0},  // PB5 RF antenna switch power: off (~80 uA; the restart turns it back on)
      {gpioPortA, 6, 1},  // PA6 flash chip select: deselected (and in deep power-down, below)
      {gpioPortA, 7, 1},  // PA7 yellow LED (active LOW): off
  };
  for (const auto& h : kHold) GPIO_PinModeSet(h.port, h.pin, gpioModePushPull, h.level);
}

[[noreturn]] static void em2Sleep(bool lowBat) {
  wand::Vec3 ref = {0, 0, 1};
  wand::Vec3 ax = {settings.axis[0], settings.axis[1], settings.axis[2]};
  if (sqrtf(ax.x * ax.x + ax.y * ax.y + ax.z * ax.z) < 0.1f) ax = {WAND_AXIS_X, WAND_AXIS_Y, WAND_AXIS_Z};
  uint8_t sens = settings.wakeThreshold;
  if (sens < 1 || sens > 63) sens = 3;
  const float tiltLimit = WAKE_TILT_DEG * sens / 3.0f;
  bool imuOn = false;
  if (!lowBat) {
    float shake;
    if (!imu::quickGravity(ref, shake)) em2Wake(3, 0, 0);
    imuOn = imu::armLowPower(sens);
    if (!imuOn) em2Wake(3, 0, 0);
  } else {
    imu::powerOff();
  }
  flashCmd(0xB9);
  em2HoldPins();
#if HAS_BUTTON
  pinMode(PIN_BUTTON, INPUT_PULLUP);
  attachInterrupt(digitalPinToInterrupt(PIN_BUTTON), onButton, FALLING);  // PA4: wakes EM2
#endif
  LowPower.deepSleepMemoryWrite(kPollsAddr, 0);
  uint32_t asleepMs = 0, pollUs = 0, polls = 0;
  while (true) {
    bool slow = asleepMs >= (uint32_t)WAKE_SLOW_AFTER_S * 1000u;
    uint32_t ms = lowBat ? LOW_BAT_POLL_MS : slow ? WAKE_EM2_SLOW_MS : WAKE_EM2_POLL_MS;
    LowPower.sleep(ms);
    asleepMs += ms;
    uint32_t t0 = micros();
#if HAS_BUTTON
    if (buttonHit || digitalRead(PIN_BUTTON) == LOW) em2Wake(2, 0, pollUs);
#endif
    if (lowBat) {
      stAdd(kStLowBatAddr, 1);
      float v = sleepBatteryVolts();
      if (v > 2.5f && v < LOW_BAT_RESUME_V) continue;
      em2Wake(4, 0, pollUs);  // charged: a fresh start sets the sleep up again normally
    }
    wand::Vec3 g;
    bool jolt = false;
    if (!imu::lowPowerPoll(g, jolt)) em2Wake(3, 0, pollUs);
    float tilt = fabsf(axisPitchDeg(g, ax) - axisPitchDeg(ref, ax));
    polls++;
    pollUs += micros() - t0;
    LowPower.deepSleepMemoryWrite(kPollsAddr, polls);
    stAdd(kStPollsAddr, 1);
    if (slow) stAdd(kStSlowAddr, 1);
    // The first second asleep: the IMU's jolt filter is still settling after being switched to
    // low-power (0.7.9c woke at the first check with tilt < 1 deg). Only tilt counts until then.
    if (jolt && asleepMs > 1000) em2Wake(0, tilt, pollUs);
    if (tilt >= tiltLimit) em2Wake(1, tilt, pollUs);
    if (pollUs >= 100000) { stAdd(kStPollMsAddr, pollUs / 1000); pollUs %= 1000; }
  }
}
#endif

void deepSleep() {
  WatchdogTimer.end();  // don't let it fire while the wand sleeps
  haptics::off();
  sound::stop();
  light::off();
  status::off();
  ir::stopLearn();
  ir::forceOff();  // strong LOW (WAKE_IMU_INT: the core's deepSleep() holds pins as they are)
  digitalWrite(PIN_USER_LED, HIGH);
  comm::end();  // stops BLE and Serial (Serial left open can block EM4 wake-up)
  stInit(); stAdd(kStWakesAddr, 1); stAdd(kStAwakeAddr, millis() / 1000);

#if WAKE_MODE == WAKE_EM2
  {
    float v = batteryVolts();
    bool low = v > 2.5f && v < LOW_BAT_SLEEP_V;  // < 2.5 V = no battery / bad reading: ignore
    if (low) { delay(50); v = batteryVolts(); low = v > 2.5f && v < LOW_BAT_SLEEP_V; }
    em2Sleep(low);
  }
#elif WAKE_MODE == WAKE_POLL
  // Remember "which way is down" so the poller can tell if we were moved.
  wand::Vec3 g;
  float shake;
  if (imu::quickGravity(g, shake)) {
    LowPower.deepSleepMemoryWrite(kGxAddr, f2u(g.x));
    LowPower.deepSleepMemoryWrite(kGyAddr, f2u(g.y));
    LowPower.deepSleepMemoryWrite(kGzAddr, f2u(g.z));
    LowPower.deepSleepMemoryWrite(kPollsAddr, 0);
    LowPower.deepSleepMemoryWrite(kSensAddr, settings.wakeThreshold);
    LowPower.deepSleepMemoryWrite(kAxAddr, f2u(settings.axis[0]));
    LowPower.deepSleepMemoryWrite(kAyAddr, f2u(settings.axis[1]));
    LowPower.deepSleepMemoryWrite(kAzAddr, f2u(settings.axis[2]));
    LowPower.deepSleepMemoryWrite(kPendAddr, 0);
    LowPower.deepSleepMemoryWrite(kMagicAddr, kMagic);
  }
  imu::powerOff();
  {
    float v = batteryVolts();
    bool low = v > 2.5f && v < LOW_BAT_SLEEP_V;  // < 2.5 V = no battery / bad reading: ignore
    LowPower.deepSleepMemoryWrite(kLowBatAddr, low ? kLowBatMagic : 0);
    if (low) sleepFor(LOW_BAT_POLL_MS);
  }
  sleepAgain();
#else
  imu::armWakeOnMotion(settings.wakeThreshold);
  // The IMU must stay powered through EM4: keep GPIO states latched.
  EMU->EM4CTRL = (EMU->EM4CTRL & ~_EMU_EM4CTRL_EM4IORETMODE_MASK) | EMU_EM4CTRL_EM4IORETMODE_EM4EXIT;
  LowPower.attachInterruptWakeup(PIN_IMU_INT, onWake, RISING);
  LowPower.deepSleep();
  while (true) {
  }
#endif
}

}  // namespace power
