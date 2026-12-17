// MagicWand v2 TEST build — v2 plus diagnostics (reset cause, sleep breadcrumbs, SET poll, boot reason in INFO). Not for wands people use.
// Arduino IDE: board "Seeed Studio XIAO MG24 (Sense)", Tools > Protocol stack > BLE (Silabs).
#include <Arduino.h>
#include <em_gpio.h>
#include <WatchdogTimer.h>
#include <ctype.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "ble.h"
#include "config.h"
#include "fx.h"
#include "imu.h"
#include "ir.h"
#include "ota.h"
#include "power.h"
#include "spells.h"
#include "store.h"

static spells::Reader reader;
static char name[24];
static const char* wakeWhy = "reset";
static bool practice = false, imuOk = false;
static uint8_t streaming = 0;
static bool extraSpells = false;   // test build: Hook, Arch, Lunge
static int learnSlot = -1;
static char learnName[16];
static uint32_t nextSampleUs = 0, lastActivity = 0, cooldownUntil = 0, lastBat = 0, restartAt = 0;
static uint8_t restartWhy = 0;
// First-use setup (the app's welcome steps): CAL up = "point the tip at the sky and hold still";
// CAL ring = "turn the wand until the light is on top and hold still". The wand takes the reading
// itself once it has been still for 0.8 s; 15 s to do it.
static uint8_t calMode = 0;   // 0 none, 1 up, 2 ring
static uint32_t calUntil = 0;
static float calStill = 0;
static spells::V3 calAcc = {0, 0, 0};
static int calN = 0;   // test build: told on the next BOOT line (power::kRestart*)
static uint16_t dur[IR_MAX_DUR];
static store::RingPrefs ring = {0xA6, 0, RING_LEDS, 0, 1, {0, 0, 0}, {0, 0, 0}};   // test build: LED ring type + which LED faces up

static void out(const char* s) { ble::out(s); }
// float as text without printf %f (the core's printf has none): f(-0.5, 3) = "-0.500"
static const char* f(float v, int dec) {
  static char b[4][16];
  static int k = 0;
  char* o = b[k++ & 3];
  long sc = dec == 3 ? 1000 : dec == 2 ? 100 : 10;
  long x = lroundf(fabsf(v) * sc);
  snprintf(o, 16, "%s%ld.%0*ld", v < 0 && x ? "-" : "", x / sc, dec, x % sc);
  return o;
}

// ------------------------------------------------------------------ IR
static void sendSlot(int slot) {
  for (int hops = 0; slot >= 0 && slot < IR_SLOTS && hops < IR_SLOTS; hops++) {
    const CodeHdr& h = store::code(slot);
    if (!h.khz) return;
    int n = store::loadCode(slot, dur, IR_MAX_DUR);
    if (hops) delay(IR_CHAIN_GAP_MS);
    ir::send(h.khz, dur, n);
    slot = (int)h.next - 1;
  }
}

static void cast(uint8_t spell) {
  int slot = cfg.bind[spell] == 255 ? -1 : cfg.bind[spell];
  bool sent = slot >= 0 && store::code(slot).khz;
  if (sent) { fx::off(); sendSlot(slot); delay(40); }   // IR first (motor and IR LED never pull current together), then let the supply settle
  fx::play(fx::kCast, sent);   // the tick means "code sent": no code, no tick
  ble::outf("CAST %s %d %d", spells::name(spell), slot, sent);
  cooldownUntil = millis() + COOLDOWN_MS;
}

