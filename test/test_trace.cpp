// test_trace.cpp — host test for firmware/MagicWand/trace.* (spells as drawings).
// A pretend hand points the wand somewhere (front, side walls, floor, ceiling, behind), holds
// still (the wand must say "ready"), draws a move, holds still again. Every grip roll and
// sensor mounting must give the same name.
//   g++ -O2 -std=c++17 -Ifirmware/MagicWand test/test_trace.cpp firmware/MagicWand/trace.cpp -o build/test_trace
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "trace.h"

using wand::Vec3;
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

enum Move { CIRCLE, ZIGZAG, UPDOWN, DOWNUP, TWIST, THRUST, NUM_MOVES };
static const char* kMove[] = {"circle", "zigzag", "updown", "downup", "twist", "thrust"};
static const wand::Spell kWant[] = {wand::kSpCircleL, wand::kSpZigZag, wand::kSpUpDown, wand::kSpDownUp, wand::kSpTwist, wand::kSpThrust};

struct Hand {
  M3 R;          // body (sensor) -> world; world: x right, y forward, z up
  Vec3 A;        // wand axis in sensor axes
  Vec3 upCarry{0, 0, 1};
  wand::Tracer tr;
  int ready = 0;
  wand::TraceEvent last;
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
    wand::TraceEvent e = tr.update(acc, gyro, dt);
    if (e.kind == wand::TraceEvent::kReady) ready++;
    if (e.kind == wand::TraceEvent::kMove) last = e;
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
  void perform(Move m, float P = 160) {
    float dur = m == CIRCLE ? 1.0f : m == ZIGZAG ? 0.9f : m == TWIST ? 0.8f : m == THRUST ? 0.3f : 0.7f;
    { Vec3 t = mv(R, A); fUp = nz(ad(upCarry, sc(t, -dt3(upCarry, t)))); fRight = cr(t, fUp); fixed = true; }
    for (int i = 0; i < dur * 100; i++) {
      float s = i / (dur * 100), r = 0, u = 0, roll = 0, th = 0;
      switch (m) {
        case CIRCLE: { float e = 0.6f * bump(s, 0, 1) + 0.4f; r = 0.8f * P * e * cosf(6.2832f * s); u = 0.8f * P * e * sinf(6.2832f * s); break; }
        case ZIGZAG: r = P * (bump(s, 0, 0.33f) - bump(s, 0.33f, 0.66f) + bump(s, 0.66f, 1)); break;
        case UPDOWN: u = P * (bump(s, 0, 0.5f) - bump(s, 0.5f, 1)); break;
        case DOWNUP: u = -P * (bump(s, 0, 0.5f) - bump(s, 0.5f, 1)); break;
        case TWIST: roll = 320 * sinf(6.2832f * 1.5f * s); r = 18 * sinf(6.2832f * 1.5f * s + 1); u = 12 * sinf(6.2832f * 3 * s); break;
        case THRUST: th = 1.6f * sinf(6.2832f * s); u = 8 * sinf(6.2832f * s); break;
        default: break;
      }
      step(r, u, roll, th, 0.01f);
    }
    fixed = false;
  }
};

int main() {
  const Vec3 mounts[] = {{0, 1, 0}, {1, 0, 0}, {0, 0, 1}, {-1, 0, 0}};
  struct Where { const char* n; float yaw, pitch; } places[] = {
      {"front", 0, 10}, {"left wall", -85, 5}, {"right wall", 85, 5}, {"floor", 0, -60}, {"feet", 0, -82}, {"ceiling", 0, 80}, {"behind", 170, 15}};
  int ok = 0, total = 0, readyFail = 0;
  for (const Vec3& mount : mounts)
    for (int grip = 0; grip < 360; grip += 45)
      for (const Where& w : places)
        for (int m = 0; m < NUM_MOVES; m++) {
          Hand h;
          h.A = mount;
          h.tr.setAxis(mount);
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
          h.last = wand::TraceEvent();
          float P = 130 + 60 * frand();
          h.perform((Move)m, P);
          h.hold(0.5f);
          total++;
          bool good = h.last.kind == wand::TraceEvent::kMove && h.last.spell == kWant[m];
          if (m == CIRCLE && h.last.spell == wand::kSpCircleR) good = true;
          if (good) ok++;
          else if (total - ok <= 25)
            printf("  miss: mount(%g,%g,%g) grip %3d %-10s %-6s -> %-10s seq=%-6s path=%5.1f turn=%6.1f roll=%5.1f thr=%5.2f ready=%d\n", mount.x, mount.y, mount.z, grip, w.n, kMove[m],
                   h.last.kind == wand::TraceEvent::kMove ? wand::spellName(h.last.spell) : "(none)", h.last.seq, h.last.pathDeg, h.last.turnDeg, h.last.rollDeg, h.last.thrustG, gotReady);
        }
  printf("trace: %d/%d named right (%.1f%%), ready missed %d times\n", ok, total, 100.0 * ok / total, readyFail);
  return ok * 100 >= total * 95 ? 0 : 1;
}
