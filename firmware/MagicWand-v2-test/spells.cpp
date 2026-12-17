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

static const char* const kNames[kNumSpells] = {"ZigZag", "CircleCW", "CircleCCW", "Strike", "Attack", "Lunge", "Hook"};
const char* name(uint8_t s) { return s < kNumSpells ? kNames[s] : "?"; }
int fromName(const char* s) {
  for (int i = 0; i < kNumSpells; i++) if (!strcasecmp(s, kNames[i])) return i;
  return -1;
}


// ---------------------------------------------------------------- shapes
// A drawing is a spell only if it looks like that spell's shape. Both are resampled to kN points evenly
// along the path, moved so their centre is at 0 and scaled so the larger side is 1 (proportions kept:
// a tall strike is not a wide zigzag). Score = mean distance between matching points, best over a small
// tilt (up to 12 degrees: a hand is never exactly level). Direction matters: no mirror, no big rotation.
static const int kN = 32;
struct P2 { float x, y; };
struct Shape { uint8_t spell; P2 p[kN]; };
static const int kMaxShapes = 56;   // 51 used
static Shape shapes[kMaxShapes];
static int nShapes = 0;

static void resample(const P2* in, int n, P2* out) {
  float total = 0;
  for (int i = 1; i < n; i++) total += hypotf(in[i].x - in[i - 1].x, in[i].y - in[i - 1].y);
  if (n < 2 || total < 1e-6f) { for (int i = 0; i < kN; i++) out[i] = n ? in[0] : P2{0, 0}; return; }
  float step = total / (kN - 1), acc = 0;
  int k = 1;
  out[0] = in[0];
  P2 prev = in[0];
  for (int i = 1; i < n && k < kN; i++) {
    float d = hypotf(in[i].x - prev.x, in[i].y - prev.y);
    while (acc + d >= step && k < kN) {
      float t = (step - acc) / d;
      prev = {prev.x + t * (in[i].x - prev.x), prev.y + t * (in[i].y - prev.y)};
      out[k++] = prev;
      d = hypotf(in[i].x - prev.x, in[i].y - prev.y);
      acc = 0;
    }
    acc += d;
    prev = in[i];
  }
  while (k < kN) out[k++] = in[n - 1];
}

static void normalise(P2* p) {
  float cx = 0, cy = 0, x0 = 1e9f, x1 = -1e9f, y0 = 1e9f, y1 = -1e9f;
  for (int i = 0; i < kN; i++) { cx += p[i].x; cy += p[i].y; x0 = fminf(x0, p[i].x); x1 = fmaxf(x1, p[i].x); y0 = fminf(y0, p[i].y); y1 = fmaxf(y1, p[i].y); }
  cx /= kN; cy /= kN;
  float s = fmaxf(x1 - x0, y1 - y0);
  if (s < 1e-6f) s = 1;
  for (int i = 0; i < kN; i++) p[i] = {(p[i].x - cx) / s, (p[i].y - cy) / s};
}

static void addShape(uint8_t spell, const P2* pts, int n) {
  if (nShapes >= kMaxShapes) return;
  Shape& sh = shapes[nShapes++];
  sh.spell = spell;
  resample(pts, n, sh.p);
  normalise(sh.p);
}

static void addArc(uint8_t spell, float cx, float cy, float r, float a0, float sweep, const P2* lead = nullptr) {
  P2 pts[50];
  int n = 0;
  if (lead) pts[n++] = *lead;
  for (int i = 0; i <= 40; i++) { float a = (a0 + sweep * i / 40) * kD2R; pts[n++] = {cx + r * cosf(a), cy + r * sinf(a)}; }
  addShape(spell, pts, n);
}

