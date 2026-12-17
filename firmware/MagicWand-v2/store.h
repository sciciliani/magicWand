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
}  // namespace store