// ------------------------------------------------------------------ INFO
static void info() {
  static char b[2200];
  float v = power::volts();
  int p = snprintf(b, sizeof(b), "INFO {\"name\":\"%s\",\"fw\":\"%s\",\"uid\":\"%08lX%08lX\",\"boot\":\"%s\",\"bat\":%d,\"volts\":%s,"
                   "\"axis\":[%s,%s,%s],\"sens\":%d,\"sleep\":%d,\"poll\":%d,\"volume\":%d,\"light\":%d,\"motor\":%d,\"chip\":\"%s\",\"leds\":%d,\"ringcal\":%d,\"extra\":%d,\"ota\":1,\"bind\":{",
                   name, FW_VERSION, (unsigned long)(getDeviceUniqueId() >> 32), (unsigned long)getDeviceUniqueId(), wakeWhy, power::percent(v), f(v, 2),
                   f(cfg.axis[0], 3), f(cfg.axis[1], 3), f(cfg.axis[2], 3), cfg.sens, cfg.sleepS, cfg.pollMs, cfg.volume, cfg.light, cfg.motor, fx::chipName(fx::ringChip()), fx::ringLeds(), ring.cal, extraSpells);
  for (int s = 0; s < spells::kNumSpells; s++)
    p += snprintf(b + p, sizeof(b) - p, "%s\"%s\":%d", s ? "," : "", spells::name(s), cfg.bind[s] == 255 ? -1 : cfg.bind[s]);
  p += snprintf(b + p, sizeof(b) - p, "},\"codes\":[");
  for (int i = 0; i < IR_SLOTS; i++) {
    const CodeHdr& h = store::code(i);
    p += snprintf(b + p, sizeof(b) - p, "%s{\"n\":\"%s\",\"k\":%u,\"l\":%u,\"x\":%d}", i ? "," : "", h.name, h.khz, h.n, (int)h.next - 1);
  }
  snprintf(b + p, sizeof(b) - p, "]}");
  out(b);
}

// ------------------------------------------------------------------ protocol
static int parseDurations(char* s, uint16_t* d, int max) {
  int n = 0;
  for (char* t = strtok(s, ","); t && n < max; t = strtok(nullptr, ",")) d[n++] = (uint16_t)atoi(t);
  return n;
}
static bool validSlot(int s) { return s >= 0 && s < IR_SLOTS; }
static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

// Going to sleep: a quick blue fade (no sound), then asleep.
static void goToSleep(const char* why) {
  out(why);
  fx::play(fx::kSleep);
  for (uint32_t t0 = millis(); fx::busy() && millis() - t0 < 600;) { fx::update(); WatchdogTimer.feed(); }
  power::sleep(cfg.axis, cfg.sens, cfg.pollMs);
}

