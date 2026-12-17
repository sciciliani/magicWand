// trace.cpp — see trace.h.
#include "trace.h"

#include <math.h>
#include <string.h>

namespace wand {

static const float kD2R = 0.017453293f;
static Vec3 add(Vec3 a, Vec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
static Vec3 sub(Vec3 a, Vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
static Vec3 mul(Vec3 a, float k) { return {a.x * k, a.y * k, a.z * k}; }
static float dot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static Vec3 cross(Vec3 a, Vec3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
static float norm(Vec3 a) { return sqrtf(dot(a, a)); }
static Vec3 unit(Vec3 a) { float n = norm(a); return n > 1e-9f ? mul(a, 1.0f / n) : Vec3{0, 0, 1}; }

static const char* const kNames[kNumSpells] = {"-", "Circle-ccw", "Circle-cw", "ZigZag", "Up-down", "Down-up", "Up", "Down",
                                               "Left", "Right", "Left-right", "Right-left", "Twist", "Thrust", "Pull", "?"};
const char* spellName(Spell s) { return s < kNumSpells ? kNames[s] : "?"; }

void Tracer::setAxis(Vec3 a) { a_ = unit(a); }

void Tracer::forget() { ready_ = false; armed_ = true; inMove_ = false; n_ = 0; }

void Tracer::setRest(const Vec3& upG) {
  Vec3 U = unit(upG);
  Vec3 up = sub(U, mul(a_, dot(U, a_)));
  if (norm(up) < 0.35f) {
    // pointing almost straight up or down: gravity can't say which way is up on the screen;
    // use the screen-up carried by the gyro from when it last pointed more level
    up = sub(carry_, mul(a_, dot(carry_, a_)));
    if (norm(up) < 0.1f) up = cross(a_, fabsf(a_.x) < 0.9f ? Vec3{1, 0, 0} : Vec3{0, 1, 0});
  }
  up_ = unit(up);
  right_ = unit(cross(a_, up_));
  grav_ = U;
  for (int i = 0; i < 3; i++)
    for (int j = 0; j < 3; j++) M_[i][j] = i == j ? 1.0f : 0.0f;
  yaw_ = pitch_ = 0;
}

TraceEvent Tracer::update(const Vec3& acc, const Vec3& g, float dt) {
  TraceEvent ev;
  // 1. turn the rest pose by this sample's rotation (body rates): M = M * R(w dt)
  Vec3 w = mul(g, kD2R * dt);
  float ang = norm(w);
  if (ang > 1e-9f) {
    Vec3 k = mul(w, 1.0f / ang);
    float c = cosf(ang), s = sinf(ang), t = 1 - c;
    float R[3][3] = {{t * k.x * k.x + c, t * k.x * k.y - s * k.z, t * k.x * k.z + s * k.y},
                     {t * k.x * k.y + s * k.z, t * k.y * k.y + c, t * k.y * k.z - s * k.x},
                     {t * k.x * k.z - s * k.y, t * k.y * k.z + s * k.x, t * k.z * k.z + c}};
    float N[3][3];
    for (int i = 0; i < 3; i++)
      for (int j = 0; j < 3; j++) N[i][j] = M_[i][0] * R[0][j] + M_[i][1] * R[1][j] + M_[i][2] * R[2][j];
    memcpy(M_, N, sizeof(N));
  }
  if (++steps_ >= 100) {  // keep M a rotation (Gram-Schmidt on its columns)
    steps_ = 0;
    Vec3 c0 = unit({M_[0][0], M_[1][0], M_[2][0]});
    Vec3 c1 = {M_[0][1], M_[1][1], M_[2][1]};
    c1 = unit(sub(c1, mul(c0, dot(c0, c1))));
    Vec3 c2 = cross(c0, c1);
    Vec3 cs[3] = {c0, c1, c2};
    for (int j = 0; j < 3; j++) { M_[0][j] = cs[j].x; M_[1][j] = cs[j].y; M_[2][j] = cs[j].z; }
  }
  // gravity in today's axes (turned by the gyro, nudged by the accelerometer) and the screen-up
  // across the wand, carried by the gyro whenever the wand points almost straight up or down
  Vec3 au = unit(acc);
  if (!gbInit_) { gb_ = au; carry_ = cross(a_, fabsf(a_.x) < 0.9f ? Vec3{1, 0, 0} : Vec3{0, 1, 0}); gbInit_ = true; }
  gb_ = sub(gb_, cross(w, gb_));       // a vector fixed in the room, seen from the turning wand
  carry_ = sub(carry_, cross(w, carry_));
  if (fabsf(norm(acc) - 1.0f) < 0.15f) gb_ = add(mul(gb_, 0.98f), mul(au, 0.02f));
  gb_ = unit(gb_);
  Vec3 across = sub(gb_, mul(a_, dot(gb_, a_)));
  if (norm(across) > 0.5f) carry_ = unit(across);
  else carry_ = unit(sub(carry_, mul(a_, dot(carry_, a_))));
  // 2. where the tip points, in the rest pose's axes
  Vec3 d = {M_[0][0] * a_.x + M_[0][1] * a_.y + M_[0][2] * a_.z,
            M_[1][0] * a_.x + M_[1][1] * a_.y + M_[1][2] * a_.z,
            M_[2][0] * a_.x + M_[2][1] * a_.y + M_[2][2] * a_.z};
  float fwd = dot(d, a_), rx = dot(d, right_), uy = dot(d, up_);
  yaw_ = atan2f(rx, fwd) / kD2R;
  pitch_ = atan2f(uy, sqrtf(fwd * fwd + rx * rx)) / kD2R;
  // speeds: the tip (turning across the wand), the roll (about it) and the push along it
  float roll = dot(g, a_);
  float tip = norm(sub(g, mul(a_, roll)));
  Vec3 gNow = {M_[0][0] * grav_.x + M_[1][0] * grav_.y + M_[2][0] * grav_.z,
               M_[0][1] * grav_.x + M_[1][1] * grav_.y + M_[2][1] * grav_.z,
               M_[0][2] * grav_.x + M_[1][2] * grav_.y + M_[2][2] * grav_.z};
  float thrust = dot(sub(acc, gNow), a_);

  // 3. rest -> ready
  float speed = norm(g);
  if (speed > armDps) { moved_ += speed * dt; if (moved_ > armDeg) armed_ = true; }
  bool still = speed < stillDps && fabsf(norm(acc) - 1.0f) < stillG;
  if (still) { quiet_ += dt; quietAcc_ = add(quietAcc_, acc); quietN_++; }
  else { quiet_ = 0; quietAcc_ = {0, 0, 0}; quietN_ = 0; }
  if (armed_ && !inMove_ && quiet_ >= restS && quietN_ > 0) {
    setRest(quietAcc_);
    ready_ = true; armed_ = false; moved_ = 0;
    ev.kind = TraceEvent::kReady;
    return ev;
  }
  if (!ready_) return ev;

  // 4. moves
  bool busy = tip > startDps || fabsf(roll) > twistDps || fabsf(thrust) > thrustStartG;
  if (!inMove_) {
    if (!busy) return ev;
    inMove_ = true; n_ = 0; calm_ = 0; t_ = 0; roll_ = 0; thrMax_ = 0; thrMin_ = 0; thrFirst_ = 0;
  }
  if (n_ < kMaxPts) { px_[n_] = yaw_; py_[n_] = pitch_; n_++; }
  t_ += dt;
  roll_ += fabsf(roll) * dt;
  if (thrust > thrMax_) thrMax_ = thrust;
  if (thrust < thrMin_) thrMin_ = thrust;
  if (!thrFirst_ && fabsf(thrust) > 0.6f) thrFirst_ = thrust > 0 ? 1 : -1;
  bool calm = tip < stopDps && fabsf(roll) < 40.0f && fabsf(thrust) < 0.25f;
  calm_ = calm ? calm_ + dt : 0;
  if (t_ > maxS) { inMove_ = false; n_ = 0; return ev; }   // too long: not a spell
  if (calm_ < stopS) return ev;
  inMove_ = false;
  ev.kind = TraceEvent::kMove;
  ev.ms = t_ * 1000;
  ev.rollDeg = roll_;
  ev.thrustG = thrMax_ > -thrMin_ ? thrMax_ : thrMin_;
  ev.spell = classify(ev);
  if (ev.spell == kSpNone) ev.kind = TraceEvent::kNone;   // a twitch
  return ev;
}

Spell Tracer::classify(TraceEvent& ev) {
  struct Leg { char dir; float deg; };
  Leg legs[64]; int nl = 0;
  float len = 0, turn = 0, prev = 0; bool hasPrev = false;
  float minX = 1e9f, maxX = -1e9f, minY = 1e9f, maxY = -1e9f;
  for (int i = 0; i < n_; i++) {
    minX = fminf(minX, px_[i]); maxX = fmaxf(maxX, px_[i]);
    minY = fminf(minY, py_[i]); maxY = fmaxf(maxY, py_[i]);
  }
  for (int i = 1; i < n_; i++) {
    float dx = px_[i] - px_[i - 1], dy = py_[i] - py_[i - 1];
    float m = sqrtf(dx * dx + dy * dy);
    len += m;
    if (m < 0.075f) continue;  // slower than ~7 deg/s at 100 Hz: doesn't count
    float a = atan2f(dy, dx);
    if (hasPrev) { float da = a - prev; while (da > 3.14159265f) da -= 6.2831853f; while (da < -3.14159265f) da += 6.2831853f; turn += da; }
    prev = a; hasPrev = true;
    char dir = fabsf(dy) >= fabsf(dx) ? (dy > 0 ? 'U' : 'D') : (dx > 0 ? 'R' : 'L');
    if (nl && legs[nl - 1].dir == dir) legs[nl - 1].deg += m;
    else if (nl < 64) legs[nl++] = {dir, m};
  }
  ev.pathDeg = len;
  ev.turnDeg = turn / kD2R;
  // not drawings: a twist (about the wand's length) or a push along it
  if (ev.rollDeg > 90.0f && ev.rollDeg > 1.5f * len) return kSpTwist;
  if (fabsf(ev.thrustG) > 0.7f && len < 30.0f && ev.rollDeg < 60.0f) return thrFirst_ >= 0 ? kSpThrust : kSpPull;
  if (len < 12.0f) return kSpNone;  // a twitch
  // drop small legs, join equal neighbours
  float minLeg = len * 0.12f > 5.0f ? len * 0.12f : 5.0f;
  Leg L[64]; int nL = 0;
  for (int i = 0; i < nl; i++) {
    if (legs[i].deg < minLeg) continue;
    if (nL && L[nL - 1].dir == legs[i].dir) L[nL - 1].deg += legs[i].deg;
    else L[nL++] = legs[i];
  }
  if (!nL) return kSpUnknown;
  float top = 0;
  for (int i = 0; i < nL; i++) if (L[i].deg > top) top = L[i].deg;
  int s0 = 0, s1 = nL;   // a small wobble at the start or the end doesn't change the name
  while (s1 - s0 > 2 && L[s1 - 1].deg < 0.4f * top) s1--;
  while (s1 - s0 > 2 && L[s0].deg < 0.4f * top) s0++;
  int k = 0, horiz = 0;
  for (int i = s0; i < s1 && k < 11; i++) { ev.seq[k++] = L[i].dir; if (L[i].dir == 'L' || L[i].dir == 'R') horiz++; }
  ev.seq[k] = 0;
  float w = maxX - minX, h = maxY - minY;
  float turned = fabsf(ev.turnDeg);
  float mn = w < h ? w : h, mx = w > h ? w : h;
  const char* s = ev.seq;
  if (!strncmp(s, "RLR", 3) || !strncmp(s, "LRL", 3) || (horiz >= 3 && h < 0.6f * w)) return kSpZigZag;
  if (turned >= 270.0f && mn > 0.4f * mx) return ev.turnDeg > 0 ? kSpCircleL : kSpCircleR;
  if (!strcmp(s, "UD")) return kSpUpDown;
  if (!strcmp(s, "DU")) return kSpDownUp;
  if (!strcmp(s, "U")) return kSpUp;
  if (!strcmp(s, "D")) return kSpDown;
  if (!strcmp(s, "LR")) return kSpLeftRight;
  if (!strcmp(s, "RL")) return kSpRightLeft;
  if (!strcmp(s, "L")) return kSpLeft;
  if (!strcmp(s, "R")) return kSpRight;
  return kSpUnknown;
}

}  // namespace wand
