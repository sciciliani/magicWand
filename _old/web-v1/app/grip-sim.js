// grip-sim.js — a pretend wand with real physics, for the grip lab's demo (grip.html?demo).
// A hand holds the wand pointing forward, rolled by `grip` degrees around its length, and
// moves the tip; the sensor sits in the wand with its own axes (`mount`: which sensor axis
// points to the tip). From that it makes the raw IMU readings the real wand would make, and
// runs the firmware's own maths (FeatureFrame) with the wand's axis SETTING on them.
// With the default mount (+Y) and the factory setting (+X) it shows exactly the problem:
// up-down turns into right-left when the wand is rolled.
import { MockWand } from './wand-link.js';
import { FeatureFrame, v3 } from './grip-math.js';

const D2R = Math.PI / 180;
const matMul = (A, B) => A.map((r) => [0, 1, 2].map((j) => r[0] * B[0][j] + r[1] * B[1][j] + r[2] * B[2][j]));
const matVec = (A, v) => A.map((r) => r[0] * v[0] + r[1] * v[1] + r[2] * v[2]);
const T = (A) => [0, 1, 2].map((i) => [A[0][i], A[1][i], A[2][i]]);
const Rx = (a) => [[1, 0, 0], [0, Math.cos(a), -Math.sin(a)], [0, Math.sin(a), Math.cos(a)]];
const Ry = (a) => [[Math.cos(a), 0, Math.sin(a)], [0, 1, 0], [-Math.sin(a), 0, Math.cos(a)]];
const Rz = (a) => [[Math.cos(a), -Math.sin(a), 0], [Math.sin(a), Math.cos(a), 0], [0, 0, 1]];
// body frame: x = wand's right, y = along the wand (handle -> tip), z = wand's top
const MOUNTS = {   // sensor = S · body
  '+Y': [[1, 0, 0], [0, 1, 0], [0, 0, 1]],
  '-Y': [[-1, 0, 0], [0, -1, 0], [0, 0, 1]],
  '+X': [[0, 1, 0], [-1, 0, 0], [0, 0, 1]],
  '-X': [[0, -1, 0], [1, 0, 0], [0, 0, 1]],
  '+Z': [[1, 0, 0], [0, 0, -1], [0, 1, 0]],
};
const rot = (k, a) => {   // rotation by angle a about unit axis k (Rodrigues)
  const [x, y, z] = k, c = Math.cos(a), s = Math.sin(a), C = 1 - c;
  return [[c + x * x * C, x * y * C - z * s, x * z * C + y * s], [y * x * C + z * s, c + y * y * C, y * z * C - x * s], [z * x * C - y * s, z * y * C + x * s, c + z * z * C]];
};
const bump = (s, a, b) => (s <= a || s >= b ? 0 : Math.sin(Math.PI * (s - a) / (b - a)) ** 2);
const noise = (s) => (Math.random() - 0.5) * 2 * s;

export class SimWand extends MockWand {
  constructor({ mount = '+Y' } = {}) {
    super();
    this.mount = MOUNTS[mount] ? mount : '+Y';
    this.s.fw = '0.7.7-demo';
    if (!this.g.some((x) => x.c)) ['Circle', 'Stroke', 'ZigZag', 'TipUp'].forEach((n, i) => { this.g[i] = { n, c: 3, t: 0.5, b: -1 }; });
    this._grip = 0;           // roll in the hand, degrees
    this.R = matMul(Rx(10 * D2R), Ry(0));   // body -> world: pointing forward, tip 10° up
    this.motion = null;       // { move, t, dur }
    this.tipUpUntil = 0;
    this.stream = 0;
    this.ff = new FeatureFrame(this.s.axis);
    this._acc = [0, 0, 1]; this._gyro = [0, 0, 0];
  }
  get grip() { return this._grip; }
  // roll around the wand's length, turned smoothly over half a second (the gyro sees it, like a real hand)
  set grip(deg) { this._gripTo = deg; }
  /** Demo: act out a move with the tip (as the person sees it). */
  perform(move, speed = 1) {
    const dur = { circle: 1, zigzag: 0.9, stroke: 0.45, tipup: 0.45, updown: 0.7, downup: 0.7, leftright: 0.7, hit: 0.35 }[move] || 0.6;
    this.motion = { move, t: 0, dur: dur / speed, P: (this.aimAt ? 140 : 220) * speed };   // pointer demo: hand-sized moves
    this._mv = { move, rows: [] };
  }
  // After a move: what the firmware's classifier would roughly say. A one-way move is only
  // recognised if the wand's own features show it in the right direction (so a wrong axis
  // + a rolled grip fails, as on the real wand).
  _verdict() {
    const { move, rows } = this._mv; this._mv = null;
    let sxx = 0, syy = 0;
    for (const [r, u] of rows) { sxx += r * r; syy += u * u; }
    const vertical = syy > 2 * sxx, horizontal = sxx > 2 * syy;
    const want = { stroke: 'v', tipup: 'v', updown: 'v', zigzag: 'h', leftright: 'h' }[move];
    const ok = move === 'circle' ? !(vertical || horizontal) : want === 'v' ? vertical : want === 'h' ? horizontal : false;
    const wire = { circle: 'circle', stroke: 'stroke', tipup: 'tipup', zigzag: 'zigzag' }[move];
    const g = this.g.findIndex((x) => x.c && x.n.toLowerCase() === wire);
    const any = this.g.findIndex((x) => x.c);
    this._line(`SEG ${rows.length * 4}`);
    if (g >= 0) this._line(`MATCH ${g} ${ok ? '0.24' : '0.97'} ${ok ? '0.80' : '1.10'} ${ok ? 1 : 0}`);
    else this._line(`MATCH ${any} 0.95 1.20 0`);
  }
  pointUp(ms = 1800) { this.tipUpUntil = performance.now() + ms; }
  /** Demo pointer: the hand turns the tip toward this direction (degrees right / up of straight ahead). */
  aim(yawDeg, pitchDeg) { this.aimAt = [yawDeg, pitchDeg]; }
  /** Demo: twist the wand in the hand like a key, back and forth (about its own length). */
  twist(ms = 1600) { this._twistUntil = performance.now() + ms; this._twistT = 0; }

