// spells.h — spells as drawings (docs/MagicWand-v2.md §4). Pure C++ (host test: test/v2_spells.cpp).
#pragma once
#include <stdint.h>

namespace spells {

struct V3 { float x, y, z; };

// kAttack (Dec 12) took kArch's place: the fencing attack (wind the tip back across the chest, snap it back at the target)
enum Spell : uint8_t { kZigZag, kCircleCW, kCircleCCW, kStrike, kAttack, kLunge, kHook, kNumSpells, kNone = 255 };
const char* name(uint8_t s);        // "ZigZag" ... ; "?" for kNone
int fromName(const char* s);        // -1 if unknown

struct Event {
  enum Kind : uint8_t { kNothing, kReady, kMove } kind = kNothing;
  uint8_t spell = kNone;            // kMove: the spell, or kNone (not a spell)
  char legs[12] = {0};
  float path = 0, turn = 0, roll = 0, thrust = 0;
  uint8_t best = kNone;             // drawings: the closest shape (named or not)
  float score = 9;                  // how far the drawing is from the spell's shape (0 = exact, unit size)
  uint8_t next = kNone;             // the next-closest spell, and its score
  float nextScore = 9;
};

class Reader {
 public:
  void setAxis(V3 a);               // handle -> tip, sensor axes
  void setSens(int s);              // 1..10
  void setExtra(bool on);           // Hook, Lunge (off by default: Circle, Strike, ZigZag, Attack are the core)
  Event update(const V3& acc, const V3& gyro, float dt);   // g, deg/s (bias removed), s
  bool ready() const { return ready_; }
  float x() const { return x_; }    // tip, degrees right of the rest pose
  float y() const { return y_; }    // degrees up

 private:
  void rest(const V3& up);
  uint8_t classify(Event& e);
  V3 a_{0, 1, 0}, up_{0, 0, 1}, right_{1, 0, 0}, grav_{0, 0, 1}, gb_{0, 0, 1}, carry_{0, 0, 1}, qAcc_{0, 0, 0};
  float M_[3][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
  float k_ = 1.0f, x_ = 0, y_ = 0, moved_ = 0, quiet_ = 0, calm_ = 0, t_ = 0, roll_ = 0, thrMax_ = 0, thrMin_ = 0;
  int qN_ = 0, steps_ = 0, n_ = 0, thrFirst_ = 0, sens_ = 5;
  bool extra_ = false;
  bool ready_ = false, armed_ = true, inMove_ = false, init_ = false;
  static constexpr int kMax = 300;   // 3 s at 100 Hz
  float px_[kMax], py_[kMax];
};

}  // namespace spells
