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
// NVM3 objects are at most 254 bytes on this core (NVM3_DEFAULT_MAX_OBJECT_SIZE): codes are stored in
// chunks of 250. Until Dec 12 the chunks were 700 bytes, so any code over ~116 durations (an AC) was refused.
static const size_t kChunk = 250;
static const int kChunks = 8;   // 2000 bytes >= header + IR_MAX_DUR durations
static CodeHdr hdrs[IR_SLOTS];
static uint8_t buf[sizeof(CodeHdr) + IR_MAX_DUR * 2];
static_assert(sizeof(CodeHdr) + IR_MAX_DUR * 2 <= kChunk * kChunks, "codes don't fit");
static_assert(sizeof(Settings) <= 254 && sizeof(RingPrefs) <= 254, "one NVM3 object each");

// chunks 0-3 keep the old keys (codes saved before Dec 12 still load), 4-7 live above them
static uint32_t codeKey(int slot, int c) { return c < 4 ? 0x100 + slot * 4 + c : 0x180 + slot * 4 + (c - 4); }

static void tidy() { if (nvm3_repackNeeded(nvm3_defaultHandle)) nvm3_repack(nvm3_defaultHandle); }
static bool put(uint32_t key, const void* data, size_t len) {   // one small object (settings, ring)
  bool ok = nvm3_writeData(nvm3_defaultHandle, key, data, len) == ECODE_NVM3_OK;
  tidy();
  return ok;
}
static size_t get(uint32_t key, void* data, size_t max) {
  uint32_t type; size_t n;
  if (nvm3_getObjectInfo(nvm3_defaultHandle, key, &type, &n) != ECODE_NVM3_OK || n > max) return 0;
  return nvm3_readData(nvm3_defaultHandle, key, data, n) == ECODE_NVM3_OK ? n : 0;
}
static bool putCode(int slot, const uint8_t* p, size_t len) {
  int chunks = (int)((len + kChunk - 1) / kChunk);
  bool ok = true;
  for (int c = 0; c < kChunks; c++) {
    if (ok && c < chunks) {
      size_t n = c == chunks - 1 ? len - c * kChunk : kChunk;
      if (nvm3_writeData(nvm3_defaultHandle, codeKey(slot, c), p + c * kChunk, n) != ECODE_NVM3_OK) {
        tidy();   // full of old copies? make room once and retry
        ok = nvm3_writeData(nvm3_defaultHandle, codeKey(slot, c), p + c * kChunk, n) == ECODE_NVM3_OK;
      }
    } else {
      nvm3_deleteObject(nvm3_defaultHandle, codeKey(slot, c));
    }
  }
  tidy();
  return ok;
}
static size_t getCode(int slot, uint8_t* p, size_t max) {
  size_t total = 0;
  for (int c = 0; c < kChunks; c++) {
    uint32_t type; size_t n;
    if (nvm3_getObjectInfo(nvm3_defaultHandle, codeKey(slot, c), &type, &n) != ECODE_NVM3_OK || total + n > max) break;
    if (nvm3_readData(nvm3_defaultHandle, codeKey(slot, c), p + total, n) != ECODE_NVM3_OK) break;
    total += n;
  }
  return total;
}

static void defaults() {
  memset(&cfg, 0, sizeof(cfg));
  cfg.magic = kMagic;
  cfg.axis[0] = DEF_AXIS_X; cfg.axis[1] = DEF_AXIS_Y; cfg.axis[2] = DEF_AXIS_Z;
  cfg.pollMs = DEF_POLL_MS;
  cfg.sens = DEF_SENS; cfg.volume = DEF_VOLUME; cfg.light = DEF_LIGHT; cfg.motor = DEF_MOTOR; cfg.sleepS = DEF_SLEEP_S;
  memset(cfg.bind, 255, sizeof(cfg.bind));
}

void begin() {
  if (get(kSettingsKey, &cfg, sizeof(cfg)) != sizeof(cfg) || cfg.magic != kMagic) { factory(); return; }
  if (cfg.pollMs < 100 || cfg.pollMs > 2000 || cfg.pollMs == 250) cfg.pollMs = DEF_POLL_MS;   // 250 = the old default
  if (cfg.sleepS < 20 || cfg.sleepS > 600 || cfg.sleepS == 60 || cfg.sleepS == 600) cfg.sleepS = DEF_SLEEP_S;   // 60, 600 = old defaults
  for (int i = 0; i < IR_SLOTS; i++) {   // the header is the start of the code object: read it all, keep the header
    if (getCode(i, buf, sizeof(buf)) >= sizeof(CodeHdr)) memcpy(&hdrs[i], buf, sizeof(CodeHdr));
    else memset(&hdrs[i], 0, sizeof(CodeHdr));
  }
}

bool saveSettings() { return put(kSettingsKey, &cfg, sizeof(cfg)); }
const CodeHdr& code(int slot) { return hdrs[slot]; }

static bool writeCode(int slot, const uint16_t* d, int n) {
  memcpy(buf, &hdrs[slot], sizeof(CodeHdr));
  memcpy(buf + sizeof(CodeHdr), d, n * 2);
  return putCode(slot, buf, sizeof(CodeHdr) + n * 2);
}

bool saveCode(int slot, const char* name, uint16_t khz, const uint16_t* d, int n) {
  if (slot < 0 || slot >= IR_SLOTS || n <= 0 || n > IR_MAX_DUR) return false;
  CodeHdr& h = hdrs[slot];
  CodeHdr was = h;
  memset(h.name, 0, sizeof(h.name));
  strncpy(h.name, name, sizeof(h.name) - 1);
  h.khz = khz; h.n = n;
  if (writeCode(slot, d, n)) return true;
  h = was;   // not stored: don't report it as there
  return false;
}

int loadCode(int slot, uint16_t* d, int max) {
  if (slot < 0 || slot >= IR_SLOTS || !hdrs[slot].khz) return 0;
  size_t got = getCode(slot, buf, sizeof(buf));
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
  putCode(slot, nullptr, 0);
  for (int i = 0; i < IR_SLOTS; i++) if (hdrs[i].next == slot + 1) setNext(i, -1);
  for (uint8_t& b : cfg.bind) if (b == slot) b = 255;
}

bool loadRing(RingPrefs& r) { return get(0x11, &r, sizeof(r)) == sizeof(r) && r.magic == 0xA6; }
bool saveRing(const RingPrefs& r) { RingPrefs c = r; c.magic = 0xA6; return put(0x11, &c, sizeof(c)); }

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
  // same as the app's FACTORY (sites/app/wand/js/toys.js); ZigZag is left free
  cfg.bind[spells::kCircleCW] = 0;    // lamp on/off + chest open/close
  cfg.bind[spells::kCircleCCW] = 2;   // knight stands up
  cfg.bind[spells::kStrike] = 3;      // master TV code (chain 3 -> 6)
  cfg.bind[spells::kAttack] = 1;      // knight falls
  saveSettings();
}

}  // namespace store