static void handle(char* line) {
  lastActivity = millis();
  char* save = nullptr;
  char* cmd = strtok_r(line, " ", &save);
  if (!cmd) return;
  char* a1 = strtok_r(nullptr, " ", &save);
  char* a2 = strtok_r(nullptr, " ", &save);
  int i1 = a1 ? atoi(a1) : -1;

  if (!strcmp(cmd, "HELLO")) return info();
  if (!strcmp(cmd, "BOOT")) return ble::outf("BOOT %s %s %s%s", name, FW_VERSION, wakeWhy, imuOk ? "" : " (IMU not answering)");   // the start-up line again (test build)
  if (!strcmp(cmd, "IMU")) {   // test build: the sensor's setup and one reading. Awake should be "48 4C 00 00", about 1000 mg, gyro near 0
    uint8_t xl, g, c6, tap; imu::regs(xl, g, c6, tap);
    spells::V3 a = {0, 0, 0}, w = {0, 0, 0};
    bool ok = imuOk && imu::read(a, w);
    return ble::outf("IMU setup %02X %02X %02X %02X%s | acc %d mg (%d %d %d) | gyro %d %d %d deg/s%s", xl, g, c6, tap, imuOk ? "" : " (not started)",
                     (int)(sqrtf(a.x * a.x + a.y * a.y + a.z * a.z) * 1000), (int)(a.x * 1000), (int)(a.y * 1000), (int)(a.z * 1000),
                     (int)w.x, (int)w.y, (int)w.z, ok ? "" : " (read failed)");
  }
  if (!strcmp(cmd, "OTA")) { char* a3 = strtok_r(nullptr, " ", &save); return ota::command(a1, a2, a3); }   // firmware update (ota.h)
  if (!strcmp(cmd, "STREAM")) { streaming = (i1 == 1 || i1 == 2) ? i1 : 0; return ble::outf("OK STREAM %d", streaming); }   // 1: 50 Hz averaged, 2: every 100 Hz sample (recorder)
  if (!strcmp(cmd, "PRACTICE")) { practice = i1 == 1; return ble::outf("OK PRACTICE %d", practice); }
  if (!strcmp(cmd, "BAT")) { float v = power::volts(); return ble::outf("BAT %d %s", power::percent(v), f(v, 2)); }
  if (!strcmp(cmd, "SLEEP")) goToSleep("SLEEP requested");
  if (!strcmp(cmd, "RESET")) {
    if (!a1 || strcmp(a1, "yes")) return out("ERR RESET yes");
    store::factory();
    out("OK RESET");
    restartAt = millis() + 200; restartWhy = power::kRestartCmd;
    return;
  }
  if (!strcmp(cmd, "CAL")) {   // CAL up | CAL ring | CAL off
    if (a1 && !strcmp(a1, "off")) { calMode = 0; fx::off(); return out("OK CAL off"); }
    if (a1 && !strcmp(a1, "up")) calMode = 1;
    else if (a1 && !strcmp(a1, "ring")) { calMode = 2; fx::pixel(0, 0xFF6A00, 15000); }
    else return out("ERR CAL up|ring|off");
    calUntil = millis() + 15000; calStill = 0; calAcc = {0, 0, 0}; calN = 0;
    lastActivity = millis();
    return ble::outf("OK CAL %s: %s", a1, calMode == 1 ? "point the tip at the sky and hold still" : "turn the wand until the lit LED is on top, hold it level and still");
  }
  if (!strcmp(cmd, "LINKLOG")) return ble::linkLog();   // test build: why the last links closed
  if (!strcmp(cmd, "RINGCAL")) {   // test build: RINGCAL <k> = "LED k faces up now" (do 0, then another one)
    if (!a1 || i1 < 0 || i1 >= fx::ringLeds()) return out("ERR RINGCAL <led>");
    int8_t dir;
    int r = fx::calibrateUp(i1, ring.led0, dir);
    if (r == -1) return out("ERR RINGCAL: hold the wand level (not upright)");
    if (r == -2) return out("ERR RINGCAL: do LED 0 first");
    ring.dir = dir; ring.cal = 1;
    store::saveRing(ring);
    return ble::outf("OK RINGCAL %d dir %d", i1, dir);
  }
  if (!strcmp(cmd, "RING")) {   // test build: RING <led> <rrggbb> [ms] | RING up <rrggbb> [ms] | RING off
    if (a1 && !strcmp(a1, "off")) { fx::off(); return out("OK RING off"); }
    if (a1 && !strcmp(a1, "up")) {
      char* a3 = strtok_r(nullptr, " ", &save);
      fx::followUp(a2 ? strtoul(a2, nullptr, 16) : 0xFF6A00, a3 ? (uint16_t)clampi(atoi(a3), 200, 30000) : 10000);
      return ble::outf("OK RING up (LED %d now)", fx::upLed());
    }
    char* a3 = strtok_r(nullptr, " ", &save);
    if (i1 < 0 || i1 >= fx::ringLeds() || !a2) return out("ERR RING <led> <rrggbb> [ms] | RING off");
    uint16_t ms = a3 ? (uint16_t)clampi(atoi(a3), 50, 10000) : 1500;
    fx::pixel(i1, strtoul(a2, nullptr, 16), ms);
    return ble::outf("OK RING %d %s %u", i1, a2, ms);
  }
  if (!strcmp(cmd, "TEST")) {
    int f = a1 ? fx::fromName(a1) : -1;
    if (f < 0) return out("ERR TEST cast|ready|wake|error|learned|lowbat|buzz");
    fx::play((fx::Fx)f);
    return ble::outf("OK TEST %s", a1);
  }
  if (!strcmp(cmd, "SET")) {
    if (!a1 || !a2) return out("ERR SET <key> <value>");
    if (!strcmp(a1, "axis")) {
      char* a3 = strtok_r(nullptr, " ", &save);
      char* a4 = strtok_r(nullptr, " ", &save);
      if (!a3 || !a4) return out("ERR SET axis x y z");
      float x = atof(a2), y = atof(a3), z = atof(a4), n = sqrtf(x * x + y * y + z * z);
      if (n < 0.5f) return out("ERR SET axis");
      cfg.axis[0] = x / n; cfg.axis[1] = y / n; cfg.axis[2] = z / n;
      reader.setAxis({cfg.axis[0], cfg.axis[1], cfg.axis[2]});
      fx::setAxis(cfg.axis[0], cfg.axis[1], cfg.axis[2]);
    } else if (!strcmp(a1, "extra")) {   // test build: Hook, Arch, Lunge on/off (off by default, not saved yet)
      extraSpells = atoi(a2) == 1;
      reader.setExtra(extraSpells);
    } else if (!strcmp(a1, "sens")) {
      cfg.sens = clampi(atoi(a2), 1, 10);
      reader.setSens(cfg.sens);
    } else if (!strcmp(a1, "sleep")) {
      cfg.sleepS = clampi(atoi(a2), 20, 600);
    } else if (!strcmp(a1, "poll")) {   // asleep: ms between motion checks (100-2000)
      cfg.pollMs = clampi(atoi(a2), 100, 2000);
    } else if (!strcmp(a1, "volume") || !strcmp(a1, "light") || !strcmp(a1, "motor")) {
      int v = clampi(atoi(a2), 0, 100);
      if (a1[0] == 'v') cfg.volume = v; else if (a1[0] == 'l') cfg.light = v; else cfg.motor = v ? 1 : 0;
      fx::set(cfg.volume, cfg.light, cfg.motor);
    } else if (!strcmp(a1, "chip") || !strcmp(a1, "leds")) {   // test build: LED ring type
      int c = fx::ringChip(), n = fx::ringLeds();
      if (a1[0] == 'c') { c = fx::chipFromName(a2); if (c < 0) return out("ERR SET chip grb|grbw|grb16"); }
      else n = clampi(atoi(a2), 1, RING_MAX_LEDS);
      fx::setRing(c, n);
      ring.chip = c; ring.leds = n;
      store::saveRing(ring);
      return ble::outf("OK SET %s %s", a1, a2);
    } else if (!strcmp(a1, "name")) {
      if (!strncasecmp(a2, NAME_PREFIX "-", sizeof(NAME_PREFIX))) a2 += sizeof(NAME_PREFIX);   // "Wand-Phoenix" -> "Phoenix": the prefix is added back
      size_t n = strlen(a2);
      if (!n || n > 15) return out("ERR SET name: 1-15 of A-Z a-z 0-9 -");
      for (size_t k = 0; k < n; k++) if (!isalnum((unsigned char)a2[k]) && a2[k] != '-') return out("ERR SET name: 1-15 of A-Z a-z 0-9 -");
      strcpy(cfg.name, a2);
      restartAt = millis() + 300; restartWhy = power::kRestartName;   // advertise the new name
    } else {
      return out("ERR SET axis|sens|sleep|poll|volume|light|motor|chip|leds|name");
    }
    if (!store::saveSettings()) return out("ERR storage");
    return ble::outf("OK SET %s %s", a1, a2);
  }
  if (!strcmp(cmd, "BIND")) {
    int sp = a1 ? spells::fromName(a1) : -1;
    if (sp < 0 || !a2) return out("ERR BIND <spell> <slot|->");
    int slot = !strcmp(a2, "-") ? 255 : atoi(a2);
    if (slot != 255 && !validSlot(slot)) return out("ERR BIND slot");
    cfg.bind[sp] = slot;
    store::saveSettings();
    return ble::outf("OK BIND %s %s", spells::name(sp), a2);
  }
  if (!strcmp(cmd, "CODE")) {   // CODE <slot> <khz> <name> <d1,d2,...>
    char* nm = strtok_r(nullptr, " ", &save);
    char* ds = strtok_r(nullptr, " ", &save);
    if (!validSlot(i1) || !a2 || !nm || !ds) return out("ERR CODE <slot> <khz> <name> <d1,d2,...>");
    int n = parseDurations(ds, dur, IR_MAX_DUR);
    if (n < 2 || !store::saveCode(i1, nm, (uint16_t)atoi(a2), dur, n)) return out("ERR CODE");
    return ble::outf("OK CODE %d %d", i1, n);
  }
  if (!strcmp(cmd, "TRY")) {    // TRY <khz> <d1,d2,...>
    if (!a1 || !a2) return out("ERR TRY <khz> <d1,d2,...>");
    int n = parseDurations(a2, dur, IR_MAX_DUR);
    fx::off();
    ir::send((uint16_t)i1, dur, n);
    return out("OK TRY");
  }
  if (!strcmp(cmd, "CHAIN")) {
    if (!validSlot(i1) || !a2) return out("ERR CHAIN <slot> <next|->");
    int nx = !strcmp(a2, "-") ? -1 : atoi(a2);
    if (!store::setNext(i1, nx)) return out("ERR CHAIN");
    return ble::outf("OK CHAIN %d %d", i1, nx);
  }
  if (!strcmp(cmd, "CCLR")) {
    if (!validSlot(i1)) return out("ERR CCLR <slot>");
    store::clearCode(i1);
    store::saveSettings();
    return ble::outf("OK CCLR %d", i1);
  }
  if (!strcmp(cmd, "DUMPC")) {
    if (!validSlot(i1) || !store::code(i1).khz) return out("ERR DUMPC empty");
    static char b[IR_MAX_DUR * 6 + 64];
    const CodeHdr& h = store::code(i1);
    int n = store::loadCode(i1, dur, IR_MAX_DUR);
    int p = snprintf(b, sizeof(b), "CODE %d %u %s ", i1, h.khz, h.name);
    for (int k = 0; k < n && p < (int)sizeof(b) - 8; k++) p += snprintf(b + p, sizeof(b) - p, "%s%u", k ? "," : "", dur[k]);
    return out(b);
  }
  if (!strcmp(cmd, "SEND")) {
    if (!validSlot(i1) || !store::code(i1).khz) return out("ERR SEND empty");
    fx::off();
    sendSlot(i1);
    return ble::outf("OK SEND %d", i1);
  }
  if (!strcmp(cmd, "LEARN")) {
    if (!validSlot(i1)) return out("ERR LEARN <slot> [name]");
    learnSlot = i1;
    strncpy(learnName, a2 ? a2 : "Learned", sizeof(learnName) - 1);
    learnName[sizeof(learnName) - 1] = 0;
    ir::learnStart();
    return ble::outf("OK LEARN %d", i1);
  }
  ble::outf("ERR unknown %s", cmd);
}

