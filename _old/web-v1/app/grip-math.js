// grip-math.js — the wand's motion maths in JavaScript, for the grip lab (grip.html).
// No DOM. FeatureFrame is a line-by-line copy of firmware/common/gesture.cpp, so the
// page can recompute the wand's four features from the raw IMU stream (STREAM 2)
// with ANY candidate axis and show what the wand would see with it.

export const v3 = {
  add: (a, b) => [a[0] + b[0], a[1] + b[1], a[2] + b[2]],
  sub: (a, b) => [a[0] - b[0], a[1] - b[1], a[2] - b[2]],
  mul: (a, s) => [a[0] * s, a[1] * s, a[2] * s],
  dot: (a, b) => a[0] * b[0] + a[1] * b[1] + a[2] * b[2],
  cross: (a, b) => [a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]],
  norm: (a) => Math.hypot(a[0], a[1], a[2]),
  unit: (a, fb = [1, 0, 0]) => { const n = Math.hypot(a[0], a[1], a[2]); return n > 1e-6 ? [a[0] / n, a[1] / n, a[2] / n] : fb; },
};
const { add, sub, mul, dot, cross, norm, unit } = v3;

const ROT = 1 / 150, THRUST = 1.5, D2R = Math.PI / 180;

/** Same as wand::FeatureFrame. acc in g, gyro in deg/s, sensor axes. */
export class FeatureFrame {
  constructor(axis = [1, 0, 0]) { this.setAxis(axis); this.up = [0, 0, 1]; this.side = [0, -1, 0]; this.gravAlpha = 0.02; this.seeded = false; }
  setAxis(a) { this.axis = unit(a); }
  reset(acc) {
    this.up = unit(acc, [0, 0, 1]);
    const s = cross(this.axis, this.up);
    if (norm(s) > 0.2) this.side = unit(s, this.side);
    this.seeded = true;
  }
  /** Returns { f: [right, up, twist, thrust] (feature units), energy }. */
  update(acc, gyro, dt) {
    if (!this.seeded) this.reset(acc);
    const w = mul(gyro, D2R);
    this.up = sub(this.up, mul(cross(w, this.up), dt));
    const an = norm(acc);
    const trust = 1 - Math.abs(an - 1) * 4;
    if (trust > 0 && an > 1e-3) this.up = add(mul(this.up, 1 - this.gravAlpha * trust), mul(acc, this.gravAlpha * trust / an));
    this.up = unit(this.up, [0, 0, 1]);
    const A = this.axis;
    const s = cross(A, this.up);
    if (norm(s) > 0.2) this.side = unit(s, this.side);
    else this.side = unit(sub(this.side, mul(A, dot(this.side, A))), this.side);
    const tipVel = cross(gyro, A);
    const thrust = dot(acc, A) - dot(this.up, A);
    return {
      f: [dot(tipVel, this.side) * ROT, dot(tipVel, this.up) * ROT, dot(gyro, A) * ROT, thrust * THRUST],
      energy: norm(gyro) + 150 * Math.abs(thrust),
    };
  }
}

/** Roll of the wand around a given axis, in degrees (from the gravity direction in sensor axes). */
export function rollAround(axis, acc) {
  const A = unit(axis);
  // a fixed reference across the axis: the sensor axis least aligned with it
  const cands = [[1, 0, 0], [0, 1, 0], [0, 0, 1]].sort((p, q) => Math.abs(dot(p, A)) - Math.abs(dot(q, A)));
  const e1 = unit(sub(cands[0], mul(A, dot(cands[0], A))));
  const e2 = cross(A, e1);
  const g = sub(acc, mul(A, dot(acc, A)));
  if (norm(g) < 0.25) return null;      // pointing (nearly) straight up or down: roll is undefined
  return Math.atan2(dot(g, e2), dot(g, e1)) * 180 / Math.PI;
}

/** Nearest sensor axis to a direction: { name: '+Y', vec: [0,1,0], off: degrees away }. */
export function nearestAxis(v) {
  const u = unit(v);
  let best = null;
  for (const [i, n] of ['X', 'Y', 'Z'].entries()) {
    for (const sg of [1, -1]) {
      const e = [0, 0, 0]; e[i] = sg;
      const off = Math.acos(Math.max(-1, Math.min(1, dot(u, e)))) * 180 / Math.PI;
      if (!best || off < best.off) best = { name: (sg > 0 ? '+' : '−') + n, vec: e, off };
    }
  }
  return best;
}