static void buildShapes() {
  if (nShapes) return;
  // circles: a full turn starting anywhere (8 starts), and a turn and a bit
  for (int a = 0; a < 360; a += 45) {
    addArc(kCircleCW, 0, 0, 1, (float)a, -360);
    addArc(kCircleCCW, 0, 0, 1, (float)a, 360);
  }
  for (int a = 0; a < 360; a += 90) {
    addArc(kCircleCW, 0, 0, 1, (float)a, -420);
    addArc(kCircleCCW, 0, 0, 1, (float)a, 420);
    addArc(kCircleCW, 0, 0, 1, (float)a + 45, -330);   // a hand often stops a little short
    addArc(kCircleCCW, 0, 0, 1, (float)a + 45, 330);
  }
  // zigzag: three strokes side to side, flat or stepping down (a Z), starting either way
  for (int dir = -1; dir <= 1; dir += 2)
    for (int di = 0; di < 3; di++) {
      const float drop = di == 0 ? 0.0f : di == 1 ? 0.15f : 0.4f;
      const P2 z[] = {{0, 0}, {1.0f * dir, -drop}, {0, -2 * drop}, {1.0f * dir, -3 * drop}};
      addShape(kZigZag, z, 4);
    }
  // strike: up, then down past the start to the target
  { const P2 s1[] = {{0, 0}, {0, 1}, {0, -0.25f}}; addShape(kStrike, s1, 3); }
  { const P2 s2[] = {{0, 0}, {0, 1}, {0, 0}}; addShape(kStrike, s2, 3); }
  // hook: up and to the left, then back down onto the target (straight back, or curving round)
  { const P2 h1[] = {{0, 0}, {-0.7f, 1}, {0, 0}}; addShape(kHook, h1, 3); }
  { const P2 h2[] = {{0, 0}, {-1, 1}, {0, 0}}; addShape(kHook, h2, 3); }
  { const P2 h3[] = {{0, 0}, {-0.45f, 0.8f}, {-0.7f, 1}, {-0.55f, 0.6f}, {0, 0}}; addShape(kHook, h3, 5); }
}

static float shapeDist(const P2* a, const P2* b) {
  float best = 1e9f;
  for (int deg = -12; deg <= 12; deg += 6) {
    float c = cosf(deg * kD2R), s = sinf(deg * kD2R), d = 0;
    for (int i = 0; i < kN; i++) {
      float x = a[i].x * c - a[i].y * s, y = a[i].x * s + a[i].y * c;
      d += hypotf(x - b[i].x, y - b[i].y);
    }
    best = fminf(best, d / kN);
  }
  return best;
}

// Best spell for a drawing, and the next-best other spell.
static void matchShape(const float* xs, const float* ys, int n, Event& e, bool extra) {
  buildShapes();
  static P2 in[300], q[kN];
  if (n > 300) n = 300;
  for (int i = 0; i < n; i++) in[i] = {xs[i], ys[i]};
  resample(in, n, q);
  normalise(q);
  float best[kNumSpells];
  for (int i = 0; i < kNumSpells; i++) best[i] = 9;
  for (int k = 0; k < nShapes; k++) {
    uint8_t sp = shapes[k].spell;
    if (!extra && sp == kHook) continue;   // the extra spells are off: not even candidates
    best[sp] = fminf(best[sp], shapeDist(q, shapes[k].p));
  }
  e.spell = kNone; e.score = e.nextScore = 9; e.next = kNone;
  for (int i = 0; i < kNumSpells; i++) {
    if (best[i] < e.score) { e.nextScore = e.score; e.next = e.spell; e.score = best[i]; e.spell = i; }
    else if (best[i] < e.nextScore) { e.nextScore = best[i]; e.next = i; }
  }
}