// ------------------------------------------------------------------ setup / loop
void setup() {
  power::setupReached();
  // Antenna: the XIAO's RF switch must be powered (PB5 HIGH) and set to the board's own antenna (PB4 LOW).
  // Unpowered, the radio only leaks through it: about -95 dBm a metre away, and links drop at once.
  GPIO_PinModeSet(gpioPortB, 5, gpioModePushPull, 1);
  GPIO_PinModeSet(gpioPortB, 4, gpioModePushPull, 0);
  power::early(1);
  // Watchdog first: if anything below freezes (it did once after waking from sleep, Dec 12), the wand restarts
  // by itself instead of staying dead until USB is plugged in.
  WatchdogTimer.begin(WDOG_PERIOD_4_S);
  power::early(2);
  ir::off();
  power::early(3);
  power::wakeChips();
  power::early(4);
  ble::serialStart();   // only with USB: on battery the bridge chip would pull our reset pin (restart loop)
  power::early(5);
  { static char why[900]; snprintf(why, sizeof(why), "%s%s%s", power::wakeReason(), power::lastStuck(), ble::linkBeforeStart()); wakeWhy = why; }
  power::stage(power::kStageStore);
  store::begin();
  WatchdogTimer.feed();
  // Always "Wand-<name>", so people spot it in any Bluetooth list; the app shows just "<name>"
  if (cfg.name[0]) snprintf(name, sizeof(name), strncasecmp(cfg.name, "Wand", 4) ? NAME_PREFIX "-%s" : "%s", cfg.name);
  else snprintf(name, sizeof(name), NAME_PREFIX "-%04X", (unsigned)(getDeviceUniqueId() & 0xFFFF));
  pinMode(PIN_USER_LED, OUTPUT); digitalWrite(PIN_USER_LED, HIGH);
  pinMode(PIN_VBAT_EN, OUTPUT); digitalWrite(PIN_VBAT_EN, LOW);
  pinMode(PIN_SWITCH, INPUT_PULLUP);
  power::stage(power::kStageFx);
  ir::begin();
  fx::begin(ir::timerIndex());
  fx::set(cfg.volume, cfg.light, cfg.motor);
  float v = 0;
  { // battery guard: too weak to start the radio? Don't (no brownout loop). Say "charge me" (two low beeps, red) so
    // the wand never looks dead, then sleep; a jolt or the switch tries again.
    if (power::tooWeakToStart(&v)) {
      char b[120];
      snprintf(b, sizeof(b), "BOOT battery too low to start (%d.%02d V, or restarting from brownouts): charge me.",
               (int)v, (int)(v * 100) % 100);
      if (ble::serialOn) Serial.println(b);
      fx::setBattery(v);
      fx::play(fx::kLowBat);
      for (uint32_t t0 = millis(); fx::busy() && millis() - t0 < 1000;) { fx::update(); WatchdogTimer.feed(); }
      fx::off();
      power::stage(power::kStageDone);
      power::sleep(cfg.axis, cfg.sens, cfg.pollMs, true);
    }
  }
  fx::setBattery(v);
  fx::play(v > 2.5f && v < LOW_BAT_V ? fx::kLowBat : fx::kWake);   // at once: the wand answers while Bluetooth starts
  if (!store::loadRing(ring)) ring = {0xA6, 0, RING_LEDS, 0, 1, {0, 0, 0}, {0, 0, 0}};
  fx::setRing(ring.chip, ring.leds);
  fx::setRingCal(ring.led0, ring.dir, ring.cal);
  fx::setAxis(cfg.axis[0], cfg.axis[1], cfg.axis[2]);
  power::stage(power::kStageImu);
  WatchdogTimer.feed();
  imuOk = imu::begin();
  if (!imuOk) { imu::off(); power::wakeChips(); imuOk = imu::begin(); }   // one more power cycle before giving up
  reader.setAxis({cfg.axis[0], cfg.axis[1], cfg.axis[2]});
  reader.setSens(cfg.sens);
  power::stage(power::kStageBle);
  WatchdogTimer.feed();
  ble::begin(name);
  WatchdogTimer.feed();
  power::stage(power::kStageDone);
  ble::outf("BOOT %s %s %s%s", name, FW_VERSION, wakeWhy, imuOk ? "" : " (IMU not answering)");
  lastActivity = millis();
  nextSampleUs = micros();
}

