// fx.cpp — see fx.h. Each effect = a few steps of {ms, buzzer Hz, ring colour, motor on}.
#include "fx.h"

#include <Arduino.h>
#include <em_cmu.h>
#include <em_gpio.h>
#include <em_timer.h>
#include <string.h>
#include <strings.h>

#include "config.h"

namespace fx {

struct Step { uint16_t ms, hz; uint32_t rgb; uint8_t motor; };
// The ring lights only for wake, ready and cast, two opposite LEDs (0 and 4): one faces you in any grip.
static const Step kWakeS[] = {{90, 880, 0x2050FF, 1}, {90, 1320, 0x2050FF, 0}, {80, 0, 0x102880, 0}};
static const Step kReadyS[] = {{120, 0, 0x806010, 0}};
static const Step kCastS[] = {{80, 1568, 0xFF9620, 1}, {80, 2093, 0xFF9620, 1}, {140, 2637, 0xFFC060, 0}};
static const Step kErrorS[] = {{120, 220, 0, 1}, {80, 0, 0, 0}, {160, 180, 0, 1}};
static const Step kLearnedS[] = {{90, 1047, 0, 0}, {60, 0, 0, 0}, {120, 1568, 0, 1}};
static const Step kLowBatS[] = {{80, 660, 0, 0}, {160, 0, 0, 0}, {80, 520, 0, 0}};
static const Step kBuzzS[] = {{150, 0, 0, 1}};
static const Step kSleepS[] = {{70, 0, 0x2050FF, 0}, {70, 0, 0x183CC0, 0}, {70, 0, 0x102880, 0}, {70, 0, 0x081440, 0}, {70, 0, 0x030818, 0}};   // going to sleep: quick blue fade, silent
struct Seq { const Step* s; uint8_t n; };
#define S(a) {a, (uint8_t)(sizeof(a) / sizeof(a[0]))}
static const Seq kSeq[kNum] = {S(kWakeS), S(kReadyS), S(kCastS), S(kErrorS), S(kLearnedS), S(kLowBatS), S(kBuzzS), S(kSleepS)};
static const char* const kNames[kNum] = {"wake", "ready", "cast", "error", "learned", "lowbat", "buzz", "sleep"};

static uint8_t vol = DEF_VOLUME, bright = DEF_LIGHT;
static bool motorOn = DEF_MOTOR;
static int cur = -1, step = 0;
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
static void ringFrame(uint32_t rgb) {
  uint8_t level = (uint16_t)RING_MAX_LEVEL * bright / 100;
  uint8_t r = ((rgb >> 16) & 255) * level / 255, g = ((rgb >> 8) & 255) * level / 255, b = (rgb & 255) * level / 255;
  if (!ringOn) {
    if (!(r | g | b)) return;
    digitalWrite(PIN_RING_DATA, LOW);
    digitalWrite(PIN_RING_PWR, HIGH);
    delayMicroseconds(1500);
    ringOn = true;
  }
  uint32_t c = SystemCoreClock / 1000000, t0h = c * 35 / 100, t1h = c * 80 / 100, tb = c * 130 / 100;
  noInterrupts();
  for (int i = 0; i < RING_LEDS; i++) {
    bool lit = RING_MAX_LIT >= 2 ? (i == 0 || i == RING_LEDS / 2) : i == 0;   // 0 and 4 on 8 LEDs
    uint8_t v[3] = {lit ? g : (uint8_t)0, lit ? r : (uint8_t)0, lit ? b : (uint8_t)0};
    for (int k = 0; k < 3; k++)
      for (int bit = 7; bit >= 0; bit--) {
        uint32_t s = DWT->CYCCNT;
        GPIO_PortOutSet(gpioPortA, 1u << 3);   // D8 = PA3
        uint32_t hi = (v[k] >> bit) & 1 ? t1h : t0h;
        while (DWT->CYCCNT - s < hi) {}
        GPIO_PortOutClear(gpioPortA, 1u << 3);
        while (DWT->CYCCNT - s < tb) {}
      }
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
  digitalWrite(PIN_MOTOR, s.motor && motorOn ? HIGH : LOW);
}

void begin(int irTimer) {
  pinMode(PIN_MOTOR, OUTPUT); digitalWrite(PIN_MOTOR, LOW);
  pinMode(PIN_RING_PWR, OUTPUT); pinMode(PIN_RING_DATA, OUTPUT); ringOff();
  GPIO_PinModeSet(gpioPortC, kBzPin, gpioModePushPull, 0);
  for (const Tmr& t : kTimers) if (t.idx != irTimer && bzSetup(t)) { bz = &t; break; }
}

void set(uint8_t volume, uint8_t light, bool motor) { vol = volume > 100 ? 100 : volume; bright = light > 100 ? 100 : light; motorOn = motor; }

void play(Fx f) {
  if (f >= kNum) return;
  cur = f; step = 0; stepAt = millis();
  apply(kSeq[f].s[0]);
}
bool busy() { return cur >= 0; }

void update() {
  if (cur < 0) return;
  const Seq& q = kSeq[cur];
  if (millis() - stepAt < q.s[step].ms) return;
  stepAt += q.s[step].ms;
  if (++step >= q.n) { off(); return; }
  apply(q.s[step]);
}

void off() {
  cur = -1;
  tone(0);
  ringOff();
  digitalWrite(PIN_MOTOR, LOW);
}

int fromName(const char* s) {
  for (int i = 0; i < kNum; i++) if (!strcasecmp(s, kNames[i])) return i;
  return -1;
}

}  // namespace fx
