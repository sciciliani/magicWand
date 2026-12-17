// store.cpp — see store.h. NVM3 objects: 0x10 settings; 0x100 + slot*4 + chunk: code header + durations
// in chunks of 700 bytes (below any NVM3 object size limit).
#include "store.h"

#include <Arduino.h>
#include <string.h>

#include "ir.h"
#include "nvm3_default.h"

Settings cfg;

namespace store {

static const uint32_t kMagic = 0x57414E32;   // "WAN2"
static const uint32_t kSettingsKey = 0x10;
static const size_t kChunk = 700;
static CodeHdr hdrs[IR_SLOTS];
static uint8_t buf[sizeof(CodeHdr) + IR_MAX_DUR * 2];

static uint32_t codeKey(int slot, int c) { return 0x100 + slot * 4 + c; }

static bool put(uint32_t key, const void* data, size_t len) {
  const uint8_t* p = (const uint8_t*)data;
  int chunks = (int)((len + kChunk - 1) / kChunk);
  for (int c = 0; c < 4; c++) {
    if (c < chunks) {
      size_t n = c == chunks - 1 ? len - c * kChunk : kChunk;
      if (nvm3_writeData(nvm3_defaultHandle, key + c, p + c * kChunk, n) != ECODE_NVM3_OK) return false;
    } else {
      nvm3_deleteObject(nvm3_defaultHandle, key + c);
    }
  }
  if (nvm3_repackNeeded(nvm3_defaultHandle)) nvm3_repack(nvm3_defaultHandle);
  return true;
}
static size_t get(uint32_t key, void* data, size_t max) {
  uint8_t* p = (uint8_t*)data;
  size_t total = 0;
  for (int c = 0; c < 4; c++) {
    uint32_t type; size_t n;
    if (nvm3_getObjectInfo(nvm3_defaultHandle, key + c, &type, &n) != ECODE_NVM3_OK || total + n > max) break;
    if (nvm3_readData(nvm3_defaultHandle, key + c, p + total, n) != ECODE_NVM3_OK) break;
    total += n;
  }
  return total;
}

static void defaults() {
  memset(&cfg, 0, sizeof(cfg));
  cfg.magic = kMagic;
  cfg.axis[0] = DEF_AXIS_X; cfg.axis[1] = DEF_AXIS_Y; cfg.axis[2] = DEF_AXIS_Z;
  cfg.sens = DEF_SENS; cfg.volume = DEF_VOLUME; cfg.light = DEF_LIGHT; cfg.motor = DEF_MOTOR; cfg.sleepS = DEF_SLEEP_S;
  memset(cfg.bind, 255, sizeof(cfg.bind));
}

void begin() {
  if (get(kSettingsKey, &cfg, sizeof(cfg)) != sizeof(cfg) || cfg.magic != kMagic) { factory(); return; }
  if (cfg.sleepS < 20 || cfg.sleepS > 600 || cfg.sleepS == 60 || cfg.sleepS == 600) cfg.sleepS = DEF_SLEEP_S;   // 60, 600 = old defaults
  for (int i = 0; i < IR_SLOTS; i++) {   // the header is the start of the code object: read it all, keep the header
    if (get(codeKey(i, 0), buf, sizeof(buf)) >= sizeof(CodeHdr)) memcpy(&hdrs[i], buf, sizeof(CodeHdr));
    else memset(&hdrs[i], 0, sizeof(CodeHdr));
  }
}

bool saveSettings() { return put(kSettingsKey, &cfg, sizeof(cfg)); }
const CodeHdr& code(int slot) { return hdrs[slot]; }

static bool writeCode(int slot, const uint16_t* d, int n) {
  memcpy(buf, &hdrs[slot], sizeof(CodeHdr));
  memcpy(buf + sizeof(CodeHdr), d, n * 2);
  return put(codeKey(slot, 0), buf, sizeof(CodeHdr) + n * 2);
}

bool saveCode(int slot, const char* name, uint16_t khz, const uint16_t* d, int n) {
  if (slot < 0 || slot >= IR_SLOTS || n <= 0 || n > IR_MAX_DUR) return false;
  CodeHdr& h = hdrs[slot];
  memset(h.name, 0, sizeof(h.name));
  strncpy(h.name, name, sizeof(h.name) - 1);
  h.khz = khz; h.n = n;
  return writeCode(slot, d, n);
}

int loadCode(int slot, uint16_t* d, int max) {
  if (slot < 0 || slot >= IR_SLOTS || !hdrs[slot].khz) return 0;
  size_t got = get(codeKey(slot, 0), buf, sizeof(buf));
  if (got < sizeof(CodeHdr)) return 0;
  int n = (int)((got - sizeof(CodeHdr)) / 2);
  if (n > max) n = max;
  memcpy(d, buf + sizeof(CodeHdr), n * 2);
  return n;
}

bool setNext(int slot, int next) {
  if (slot < 0 || slot >= IR_SLOTS || !hdrs[slot].khz || next == slot || next >= IR_SLOTS) return false;
  static uint16_t d[IR_MAX_DUR];
  int n = loadCode(slot, d, IR_MAX_DUR);
  hdrs[slot].next = next < 0 ? 0 : next + 1;
  return writeCode(slot, d, n);
}

void clearCode(int slot) {
  if (slot < 0 || slot >= IR_SLOTS) return;
  memset(&hdrs[slot], 0, sizeof(CodeHdr));
  put(codeKey(slot, 0), nullptr, 0);
  for (int i = 0; i < IR_SLOTS; i++) if (hdrs[i].next == slot + 1) setNext(i, -1);
  for (uint8_t& b : cfg.bind) if (b == slot) b = 255;
}

void factory() {
  nvm3_eraseAll(nvm3_defaultHandle);
  memset(hdrs, 0, sizeof(hdrs));
  defaults();
  static uint16_t d[IR_MAX_DUR];
  uint16_t khz;
  int n;
  // toys (NEC 32-bit)
  n = ir::fromHex(ir::kNec, "B0CACACA", d, IR_MAX_DUR, khz); saveCode(0, "Toggle", khz, d, n);   // lamp / chest
  n = ir::fromHex(ir::kNec, "B0CA6A70", d, IR_MAX_DUR, khz); saveCode(1, "KnightHit", khz, d, n);
  n = ir::fromHex(ir::kNec, "B0CAFE00", d, IR_MAX_DUR, khz); saveCode(2, "KnightHeal", khz, d, n);
  // master TV power: RCA -> Samsung -> LG -> Sony, chained
  n = ir::fromHex(ir::kRca, "F2A0D5", d, IR_MAX_DUR, khz); saveCode(3, "TV-RCA", khz, d, n);
  n = ir::fromHex(ir::kSamsung, "E0E040BF", d, IR_MAX_DUR, khz); saveCode(4, "TV-Samsung", khz, d, n);
  n = ir::fromHex(ir::kNec, "20DF10EF", d, IR_MAX_DUR, khz); saveCode(5, "TV-LG", khz, d, n);
  n = ir::sony12(21, 1, d, IR_MAX_DUR, khz); saveCode(6, "TV-Sony", khz, d, n);
  setNext(3, 4); setNext(4, 5); setNext(5, 6);
  cfg.bind[spells::kCircleCW] = 0;
  cfg.bind[spells::kCircleCCW] = 0;
  cfg.bind[spells::kStrike] = 3;
  cfg.bind[spells::kZigZag] = 1;
  cfg.bind[spells::kHook] = 2;
  saveSettings();
}

}  // namespace store
