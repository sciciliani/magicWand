// store.h — settings and IR codes in NVM3.
#pragma once
#include <stdint.h>

#include "config.h"
#include "spells.h"

struct Settings {
  uint32_t magic;
  char name[16];
  float axis[3];
  uint8_t sens, volume, light, motor;
  uint16_t sleepS;
  uint8_t bind[spells::kNumSpells];   // code slot per spell, 255 = none
  uint16_t pollMs;                    // 2.0.3 (was padding = 0 in older saves -> default)
};
struct CodeHdr {
  char name[16];
  uint16_t khz;    // 0 = empty slot
  uint8_t next;    // chained slot + 1, 0 = none
  uint8_t pad;
  uint16_t n;      // durations
};

extern Settings cfg;

namespace store {
void begin();                                       // load, or factory defaults on first boot
bool saveSettings();
const CodeHdr& code(int slot);
bool saveCode(int slot, const char* name, uint16_t khz, const uint16_t* d, int n);
int loadCode(int slot, uint16_t* d, int max);       // durations read
bool setNext(int slot, int next);                   // next = -1: none
void clearCode(int slot);
void factory();                                     // erase everything, write the defaults
// test build: LED ring type, own NVM3 object (the main settings stay compatible with the clean build)
struct RingPrefs { uint8_t magic, chip, leds, cal; int8_t dir; uint8_t pad[3]; float led0[3]; };
bool loadRing(RingPrefs& r);
bool saveRing(const RingPrefs& r);
}  // namespace store
