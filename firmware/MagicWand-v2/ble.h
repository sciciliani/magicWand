// ble.h — text protocol over Nordic UART Service (native Silabs stack) and USB Serial.
#pragma once
#include <stdint.h>

namespace ble {
void begin(const char* name);
void poll();                 // every loop
char* readLine();            // a complete line from BLE or Serial, or nullptr
void out(const char* line);  // to Serial and, if the app listens, to BLE
void outf(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
bool connected();
void end();
// USB serial only when the USB bridge chip (SAMD11) is powered, i.e. USB is plugged in. On battery the bridge is
// unpowered: driving our TX (PA08) into it half-powers it and it pulls our reset pin -> restart loop (Dec 16).
void serialStart();          // setup(): opens Serial if USB is there; poll() re-checks every second
extern bool serialOn;                  // before sleep
}  // namespace ble