static void calStep(const spells::V3& acc, const spells::V3& gyro);
static void sample() {
  spells::V3 acc, gyro;
  if (!imuOk || !imu::read(acc, gyro)) return;
  if (gyro.x * gyro.x + gyro.y * gyro.y + gyro.z * gyro.z > 900) lastActivity = millis();   // > 30 deg/s
  static spells::V3 sa = {0, 0, 0}, sg = {0, 0, 0};
  static uint8_t half = 0;
  if (streaming) {   // R lines: mg, 0.1 deg/s; STREAM 1 = 50 Hz (average of two), STREAM 2 = 100 Hz + sample number
    sa = {sa.x + acc.x, sa.y + acc.y, sa.z + acc.z};
    sg = {sg.x + gyro.x, sg.y + gyro.y, sg.z + gyro.z};
    if (streaming == 2 || ++half == 2) {
      if (streaming == 2) { sa = {sa.x * 2, sa.y * 2, sa.z * 2}; sg = {sg.x * 2, sg.y * 2, sg.z * 2}; }   // one sample: same units
      static uint16_t seq = 0;   // STREAM 2 adds a sample number: the recorder sees dropped lines
      if (streaming == 2) ble::outf("R %d %d %d %d %d %d %u", (int)(sa.x * 500), (int)(sa.y * 500), (int)(sa.z * 500), (int)(sg.x * 5), (int)(sg.y * 5), (int)(sg.z * 5), seq++);
      else ble::outf("R %d %d %d %d %d %d", (int)(sa.x * 500), (int)(sa.y * 500), (int)(sa.z * 500), (int)(sg.x * 5), (int)(sg.y * 5), (int)(sg.z * 5));
      sa = sg = {0, 0, 0};
      half = 0;
    }
  }
  fx::setGravity(acc.x, acc.y, acc.z);
  if (calMode) { calStep(acc, gyro); return; }   // setting up: no spells
  spells::Event e = reader.update(acc, gyro, 1.0f / SAMPLE_HZ);
  if (learnSlot >= 0) return;   // aiming a remote: no spells
  if (e.kind == spells::Event::kReady) {
    if (!fx::busy()) fx::play(fx::kReady);
    out("READY");
  } else if (e.kind == spells::Event::kMove && millis() >= cooldownUntil) {
    char sc[48] = "";
    if (e.score < 9) snprintf(sc, sizeof(sc), " shape=%s %s next=%s %s", spells::name(e.best), f(e.score, 3), spells::name(e.next), f(e.nextScore, 3));
    ble::outf("SPELL %s %s path=%d turn=%d roll=%d thrust=%s%s", spells::name(e.spell), e.legs[0] ? e.legs : "-", (int)e.path,
              (int)e.turn, (int)e.roll, f(e.thrust, 2), sc);
    if (e.spell != spells::kNone && !practice) cast(e.spell);
  }
}

