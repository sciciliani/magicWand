// v2_replay.cpp — replays a recording from record.html through the firmware's spell reader.
// Reads lines from stdin:  "A x y z" (axis), "K sens", "D dt_s" (sample period),
//   "S t_ms ax ay az gx gy gz [seq]" (mg, 0.1 deg/s; seq = the wand's sample number, so dropped lines keep time)
// Writes one line per event:  "READY t"  /  "MOVE t spell legs path turn roll thrust n x0,y0;x1,y1;..."
// Driven by test/v2_replay.py, which lines the events up with the takes.
//   g++ -O2 -std=c++17 -Ifirmware/MagicWand-v2-test test/v2_replay.cpp firmware/MagicWand-v2-test/spells.cpp -o build/v2_replay
#include <stdio.h>
#include <math.h>
#include <string.h>

#include "spells.h"

int main() {
  spells::Reader r;
  char line[256];
  float period = 0.01f, tx[400], ty[400];
  unsigned lastSeq = 0;
  bool haveSeq = false;
  int n = 0;
  while (fgets(line, sizeof line, stdin)) {
    if (line[0] == 'A') { float x, y, z; if (sscanf(line + 1, "%f %f %f", &x, &y, &z) == 3) r.setAxis({x, y, z}); continue; }
    if (line[0] == 'D') { sscanf(line + 1, "%f", &period); continue; }
    if (line[0] == 'K') { int k; if (sscanf(line + 1, "%d", &k) == 1) r.setSens(k); continue; }
    if (line[0] != 'S') continue;
    float t, ax, ay, az, gx, gy, gz;
    unsigned seq;
    int got = sscanf(line + 1, "%f %f %f %f %f %f %f %u", &t, &ax, &ay, &az, &gx, &gy, &gz, &seq);
    if (got < 7) continue;
    float dt = period;
    if (got == 8) {   // dropped lines: the reader still sees the right time pass
      if (haveSeq) { unsigned d = (seq - lastSeq) & 0xFFFF; if (d >= 1 && d < 50) dt = period * d; }
      lastSeq = seq; haveSeq = true;
    }
    spells::Event e = r.update({ax / 1000, ay / 1000, az / 1000}, {gx / 10, gy / 10, gz / 10}, dt);
    // keep the tip's trace while a move is going on (the reader's own copy is private)
    bool moving = r.ready() && (fabsf(r.x()) > 0 || fabsf(r.y()) > 0);
    if (moving && n < 400) { tx[n] = r.x(); ty[n] = r.y(); n++; }
    if (e.kind == spells::Event::kReady) { printf("READY %.0f\n", t); n = 0; }
    if (e.kind == spells::Event::kMove) {
      printf("MOVE %.0f %s %s %.0f %.0f %.0f %.2f %d %s %.3f %s %.3f ", t, spells::name(e.spell), e.legs[0] ? e.legs : "-", e.path, e.turn, e.roll, e.thrust, n,
             spells::name(e.best), e.score, spells::name(e.next), e.nextScore);
      for (int i = 0; i < n; i += 2) printf("%.0f,%.0f;", tx[i], ty[i]);
      printf("\n");
      n = 0;
    }
  }
}