/** Eigen decomposition of a symmetric 3x3 matrix (Jacobi). Returns [{ value, vector }] sorted small → large. */
export function eig3(m) {
  const a = m.map((r) => r.slice());
  const V = [[1, 0, 0], [0, 1, 0], [0, 0, 1]];
  for (let sweep = 0; sweep < 30; sweep++) {
    let off = 0;
    for (let p = 0; p < 3; p++) for (let q = p + 1; q < 3; q++) off += a[p][q] ** 2;
    if (off < 1e-12) break;
    for (let p = 0; p < 3; p++) for (let q = p + 1; q < 3; q++) {
      if (Math.abs(a[p][q]) < 1e-15) continue;
      const th = (a[q][q] - a[p][p]) / (2 * a[p][q]);
      const t = Math.sign(th || 1) / (Math.abs(th) + Math.sqrt(th * th + 1));
      const c = 1 / Math.sqrt(t * t + 1), s = t * c;
      for (let k = 0; k < 3; k++) {
        const akp = a[k][p], akq = a[k][q];
        a[k][p] = c * akp - s * akq; a[k][q] = s * akp + c * akq;
      }
      for (let k = 0; k < 3; k++) {
        const apk = a[p][k], aqk = a[q][k];
        a[p][k] = c * apk - s * aqk; a[q][k] = s * apk + c * aqk;
      }
      for (let k = 0; k < 3; k++) {
        const vkp = V[k][p], vkq = V[k][q];
        V[k][p] = c * vkp - s * vkq; V[k][q] = s * vkp + c * vkq;
      }
    }
  }
  return [0, 1, 2].map((i) => ({ value: a[i][i], vector: [V[0][i], V[1][i], V[2][i]] })).sort((x, y) => x.value - y.value);
}

/**
 * Finds the wand's long axis from ordinary moves: drawing spells swings the tip around axes
 * ACROSS the wand and hardly ever spins it around its length, so the direction with the least
 * rotation (smallest eigenvalue of the gyro's covariance while moving) is the long axis.
 * Only the line, not which end is the tip: the sign is chosen to agree with `hint`.
 */
export class AxisFinder {
  constructor() { this.reset(); }
  reset() { this.S = [[0, 0, 0], [0, 0, 0], [0, 0, 0]]; this.n = 0; }
  push(gyro, energy) {
    if (energy < 120) return;
    for (let i = 0; i < 3; i++) for (let j = 0; j < 3; j++) this.S[i][j] += gyro[i] * gyro[j];
    this.n++;
  }
  /** { axis, confidence 0..1 } or null if not enough moving samples yet. */
  result(hint = [1, 0, 0]) {
    if (this.n < 40) return null;
    const e = eig3(this.S.map((r) => r.map((x) => x / this.n)));
    let a = e[0].vector;
    if (dot(a, hint) < 0) a = mul(a, -1);
    // confident when the long axis rotates much less than the other two directions
    const conf = Math.max(0, Math.min(1, 1 - e[0].value / Math.max(1e-9, e[1].value) * 2));
    return { axis: a, confidence: conf, samples: this.n };
  }
}

/**
 * The main direction of a move drawn by the tip: 0° = right/left, 90° = up/down.
 * rows: [[right, up], ...] (any scale). Uses the principal direction of the velocities.
 */
export function moveDirection(rows) {
  let sxx = 0, syy = 0, sxy = 0;
  for (const [r, u] of rows) { sxx += r * r; syy += u * u; sxy += r * u; }
  if (sxx + syy < 1e-9) return null;
  const ang = 0.5 * Math.atan2(2 * sxy, sxx - syy) * 180 / Math.PI;   // −90..90
  return ((ang % 180) + 180) % 180;                                    // 0..180, 90 = vertical
}
/** 0 = a straight line, 1 = perfectly round (smallest / largest spread of the tip's velocity). */
export function roundness(rows) {
  let sxx = 0, syy = 0, sxy = 0;
  for (const [r, u] of rows) { sxx += r * r; syy += u * u; sxy += r * u; }
  const tr = sxx + syy, det = sxx * syy - sxy * sxy;
  if (tr < 1e-9) return 0;
  const d = Math.sqrt(Math.max(0, tr * tr / 4 - det));
  return (tr / 2 - d) / (tr / 2 + d);
}
/** How far a direction (0..180) is from the expected one, in degrees (0..90). */
export const angleOff = (a, b) => { const d = Math.abs(((a - b) % 180 + 180) % 180); return Math.min(d, 180 - d); };

/** Simple move catcher on a stream of { f, energy } at 25 Hz. Calls back with the rows of a move. */
export class Catcher {
  constructor({ start = 60, stop = 35, hold = 8, minLen = 4 } = {}) { Object.assign(this, { start, stop, hold, minLen }); this.reset(); }
  reset() { this.active = false; this.rows = []; this.quiet = 0; }
  push(row, energy) {
    if (!this.active) {
      if (energy > this.start) { this.active = true; this.rows = [row]; this.quiet = 0; }
      return null;
    }
    this.rows.push(row);
    this.quiet = energy < this.stop ? this.quiet + 1 : 0;
    if (this.rows.length > 120) { this.reset(); return null; }
    if (this.quiet >= this.hold) {
      const rows = this.rows.slice(0, this.rows.length - this.quiet + 1);
      this.reset();
      return rows.length >= this.minLen ? rows : null;
    }
    return null;
  }
}
