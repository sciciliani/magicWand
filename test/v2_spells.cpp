// v2_spells.cpp — host test for firmware/MagicWand-v2/spells.* (docs/MagicWand-v2.md §4).
// A pretend hand points the wand somewhere (front, side walls, floor, ceiling, behind), holds
// still (the wand must say "ready"), draws a move, holds still again. Every grip roll and
// sensor mounting must give the same name.
//   g++ -O2 -std=c++17 -Ifirmware/MagicWand-v2 test/v2_spells.cpp firmware/MagicWand-v2/spells.cpp -o build/v2_spells && ./build/v2_spells
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "spells.h"

using Vec3 = spells::V3;
static const float D2R = 0.017453293f;
struct M3 { float m[3][3]; };
static Vec3 mv(const M3& R, Vec3 v) { return {R.m[0][0]*v.x+R.m[0][1]*v.y+R.m[0][2]*v.z, R.m[1][0]*v.x+R.m[1][1]*v.y+R.m[1][2]*v.z, R.m[2][0]*v.x+R.m[2][1]*v.y+R.m[2][2]*v.z}; }
static Vec3 mtv(const M3& R, Vec3 v) { return {R.m[0][0]*v.x+R.m[1][0]*v.y+R.m[2][0]*v.z, R.m[0][1]*v.x+R.m[1][1]*v.y+R.m[2][1]*v.z, R.m[0][2]*v.x+R.m[1][2]*v.y+R.m[2][2]*v.z}; }
static M3 mm(const M3& A, const M3& B) { M3 C{}; for (int i=0;i<3;i++) for (int j=0;j<3;j++) for (int k=0;k<3;k++) C.m[i][j]+=A.m[i][k]*B.m[k][j]; return C; }
static Vec3 cr(Vec3 a, Vec3 b) { return {a.y*b.z-a.z*b.y, a.z*b.x-a.x*b.z, a.x*b.y-a.y*b.x}; }
static Vec3 sc(Vec3 a, float s) { return {a.x*s, a.y*s, a.z*s}; }
static Vec3 ad(Vec3 a, Vec3 b) { return {a.x+b.x, a.y+b.y, a.z+b.z}; }
static float dt3(Vec3 a, Vec3 b) { return a.x*b.x+a.y*b.y+a.z*b.z; }
static Vec3 nz(Vec3 a) { float n = sqrtf(dt3(a,a)); return n > 1e-9f ? sc(a, 1/n) : Vec3{0,0,1}; }
static M3 axang(Vec3 a, float ang) {
  a = nz(a); float c = cosf(ang), s = sinf(ang), t = 1 - c;
  return {{{t*a.x*a.x+c, t*a.x*a.y-s*a.z, t*a.x*a.z+s*a.y}, {t*a.x*a.y+s*a.z, t*a.y*a.y+c, t*a.y*a.z-s*a.x}, {t*a.x*a.z-s*a.y, t*a.y*a.z+s*a.x, t*a.z*a.z+c}}};
}
static unsigned long long rng = 88172645463325252ull;
static float frand() { rng ^= rng << 13; rng ^= rng >> 7; rng ^= rng << 17; return (rng >> 11) * (1.0 / 9007199254740992.0); }
static float gauss() { return (frand() + frand() + frand() + frand() - 2) * 1.7f; }
static float bump(float s, float a, float b) { if (s <= a || s >= b) return 0; float x = (s - a) / (b - a); return sinf(3.14159265f * x) * sinf(3.14159265f * x); }

enum Move { ZIGZAG, CIRCLE_CW, CIRCLE_CCW, STRIKE, ARCH, LUNGE, HOOK, TWIST, BUMP, PART_CIRCLE, SWIPE, LETTER_S, LETTER_V, ATTACK, NUM_MOVES };
static const char* kMove[] = {"zigzag", "circle-cw", "circle-ccw", "strike", "arch", "lunge", "hook", "twist-only", "bump", "2/3-circle", "swipe", "letter-S", "letter-V", "attack"};
static const int kWant[] = {spells::kZigZag, spells::kCircleCW, spells::kCircleCCW, spells::kStrike, -1, spells::kLunge, spells::kHook, -1, -1, -1, -1, -1, -1, spells::kAttack};   // the arch over the head is no longer a spell

