// ir.cpp — see ir.h.
// TX: the carrier comes from the first TIMER1..4 whose CC0 really reaches PC6 (checked at boot by reading
// the pin back). Marks connect the timer to the pin, spaces disconnect it (pin falls back LOW). Edges are
// placed with the DWT cycle counter, interrupts off for the frame.
// RX: the TSMP98000 gives one falling edge per carrier cycle; edges closer than IR_JOIN_US are one mark.
#include "ir.h"

#include <Arduino.h>
#include <em_cmu.h>
#include <em_gpio.h>
#include <em_timer.h>
#include <string.h>

#include "config.h"

namespace ir {

static_assert(PIN_IR_LED <= D7 && PIN_IR_LED != D1, "IR LED must be on D0 or D2..D7 (port C)");
static const uint8_t kPin = PIN_IR_LED;
static uint32_t perUs = 39;   // cycle counter ticks per µs

struct Tmr { TIMER_TypeDef* t; CMU_Clock_TypeDef clk; uint8_t idx; };
static const Tmr kTimers[] = {{TIMER1, cmuClock_TIMER1, 1}, {TIMER2, cmuClock_TIMER2, 2}, {TIMER3, cmuClock_TIMER3, 3}, {TIMER4, cmuClock_TIMER4, 4}};
static const Tmr* tm = nullptr;
static uint32_t top = 0;

static inline uint32_t now() { return DWT->CYCCNT; }
static inline void markOn() { tm->t->CNT = top; GPIO->TIMERROUTE_SET[tm->idx].ROUTEEN = GPIO_TIMER_ROUTEEN_CC0PEN; }
static inline void markOff() { GPIO->TIMERROUTE_CLR[tm->idx].ROUTEEN = GPIO_TIMER_ROUTEEN_CC0PEN; }

static bool carrier(const Tmr& h, uint16_t khz) {
  CMU_ClockEnable(h.clk, true);
  uint32_t f = CMU_ClockFreqGet(h.clk), period = (f + khz * 500u) / (khz * 1000u);
  if (period < 20 || period > 65536) return false;
  TIMER_Init_TypeDef init = TIMER_INIT_DEFAULT;
  init.enable = false;
  TIMER_Init(h.t, &init);
  TIMER_InitCC_TypeDef cc = TIMER_INITCC_DEFAULT;
  cc.mode = timerCCModePWM;
  TIMER_InitCC(h.t, 0, &cc);
  top = period - 1;
  TIMER_TopSet(h.t, top);
  TIMER_CompareSet(h.t, 0, (period * IR_DUTY + 50) / 100);
  GPIO->TIMERROUTE[h.idx].CC0ROUTE = ((uint32_t)gpioPortC << _GPIO_TIMER_CC0ROUTE_PORT_SHIFT) | ((uint32_t)kPin << _GPIO_TIMER_CC0ROUTE_PIN_SHIFT);
  TIMER_Enable(h.t, true);
  return true;
}
static void carrierOff(const Tmr& h) {
  GPIO->TIMERROUTE_CLR[h.idx].ROUTEEN = GPIO_TIMER_ROUTEEN_CC0PEN;
  TIMER_Enable(h.t, false);
  CMU_ClockEnable(h.clk, false);
  GPIO_PinOutClear(gpioPortC, kPin);
}

void off() {
  GPIO_PinModeSet(gpioPortC, kPin, gpioModePushPull, 0);
  pinMode(PIN_IR_RX_PWR, OUTPUT);
  digitalWrite(PIN_IR_RX_PWR, LOW);
}

void begin() {
  off();
  pinMode(PIN_IR_RX, INPUT_PULLUP);
#if defined(DCB_DEMCR_TRCENA_Msk)
  DCB->DEMCR |= DCB_DEMCR_TRCENA_Msk;
#else
  CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
#endif
  DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
  perUs = SystemCoreClock / 1000000;
  for (const Tmr& h : kTimers) {   // which timer reaches the LED pin?
    if (!carrier(h, 38)) continue;
    tm = &h;
    markOn();
    int toggles = 0;
    unsigned last = GPIO_PinInGet(gpioPortC, kPin);
    uint32_t t0 = now();
    while (now() - t0 < 300 * perUs && toggles < 20) {
      unsigned v = GPIO_PinInGet(gpioPortC, kPin);
      if (v != last) { toggles++; last = v; }
    }
    carrierOff(h);
    if (toggles >= 10) break;
    tm = nullptr;
  }
}

int timerIndex() { return tm ? tm->idx : -1; }

void send(uint16_t khz, const uint16_t* d, int n) {
  if (!tm || n <= 0 || !carrier(*tm, khz ? khz : 38)) return;
  // one frame at a time with interrupts off; long spaces (> 20 ms, between repeats) with them on
  int i = 0;
  while (i < n) {
    noInterrupts();
    uint32_t t0 = now(), at = 0;
    int j = i;
    for (; j < n; j++) {
      bool mark = (j % 2) == 0;
      if (!mark && d[j] > 20000) break;
      if (mark) markOn(); else markOff();
      at += d[j] * perUs;
      while (now() - t0 < at) {}
    }
    markOff();
    interrupts();
    if (j < n) { delay(d[j] / 1000); delayMicroseconds(d[j] % 1000); j++; }
    i = j;
  }
  carrierOff(*tm);
}

// ---- learning
static const int kEdges = 2 * IR_MAX_DUR + 2;
static volatile uint32_t edges[kEdges];
static volatile int nEdges = 0;
static volatile bool inBurst = false;
static volatile uint32_t lastPulse = 0, perSum = 0, perN = 0, joinTicks = 0;
static uint32_t startMs = 0;
static bool listening = false;

static void onPulse() {
  uint32_t t = now();
  if (!inBurst) { if (nEdges < kEdges - 1) edges[nEdges++] = t; inBurst = true; }
  else {
    uint32_t dt = t - lastPulse;
    if (dt > joinTicks) {
      uint32_t per = perN ? perSum / perN : 0;
      if (nEdges < kEdges - 1) { edges[nEdges++] = lastPulse + per; edges[nEdges++] = t; }
    } else if (perN < 4000) { perSum += dt; perN++; }
  }
  lastPulse = t;
}

void learnStart() {
  digitalWrite(PIN_IR_RX_PWR, HIGH);
  delay(50);
  nEdges = 0; inBurst = false; perSum = perN = 0; joinTicks = IR_JOIN_US * perUs;
  attachInterrupt(digitalPinToInterrupt(PIN_IR_RX), onPulse, FALLING);
  startMs = millis();
  listening = true;
}

static void learnStop() {
  detachInterrupt(digitalPinToInterrupt(PIN_IR_RX));
  digitalWrite(PIN_IR_RX_PWR, LOW);
  listening = false;
}

int learnPoll(uint16_t& khz, uint16_t* d, int max) {
  if (!listening) return -1;
  noInterrupts();
  int n = nEdges;
  uint32_t last = lastPulse;
  interrupts();
  if (n == 0) {
    if (millis() - startMs > IR_LEARN_MS) { learnStop(); return -1; }
    return 0;
  }
  if (n < kEdges - 1 && now() - last < IR_END_US * perUs) return 0;
  learnStop();
  uint32_t per = perN ? perSum / perN : 0;
  if (inBurst && n < kEdges) edges[n++] = lastPulse + per;   // close the last mark
  int nd = n - 1;
  if (nd > max) nd = max;
  for (int i = 0; i < nd; i++) {
    uint32_t us = (edges[i + 1] - edges[i]) / perUs;
    d[i] = us > 65535 ? 65535 : (us < 1 ? 1 : us);
  }
  khz = (perN >= 20 && per) ? (uint16_t)((perUs * 1000UL + per / 2) / per) : 38;
  if (khz < 20 || khz > 60) khz = 38;
  return nd >= 8 ? nd : -1;
}

// ---- factory encoders
struct PD { uint16_t khz, hm, hs, mark, one, zero, gap; uint8_t reps; };
static const PD kPD[] = {{38, 9000, 4500, 560, 1690, 560, 40000, 1},    // NEC
                         {38, 4500, 4500, 560, 1690, 560, 47000, 1},    // Samsung32
                         {38, 4000, 4000, 500, 2000, 1000, 8000, 2}};   // RCA (12 bits + inverse)

int fromHex(Proto p, const char* hex, uint16_t* d, int max, uint16_t& khz) {
  const PD& t = kPD[p];
  int n = 0;
  khz = t.khz;
  for (int r = 0; r < t.reps; r++) {
    if (r && n < max) d[n++] = t.gap;
    if (n + 2 > max) return n;
    d[n++] = t.hm; d[n++] = t.hs;
    for (const char* c = hex; *c; c++) {
      int v = (*c >= '0' && *c <= '9') ? *c - '0' : ((*c | 32) >= 'a' && (*c | 32) <= 'f') ? (*c | 32) - 'a' + 10 : -1;
      if (v < 0) continue;
      for (int k = 3; k >= 0 && n + 2 <= max; k--) { d[n++] = t.mark; d[n++] = (v >> k) & 1 ? t.one : t.zero; }
    }
    if (n < max) d[n++] = t.mark;
  }
  return n;
}

int sony12(uint8_t cmd, uint8_t addr, uint16_t* d, int max, uint16_t& khz) {
  khz = 40;
  int n = 0;
  for (int r = 0; r < 3; r++) {
    uint32_t len = 2400;
    int f0 = n;
    if (r && n < max) d[n++] = 0;   // gap, filled below
    if (n < max) d[n++] = 2400;
    for (int b = 0; b < 12 && n + 2 <= max; b++) {
      bool one = b < 7 ? (cmd >> b) & 1 : (addr >> (b - 7)) & 1;
      d[n++] = 600; d[n++] = one ? 1200 : 600;
      len += 600 + (one ? 1200 : 600);
    }
    // frames start every 45 ms: the space before frame r makes up the rest
    if (r) d[f0] = (uint16_t)(45000 - len);
    (void)len;
  }
  return n;
}

}  // namespace ir