  _rates(dt) {   // tip speed right/up in deg/s
    const m = this.motion;
    if (!m) return [0, 0];
    m.t += dt;
    const s = m.t / m.dur;
    if (s >= 1) { this.motion = null; return [0, 0]; }
    const P = m.P;
    switch (m.move) {
      case 'circle': { const e = 0.6 * bump(s, 0, 1) + 0.4; return [0.8 * P * e * Math.cos(2 * Math.PI * s), 0.8 * P * e * Math.sin(2 * Math.PI * s)]; }
      case 'zigzag': return [P * (bump(s, 0, 0.33) - bump(s, 0.33, 0.66) + bump(s, 0.66, 1)), 0];
      case 'stroke': return [-0.2 * P * bump(s, 0, 1), -P * bump(s, 0, 1)];
      case 'tipup': return [0.15 * P * bump(s, 0, 1), P * bump(s, 0, 1)];
      case 'updown': return [0, P * (bump(s, 0, 0.5) - bump(s, 0.5, 1))];
      case 'downup': return [0, -P * (bump(s, 0, 0.5) - bump(s, 0.5, 1))];
      case 'leftright': return [P * (bump(s, 0, 0.5) - bump(s, 0.5, 1)), 0];
      default: return [P * bump(s, 0, 1), 0];
    }
  }
  // The hand moves the tip: rotations about axes ACROSS the wand (its "up" and "right" as the
  // person sees them), never about the world's vertical, like a wrist and elbow do.
  _step(dt) {
    const R0 = this.R;   // before this step's roll and move: the gyro sees both
    if (this._twistUntil > performance.now()) {
      this._twistT += dt;
      this.R = matMul(this.R, Ry(Math.sin(this._twistT * 2 * Math.PI * 1.5) * 200 * D2R * dt));
    }
    if (this._gripTo != null && this._gripTo !== this._grip) {
      let d = ((this._gripTo - this._grip + 540) % 360) - 180;
      const stepDeg = Math.sign(d) * Math.min(Math.abs(d), 360 * dt);
      this.R = matMul(this.R, Ry(stepDeg * D2R));
      this._grip = (this._grip + stepDeg + 360) % 360;
      if (Math.abs(d) <= 360 * dt) { this._grip = this._gripTo; this._gripTo = null; }
    }
    const Rm = this.R;
    let [r, u] = this._rates(dt);
    const tip = matVec(Rm, [0, 1, 0]);
    const upP = v3.unit(v3.sub([0, 0, 1], v3.mul(tip, tip[2])), [0, 0, 1]);
    const rightP = v3.cross(tip, upP);
    // the arm drifts back to pointing forward, tip 10° up (or straight up for the tip-up test)
    const goalPitch = performance.now() < this.tipUpUntil ? 88 : 10;
    const pitch = Math.asin(Math.max(-1, Math.min(1, tip[2]))) / D2R;
    const yaw = Math.atan2(tip[0], tip[1]) / D2R;
    if (this.aimAt && !this.motion && performance.now() >= this.tipUpUntil) {   // follow the demo's mouse
      r += ((((this.aimAt[0] - yaw) % 360) + 540) % 360 - 180) * 8;
      u += (this.aimAt[1] - pitch) * 8;
    } else if (this.aimAt && this.motion) {
      // demo pointer: the move happens wherever the hand is aiming (a side wall, the ceiling…)
    } else {
      u += (goalPitch - pitch) * (goalPitch > 45 ? 4 : 0.8);
      if (Math.abs(pitch) < 80) r += -yaw * 0.8;
    }
    const w = v3.add(v3.mul(upP, -r * D2R), v3.mul(rightP, u * D2R));   // world angular velocity, rad/s
    const ang = v3.norm(w) * dt;
    const R1 = ang > 1e-9 ? matMul(rot(v3.unit(w), ang), Rm) : Rm;
    this.R = R1;
    const Rr = matMul(T(R0), R1);      // rotation during the step, in body axes
    const wb = [(Rr[2][1] - Rr[1][2]) / (2 * dt), (Rr[0][2] - Rr[2][0]) / (2 * dt), (Rr[1][0] - Rr[0][1]) / (2 * dt)];
    const accB = matVec(T(R1), [0, 0, 1]);   // at rest the sensor reads 1 g "up"
    const S = MOUNTS[this.mount];
    const gyro = matVec(S, wb).map((x) => x / D2R + noise(1.5));
    const acc = matVec(S, accB).map((x) => x + noise(0.01));
    return { acc, gyro };
  }
  _tick() {
    if (!this._sum) this._sum = { a: [0, 0, 0], g: [0, 0, 0] };
    let out = null;
    for (let k = 0; k < 4; k++) {
      const { acc, gyro } = this._step(0.01);
      if (this.stream === 3 && k % 2 === 1) {   // pointer stream: raw only, 50 Hz
        const a = v3.add(this._sum.a, acc).map((x) => Math.round(x * 500)), g = v3.add(this._sum.g, gyro).map((x) => Math.round(x * 5));
        this._line(`R ${a.join(' ')} ${g.join(' ')}`);
        this._sum = { a: [0, 0, 0], g: [0, 0, 0] };
        this._acc = acc; this._gyro = gyro;
        out = this.ff.update(acc, gyro, 0.01);
        continue;
      }
      this._acc = acc; this._gyro = gyro;
      this._sum.a = v3.add(this._sum.a, acc); this._sum.g = v3.add(this._sum.g, gyro);
      out = this.ff.update(acc, gyro, 0.01);
      if (this._cal) this._calStep(acc, out.energy);
    }
    if (this._mv) {
      this._mv.rows.push(out.f);
      if (!this.motion && (this._mv.idle = (this._mv.idle || 0) + 1) > 8) this._verdict();
    }
    if (this.stream === 1 || this.stream === 2) {
      const f = out.f.map((x) => Math.round(x * 100));
      this._line(`F ${f.join(' ')} ${Math.round(out.energy)}`);
      if (this.stream === 2) {
        const a = this._sum.a.map((x) => Math.round(x * 250)), g = this._sum.g.map((x) => Math.round(x * 2.5));
        this._line(`R ${a.join(' ')} ${g.join(' ')}`);
      }
    }
    this._sum = { a: [0, 0, 0], g: [0, 0, 0] };
  }
  _calStep(acc, energy) {
    const c = this._cal;
    if (energy < 10) { c.sum = v3.add(c.sum, acc); c.n++; } else { c.sum = [0, 0, 0]; c.n = 0; }
    if (c.n >= 100) {
      const a = v3.unit(c.sum);
      this._cal = null;
      this.s.axis = a.map((x) => +x.toFixed(3));
      this.ff.setAxis(this.s.axis);
      this._save();
      this._line(`CAL ok ${this.s.axis.join(' ')}`);
    }
  }
  send(line) {
    const [cmd, a1, a2, a3, a4] = line.split(' ');
    if (cmd === 'STREAM') { this.stream = ['1', '2', '3'].includes(a1) ? +a1 : 0; this._emit(`OK STREAM ${this.stream}`); return; }
    if (cmd === 'SET' && a1 === 'axis') {
      const a = v3.unit([+a2, +a3, +a4]);
      this.s.axis = a.map((x) => +x.toFixed(3)); this.ff.setAxis(this.s.axis); this._save();
      this._emit(`OK SET axis ${this.s.axis.join(' ')}`); return;
    }
    if (cmd === 'CAL') { this._cal = { sum: [0, 0, 0], n: 0 }; this._emit('CAL hold the wand still, tip pointing straight up'); return; }
    if (cmd === 'IMU') {
      const a = this._acc.map((x) => x.toFixed(3)), g = this._gyro.map((x) => x.toFixed(1));
      this._emit(`IMU ok acc ${a.join(' ')} g, gyro ${g.join(' ')} dps`); return;
    }
    super.send(line);
  }
}