struct Hand {
  M3 R;          // body (sensor) -> world; world: x right, y forward, z up
  Vec3 A;        // wand axis in sensor axes
  Vec3 upCarry{0, 0, 1};
  spells::Reader tr;
  int ready = 0, moves = 0;
  spells::Event last;
  bool fixed = false; Vec3 fUp{0, 0, 1}, fRight{1, 0, 0};   // while drawing: the person's own screen axes
  void step(float r, float u, float roll, float thrustG, float dt) {   // tip deg/s right/up, roll deg/s, push g
    Vec3 t = mv(R, A);
    Vec3 upP = ad(Vec3{0, 0, 1}, sc(t, -t.z));
    if (sqrtf(dt3(upP, upP)) < 0.3f) upP = ad(upCarry, sc(t, -dt3(upCarry, t)));
    upP = nz(upP); upCarry = upP;
    Vec3 rightP = cr(t, upP);
    if (fixed) { upP = fUp; rightP = fRight; }   // a drawing turns about fixed axes (a flat screen in front of you)
    Vec3 w = ad(ad(sc(upP, -r * D2R), sc(rightP, u * D2R)), sc(t, roll * D2R));
    float ang = sqrtf(dt3(w, w)) * dt;
    if (ang > 1e-9f) R = mm(axang(w, ang), R);
    Vec3 gyro = sc(mtv(R, w), 1 / D2R);
    Vec3 accW = ad(Vec3{0, 0, 1}, sc(mv(R, A), thrustG));
    Vec3 acc = mtv(R, accW);
    gyro = ad(gyro, Vec3{gauss() * 0.8f, gauss() * 0.8f, gauss() * 0.8f});
    acc = ad(acc, Vec3{gauss() * 0.006f, gauss() * 0.006f, gauss() * 0.006f});
    spells::Event e = tr.update(acc, gyro, dt);
    if (e.kind == spells::Event::kReady) ready++;
    if (e.kind == spells::Event::kMove) { last = e; moves++; }
  }
  void hold(float s) { for (int i = 0; i < s * 100; i++) step(0, 0, 0, 0, 0.01f); }
  void aim(float yawDeg, float pitchDeg, float s = 0.8f) {   // turn the tip toward a direction smoothly
    for (int i = 0; i < s * 100; i++) {
      Vec3 t = mv(R, A);
      float p = asinf(fmaxf(-1, fminf(1, t.z))) / D2R, y = atan2f(t.x, t.y) / D2R;
      float dy = yawDeg - y; while (dy > 180) dy -= 360; while (dy < -180) dy += 360;
      float k = 6.0f * fminf(1.0f, i / 20.0f);
      step(fabsf(p) < 80 ? dy * k : 0, (pitchDeg - p) * k, 0, 0, 0.01f);
    }
  }
  // Arch: a semicircle over the head = a turn of 180 deg about a fixed centre direction C that sits
  // `rho` to the right of where the wand points: up first, over, and down at the same height.
  Vec3 archC{0, 1, 0}; float archSign = 1;
  void archStart(float rho) {
    Vec3 t = mv(R, A);
    archC = mv(axang(sc(fUp, -1), rho * D2R), t);
    Vec3 v0 = cr(archC, t);
    archSign = dt3(v0, fUp) > 0 ? 1 : -1;
  }
  void archStep(float s, float dur, float roll) {
    float rate = 180.0f / dur * 1.5f * bump(s, 0, 1) * 1.0f;   // integral of bump = 0.5 -> ~180 deg... scaled below
    Vec3 t = mv(R, A);
    Vec3 w = ad(sc(archC, archSign * rate * 1.333f * D2R), sc(t, roll * D2R));
    float ang = sqrtf(dt3(w, w)) * 0.01f;
    if (ang > 1e-9f) R = mm(axang(w, ang), R);
    Vec3 gyro = ad(sc(mtv(R, w), 1 / D2R), Vec3{gauss() * 0.8f, gauss() * 0.8f, gauss() * 0.8f});
    Vec3 acc = ad(mtv(R, Vec3{0, 0, 1}), Vec3{gauss() * 0.006f, gauss() * 0.006f, gauss() * 0.006f});
    spells::Event e = tr.update(acc, gyro, 0.01f);
    if (e.kind == spells::Event::kReady) ready++;
    if (e.kind == spells::Event::kMove) { last = e; moves++; }
  }
  void perform(Move m, float P = 160) {
    float dur = m == ZIGZAG ? 0.9f : (m == CIRCLE_CW || m == CIRCLE_CCW) ? 1.0f : m == ARCH ? 1.0f : m == LUNGE ? 0.45f : m == TWIST ? 0.8f : m == BUMP ? 0.08f : m == PART_CIRCLE ? 0.7f : m == SWIPE ? 0.4f : m == LETTER_S ? 1.0f : m == ATTACK ? 1.05f : 0.7f;
    { Vec3 t = mv(R, A); fUp = nz(ad(upCarry, sc(t, -dt3(upCarry, t)))); fRight = cr(t, fUp); fixed = true; }
    if (m == ARCH) archStart(45 + P / 8);
    for (int i = 0; i < dur * 100; i++) {
      float s = i / (dur * 100), r = 0, u = 0, roll = 0, th = 0;
      switch (m) {
        case ZIGZAG: r = P * (bump(s, 0, 0.33f) - bump(s, 0.33f, 0.66f) + bump(s, 0.66f, 1)); break;
        case CIRCLE_CCW: case CIRCLE_CW: { float e = 0.3f * bump(s, 0, 1) + 0.7f, a = 6.2832f * s;
          r = -0.8f * P * e * sinf(a); u = 0.8f * P * e * cosf(a); if (m == CIRCLE_CW) r = -r; break; }
        case STRIKE: u = P * (bump(s, 0, 0.45f) - 1.3f * bump(s, 0.45f, 1) * 0.77f); r = 6 * sinf(6.2832f * s); break;
        case HOOK: { float b1 = bump(s, 0, 0.5f), b2 = bump(s, 0.5f, 1); r = -0.75f * P * b1 + 0.75f * P * b2; u = P * b1 - P * b2; break; }
        case ARCH: roll = 220 * sinf(6.2832f * s); break;   // the sweep itself: archStep() below
        case LUNGE: roll = 300 * bump(s, 0, 0.7f); th = 1.3f * sinf(6.2832f * s); u = 6 * sinf(6.2832f * s); break;
        case TWIST: roll = 320 * sinf(6.2832f * 1.5f * s); r = 18 * sinf(6.2832f * 1.5f * s + 1); u = 12 * sinf(6.2832f * 3 * s); break;
        case BUMP: th = 0.6f * sinf(6.2832f * s); r = 40 * sinf(6.2832f * s); break;
        case PART_CIRCLE: { float a = 4.19f * s; r = 1.2f * P * cosf(a); u = -1.2f * P * sinf(a); break; }   // two thirds of a turn: right, down, left, up a bit
        case SWIPE: r = P * bump(s, 0, 1) * 1.3f; break;
        case LETTER_S: { float a = 6.2832f * s; r = -0.6f * P * sinf(a) * (s < 0.5f ? 1 : -1); u = -0.6f * P * fabsf(cosf(a)) - 0.2f * P; break; }
        case ATTACK: u = (330 + P) * (bump(s, 0, 0.4f) - bump(s, 0.6f, 1)); r = 4.0f * P * (bump(s, 0.3f, 0.5f) - bump(s, 0.5f, 0.7f)); break;   // like his: far up, across at the top, back
        case LETTER_V: u = -P * bump(s, 0, 0.5f) + P * bump(s, 0.5f, 1); r = 0.5f * P; break;
        default: break;
      }
      if (m == ARCH) archStep(s, dur, roll); else step(r, u, roll, th, 0.01f);
    }
    fixed = false;
  }
};