void Reader::setAxis(V3 a) { a_ = unit(a); init_ = false; ready_ = false; armed_ = true; }
void Reader::setExtra(bool on) { extra_ = on; }
void Reader::setSens(int s) { if (s < 1) s = 1; if (s > 10) s = 10; k_ = 1.5f - s / 10.0f; sens_ = s; }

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
  if (armed_ && !inMove_ && quiet_ >= 0.45f) {   // hold still 0.45 s (was 0.6, Dec 16)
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
  for (int i = 1; i < n_; i++) {
    minX = fminf(minX, px_[i]); maxX = fmaxf(maxX, px_[i]); minY = fminf(minY, py_[i]);
    maxY = fmaxf(maxY, py_[i]);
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
  // not drawings
  // Lunge: a twist and a push forward with the tip still pointing the same way. A swing also twists and
  // shakes the wand along its length, so the push must come forward first, and the tip
  // must not travel (a drawing goes on to be read as one).
  if (extra_ && e.roll >= 40 * k && thrMax_ >= 0.5f * k && thrFirst_ > 0 && len < 40 && fabsf(e.turn) < 200) return kLunge;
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
  // ZigZag is a shake side to side, however it starts and however many strokes (real casts, Dec 11:
  // left-right-left along one line, starting in the middle): three or more legs, all sideways, and flat.
  {
    bool side = nc >= 3;
    for (int i = 0; i < nc; i++) if (e.legs[i] != 'L' && e.legs[i] != 'R') side = false;
    float w = maxX - minX, h = maxY - minY;
    if (side && w >= 15 * k && h < 0.45f * w) { e.best = kZigZag; e.score = 0; return kZigZag; }
  }
  // the drawing must look like the spell: close to its shape, and clearly closer than to any other
  matchShape(px_, py_, n_, e, extra_);
  // Attack (fencing). His real attacks (Dec 12, 13 casts): the tip goes 120-145 degrees away and comes
  // back, like his Strikes (110-120 up and down), but it crosses sideways at the far end (legs U-L-R-D),
  // so the path is much longer for the reach: 2.6-3.4 x (Strikes 2.1-2.2 x). If he pauses at the far
  // end, the way back is a move of its own that starts far out: that counts too. A circle also travels
  // ~3 x its size, so a clear circle wins first.
  {
    int ip = 0; float dmax = 0;
    for (int i = 0; i < n_; i++) { float d = sqrtf(px_[i] * px_[i] + py_[i] * py_[i]); if (d > dmax) { dmax = d; ip = i; } }
    float d0 = sqrtf(px_[0] * px_[0] + py_[0] * py_[0]), dEnd = sqrtf(px_[n_ - 1] * px_[n_ - 1] + py_[n_ - 1] * py_[n_ - 1]);
    int ib = ip;
    while (ib < n_ - 1 && sqrtf(px_[ib] * px_[ib] + py_[ib] * py_[ib]) > 0.3f * dmax) ib++;
    float back = (ib - ip) * 0.01f;   // seconds (100 Hz)
    float lim = 0.09f + 0.01f * sens_;
    bool circle = (e.spell == kCircleCW || e.spell == kCircleCCW) && e.score <= lim && e.score <= 0.6f * e.nextScore;
    bool farHome = dmax >= 80 * k && dEnd <= 0.3f * dmax && back <= 0.6f;
    bool crossing = len >= 2.45f * dmax;          // out, across, back
    bool returnOnly = d0 >= 0.7f * dmax;          // the wind-up was its own move (a pause at the far end)
    if (!circle && farHome && (crossing || returnOnly)) { e.best = kAttack; e.score = 0; e.next = kNone; return kAttack; }
  }
  // Real casts (Dec 11): clear circles and strikes score 0.03-0.08 with the next shape at 0.13-0.26, so
  // "clearly closer to one shape than to any other" is what tells a spell, not how perfect it is.
  float limit = 0.09f + 0.01f * sens_;   // sensitivity 1: 0.10 (strict) ... 5: 0.14 ... 10: 0.19 (loose)
  uint8_t got = e.spell;
  e.best = got;
  e.spell = kNone;
  if (got == kNone || e.score > limit) return kNone;
  float h = maxY - minY;
  if (got == kCircleCW || got == kCircleCCW) {   // a circle comes back to where it started (2/3 of one is not a circle)
    float dx = px_[n_ - 1] - px_[0], dy = py_[n_ - 1] - py_[0], size = fmaxf(maxX - minX, h);
    if (sqrtf(dx * dx + dy * dy) > 0.4f * size) return kNone;
  }
  if (e.next != kNone && e.score > 0.6f * e.nextScore) return kNone;   // not clearly one shape: not sure
  return got;
}

}  // namespace spells
