// ble.cpp — NUS on the native Silicon Labs stack (Tools > Protocol stack > BLE (Silabs)).
// sl_bt_on_event() runs in the stack's task: it only moves bytes and flags. Sending never waits
// for the app: a full queue drops the line.
#ifndef ARDUINO_SILABS_STACK_BLE_SILABS
#error "Select Tools > Protocol stack > BLE (Silabs)"
#endif
#include "ble.h"

#include <Arduino.h>
#include <em_gpio.h>
#include <sl_bluetooth.h>
#include <stdarg.h>
#include <string.h>

namespace ble {

// 6E40000x-B5A3-F393-E0A9-E50E24DCCA9E, little-endian
static const uuid_128 kSvc = {{0x9E, 0xCA, 0xDC, 0x24, 0x0E, 0xE5, 0xA9, 0xE0, 0x93, 0xF3, 0xA3, 0xB5, 0x01, 0x00, 0x40, 0x6E}};
static const uuid_128 kRx = {{0x9E, 0xCA, 0xDC, 0x24, 0x0E, 0xE5, 0xA9, 0xE0, 0x93, 0xF3, 0xA3, 0xB5, 0x02, 0x00, 0x40, 0x6E}};
static const uuid_128 kTx = {{0x9E, 0xCA, 0xDC, 0x24, 0x0E, 0xE5, 0xA9, 0xE0, 0x93, 0xF3, 0xA3, 0xB5, 0x03, 0x00, 0x40, 0x6E}};
static const uint16_t kMaxPayload = 244;
static const size_t kRing = 2048, kLine = 2048;

static char ring[kRing];
static volatile size_t head = 0, tail = 0;
static volatile bool booted = false, linkUp = false, subscribed = false, advFailed = false, stopping = false;
static volatile uint8_t conn = SL_BT_INVALID_CONNECTION_HANDLE;
static volatile uint16_t payload = 20;
static uint16_t rxHandle = 0, txHandle = 0;
static uint8_t advSet = 0xFF;
static bool started = false;
static char devName[24] = "Wand";
static char bleLine[kLine], serLine[kLine];
static size_t bleLen = 0, serLen = 0;

// Built by hand: the UART service is in the advertisement, so the app finds the wand by service whatever its name;
// the name ("Wand-Phoenix") goes in the scan response.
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
  if (!sc) sc = sl_bt_gattdb_add_service(s, sl_bt_gattdb_primary_service, SL_BT_GATTDB_ADVERTISED_SERVICE, 2, gapUuid, &gap);
  if (!sc) sc = sl_bt_gattdb_add_uuid16_characteristic(s, gap, SL_BT_GATTDB_CHARACTERISTIC_READ, 0, 0, nameUuid,
                                                         sl_bt_gattdb_fixed_length_value, len, len, (const uint8_t*)devName, &nameChar);
  if (!sc) sc = sl_bt_gattdb_start_service(s, gap);
  if (!sc) sc = sl_bt_gattdb_add_service(s, sl_bt_gattdb_primary_service, 0, sizeof(kSvc.data), kSvc.data, &nus);
  if (!sc) sc = sl_bt_gattdb_add_uuid128_characteristic(s, nus, SL_BT_GATTDB_CHARACTERISTIC_WRITE | SL_BT_GATTDB_CHARACTERISTIC_WRITE_NO_RESPONSE,
                                                          0, 0, kRx, sl_bt_gattdb_variable_length_value, kMaxPayload, 1, &zero, &rxHandle);
  if (!sc) sc = sl_bt_gattdb_add_uuid128_characteristic(s, nus, SL_BT_GATTDB_CHARACTERISTIC_NOTIFY, 0, 0, kTx,
                                                          sl_bt_gattdb_variable_length_value, kMaxPayload, 1, &zero, &txHandle);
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

void poll() {
  static uint32_t retryAt = 0, usbAt = 0;
  if (!serialOn && millis() - usbAt >= 1000) { usbAt = millis(); serialStart(); }   // USB plugged in later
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
    if (char* l = feed(c, bleLine, bleLen)) return l;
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
      if (++tries > 5 || !linkUp) return;   // queue full: drop the rest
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
  notify(buf, n + 1);
}

void outf(const char* fmt, ...) {
  char buf[400];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(buf, sizeof(buf), fmt, ap);
  va_end(ap);
  out(buf);
}

bool connected() { return started && linkUp; }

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
      break;
    case sl_bt_evt_connection_closed_id:
      if (evt->data.evt_connection_closed.connection != conn) break;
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
      if (a.connection != conn || a.attribute != rxHandle) break;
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