int main() {
  const Vec3 mounts[] = {{0, 1, 0}, {1, 0, 0}, {0, 0, 1}, {-1, 0, 0}};
  struct Where { const char* n; float yaw, pitch; } places[] = {
      {"front", 0, 10}, {"left wall", -85, 5}, {"right wall", 85, 5}, {"floor", 0, -60}, {"feet", 0, -82}, {"ceiling", 0, 80}, {"behind", 170, 15}};
  int ok = 0, total = 0, readyFail = 0;
  float worstOk = 0, bestBad = 9, scoreSum[NUM_MOVES] = {0}, scoreMax[NUM_MOVES] = {0}, scoreMin[NUM_MOVES]; int scoreN[NUM_MOVES] = {0};
  for (float& x : scoreMin) x = 9;
  for (const Vec3& mount : mounts)
    for (int grip = 0; grip < 360; grip += 45)
      for (const Where& w : places)
        for (int m = 0; m < NUM_MOVES; m++) {
          Hand h;
          h.A = mount;
          h.tr.setAxis(mount); h.tr.setExtra(true);
          // body -> world: sensor axis `mount` points forward (+y world), then rolled by grip
          Vec3 a = mount, f{0, 1, 0};
          Vec3 ax = cr(a, f);
          float ang = acosf(fmaxf(-1, fminf(1, dt3(a, f))));
          M3 R0 = sqrtf(dt3(ax, ax)) < 1e-6f ? (dt3(a, f) > 0 ? axang({0, 0, 1}, 0) : axang({0, 0, 1}, 3.14159f)) : axang(ax, ang);
          h.R = mm(axang(f, grip * D2R), R0);
          h.hold(0.3f);
          h.aim(w.yaw, w.pitch);
          int r0 = h.ready;
          h.hold(0.9f);
          bool gotReady = h.ready > r0;
          if (!gotReady) readyFail++;
          h.last = spells::Event();
          h.moves = 0;
          float P = 130 + 60 * frand();
          h.perform((Move)m, P);
          h.hold(0.5f);
          total++;
          bool fired = h.moves && h.last.spell != spells::kNone;
          bool good = kWant[m] < 0 ? !fired : (fired && h.last.spell == kWant[m]);
          if (h.moves && m != LUNGE && m != TWIST && m != BUMP) { float sc = h.last.score; scoreSum[m] += sc; scoreN[m]++; if (sc > scoreMax[m]) scoreMax[m] = sc; if (sc < scoreMin[m]) scoreMin[m] = sc; if (kWant[m] >= 0 && good) { if (sc > worstOk) worstOk = sc; } else if (kWant[m] < 0 && sc < bestBad) bestBad = sc; }
          if (good) ok++;
          else if (total - ok <= 25)
            printf("  miss: mount(%g,%g,%g) grip %3d %-10s %-6s -> %-10s seq=%-6s path=%5.1f turn=%6.1f roll=%5.1f thr=%5.2f score=%.3f next=%s %.3f ready=%d\n", mount.x, mount.y, mount.z, grip, w.n, kMove[m],
                   h.moves ? spells::name(h.last.spell) : "(none)", h.last.legs, h.last.path, h.last.turn, h.last.roll, h.last.thrust, h.last.score, spells::name(h.last.next), h.last.nextScore, gotReady);
        }
  for (int m = 0; m < NUM_MOVES; m++) if (scoreN[m]) printf("  %-11s score min %.3f mean %.3f max %.3f\n", kMove[m], scoreMin[m], scoreSum[m] / scoreN[m], scoreMax[m]);
  printf("shape score: worst right spell %.3f, closest non-spell %.3f\n", worstOk, bestBad);
  printf("v2 spells: %d/%d named right (%.1f%%), ready missed %d times\n", ok, total, 100.0 * ok / total, readyFail);
  return ok == total ? 0 : 1;
}
