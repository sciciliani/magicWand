// fx.cpp — see fx.h. Each effect = a few steps of {ms, buzzer Hz, ring colour, motor on}.
#include "fx.h"

#include <Arduino.h>
#include <em_cmu.h>
#include <em_gpio.h>
#include <em_timer.h>
#include <math.h>
#include <string.h>
#include <strings.h>

#include "config.h"

namespace fx {

struct Step { uint16_t ms, hz; uint32_t rgb; uint8_t motor; };
// Effects light the LED facing up (towards your eyes), found from gravity once the ring is calibrated
// (RINGCAL); before that, or with the wand upright, LEDs 0 and n/2.
// The motor never runs while the buzzer sings: its start-up current makes the tone click (Dec 12). So each
// effect buzzes first (or last), and the notes play on their own.
static const Step kWakeS[] = {{90, 0, 0x2050FF, 1}, {90, 880, 0x2050FF, 0}, {90, 1320, 0x2050FF, 0}, {80, 0, 0x102880, 0}};
static const Step kReadyS[] = {{140, 0, 0xFF6A00, 1}};   // silent step: a tiny tick says "ready to cast"
static const Step kCastS[] = {{90, 0, 0xFF6A00, 1}, {30, 0, 0xFF6A00, 0}, {70, 1568, 0xFF6A00, 0}, {70, 2093, 0xFF6A00, 0}, {140, 2637, 0xFF8C10, 0}};
static const Step kErrorS[] = {{120, 220, 0xFF0000, 0}, {80, 0, 0, 0}, {160, 180, 0xFF0000, 0}, {30, 0, 0, 0}, {120, 0, 0xFF0000, 1}};
static const Step kLearnedS[] = {{90, 1047, 0x00FF20, 0}, {60, 0, 0, 0}, {120, 1568, 0x00FF20, 0}, {30, 0, 0, 0}, {100, 0, 0x00FF20, 1}};
static const Step kLowBatS[] = {{80, 660, 0xFF2000, 0}, {160, 0, 0, 0}, {80, 520, 0xFF2000, 0}};
static const Step kBuzzS[] = {{150, 0, 0, 1}};
static const Step kSleepS[] = {{70, 0, 0x2050FF, 0}, {70, 0, 0x183CC0, 0}, {70, 0, 0x102880, 0}, {70, 0, 0x081440, 0}, {70, 0, 0x030818, 0}};   // going to sleep: quick blue fade, silent
struct Seq { const Step* s; uint8_t n; };
#define S(a) {a, (uint8_t)(sizeof(a) / sizeof(a[0]))}
static const Seq kSeq[kNum] = {S(kWakeS), S(kReadyS), S(kCastS), S(kErrorS), S(kLearnedS), S(kLowBatS), S(kBuzzS), S(kSleepS)};
static const char* const kNames[kNum] = {"wake", "ready", "cast", "error", "learned", "lowbat", "buzz", "sleep"};

static uint8_t vol = DEF_VOLUME, bright = DEF_LIGHT;
static bool motorOn = DEF_MOTOR;
// Motor guard (Dec 12). The coin motor hangs straight off D2 (red to D2, black to GND): ~60 mA from one pin and a
// kick-back every time it stops. So: short ticks only, never two close together, none while starting up, none on a
// weak battery. Off is always driven LOW (never left floating), so the coasting motor brakes through the pin.
static const uint16_t kMotorMaxMs = 30;      // long enough to feel a tick
static const uint16_t kMotorGapMs = 500;     // ticks at least 0.5 s apart ("ready" then "sent" both fit; 30 ms in 500 = 6% duty)
static uint32_t motorUntil = 0, motorFreeAt = 0;
static float battery = 4.0f;
static bool motorAllowed() { return motorOn && (battery < 2.5f || battery >= 3.5f) && (int32_t)(millis() - motorFreeAt) >= 0; }
static int cur = -1, step = 0;
static bool fxMotor = true;   // this effect may tick the motor
static uint32_t stepAt = 0;

// ---- buzzer: a TIMER's CC0 routed to PC0 (first one that really toggles the pin)
struct Tmr { TIMER_TypeDef* t; CMU_Clock_TypeDef clk; uint8_t idx; };
static const Tmr kTimers[] = {{TIMER3, cmuClock_TIMER3, 3}, {TIMER1, cmuClock_TIMER1, 1}, {TIMER2, cmuClock_TIMER2, 2}, {TIMER4, cmuClock_TIMER4, 4}};
static const Tmr* bz = nullptr;
static uint32_t bzHz = 0;
static bool bzClock = false;
static const uint8_t kBzPin = PIN_BUZZER;   // port C bit

static void bzClockOn(bool on) {   // only on a change: a timer register touched while unclocked faults
  if (!bz || on == bzClock) return;
  bzClock = on;
  if (on) { CMU_ClockEnable(bz->clk, true); }
  else { TIMER_Enable(bz->t, false); CMU_ClockEnable(bz->clk, false); }
}
static void tone(uint16_t hz) {
  if (!bz) return;
  if (!hz || !vol) {
    GPIO->TIMERROUTE_CLR[bz->idx].ROUTEEN = GPIO_TIMER_ROUTEEN_CC0PEN;
    GPIO_PinOutClear(gpioPortC, kBzPin);
    bzClockOn(false);
    return;
  }
  bzClockOn(true);
  uint32_t period = bzHz / hz;
  if (period < 4) period = 4;
  if (period > 65535) period = 65535;
  float a = vol / 100.0f;
  uint32_t on = (uint32_t)(period * 0.5f * a * a);   // duty sets the loudness
  if (on < 1) on = 1;
  TIMER_TopSet(bz->t, period - 1);
  TIMER_CompareSet(bz->t, 0, on);
  TIMER_CounterSet(bz->t, 0);
  TIMER_Enable(bz->t, true);
  GPIO->TIMERROUTE_SET[bz->idx].ROUTEEN = GPIO_TIMER_ROUTEEN_CC0PEN;
}
static bool bzSetup(const Tmr& t) {
  CMU_ClockEnable(t.clk, true);
  uint32_t f = CMU_ClockFreqGet(t.clk), div = 1;
  TIMER_Init_TypeDef init = TIMER_INIT_DEFAULT;
  init.enable = false;
  init.prescale = timerPrescale1;
  static const TIMER_Prescale_TypeDef kP[] = {timerPrescale1, timerPrescale2, timerPrescale4, timerPrescale8, timerPrescale16, timerPrescale32, timerPrescale64};
  for (int k = 0; k < 7; k++) { div = 1u << k; init.prescale = kP[k]; if (f / div / 150 <= 65535) break; }
  bzHz = f / div;
  TIMER_Init(t.t, &init);
  TIMER_InitCC_TypeDef cc = TIMER_INITCC_DEFAULT;
  cc.mode = timerCCModePWM;
  TIMER_InitCC(t.t, 0, &cc);
  GPIO->TIMERROUTE[t.idx].CC0ROUTE = ((uint32_t)gpioPortC << _GPIO_TIMER_CC0ROUTE_PORT_SHIFT) | ((uint32_t)kBzPin << _GPIO_TIMER_CC0ROUTE_PIN_SHIFT);
  // probe: 4 kHz for 3 ms, count edges read back
  uint32_t per = bzHz / 4000;
  TIMER_TopSet(t.t, per - 1); TIMER_CompareSet(t.t, 0, per / 2); TIMER_CounterSet(t.t, 0); TIMER_Enable(t.t, true);
  GPIO->TIMERROUTE_SET[t.idx].ROUTEEN = GPIO_TIMER_ROUTEEN_CC0PEN;
  int edges = 0;
  unsigned last = GPIO_PinInGet(gpioPortC, kBzPin);
  uint32_t t0 = micros();
  while (micros() - t0 < 3000 && edges < 12) { unsigned v = GPIO_PinInGet(gpioPortC, kBzPin); if (v != last) { edges++; last = v; } }
  GPIO->TIMERROUTE_CLR[t.idx].ROUTEEN = GPIO_TIMER_ROUTEEN_CC0PEN;
  GPIO_PinOutClear(gpioPortC, kBzPin);
  TIMER_Enable(t.t, false);
  CMU_ClockEnable(t.clk, false);
  return edges >= 6;
}

// ---- ring: WS2812B, power from a pin, data bit-banged with the cycle counter
static bool ringOn = false;
static uint8_t chip = 0, nLeds = RING_LEDS;   // test build: SET chip / SET leds
// ---- which LED faces up: gravity across the wand, compared with LED 0's outward direction
struct F3 { float x, y, z; };
static F3 axisA = {0, 1, 0}, led0 = {0, 0, 0}, grav = {0, 0, 1};
static int8_t ledDir = 1;        // +1: LED numbers go anticlockwise seen from the tip, -1: clockwise
static bool ringCal = false, follow = false;
static uint32_t followRgb = 0;
static float dot3(F3 a, F3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static F3 across(F3 v) { float k = dot3(v, axisA); return {v.x - k * axisA.x, v.y - k * axisA.y, v.z - k * axisA.z}; }
static F3 unit3(F3 v) { float n = sqrtf(dot3(v, v)); return n > 1e-6f ? F3{v.x / n, v.y / n, v.z / n} : F3{0, 0, 0}; }
static F3 cross3(F3 a, F3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
static float angleFromLed0(F3 u) {   // degrees, around the wand axis
  return atan2f(dot3(cross3(led0, u), axisA), dot3(led0, u)) * 57.2958f;
}
int upLed() {
  F3 u = across(grav);
  if (!ringCal || sqrtf(dot3(u, u)) < 0.4f) return -1;   // not calibrated, or wand upright
  float a = angleFromLed0(unit3(u)) * ledDir;
  int k = (int)lroundf(a / (360.0f / nLeds));
  return ((k % nLeds) + nLeds) % nLeds;
}
static uint32_t effectMask() {
  int k = upLed();
  if (k >= 0) return 1u << k;
  return RING_MAX_LIT >= 2 ? (1u << 0) | (1u << (nLeds / 2)) : 1u;   // LEDs 0 and n/2
}
void setAxis(float x, float y, float z) { axisA = unit3({x, y, z}); }
void setGravity(float x, float y, float z) { grav = {0.9f * grav.x + 0.1f * x, 0.9f * grav.y + 0.1f * y, 0.9f * grav.z + 0.1f * z}; }
void setRingCal(const float* l0, int8_t dir, bool ok) { led0 = unit3({l0[0], l0[1], l0[2]}); ledDir = dir < 0 ? -1 : 1; ringCal = ok; }
// RINGCAL k: "LED k faces up now". k = 0 sets LED 0's direction; any other k then sets which way the numbers go.
int calibrateUp(int k, float* l0, int8_t& dir) {
  F3 u = unit3(across(grav));
  if (sqrtf(dot3(u, u)) < 0.5f) return -1;   // wand upright: no "up" across it
  if (k == 0) { led0 = u; ringCal = true; }
  else {
    if (!ringCal) return -2;
    float a = angleFromLed0(u);
    ledDir = (a * (k <= nLeds / 2 ? 1 : -1)) >= 0 ? 1 : -1;
  }
  l0[0] = led0.x; l0[1] = led0.y; l0[2] = led0.z;
  dir = ledDir;
  return 0;
}
static uint32_t pixelUntil = 0;   // test build: a single LED lit by RING
static void ringFrame(uint32_t rgb, uint32_t mask = 0xFFFFFFFF) {
  if (mask == 0xFFFFFFFF) mask = effectMask();
  uint8_t level = (uint16_t)RING_MAX_LEVEL * bright / 100;
  auto sc = [&](uint32_t v) { return (uint8_t)(v ? (v * level + 254) / 255 : 0); };   // round up: a dim colour stays visible
  uint8_t r = sc((rgb >> 16) & 255), g = sc((rgb >> 8) & 255), b = sc(rgb & 255);
  if (!ringOn) {
    if (!(r | g | b)) return;
    digitalWrite(PIN_RING_DATA, LOW);
    digitalWrite(PIN_RING_PWR, HIGH);
    delayMicroseconds(1500);
    ringOn = true;
  }
  uint32_t c = SystemCoreClock / 1000000, t0h = c * 35 / 100, t1h = c * 80 / 100, tb = c * 130 / 100;
  noInterrupts();
  auto sendByte = [&](uint8_t v) {
    for (int bit = 7; bit >= 0; bit--) {
      uint32_t s = DWT->CYCCNT;
      GPIO_PortOutSet(gpioPortA, 1u << 3);   // D8 = PA3
      uint32_t hi = (v >> bit) & 1 ? t1h : t0h;
      while (DWT->CYCCNT - s < hi) {}
      GPIO_PortOutClear(gpioPortA, 1u << 3);
      while (DWT->CYCCNT - s < tb) {}
    }
  };
  for (int i = 0; i < nLeds; i++) {
    bool lit = (mask >> i) & 1;
    uint8_t v[3] = {lit ? g : (uint8_t)0, lit ? r : (uint8_t)0, lit ? b : (uint8_t)0};
    for (int k = 0; k < 3; k++) {
      sendByte(v[k]);
      if (chip == 2) sendByte(v[k]);   // grb16: 16 bits per colour, 0xAB -> 0xABAB
    }
    if (chip == 1) sendByte(0);        // grbw: white channel off
  }
  interrupts();
}
static void ringOff() {
  if (ringOn) ringFrame(0);
  digitalWrite(PIN_RING_DATA, LOW);
  digitalWrite(PIN_RING_PWR, LOW);
  ringOn = false;
}
static_assert(PIN_RING_DATA == D8, "ringFrame() writes PA3 directly");

static void apply(const Step& s) {
  tone(s.hz);
  if (s.rgb) ringFrame(s.rgb); else ringOff();
  if (s.motor && fxMotor && cur != kWake && !motorUntil && motorAllowed()) {
    digitalWrite(PIN_MOTOR, HIGH);
    motorUntil = millis() + kMotorMaxMs;
    motorFreeAt = millis() + kMotorGapMs;
  }
}

void begin(int irTimer) {
  pinMode(PIN_MOTOR, OUTPUT); digitalWrite(PIN_MOTOR, LOW);
  pinMode(PIN_RING_PWR, OUTPUT); pinMode(PIN_RING_DATA, OUTPUT); ringOff();
  GPIO_PinModeSet(gpioPortC, kBzPin, gpioModePushPull, 0);
  for (const Tmr& t : kTimers) if (t.idx != irTimer && bzSetup(t)) { bz = &t; break; }
}

void set(uint8_t volume, uint8_t light, bool motor) { vol = volume > 100 ? 100 : volume; bright = light > 100 ? 100 : light; motorOn = motor; }

void play(Fx f, bool motor) {
  if (f >= kNum) return;
  cur = f; step = 0; stepAt = millis(); fxMotor = motor;
  apply(kSeq[f].s[0]);
}
bool busy() { return cur >= 0; }

void tick() {
  if (cur >= 0 && kSeq[cur].s[step].hz) return;   // never under a tone: the start-up current makes it click
  if (motorUntil || !motorAllowed()) return;
  digitalWrite(PIN_MOTOR, HIGH);
  motorUntil = millis() + kMotorMaxMs;
  motorFreeAt = millis() + kMotorGapMs;
}

void pixel(int i, uint32_t rgb, uint16_t ms) {   // test build: one LED, nothing else
  off();
  if (i < 0 || i >= nLeds || !rgb) return;
  ringFrame(rgb, 1u << i);
  pixelUntil = millis() + (ms ? ms : 1);
}

void followUp(uint32_t rgb, uint16_t ms) {   // test build: keep lighting whichever LED faces up
  off();
  follow = true; followRgb = rgb;
  pixelUntil = millis() + ms;
}

void setBattery(float v) { battery = v; }

void update() {
  if (motorUntil && (int32_t)(millis() - motorUntil) >= 0) { motorUntil = 0; digitalWrite(PIN_MOTOR, LOW); }
  if (pixelUntil && (int32_t)(millis() - pixelUntil) >= 0) { pixelUntil = 0; follow = false; ringOff(); }
  if (follow) {
    static uint32_t last = 0;
    if (millis() - last >= 80) { last = millis(); int k = upLed(); ringFrame(followRgb, k >= 0 ? 1u << k : effectMask()); }
    return;
  }
  if (cur < 0) return;
  const Seq& q = kSeq[cur];
  if (millis() - stepAt < q.s[step].ms) return;
  stepAt += q.s[step].ms;
  if (++step >= q.n) { off(); return; }
  apply(q.s[step]);
}

void off() {
  cur = -1;
  pixelUntil = 0;
  follow = false;
  tone(0);
  ringOff();
  digitalWrite(PIN_MOTOR, LOW);
  motorUntil = 0;
}

static const char* const kChips[] = {"grb", "grbw", "grb16"};
void setRing(uint8_t c, uint8_t leds) {
  off();
  if (c < 3) chip = c;
  if (leds >= 1 && leds <= RING_MAX_LEDS) nLeds = leds;
}
uint8_t ringChip() { return chip; }
uint8_t ringLeds() { return nLeds; }
const char* chipName(uint8_t c) { return c < 3 ? kChips[c] : "?"; }
int chipFromName(const char* s) {
  for (int i = 0; i < 3; i++) if (!strcasecmp(s, kChips[i])) return i;
  return -1;
}

int fromName(const char* s) {
  for (int i = 0; i < kNum; i++) if (!strcasecmp(s, kNames[i])) return i;
  return -1;
}

}  // namespace fx