static void calStep(const spells::V3& acc, const spells::V3& gyro) {
  lastActivity = millis();
  if ((int32_t)(millis() - calUntil) >= 0) {
    ble::outf("CAL %s timeout", calMode == 1 ? "up" : "ring");
    calMode = 0; fx::off(); fx::play(fx::kError);
    return;
  }
  float gs = sqrtf(gyro.x * gyro.x + gyro.y * gyro.y + gyro.z * gyro.z), an = sqrtf(acc.x * acc.x + acc.y * acc.y + acc.z * acc.z);
  if (gs < 8 && fabsf(an - 1) < 0.06f) { calStill += 1.0f / SAMPLE_HZ; calAcc = {calAcc.x + acc.x, calAcc.y + acc.y, calAcc.z + acc.z}; calN++; }
  else { calStill = 0; calAcc = {0, 0, 0}; calN = 0; }
  if (calStill < 0.8f || !calN) return;
  spells::V3 g = {calAcc.x / calN, calAcc.y / calN, calAcc.z / calN};
  if (calMode == 1) {   // at rest the accelerometer reads "up": with the tip at the sky, that is the wand's axis
    float n = sqrtf(g.x * g.x + g.y * g.y + g.z * g.z);
    cfg.axis[0] = g.x / n; cfg.axis[1] = g.y / n; cfg.axis[2] = g.z / n;
    reader.setAxis({cfg.axis[0], cfg.axis[1], cfg.axis[2]});
    fx::setAxis(cfg.axis[0], cfg.axis[1], cfg.axis[2]);
    store::saveSettings();
    ble::outf("CAL up ok %s %s %s", f(cfg.axis[0], 3), f(cfg.axis[1], 3), f(cfg.axis[2], 3));
  } else {
    int8_t dir;
    for (int i = 0; i < 20; i++) fx::setGravity(g.x, g.y, g.z);   // settle the smoothed gravity on this pose
    int r = fx::calibrateUp(0, ring.led0, dir);
    if (r == -1) { calStill = 0; calAcc = {0, 0, 0}; calN = 0; return; }   // upright: wait for a level hold
    ring.cal = 1; ring.dir = dir;
    store::saveRing(ring);
    out("CAL ring ok");
  }
  calMode = 0;
  fx::off();
  fx::play(fx::kLearned);
}

