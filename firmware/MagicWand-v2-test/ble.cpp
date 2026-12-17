// ble.cpp — NUS on the native Silicon Labs stack (Tools > Protocol stack > BLE (Silabs)).
// sl_bt_on_event() runs in the stack's task: it only moves bytes and flags. Sending never waits
// for the app: a full queue drops the line.
#ifndef ARDUINO_SILABS_STACK_BLE_SILABS
#error "Select Tools > Protocol stack > BLE (Silabs)"
#endif
#include "ble.h"

#include <Arduino.h>
#include <ArduinoLowPower.h>
#include <em_gpio.h>
#include <sl_bluetooth.h>
#include <stdarg.h>
#include <string.h>

namespace ble {

// 6E40000x-B5A3-F393-E0A9-E50E24DCCA9E, little-endian
static const uuid_128 kSvc = {{0x9E, 0xCA, 0xDC, 0x24, 0x0E, 0xE5, 0xA9, 0xE0, 0x93, 0xF3, 0xA3, 0xB5, 0x01, 0x00, 0x40, 0x6E}};
static const uuid_128 kRx = {{0x9E, 0xCA, 0xDC, 0x24, 0x0E, 0xE5, 0xA9, 0xE0, 0x93, 0xF3, 0xA3, 0xB5, 0x02, 0x00, 0x40, 0x6E}};
static const uuid_128 kTx = {{0x9E, 0xCA, 0xDC, 0x24, 0x0E, 0xE5, 0xA9, 0xE0, 0x93, 0xF3, 0xA3, 0xB5, 0x03, 0x00, 0x40, 0x6E}};
static const uuid_128 kOtaData = {{0x9E, 0xCA, 0xDC, 0x24, 0x0E, 0xE5, 0xA9, 0xE0, 0x93, 0xF3, 0xA3, 0xB5, 0x04, 0x00, 0x40, 0x6E}};   // 6E400004
static const uint16_t kMaxPayload = 244;
static const size_t kRing = 2048, kLine = 2048;

static char ring[kRing];
static volatile size_t head = 0, tail = 0;
static volatile bool booted = false, linkUp = false, subscribed = false, advFailed = false, stopping = false;
static volatile uint8_t conn = SL_BT_INVALID_CONNECTION_HANDLE;
static volatile uint16_t payload = 20;
static uint16_t rxHandle = 0, txHandle = 0, otaHandle = 0;
static const size_t kOtaRing = 12288;           // firmware-update bytes, event task -> loop (the app keeps <= 6 KB in flight)
static uint8_t otaRing[kOtaRing];
static volatile size_t otaHead = 0, otaTail = 0;
static volatile uint32_t otaLost = 0;
static uint8_t advSet = 0xFF;
static bool started = false;
static char devName[24] = "Wand";
static char bleLine[kLine], serLine[kLine];

// ---- test build: link log. The stack's task only stores numbers; poll() prints and keeps them.
// Every close prints "LINK closed ..." and stays in a list of the last 6 (LINKLOG). The link state is
// also kept in backup RAM (words 16-21), so a restart while connected shows on the next BOOT line.
struct LinkRec { uint32_t at, secs, rxLines, txLines, dropped, sinceRx, gapMax; uint16_t reason, interval, timeout; int8_t rssi; };
static const int kRecs = 6;
static LinkRec recs[kRecs];
static int nRecs = 0;
static volatile uint16_t closeReason = 0, cInterval = 0, cLatency = 0, cTimeout = 0;
static volatile bool closedFlag = false, openedFlag = false, paramsFlag = false;
static uint32_t openAt = 0, rxLines = 0, txLines = 0, dropped = 0, lastRxAt = 0, lastLoopAt = 0, gapMax = 0;
static int8_t rssiNow = 0, rssiMin = 0;
static const uint32_t kLinkAddr = 16, kLinkMagic = 0x4C494E4B;   // "LINK"; 17 = up, 18 = secs, 19 = rssi, 20 = dropped, 21 = gapMax

static const char* reasonName(uint16_t r) {
  switch (r) {
    case 0x1008: return "supervision timeout: radio lost (range, body, or the wand stopped answering)";
    case 0x1013: return "closed by the computer/page";
    case 0x1016: return "closed by the wand";
    case 0x1022: return "link-layer timeout";
    case 0x103E: return "failed to set up";
    case 0x101F: return "unspecified error";
    case 0x103D: return "MIC failure";
    case 0x1028: return "instant passed";
    default: return "other";
  }
}
static size_t bleLen = 0, serLen = 0;

// Advertising packet: flags + the UART service (21 of 31 bytes), so phones and pages find the wand by service.
// Scan response: the full name ("Wand-Phoenix", up to 20 characters). Built by hand: the stack's own generator
// may leave the 128-bit service out when the name is long.
static sl_status_t advertise() {
  uint8_t adv[31], rsp[31];
  size_t a = 0, r = 0;
  adv[a++] = 2; adv[a++] = 0x01; adv[a++] = 0x06;                       // flags: general discoverable, LE only
  adv[a++] = 17; adv[a++] = 0x07; memcpy(adv + a, kSvc.data, 16); a += 16; // complete list of 128-bit services
  size_t n = strlen(devName); if (n > 29) n = 29;
  rsp[r++] = (uint8_t)(n + 1); rsp[r++] = 0x09; memcpy(rsp + r, devName, n); r += n;   // complete local name
  sl_status_t sc = sl_bt_legacy_advertiser_set_data(advSet, sl_bt_advertiser_advertising_data_packet, a, adv);
  if (sc == SL_STATUS_OK) sc = sl_bt_legacy_advertiser_set_data(advSet, sl_bt_advertiser_scan_response_packet, r, rsp);
  return sc == SL_STATUS_OK ? sl_bt_legacy_advertiser_start(advSet, sl_bt_advertiser_connectable_scannable) : sc;
}

static void setUp() {
  if (started || !booted) return;
  uint16_t s = 0, gap = 0, nameChar = 0, nus = 0;
  const uint8_t zero = 0, gapUuid[] = {0x00, 0x18};
  const sl_bt_uuid_16_t nameUuid = {{0x00, 0x2A}};
  uint16_t len = (uint16_t)strlen(devName);
  sl_status_t sc = sl_bt_gattdb_new_session(&s);
  if (!sc) sc = sl_bt_gattdb_add_service(s, sl_bt_gattdb_primary_service, 0, 2, gapUuid, &gap);
  if (!sc) sc = sl_bt_gattdb_add_uuid16_characteristic(s, gap, SL_BT_GATTDB_CHARACTERISTIC_READ, 0, 0, nameUuid,
                                                         sl_bt_gattdb_fixed_length_value, len, len, (const uint8_t*)devName, &nameChar);
  if (!sc) sc = sl_bt_gattdb_start_service(s, gap);
  // The UART service is in the advertisement, so pages find the wand by service whatever its name ("Phoenix")
  if (!sc) sc = sl_bt_gattdb_add_service(s, sl_bt_gattdb_primary_service, SL_BT_GATTDB_ADVERTISED_SERVICE, sizeof(kSvc.data), kSvc.data, &nus);
  if (!sc) sc = sl_bt_gattdb_add_uuid128_characteristic(s, nus, SL_BT_GATTDB_CHARACTERISTIC_WRITE | SL_BT_GATTDB_CHARACTERISTIC_WRITE_NO_RESPONSE,
                                                          0, 0, kRx, sl_bt_gattdb_variable_length_value, kMaxPayload, 1, &zero, &rxHandle);
  if (!sc) sc = sl_bt_gattdb_add_uuid128_characteristic(s, nus, SL_BT_GATTDB_CHARACTERISTIC_NOTIFY, 0, 0, kTx,
                                                          sl_bt_gattdb_variable_length_value, kMaxPayload, 1, &zero, &txHandle);
  if (!sc) sc = sl_bt_gattdb_add_uuid128_characteristic(s, nus, SL_BT_GATTDB_CHARACTERISTIC_WRITE | SL_BT_GATTDB_CHARACTERISTIC_WRITE_NO_RESPONSE,
                                                          0, 0, kOtaData, sl_bt_gattdb_variable_length_value, kMaxPayload, 1, &zero, &otaHandle);
  if (!sc) sc = sl_bt_gattdb_start_service(s, nus);
  if (!sc) sc = sl_bt_gattdb_commit(s);
  if (sc) { if (s) sl_bt_gattdb_abort(s); return; }   // retried from poll()
  uint16_t mtu;
  sl_bt_gatt_server_set_max_mtu(kMaxPayload + 3, &mtu);
  int16_t pmin, pmax;
  sl_bt_system_set_tx_power(0, 100, &pmin, &pmax);   // up to +10 dBm: the body blocks 2.4 GHz
  sc = sl_bt_advertiser_create_set(&advSet);
  if (!sc) sc = sl_bt_advertiser_set_timing(advSet, 320, 320, 0, 0);   // 200 ms
  if (!sc) sc = advertise();
  advFailed = sc != SL_STATUS_OK;
  started = true;
}

void begin(const char* name) {
  strncpy(devName, name, sizeof(devName) - 1);
  setUp();
}

static void linkPoll() {
  uint32_t now = millis();
  if (linkUp && lastLoopAt && now - lastLoopAt > gapMax) gapMax = now - lastLoopAt;   // the main loop stalled this long
  lastLoopAt = now;
  if (openedFlag) {
    openedFlag = false;
    openAt = now; rxLines = txLines = dropped = gapMax = 0; lastRxAt = now; rssiNow = rssiMin = 0;
    LowPower.deepSleepMemoryWrite(kLinkAddr, kLinkMagic);
    LowPower.deepSleepMemoryWrite(kLinkAddr + 1, 1);
    LowPower.deepSleepMemoryWrite(kLinkAddr + 2, 0);
    if (serialOn) Serial.println("LINK open");
  }
  if (paramsFlag) {
    paramsFlag = false;
    char b[96];
    snprintf(b, sizeof(b), "LINK params interval %u.%02u ms latency %u timeout %u ms", cInterval * 125 / 100, (cInterval * 125) % 100, cLatency, cTimeout * 10);
    if (serialOn) Serial.println(b);
  }
  static uint32_t lastTick = 0;
  if (linkUp && conn != SL_BT_INVALID_CONNECTION_HANDLE && now - lastTick >= 1000) {   // once a second: signal + breadcrumb
    lastTick = now;
    int8_t r;
    if (sl_bt_connection_get_median_rssi(conn, &r) == SL_STATUS_OK && r != 127) { rssiNow = r; if (!rssiMin || r < rssiMin) rssiMin = r; }
    LowPower.deepSleepMemoryWrite(kLinkAddr + 2, (now - openAt) / 1000);
    LowPower.deepSleepMemoryWrite(kLinkAddr + 3, (uint32_t)(int32_t)rssiNow);
    LowPower.deepSleepMemoryWrite(kLinkAddr + 4, dropped);
    LowPower.deepSleepMemoryWrite(kLinkAddr + 5, gapMax);
  }
  if (closedFlag) {
    closedFlag = false;
    LinkRec r = {now / 1000, (now - openAt) / 1000, rxLines, txLines, dropped, now - lastRxAt, gapMax, closeReason, cInterval, cTimeout, rssiNow};
    if (nRecs == kRecs) { memmove(recs, recs + 1, sizeof(LinkRec) * (kRecs - 1)); nRecs--; }
    recs[nRecs++] = r;
    LowPower.deepSleepMemoryWrite(kLinkAddr + 1, 0);
    if (serialOn) {
      char b[300];
      snprintf(b, sizeof(b), "LINK closed 0x%04X %s | up %lus, signal %d dBm (worst %d), page sent %lu lines (last %lu ms before), wand sent %lu, dropped %lu, loop stall max %lu ms",
               r.reason, reasonName(r.reason), (unsigned long)r.secs, r.rssi, rssiMin, (unsigned long)r.rxLines, (unsigned long)r.sinceRx,
               (unsigned long)r.txLines, (unsigned long)r.dropped, (unsigned long)r.gapMax);
      Serial.println(b);
    }
  }
}

// The last closes, oldest first (LINKLOG), and what backup RAM says about the link before this start.
void linkLog() {
  if (!nRecs) outf("LINKLOG none since start (%lus ago)", (unsigned long)(millis() / 1000));
  for (int i = 0; i < nRecs; i++) {
    const LinkRec& r = recs[i];
    outf("LINKLOG %d at %lus: 0x%04X %s | up %lus, signal %d dBm, page sent %lu (last %lu ms before), wand sent %lu, dropped %lu, stall %lu ms, interval %u.%02u ms, timeout %u ms",
         i, (unsigned long)r.at, r.reason, reasonName(r.reason), (unsigned long)r.secs, r.rssi, (unsigned long)r.rxLines, (unsigned long)r.sinceRx,
         (unsigned long)r.txLines, (unsigned long)r.dropped, (unsigned long)r.gapMax, r.interval * 125 / 100, (r.interval * 125) % 100, r.timeout * 10);
  }
}

// For the BOOT line: "" or " while connected 123s (signal -70 dBm, dropped 0, stall 12 ms)". Read once, then cleared.
const char* linkBeforeStart() {
  static char b[96];
  b[0] = 0;
  if (LowPower.deepSleepMemoryRead(kLinkAddr) == kLinkMagic && LowPower.deepSleepMemoryRead(kLinkAddr + 1))
    snprintf(b, sizeof(b), " while connected %lus (signal %d dBm, dropped %lu, stall %lu ms)", (unsigned long)LowPower.deepSleepMemoryRead(kLinkAddr + 2),
             (int)(int32_t)LowPower.deepSleepMemoryRead(kLinkAddr + 3), (unsigned long)LowPower.deepSleepMemoryRead(kLinkAddr + 4),
             (unsigned long)LowPower.deepSleepMemoryRead(kLinkAddr + 5));
  LowPower.deepSleepMemoryWrite(kLinkAddr, 0);
  return b;
}

void poll() {
  static uint32_t retryAt = 0, usbAt = 0;
  if (!serialOn && millis() - usbAt >= 1000) { usbAt = millis(); serialStart(); }   // USB plugged in later
  linkPoll();
  if (!started) { if (millis() >= retryAt) { retryAt = millis() + 1000; setUp(); } return; }
  if (advFailed && !linkUp && !stopping && millis() >= retryAt) {
    retryAt = millis() + 1000;
    if (advertise() == SL_STATUS_OK) advFailed = false;
  }
}

static char* feed(char c, char* buf, size_t& len) {
  if (c == '\r') return nullptr;
  if (c == '\n') { buf[len] = 0; len = 0; return buf; }
  if (len < kLine - 1) buf[len++] = c;
  return nullptr;
}

char* readLine() {
  while (tail != head) {
    char c = ring[tail];
    tail = (tail + 1) % kRing;
    if (char* l = feed(c, bleLine, bleLen)) { rxLines++; lastRxAt = millis(); return l; }
  }
  while (serialOn && Serial.available()) {
    int c = Serial.read();
    if (c < 0) break;
    if (char* l = feed((char)c, serLine, serLen)) return l;
  }
  return nullptr;
}

static void notify(const char* p, size_t n) {
  while (n > 0 && linkUp && subscribed) {
    size_t k = n < payload ? n : payload;
    int tries = 0;
    while (sl_bt_gatt_server_send_notification(conn, txHandle, k, (const uint8_t*)p) != SL_STATUS_OK)
      if (++tries > 5 || !linkUp) { if (linkUp) dropped++; return; }   // queue full: drop the rest
    p += k;
    n -= k;
  }
}

void out(const char* line) {
  if (serialOn) { Serial.print(line); Serial.print('\n'); }
  static char buf[kLine + 1];
  size_t n = strlen(line);
  if (n >= kLine) n = kLine - 1;
  memcpy(buf, line, n);
  buf[n] = '\n';
  if (linkUp && subscribed) txLines++;
  notify(buf, n + 1);
}

void outf(const char* fmt, ...) {
  static char buf[1100];   // static: the BOOT line of the test build is long
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(buf, sizeof(buf), fmt, ap);
  va_end(ap);
  out(buf);
}

bool connected() { return started && linkUp; }

size_t otaRead(uint8_t* dst, size_t max) {
  size_t n = 0, t = otaTail, h = otaHead;
  while (n < max && t != h) { dst[n++] = otaRing[t]; t = (t + 1) % kOtaRing; }
  otaTail = t;
  return n;
}
void otaClear() { otaTail = otaHead; otaLost = 0; }
bool otaDropped() { return otaLost != 0; }
uint16_t otaChunk() { return payload & ~3u; }

bool serialOn = false;
// The bridge's TX (our RX, PA09) idles high when it's powered. Read it with a pull-down: high = USB is there.
static bool usbThere() {
  GPIO_PinModeSet(gpioPortA, 9, gpioModeInputPull, 0);   // pull-down
  delayMicroseconds(100);
  bool on = GPIO_PinInGet(gpioPortA, 9);
  GPIO_PinModeSet(gpioPortA, 9, gpioModeDisabled, 0);
  return on;
}
void serialStart() {
  if (serialOn || !usbThere()) return;
  Serial.begin(115200);
  serialOn = true;
}

void end() {
  stopping = true;
  if (started) {
    if (conn != SL_BT_INVALID_CONNECTION_HANDLE) sl_bt_connection_close(conn);
    sl_bt_advertiser_stop(advSet);
    delay(50);
  }
  if (serialOn) Serial.end();
  serialOn = false;
  GPIO_PinModeSet(gpioPortA, 8, gpioModeDisabled, 0);   // TX: never drive the bridge while asleep
  GPIO_PinModeSet(gpioPortA, 9, gpioModeDisabled, 0);
}

static void onEvent(sl_bt_msg_t* evt) {
  switch (SL_BT_MSG_ID(evt->header)) {
    case sl_bt_evt_system_boot_id: booted = true; break;
    case sl_bt_evt_connection_opened_id:
      conn = evt->data.evt_connection_opened.connection;
      payload = 20; subscribed = false; linkUp = true;
      openedFlag = true;
      break;
    case sl_bt_evt_connection_parameters_id: {
      const sl_bt_evt_connection_parameters_t& p = evt->data.evt_connection_parameters;
      if (p.connection != conn) break;
      cInterval = p.interval; cLatency = p.latency; cTimeout = p.timeout; paramsFlag = true;
      break;
    }
    case sl_bt_evt_connection_closed_id:
      if (evt->data.evt_connection_closed.connection != conn) break;
      closeReason = evt->data.evt_connection_closed.reason; closedFlag = true;
      linkUp = false; subscribed = false; conn = SL_BT_INVALID_CONNECTION_HANDLE;
      tail = head;   // drop what the old link left unread
      if (!stopping && advertise() != SL_STATUS_OK) advFailed = true;
      break;
    case sl_bt_evt_gatt_mtu_exchanged_id: {
      uint16_t m = evt->data.evt_gatt_mtu_exchanged.mtu;
      uint16_t p = m > 3 ? m - 3 : 20;
      payload = p > kMaxPayload ? kMaxPayload : p;
      break;
    }
    case sl_bt_evt_gatt_server_characteristic_status_id: {
      const sl_bt_evt_gatt_server_characteristic_status_t& s = evt->data.evt_gatt_server_characteristic_status;
      if (s.characteristic == txHandle && s.status_flags == sl_bt_gatt_server_client_config)
        subscribed = (s.client_config_flags & sl_bt_gatt_server_notification) != 0;
      break;
    }
    case sl_bt_evt_gatt_server_attribute_value_id: {
      const sl_bt_evt_gatt_server_attribute_value_t& a = evt->data.evt_gatt_server_attribute_value;
      if (a.connection != conn) break;
      if (a.attribute == otaHandle && otaHandle) {
        size_t h = otaHead;
        for (uint8_t i = 0; i < a.value.len; i++) {
          size_t nx = (h + 1) % kOtaRing;
          if (nx == otaTail) { otaLost = otaLost + 1; break; }
          otaRing[h] = a.value.data[i];
          h = nx;
        }
        __sync_synchronize();
        otaHead = h;
        break;
      }
      if (a.attribute != rxHandle) break;
      size_t h = head;
      for (uint8_t i = 0; i < a.value.len; i++) {
        size_t nx = (h + 1) % kRing;
        if (nx == tail) break;
        ring[h] = (char)a.value.data[i];
        h = nx;
      }
      __sync_synchronize();
      head = h;
      break;
    }
    default: break;
  }
}

}  // namespace ble

void sl_bt_on_event(sl_bt_msg_t* evt) { ble::onEvent(evt); }
