// power.cpp — see power.h.
// Asleep = EM2 (LowPower.sleep), never rebooting, every pin holding its level: no clicks. The IMU watches in its own
// low-power mode; the chip looks every 250 ms (~1 ms awake). Picked up or switch pressed -> flag in backup RAM ->
// systemReset() -> a normal start that says why.
#include "power.h"

#include <Arduino.h>
#include <ArduinoLowPower.h>
#include <WatchdogTimer.h>
#include <em_cmu.h>
#include <em_emu.h>
#include <em_gpio.h>
#include <math.h>

#include "ble.h"
#include "config.h"
#include "fx.h"
#include "imu.h"
#include "ir.h"

namespace power {

static const uint32_t kFlagAddr = 8, kMagic = 0x57414B45;   // "WAKE"; word 9 = reason
static const uint32_t kSleepAddr = 11, kSleepMagic = 0x534C4550;   // "SLEP": words 12-13 = checks done, flat
static const char* const kWhy[] = {"reset", "moved", "button"};
// test build, words 24-30: what woke it (code<<24 | WAKE_UP_SRC<<16 | tilt mg), sensor alarms, failed reads,
// max tilt mg, max shake mg, last step of the sleep loop, seconds asleep. Survive a restart (not a power loss).
static const uint32_t kWhyAddr = 24;
enum { kWAlarms = 25, kWFails, kWTilt, kWShake, kWStep, kWSecs };
static const uint32_t kRestartAddr = 14, kRestartMagic = 0x52535400;   // "RST" + reason in the low byte
static const char* const kRestartWhy[] = {"", "switch tap", "switch hold (factory reset)", "RESET command", "new name"};

void restart(uint8_t why) {
  LowPower.deepSleepMemoryWrite(kRestartAddr, kRestartMagic | why);
  systemReset();
}

// Test build, word 31: start-up breadcrumbs, zeroed when the wand falls asleep. Bits 0-7 count program starts
// (bumped from a constructor, before the core starts the clocks and the radio), bits 8-15 count setup() entries.
// A wake that never comes back shows here as "program 0" (stuck in the bootloader) or "setup 0" (core start-up).
static const uint32_t kBootAddr = 31;
// Word 15: every reset cause since sleep, OR-ed. Word 7: start-up steps (bits 0-7 this start, 8-15 the start before,
// 16-23 furthest any start got), so a start that dies early says where and why.
static const uint32_t kCauseAddr = 15, kStepAddr = 7;
#if defined(BURAM)
__attribute__((constructor)) static void bootCrumb() {
  CMU_ClockEnable(cmuClock_BURAM, true);
  uint32_t w = BURAM->RET[kBootAddr].REG;
  if ((w & 0xFFFF0000u) != 0xB0070000u) w = 0xB0070000u;
  BURAM->RET[kBootAddr].REG = (w & 0xFFFFFF00u) | ((w + 1) & 0xFFu);
}
#endif
static const char* const kStepName[] = {"nothing", "antenna on", "watchdog on", "IR off", "flash + motion sensor woken", "serial checked"};
void early(uint8_t s) {
  uint32_t w = LowPower.deepSleepMemoryRead(kStepAddr);
  if ((w >> 24) != 0xE5) w = 0xE5000000u;
  uint32_t far = (w >> 16) & 0xFF;
  LowPower.deepSleepMemoryWrite(kStepAddr, 0xE5000000u | (s > far ? s : far) << 16 | (w & 0xFF00u) | s);
}
void setupReached() {
  uint32_t st = LowPower.deepSleepMemoryRead(kStepAddr);   // the start before this one: how far it got
  if ((st >> 24) == 0xE5) LowPower.deepSleepMemoryWrite(kStepAddr, (st & 0xFFFF0000u) | (st & 0xFFu) << 8);
  uint32_t w = LowPower.deepSleepMemoryRead(kBootAddr);
  if ((w & 0xFFFF0000u) != 0xB0070000u) w = 0xB0070000u;
  LowPower.deepSleepMemoryWrite(kBootAddr, (w & 0xFFFF00FFu) | ((((w >> 8) + 1) & 0xFFu) << 8));
}

// The core reads and clears the reset cause before setup() runs: grab it first, from a global
// constructor (runs before main()), then clear it so the next start shows only its own cause.
static uint32_t bootCause = 0;
static int lastWake = 0;   // 0 reset, 1 moved, 2 switch (wakeReason() sets it)
#if defined(EMU_RSTCAUSE_PIN)
__attribute__((constructor)) static void grabResetCause() {
  bootCause = EMU->RSTCAUSE;
  EMU->CMD = EMU_CMD_RSTCAUSECLR;
#if defined(BURAM)
  CMU_ClockEnable(cmuClock_BURAM, true);
  if ((BURAM->RET[kBootAddr].REG & 0xFFFF0000u) == 0xB0070000u) BURAM->RET[kCauseAddr].REG |= bootCause;   // only after a sleep
#endif
}
#endif

// The BOOT line says why the chip started and, if it was asleep, how far the sleep got:
// "reset (power-on watchdog) asleep: 1234 checks" tells a frozen sleep from one that never saw a move.
const char* wakeReason() {
  static char b[700];
  int why = 0;
  if (LowPower.deepSleepMemoryRead(kFlagAddr) == kMagic) {
    uint32_t w = LowPower.deepSleepMemoryRead(kFlagAddr + 1);
    why = w < 3 ? (int)w : 0;
    lastWake = why;
    LowPower.deepSleepMemoryWrite(kFlagAddr, 0);
  }
  int p = snprintf(b, sizeof(b), "%s", kWhy[why]);
#if defined(EMU_RSTCAUSE_PIN)
  uint32_t c = bootCause;
  uint32_t bod = 0;   // supply dipped (brownout): too much current at once on the battery
#ifdef EMU_RSTCAUSE_DVDDBOD
  bod |= c & EMU_RSTCAUSE_DVDDBOD;
#endif
#ifdef EMU_RSTCAUSE_AVDDBOD
  bod |= c & EMU_RSTCAUSE_AVDDBOD;
#endif
#ifdef EMU_RSTCAUSE_DECBOD
  bod |= c & EMU_RSTCAUSE_DECBOD;
#endif
  if (!c) p += snprintf(b + p, p < (int)sizeof(b) ? sizeof(b) - p : 0, " (cause unknown)"); else
  p += snprintf(b + p, p < (int)sizeof(b) ? sizeof(b) - p : 0, " (%s%s%s%s%s%s)", c & EMU_RSTCAUSE_POR ? "power-on " : "", c & EMU_RSTCAUSE_PIN ? "reset-pin " : "",
                c & EMU_RSTCAUSE_WDOG0 ? "watchdog " : "", c & EMU_RSTCAUSE_SYSREQ ? "software " : "", c & EMU_RSTCAUSE_LOCKUP ? "lockup " : "",
                bod ? "brownout " : "");
#endif
  uint32_t rw = LowPower.deepSleepMemoryRead(kRestartAddr);
  if ((rw & 0xFFFFFF00) == kRestartMagic) {
    if ((rw & 0xFF) && (rw & 0xFF) < 5) p += snprintf(b + p, p < (int)sizeof(b) ? sizeof(b) - p : 0, " by %s", kRestartWhy[rw & 0xFF]);
    LowPower.deepSleepMemoryWrite(kRestartAddr, 0);
  }
  if (LowPower.deepSleepMemoryRead(kSleepAddr) == kSleepMagic) {
    uint32_t fl = LowPower.deepSleepMemoryRead(kSleepAddr + 2);
    p += snprintf(b + p, p < (int)sizeof(b) ? sizeof(b) - p : 0, " asleep: %lu checks%s%s", (unsigned long)LowPower.deepSleepMemoryRead(kSleepAddr + 1),
             fl & 1 ? ", movement watch OFF (IMU not answering): switch only" : "", fl & 2 ? ", low battery (shakes only)" : "");
    uint32_t w = LowPower.deepSleepMemoryRead(kWhyAddr);
    static const char* const kCode[] = {"?", "shake", "tilt", "sensor read failed"};
    static const char* const kStep[] = {"?", "sleeping", "timer woke the chip", "reading the sensor", "check done"};
    auto rd = [](uint32_t a) { return (unsigned long)LowPower.deepSleepMemoryRead(a); };
    uint32_t st = LowPower.deepSleepMemoryRead(kWStep);
    p += snprintf(b + p, p < (int)sizeof(b) ? sizeof(b) - p : 0, " | %lus asleep, last step: %s, max tilt %lu mg, max shake %lu mg, sensor alarms %lu, failed reads %lu",
                  rd(kWSecs), kStep[st < 5 ? st : 0], rd(kWTilt), rd(kWShake), rd(kWAlarms), rd(kWFails));
    if ((w >> 24) && (w >> 24) < 4) p += snprintf(b + p, p < (int)sizeof(b) ? sizeof(b) - p : 0, " | woke by %s (tilt %lu mg, src 0x%02lX)", kCode[w >> 24], (unsigned long)(w & 0xFFFF), (unsigned long)((w >> 16) & 0xFF));
    uint32_t bc = LowPower.deepSleepMemoryRead(kBootAddr);
    if ((bc & 0xFFFF0000u) == 0xB0070000u) {   // this start counts once in each: show the starts before it
      p += snprintf(b + p, p < (int)sizeof(b) ? sizeof(b) - p : 0, " | since sleep: %d program start(s) before this one, %d reached setup",
                    (int)(bc & 0xFF) - 1, (int)((bc >> 8) & 0xFF) - 1);
      uint32_t st = LowPower.deepSleepMemoryRead(kStepAddr), cs = LowPower.deepSleepMemoryRead(kCauseAddr);
      if ((st >> 24) == 0xE5) {
        uint32_t prev = (st >> 8) & 0xFF, far = (st >> 16) & 0xFF;
        p += snprintf(b + p, p < (int)sizeof(b) ? sizeof(b) - p : 0, ", the start before got to: %s, furthest: %s", kStepName[prev < 6 ? prev : 0], kStepName[far < 6 ? far : 0]);
      }
#if defined(EMU_RSTCAUSE_PIN)
      p += snprintf(b + p, p < (int)sizeof(b) ? sizeof(b) - p : 0, ", reset causes 0x%08lX (%s%s%s%s%s%s)", (unsigned long)cs, cs & EMU_RSTCAUSE_POR ? "power-on " : "",
                    cs & EMU_RSTCAUSE_PIN ? "reset-pin " : "", cs & EMU_RSTCAUSE_WDOG0 ? "watchdog " : "", cs & EMU_RSTCAUSE_SYSREQ ? "software " : "",
                    cs & EMU_RSTCAUSE_LOCKUP ? "lockup " : "", (cs & ~(EMU_RSTCAUSE_POR | EMU_RSTCAUSE_PIN | EMU_RSTCAUSE_WDOG0 | EMU_RSTCAUSE_SYSREQ | EMU_RSTCAUSE_LOCKUP)) ? "other/brownout " : "");
#endif
    }
    LowPower.deepSleepMemoryWrite(kSleepAddr, 0);
  }
  return b;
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

static void flashWake();
[[noreturn]] static void wake(int reason) {
  LowPower.deepSleepMemoryWrite(kFlagAddr + 1, reason);
  LowPower.deepSleepMemoryWrite(kFlagAddr, kMagic);
  // Dec 16: on battery the restart after a wake never reached setup(). The SPI flash was still in deep power-down
  // (only setup() woke it), and the bootloader / core start-up run before setup(): wake it first, like a cold start.
  flashWake();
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

static void flashWake() {   // SPI flash: release from deep power-down (0xAB); CS PA6, CLK PA0, DI PB0
  GPIO_PinModeSet(gpioPortA, 6, gpioModePushPull, 1);
  GPIO_PinModeSet(gpioPortA, 0, gpioModePushPull, 0);
  GPIO_PinModeSet(gpioPortB, 0, gpioModePushPull, 0);
  GPIO_PinOutClear(gpioPortA, 6);
  for (int i = 7; i >= 0; i--) {
    if ((0xABu >> i) & 1) GPIO_PinOutSet(gpioPortB, 0); else GPIO_PinOutClear(gpioPortB, 0);
    GPIO_PinOutSet(gpioPortA, 0);
    GPIO_PinOutClear(gpioPortA, 0);
  }
  GPIO_PinOutSet(gpioPortA, 6);
  GPIO_PinModeSet(gpioPortA, 0, gpioModeDisabled, 0);
  GPIO_PinModeSet(gpioPortB, 0, gpioModeDisabled, 0);
  delayMicroseconds(50);   // tRES1: the flash needs ~30 us before it answers
}

void wakeChips() {
  flashWake();
  // IMU: a real power cycle, with its I2C lines (PB2/PB3) held low so the pull-ups can't keep it half alive
  GPIO_PinModeSet(gpioPortD, 5, gpioModePushPull, 0);
  GPIO_PinModeSet(gpioPortB, 2, gpioModePushPull, 0);
  GPIO_PinModeSet(gpioPortB, 3, gpioModePushPull, 0);
  delay(40);
  GPIO_PinModeSet(gpioPortB, 2, gpioModeDisabled, 0);
  GPIO_PinModeSet(gpioPortB, 3, gpioModeDisabled, 0);
}

static const uint32_t kStageAddr = 22, kStageMagic = 0x53544700;   // "STG" + stage in the low byte
static const char* const kStageName[] = {"", "start", "storage", "lights", "imu", "bluetooth", "done"};
const char* lastStuck() {
  static char b[48];
  b[0] = 0;
  uint32_t w = LowPower.deepSleepMemoryRead(kStageAddr);
  uint8_t s = w & 0xFF;
  if ((w & 0xFFFFFF00) == kStageMagic && s && s < kStageDone) snprintf(b, sizeof(b), " (last start froze at %s)", kStageName[s]);
  return b;
}
void stage(uint8_t s) { LowPower.deepSleepMemoryWrite(kStageAddr, kStageMagic | s); }

static const uint32_t kBodAddr = 23, kBodMagic = 0x424F4400;   // "BOD" + restarts in a row from a brownout
static bool brownedOut() {
#if defined(EMU_RSTCAUSE_PIN)
  uint32_t bod = 0;
#ifdef EMU_RSTCAUSE_DVDDBOD
  bod |= bootCause & EMU_RSTCAUSE_DVDDBOD;
#endif
#ifdef EMU_RSTCAUSE_AVDDBOD
  bod |= bootCause & EMU_RSTCAUSE_AVDDBOD;
#endif
#ifdef EMU_RSTCAUSE_DECBOD
  bod |= bootCause & EMU_RSTCAUSE_DECBOD;
#endif
  return bod != 0;
#else
  return false;
#endif
}
bool tooWeakToStart(float* out) {
  uint32_t w = LowPower.deepSleepMemoryRead(kBodAddr);
  uint32_t n = (w & 0xFFFFFF00) == kBodMagic ? (w & 0xFF) : 0;
  n = brownedOut() ? n + 1 : 0;
  if (lastWake == 2) n = 0;   // the switch: the person asked, give it a try
  LowPower.deepSleepMemoryWrite(kBodAddr, kBodMagic | (n > 250 ? 250 : n));
  float v = volts();
  if (out) *out = v;
  bool flat = v > 2.5f && v < FLAT_BAT_V;   // below 2.5 V: no battery (USB only), go on
  return flat || n >= 2;
}
void startedOk() { LowPower.deepSleepMemoryWrite(kBodAddr, kBodMagic); }

void sleep(const float axis[3], int sens, int pollMs, bool lowBatIn) {
  // The watchdog keeps running (end() can't be trusted to stop it, and it may run on in EM2): every
  // check below feeds it, so it only fires if the sleep loop itself freezes (then: restart = awake).
  WatchdogTimer.feed();
  fx::off();
  ir::off();
  ble::end();
  // Always: switch OR accelerometer -> boot (Dec 16). The battery never turns the movement watch off any more:
  // a wand that ignores being picked up looks dead. Low battery only makes the checks slower and shake-only, and
  // the start that follows says "charge me" (setup) instead of starting the radio.
  spells::V3 ref = {0, 0, 1};
  bool jolt;
  uint8_t ths = (uint8_t)(1 + (10 - sens) / 2);   // sensitivity 10 -> 1 (31 mg) ... 1 -> 5 (155 mg)
  bool watch = imu::sleepMode(ths) && imu::pollSleep(ref, jolt);
  if (!watch) imu::off();   // IMU not answering: the switch is the only way out
  bool lowBat = lowBatIn;
  flashSleep();
  static const struct { GPIO_Port_TypeDef p; uint8_t pin, level; } kHold[] = {
      {gpioPortC, 0, 0}, {gpioPortC, 2, 0}, {gpioPortC, 6, 0}, {gpioPortC, 7, 0},   // buzzer, motor, IR LED, receiver power
      {gpioPortA, 5, 0}, {gpioPortA, 3, 0},                                          // ring power, ring data
      {gpioPortC, 8, 0}, {gpioPortD, 3, 0}, {gpioPortB, 5, 0}, {gpioPortA, 7, 1}};   // mic, battery divider, RF switch, yellow LED
  for (const auto& h : kHold) GPIO_PinModeSet(h.p, h.pin, gpioModePushPull, h.level);
  pinMode(PIN_SWITCH, INPUT_PULLUP);
  attachInterrupt(digitalPinToInterrupt(PIN_SWITCH), onSwitch, FALLING);   // PA4 wakes EM2
  (void)axis;
  uint32_t asleep = 0, checks = 0;
  LowPower.deepSleepMemoryWrite(kSleepAddr + 1, 0);
  for (uint32_t a = kWhyAddr; a <= kWSecs; a++) LowPower.deepSleepMemoryWrite(a, 0);
  LowPower.deepSleepMemoryWrite(kBootAddr, 0xB0070000u);   // start-up breadcrumbs from here
  LowPower.deepSleepMemoryWrite(kCauseAddr, 0);
  LowPower.deepSleepMemoryWrite(kStepAddr, 0xE5000000u);
  uint32_t maxTilt = 0, maxShake = 0;
  uint32_t early = 0, failed = 0, failsInRow = 0;
  LowPower.deepSleepMemoryWrite(kSleepAddr + 2, (watch ? 0 : 1) | (lowBat ? 2 : 0));
  LowPower.deepSleepMemoryWrite(kSleepAddr, kSleepMagic);
  while (true) {
    uint32_t ms = !watch ? 1000 : lowBat ? 2000 : (uint32_t)pollMs;
    LowPower.deepSleepMemoryWrite(kWStep, 1);
    LowPower.sleep(ms);
    LowPower.deepSleepMemoryWrite(kWStep, 2);
    WatchdogTimer.feed();
    asleep += ms;
    LowPower.deepSleepMemoryWrite(kWSecs, asleep / 1000);
    if (pressed || digitalRead(PIN_SWITCH) == LOW) wake(2);
    LowPower.deepSleepMemoryWrite(kSleepAddr + 1, ++checks);   // breadcrumb for the next BOOT line
    if (!watch) continue;   // (the switch is the only way out)
    spells::V3 g;
    // A read can fail once (bus waking up): only three in a row count, and then a restart is the fix anyway.
    LowPower.deepSleepMemoryWrite(kWStep, 3);
    bool ok = imu::pollSleep(g, jolt);
    LowPower.deepSleepMemoryWrite(kWStep, 4);
    if (!ok) {
      LowPower.deepSleepMemoryWrite(kWFails, ++failed);
      if (++failsInRow >= 3) { LowPower.deepSleepMemoryWrite(kWhyAddr, 3u << 24); wake(1); }
      continue;
    }
    failsInRow = 0;
    // Dec 16: the sensor's own wake-up alarm ("jolt") fired 1.5 s into every sleep with the wand lying still, so the
    // wand never stayed asleep. It's only counted now (for the BOOT line); what wakes the wand is the reading itself:
    //   tilt  = gravity moved > 0.2 g (~12 deg) in ANY direction from how it lay down (tip up/down or rolled)
    //   shake = the reading is > 0.25 g away from 1 g (being moved hard right now)
    float dx = g.x - ref.x, dy = g.y - ref.y, dz = g.z - ref.z;
    float d2 = dx * dx + dy * dy + dz * dz;
    float mag = sqrtf(g.x * g.x + g.y * g.y + g.z * g.z);
    bool turned = d2 > 0.04f, shaken = fabsf(mag - 1.0f) > 0.25f;
    uint32_t mg = (uint32_t)fminf(sqrtf(d2) * 1000.0f, 65535.0f), sh = (uint32_t)fminf(fabsf(mag - 1.0f) * 1000.0f, 65535.0f);
    if (mg > maxTilt) LowPower.deepSleepMemoryWrite(kWTilt, maxTilt = mg);
    if (sh > maxShake) LowPower.deepSleepMemoryWrite(kWShake, maxShake = sh);
    if (jolt) LowPower.deepSleepMemoryWrite(kWAlarms, ++early);
    uint32_t code = shaken ? 1 : (!lowBat && turned) ? 2 : 0;
    if (code) { LowPower.deepSleepMemoryWrite(kWhyAddr, code << 24 | (uint32_t)imu::lastSrc() << 16 | mg); wake(1); }
  }
}

}  // namespace power
