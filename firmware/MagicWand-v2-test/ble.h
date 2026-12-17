// ble.h — text protocol over Nordic UART Service (native Silabs stack) and USB Serial.
#pragma once
#include <stddef.h>
#include <stdint.h>

namespace ble {
void begin(const char* name);
void poll();                 // every loop
char* readLine();            // a complete line from BLE or Serial, or nullptr
void out(const char* line);  // to Serial and, if the app listens, to BLE
void outf(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
bool connected();
void end();                  // before sleep
// USB serial only when the USB bridge chip (SAMD11) is powered, i.e. USB is plugged in. On battery the bridge is
// unpowered: driving our TX (PA08) into it half-powers it and it pulls our reset pin -> restart loop (Dec 16).
void serialStart();          // setup(): opens Serial if USB is there; poll() re-checks every second
extern bool serialOn;
void linkLog();              // test build: LINKLOG lines, the last closes
const char* linkBeforeStart();
// firmware update (ota.cpp): the app writes the .gbl bytes on 6E400004-... (write without response)
size_t otaRead(uint8_t* dst, size_t max);
void otaClear();
bool otaDropped();
uint16_t otaChunk();         // the biggest write the app may send (multiple of 4)   // test build: " while connected 12s (...)" if the chip restarted mid-link
}  // namespace ble
