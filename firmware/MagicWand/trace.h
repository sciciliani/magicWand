// trace.h — spells as drawings (0.8.0). Pure C++, no Arduino headers (host-tested: test/test_trace.cpp).
//
// The wand works like a laser pointer that re-centres itself:
//   1. It moves, then is held still for REST_S: that pose becomes the middle of an imaginary
//      screen ("ready": the wand blinks). Gravity says which way is up on that screen.
//   2. The gyro alone turns the wand away from that pose; the tip's direction, read in the rest
//      pose's axes, is a point on the screen (degrees right / up). Rolling the wand in the hand
//      doesn't move it, and it works the same pointing at a wall, the floor or the ceiling.
//   3. A move = from "fast" until "slow for a moment". Its 2D path is named from its legs
//      (stretches going mainly one way) and how far it turned: circle, zigzag, up-down...
//      Two moves aren't drawings: a twist (turning about the wand's own length, like a key) and
//      a thrust (pushed along its length, like a poke). Those are measured separately.
// The same rules run in the browser test bench (app/pointer.js).
#pragma once
#include <stdint.h>

#include "gesture.h"  // Vec3

namespace wand {

enum Spell : uint8_t {
  kSpNone, kSpCircleL, kSpCircleR, kSpZigZag, kSpUpDown, kSpDownUp, kSpUp, kSpDown,
  kSpLeft, kSpRight, kSpLeftRight, kSpRightLeft, kSpTwist, kSpThrust, kSpPull, kSpUnknown, kNumSpells
};
const char* spellName(Spell s);   // "Circle-ccw", "ZigZag", "Up-down", ... "?"

struct TraceEvent {
  enum Kind : uint8_t { kNone, kReady, kMove } kind = kNone;
  Spell spell = kSpNone;
  char seq[12] = {0};       // legs, e.g. "UD", "RLR" (debug)
  float pathDeg = 0, turnDeg = 0, rollDeg = 0, thrustG = 0, ms = 0;
};

class Tracer {
 public:
  void setAxis(Vec3 a);               // handle -> tip, sensor axes (settings.axis)
  // accG in g, gyroDps bias-corrected deg/s, dt s (100 Hz).
  TraceEvent update(const Vec3& accG, const Vec3& gyroDps, float dt);
  bool ready() const { return ready_; }
  bool moving() const { return inMove_; }
  float yaw() const { return yaw_; }     // degrees right of the rest pose
  float pitch() const { return pitch_; } // degrees up
  void forget();                         // not ready until the next rest (e.g. after a cast)

  // knobs (defaults agreed with the pointer test bench)
  float restS = 0.6f, stillDps = 6.0f, stillG = 0.05f, armDeg = 25.0f, armDps = 40.0f;
  float startDps = 60.0f, stopDps = 25.0f, stopS = 0.2f, maxS = 5.0f;
  float twistDps = 120.0f, thrustStartG = 0.5f;

 private:
  void setRest(const Vec3& upG);
  Spell classify(TraceEvent& ev);
  Vec3 a_{1, 0, 0};
  float M_[3][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
  Vec3 up_{0, 0, 1}, right_{1, 0, 0}, grav_{0, 0, 1};
  Vec3 gb_{0, 0, 1};       // gravity "up" in today's sensor axes (gyro + a little accelerometer)
  Vec3 carry_{0, 0, 1};    // screen-up across the wand, carried by the gyro while it points up/down
  bool gbInit_ = false;
  bool ready_ = false, armed_ = true, inMove_ = false;
  float moved_ = 0, quiet_ = 0, yaw_ = 0, pitch_ = 0;
  Vec3 quietAcc_{0, 0, 0};
  int quietN_ = 0, steps_ = 0;
  // the move in progress
  static constexpr int kMaxPts = 500;
  float px_[kMaxPts], py_[kMaxPts];
  int n_ = 0;
  float calm_ = 0, t_ = 0, roll_ = 0, thrMax_ = 0, thrMin_ = 0;
  int thrFirst_ = 0;   // +1 / -1: sign of the first big push along the wand
};

}  // namespace wand
