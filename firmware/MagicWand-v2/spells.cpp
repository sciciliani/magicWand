// spells.cpp — see spells.h.
#include "spells.h"

#include <math.h>
#include <string.h>
#include <strings.h>

namespace spells {

static const float kD2R = 0.017453293f;
static V3 add(V3 a, V3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
static V3 sub(V3 a, V3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
static V3 mul(V3 a, float k) { return {a.x * k, a.y * k, a.z * k}; }
static float dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static V3 cross(V3 a, V3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
static float norm(V3 a) { return sqrtf(dot(a, a)); }
static V3 unit(V3 a) { float n = norm(a); return n > 1e-9f ? mul(a, 1.0f / n) : V3{0, 0, 1}; }
static V3 across(V3 v, V3 a) { return sub(v, mul(a, dot(v, a))); }   // v without its part along a
static V3 anyPerp(V3 a) { return unit(cross(a, fabsf(a.x) < 0.9f ? V3{1, 0, 0} : V3{0, 1, 0})); }

static const char* const kNames[kNumSpells] = {"ZigZag", "CircleCW", "CircleCCW", "Strike", "Arch", "Lunge", "Hook"};
const char* name(uint8_t s) { return s < kNumSpells ? kNames[s] : "?"; }
int fromName(const char* s) {
  for (int i = 0; i < kNumSpells; i++) if (!strcasecmp(s, kNames[i])) return i;
  return -1;
}

void Reader::setAxis(V3 a) { a_ = unit(a); init_ = false; ready_ = false; armed_ = true; }
void Reader::setSens(int s) { if (s < 1) s = 1; if (s > 10) s = 10; k_ = 1.5f - s / 10.0f; }

void Reader::rest(const V3& upG) {
  V3 U = unit(upG);
  V3 up = across(U, a_);
  if (norm(up) < 0.35f) up = across(carry_, a_);   // near vertical: the carried screen-up
  if (norm(up) < 0.1f) up = anyPerp(a_);
  up_ = unit(up);
  right_ = unit(cross(a_, up_));
  grav_ = U;
  memset(M_, 0, sizeof(M_));
  M_[0][0] = M_[1][1] = M_[2][2] = 1;
  x_ = y_ = 0;
}

Event Reader::update(const V3& acc, const V3& g, float dt) {
  Event e;
  // turn the rest pose: M = M * R(w dt)
  V3 w = mul(g, kD2R * dt);
  float ang = norm(w);
  if (ang > 1e-9f) {
    V3 k = mul(w, 1.0f / ang);
    float c = cosf(ang), s = sinf(ang), t = 1 - c;
    float R[3][3] = {{t * k.x * k.x + c, t * k.x * k.y - s * k.z, t * k.x * k.z + s * k.y},
                     {t * k.x * k.y + s * k.z, t * k.y * k.y + c, t * k.y * k.z - s * k.x},
                     {t * k.x * k.z - s * k.y, t * k.y * k.z + s * k.x, t * k.z * k.z + c}};
    float N[3][3];
    for (int i = 0; i < 3; i++)
      for (int j = 0; j < 3; j++) N[i][j] = M_[i][0] * R[0][j] + M_[i][1] * R[1][j] + M_[i][2] * R[2][j];
    memcpy(M_, N, sizeof(N));
  }
  if (++steps_ >= 100) {   // keep M a rotation
    steps_ = 0;
    V3 c0 = unit({M_[0][0], M_[1][0], M_[2][0]});
    V3 c1 = unit(across({M_[0][1], M_[1][1], M_[2][1]}, c0));
    V3 c2 = cross(c0, c1), cs[3] = {c0, c1, c2};
    for (int j = 0; j < 3; j++) { M_[0][j] = cs[j].x; M_[1][j] = cs[j].y; M_[2][j] = cs[j].z; }
  }
  // gravity in today's axes and the carried screen-up (for rests pointing straight up/down)
  V3 au = unit(acc);
  if (!init_) { gb_ = au; carry_ = anyPerp(a_); init_ = true; }
  gb_ = sub(gb_, cross(w, gb_));
  carry_ = sub(carry_, cross(w, carry_));
  if (fabsf(norm(acc) - 1.0f) < 0.15f) gb_ = add(mul(gb_, 0.98f), mul(au, 0.02f));
  gb_ = unit(gb_);
  V3 ac = across(gb_, a_);
  carry_ = norm(ac) > 0.5f ? unit(ac) : unit(across(carry_, a_));
  // the tip in the rest pose's axes
  V3 d = {M_[0][0] * a_.x + M_[0][1] * a_.y + M_[0][2] * a_.z, M_[1][0] * a_.x + M_[1][1] * a_.y + M_[1][2] * a_.z,
          M_[2][0] * a_.x + M_[2][1] * a_.y + M_[2][2] * a_.z};
  // azimuthal map centred on the rest direction: smooth for any move short of pointing straight back
  // (an arch over the head goes through the zenith without a jump); for small moves x,y = yaw,pitch
  float fwd = dot(d, a_), rx = dot(d, right_), uy = dot(d, up_), side = sqrtf(rx * rx + uy * uy);
  float th = atan2f(side, fwd) / kD2R;
  x_ = side > 1e-6f ? th * rx / side : 0;
  y_ = side > 1e-6f ? th * uy / side : 0;
  float roll = dot(g, a_);
  float tip = norm(across(g, a_));
  V3 gNow = {M_[0][0] * grav_.x + M_[1][0] * grav_.y + M_[2][0] * grav_.z,
             M_[0][1] * grav_.x + M_[1][1] * grav_.y + M_[2][1] * grav_.z,
             M_[0][2] * grav_.x + M_[1][2] * grav_.y + M_[2][2] * grav_.z};
  float thrust = dot(sub(acc, gNow), a_);

  // rest -> ready
  float speed = norm(g);
  if (speed > 40) { moved_ += speed * dt; if (moved_ > 25) armed_ = true; }
  if (speed < 6 && fabsf(norm(acc) - 1.0f) < 0.05f) { quiet_ += dt; qAcc_ = add(qAcc_, acc); qN_++; }
  else { quiet_ = 0; qAcc_ = {0, 0, 0}; qN_ = 0; }
  if (armed_ && !inMove_ && quiet_ >= 0.6f) {
    rest(qAcc_);
    ready_ = true; armed_ = false; moved_ = 0;
    e.kind = Event::kReady;
    return e;
  }
  if (!ready_) return e;

  // moves
  bool busy = tip > 60 || fabsf(roll) > 120 || fabsf(thrust) > 0.5f;
  if (!inMove_) {
    if (!busy) return e;
    inMove_ = true; n_ = 0; calm_ = t_ = roll_ = thrMax_ = thrMin_ = 0; thrFirst_ = 0;
  }
  if (n_ < kMax) { px_[n_] = x_; py_[n_] = y_; n_++; }
  t_ += dt;
  roll_ += fabsf(roll) * dt;
  if (thrust > thrMax_) thrMax_ = thrust;
  if (thrust < thrMin_) thrMin_ = thrust;
  if (!thrFirst_ && fabsf(thrust) > 0.4f) thrFirst_ = thrust > 0 ? 1 : -1;
  bool calm = tip < 25 && fabsf(roll) < 40 && fabsf(thrust) < 0.25f;
  calm_ = calm ? calm_ + dt : 0;
  if (t_ > 3.0f) { inMove_ = false; return e; }   // too long: not a spell
  if (calm_ < 0.2f) return e;
  inMove_ = false;
  e.kind = Event::kMove;
  e.roll = roll_;
  e.thrust = thrMax_ > -thrMin_ ? thrMax_ : thrMin_;
  e.spell = classify(e);
  if (e.spell == kNone && !e.legs[0]) e.kind = Event::kNothing;   // twitch or twist alone: ignored
  return e;
}

uint8_t Reader::classify(Event& e) {
  const float k = k_;
  // path, turning, extent, legs (U/D/L/R)
  struct Leg { char dir; float deg; };
  Leg legs[48]; int nl = 0;
  float len = 0, turn = 0, prev = 0; bool hasPrev = false;
  float minX = px_[0], maxX = px_[0], minY = py_[0], maxY = py_[0];
  int top = 0;
  for (int i = 1; i < n_; i++) {
    minX = fminf(minX, px_[i]); maxX = fmaxf(maxX, px_[i]); minY = fminf(minY, py_[i]);
    if (py_[i] > maxY) { maxY = py_[i]; top = i; }
    float dx = px_[i] - px_[i - 1], dy = py_[i] - py_[i - 1], m = sqrtf(dx * dx + dy * dy);
    len += m;
    if (m < 0.075f) continue;   // slower than ~7 deg/s
    float a = atan2f(dy, dx);
    if (hasPrev) { float da = a - prev; while (da > 3.14159265f) da -= 6.2831853f; while (da < -3.14159265f) da += 6.2831853f; turn += da; }
    prev = a; hasPrev = true;
    char dir = fabsf(dy) >= fabsf(dx) ? (dy > 0 ? 'U' : 'D') : (dx > 0 ? 'R' : 'L');
    if (nl && legs[nl - 1].dir == dir) legs[nl - 1].deg += m;
    else if (nl < 48) legs[nl++] = {dir, m};
  }
  e.path = len;
  e.turn = turn / kD2R;
  float thr = fabsf(e.thrust);
  // not drawings
  if (e.roll >= 40 * k && thr >= 0.5f * k && thrFirst_ > 0) return kLunge;
  if (e.roll >= 90 && e.roll > 1.5f * len && len < 45) return kNone;   // a wrist twist alone (tip barely moves)
  if (len < 12 * k) return kNone;                        // a twitch
  // legs: drop small ones, join equal neighbours, trim a small first/last one
  float minLeg = fmaxf(5.0f, len * 0.12f);
  Leg L[48]; int nL = 0;
  for (int i = 0; i < nl; i++) {
    if (legs[i].deg < minLeg) continue;
    if (nL && L[nL - 1].dir == legs[i].dir) L[nL - 1].deg += legs[i].deg;
    else L[nL++] = legs[i];
  }
  float big = 0;
  for (int i = 0; i < nL; i++) big = fmaxf(big, L[i].deg);
  int s0 = 0, s1 = nL, horiz = 0, nc = 0;
  while (s1 - s0 > 2 && L[s1 - 1].deg < 0.4f * big) s1--;
  while (s1 - s0 > 2 && L[s0].deg < 0.4f * big) s0++;
  for (int i = s0; i < s1 && nc < 11; i++) { e.legs[nc++] = L[i].dir; if (L[i].dir == 'L' || L[i].dir == 'R') horiz++; }
  e.legs[nc] = 0;
  float w = maxX - minX, h = maxY - minY, aturn = fabsf(e.turn);
  float x0 = px_[0], y0 = py_[0], yEnd = py_[n_ - 1];
  float rise = maxY - y0, fall = maxY - yEnd, endTol = 15 + (1 - k) * 10;
  float upAng = atan2f(rise, px_[top] - x0) / kD2R;   // direction from the start to the highest point
  if (aturn >= 140 && aturn <= 260 && rise >= 35 * k && e.roll >= 60 * k) return kArch;
  const char* s = e.legs;
  if (!strncmp(s, "RLR", 3) || !strncmp(s, "LRL", 3) || (horiz >= 3 && h < 0.6f * w)) return kZigZag;
  if (aturn >= 270 - (1 - k) * 80 && fminf(w, h) > 0.4f * fmaxf(w, h)) return e.turn > 0 ? kCircleCCW : kCircleCW;
  if (rise >= 18 * k && fall >= 18 * k && fabsf(yEnd - y0) <= endTol) {
    if (upAng >= 60 && upAng <= 120 && w < 0.7f * h) return kStrike;
    if (upAng > 120 && upAng <= 170) return kHook;
  }
  return kNone;
}

}  // namespace spells