static void pollSwitch() {
  static uint32_t downAt = 0;
  static bool down = false, armed = false, done = false;
  bool p = digitalRead(PIN_SWITCH) == LOW;
  if (!armed) { armed = !p; return; }   // held since boot (it woke us): wait for release
  if (p && !down) { down = true; done = false; downAt = millis(); }
  if (p && down && !done && millis() - downAt >= SWITCH_RESET_MS) {
    done = true;
    out("RESET switch");
    store::factory();
    fx::play(fx::kLearned);
    restartAt = millis() + 500; restartWhy = power::kRestartHold;
  }
  if (!p && down) {
    down = false;
    if (!done && millis() - downAt > 50) { restartAt = millis() + 50; restartWhy = power::kRestartTap; out("RESTART switch tap"); }   // tap: restart
  }
}

void loop() {
  WatchdogTimer.feed();
  static bool okMarked = false;
  if (!okMarked && millis() > 10000) { okMarked = true; power::startedOk(); }   // ran 10 s: not a brownout loop
  ble::poll();
  if (char* line = ble::readLine()) handle(line);
  if (ota::active()) {   // receiving new firmware: nothing else (no motion, no effects, no sleep)
    ota::poll();
    lastActivity = millis();
    return;
  }
  if ((int32_t)(micros() - nextSampleUs) >= 0) {
    nextSampleUs += 1000000 / SAMPLE_HZ;
    if ((int32_t)(micros() - nextSampleUs) > 50000) nextSampleUs = micros();   // fell behind: don't catch up
    sample();
  }
  if (learnSlot >= 0) {
    uint16_t khz;
    int n = ir::learnPoll(khz, dur, IR_MAX_DUR);
    if (n != 0) {
      if (n > 0 && store::saveCode(learnSlot, learnName, khz, dur, n)) { ble::outf("LEARN %d ok %u %d", learnSlot, khz, n); fx::play(fx::kLearned); }
      else { ble::outf("LEARN %d timeout", learnSlot); fx::play(fx::kError); }
      learnSlot = -1;
      lastActivity = millis();
    }
  }
  fx::update();
  pollSwitch();
  uint32_t now = millis();
  if (restartAt && now >= restartAt) { delay(50); power::restart(restartWhy); }
  if (ble::connected() && now - lastBat > 60000) { lastBat = now; float v = power::volts(); fx::setBattery(v); ble::outf("BAT %d %s", power::percent(v), f(v, 2)); }
  // Idle = no motion and no command from the page, connected or not (Dec 16). A link that died without the
  // radio noticing used to keep the wand awake for ever, deaf and not advertising: only a power cycle got it back.
  if (learnSlot < 0 && now - lastActivity > (uint32_t)cfg.sleepS * 1000) {
    goToSleep("SLEEP idle");
  }
}
