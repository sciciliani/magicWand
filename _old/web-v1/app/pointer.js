// pointer.js — use the wand as a laser pointer on the screen (pointer.html).
//
// First time with a wand: three quick steps (below) find where the wand points inside the sensor;
// the page then saves it ON THE WAND (SET axis), so every later session is just "hold still".
// While pointing, each move is named: circle, zigzag, up-down, down-up… (shapeStep / classify).
//
// The page reads the raw sensor (STREAM 3: 50 Hz, firmware 0.7.7; or STREAM 2: 25 Hz on 0.7.6)
// and moves a dot where the tip points. It never trusts how the board sits in the wand or in
// the hand. Calibration, once per wand:
//   1. Point at the centre ring and hold still: gravity says where "up" is for the sensor,
//      and the still gyro gives its zero (bias).
//   2. Point at the mark at the top and hold still: the turn you made is a turn about the
//      wand's own "right" axis, and its size says how many degrees the screen spans.
//   3. Twist the wand like a key, still pointing at the mark: that turn is about the wand's
//      own length, which gives exactly which sensor direction is the wand (handle -> tip).
//      (Up × right would give it too, but only if the wand was level at step 1.)
// After that, the screen follows the wand: every time it moves and is then held still, that pose
// becomes the middle of the screen (setRest / autoCenterStep). Pointing at a side wall, the
// ceiling or the floor, you draw on the same screen; the gyro alone measures the turn away from
// the rest pose, and the tip's direction (not the grip) is what's drawn, so rolling doesn't matter.
import { BleWand, bluetoothAvailable } from './wand-link.js';
import { SimWand } from './grip-sim.js';
import { FeatureFrame, eig3, v3 } from './grip-math.js';

const $ = (s) => document.querySelector(s);
const params = new URLSearchParams(location.search);
const DEMO = params.has('demo');
const D2R = Math.PI / 180;
const TOP_MARK = 0.08;          // the calibration mark sits 8 % from the top of the stage
const store = {
  get: (k) => { try { return JSON.parse(localStorage.getItem('wandPointer:' + k)); } catch { return null; } },
  set: (k, v) => { try { localStorage.setItem('wandPointer:' + k, JSON.stringify(v)); } catch { /* private mode */ } },
};

let link = null, connected = false, info = null, rate = 25;
let phase = 'off';              // off | center | top | twist | live
let A = null;                   // the wand's long axis (handle -> tip) in sensor axes
let halfV = 20;                 // degrees from the centre to the top edge
let bias = [0, 0, 0];
const ff = new FeatureFrame([1, 0, 0]);
let yaw = 0, pitch = 0;           // where the dot is (kept on the screen)
let rawYaw = 0, rawPitch = 0;     // where the tip really points (moves are read from these)
let still = { n: 0, acc: [0, 0, 0], gyro: [0, 0, 0] };
let turn = null;                // calibration step 2: { rot, moved }
let U0 = [0, 0, 1];

// ------------------------------------------------------------------ connection
// A dropped link (the radio blocked by your body when you turn round, or the wand asleep) comes
// back by itself: same wand, no Chrome chooser, every 2 s for a minute.
let userClosed = false, retry = null;
async function connect() {
  if (retry) { stopRetry(); status('Disconnected'); message(''); return; }
  if (connected) { userClosed = true; link.send('STREAM 0'); link.send('PRACTICE 0'); link.disconnect(); return; }
  await open(null);
}
async function open(device) {
  try {
    const me = link = DEMO ? new SimWand({ mount: params.get('mount') || '+Y' }) : new BleWand(device);
    link.onLine((l) => { if (me === link) onLine(l); });
    link.onClose(() => { if (me === link) onClosed(); });   // older links to the same wand stay quiet
    userClosed = false;
    status(device ? 'Reconnecting…' : 'Connecting…');
    await link.connect((p) => status(p));
    connected = true;
    stopRetry();
    $('#connectBtn').textContent = 'Disconnect';
    hello(me);
    return true;
  } catch (e) {
    if (!device && e.name !== 'NotFoundError') status('Could not connect: ' + e.message);
    if (!device) link = null;
    return false;
  }
}
function onClosed() {
  const wasLive = connected;
  connected = false; phase = 'off'; mv = null;
  $('#connectBtn').textContent = 'Connect wand';
  if (userClosed || DEMO || !wasLive || !link?.device) { status('Disconnected'); message(''); return; }
  const device = link.device, t0 = Date.now();
  drops++;
  console.log(`[pointer] link lost at ${new Date().toLocaleTimeString()} (drop #${drops}); reconnecting`);
  message('The wand’s signal was lost', 'reconnecting by itself… (keep it in front of you)');
  $('#connectBtn').textContent = 'Stop reconnecting';
  const tryOnce = async () => {
    if (!retry) return;
    // A wand left still sleeps (3 min while connected) and wakes, rebooted, when picked up: keep
    // trying for as long as the page is open, every 2 s at first, then every 5 s.
    const secs = Math.round((Date.now() - t0) / 1000);
    if (secs > 20) message('The wand seems to be asleep', 'pick it up and move it: it reconnects by itself');
    status(`Reconnecting… (${secs} s)`);
    if (await open(device)) return;
    if (retry) retry = setTimeout(tryOnce, secs > 60 ? 5000 : 2000);
  };
  retry = setTimeout(tryOnce, 300);
}
let drops = 0;
let wandSays = null, wandReadyAt = 0;   // 0.8.0: what the wand itself recognised, and its ready blink
function stopRetry() { if (retry) clearTimeout(retry); retry = null; if (!connected) $('#connectBtn').textContent = 'Connect wand'; }
const status = (t) => { $('#status').textContent = t; };
const message = (t, small = '') => { $('#msg').innerHTML = t ? `${t}${small ? `<small>${small}</small>` : ''}` : ''; };
const fwAtLeast = (fw, want) => {
  const a = String(fw || '').match(/(\d+)\.(\d+)\.(\d+)/); if (!a) return false;
  const b = want.split('.').map(Number);
  for (let i = 0; i < 3; i++) if (+a[i + 1] !== b[i]) return +a[i + 1] > b[i];
  return true;
};

// HELLO until the wand answers: a write can fail right after connecting (the link is still
// settling), and a lost HELLO used to leave the page waiting forever.
function hello(me, n = 0) {
  if (me !== link || !connected || gotInfo(me)) return;
  if (n >= 8) { status('The wand doesn’t answer HELLO. Open Chrome’s console (⌥⌘J) for the link log, and the Serial Monitor'); return; }
  if (n) console.log(`[pointer] no INFO yet, HELLO again (${n + 1})`);
  link.send('HELLO');
  setTimeout(() => hello(me, n + 1), 1500);
}
const gotInfo = (me) => me.__info === true;
function onLine(line) {
  if (!line.startsWith('R ')) console.log('[pointer] <<', line);
  if (line.startsWith('ERR')) status(line);
  if (line.startsWith('SPELL ')) { wandSays = { text: line.split(' ')[1], at: performance.now() }; }   // firmware 0.8.0 names moves itself
  if (line === 'READY') wandReadyAt = performance.now();
  if (line.startsWith('INFO ')) link.__info = true;
  if (line.startsWith('INFO ')) {
    try { info = JSON.parse(line.slice(5)); } catch { return; }
    if (!fwAtLeast(info.fw, '0.7.6')) { status(`${info.name}: firmware ${info.fw} — the pointer needs 0.7.6 or newer`); return; }
    rate = fwAtLeast(info.fw, '0.7.7') ? 50 : 25;
    link.send(`STREAM ${rate === 50 ? 3 : 2}`);
    link.send('PRACTICE 1');            // spells are recognised but fire nothing while pointing
    ff.gravAlpha = rate === 50 ? 0.04 : 0.08;
    // Where the wand points inside the sensor is a fact of how it was built: once known, the wand
    // keeps it (SET axis, saved on the wand), so every later session is only "hold still".
    const saved = store.get(info.name);
    const wandAxis = v3.unit(info.axis || [1, 0, 0]);
    const factory = Math.abs(wandAxis[0] - 1) < 1e-3;       // [1,0,0] = never measured
    if (saved?.A) {
      A = saved.A; halfV = saved.halfV || 20;
      if (v3.dot(A, wandAxis) < 0.985) saveAxisOnWand();    // the wand didn't have it yet
    } else if (!factory) {
      A = wandAxis; halfV = 20;
    } else A = null;
    if (A) ff.setAxis(A);
    status(`${info.name} · ${rate} Hz${A ? ` · tip = sensor ${axisName(A)}` : ' · first time: 3 quick steps'}`);
    startCalibration(!A);
    return;
  }
  if (line.startsWith('R ')) {
    lastR = performance.now(); streamNudges = 0;
    const n = line.slice(2).split(' ').map(Number);
    onSample([n[0] / 1000, n[1] / 1000, n[2] / 1000], [n[3] / 10, n[4] / 10, n[5] / 10], 1 / rate);
  }
}

// ------------------------------------------------------------------ calibration
function saveAxisOnWand() {
  if (!A || !link) return;
  link.send(`SET axis ${A.map((x) => x.toFixed(3)).join(' ')}`);
}
function configLines() {
  return `#define WAND_AXIS_X ${A[0].toFixed(3)}f\n#define WAND_AXIS_Y ${A[1].toFixed(3)}f\n#define WAND_AXIS_Z ${A[2].toFixed(3)}f`;
}
function startCalibration(full) {
  if (full) A = null;
  phase = 'center';
  still = { n: 0, acc: [0, 0, 0], gyro: [0, 0, 0] };
  message('Point the wand at the ring in the middle and hold still', A ? '' : 'first time only: step 1 of 3');
}
function stillStep(acc, gyro, useBias) {
  const g = useBias ? v3.sub(gyro, bias) : gyro;
  const ok = v3.norm(g) < (useBias ? 5 : 8) && Math.abs(v3.norm(acc) - 1) < 0.06;
  if (!ok) { still = { n: 0, acc: [0, 0, 0], gyro: [0, 0, 0] }; return false; }
  still.n++; still.acc = v3.add(still.acc, acc); still.gyro = v3.add(still.gyro, gyro);
  return still.n >= rate * 0.8;
}
function onSample(acc, gyro, dt) {
  if (v3.norm(v3.sub(gyro, bias)) > 4) lastHand = performance.now();   // in a hand (keep-alive)
  if (phase === 'center') {
    if (!stillStep(acc, gyro, false)) return;
    bias = v3.mul(still.gyro, 1 / still.n);
    U0 = v3.unit(still.acc);
    ff.reset(U0);
    if (A) { recenterFrom(U0); phase = 'live'; message(''); return; }
    phase = 'top';
    turn = { rot: [0, 0, 0], moved: false };
    still = { n: 0, acc: [0, 0, 0], gyro: [0, 0, 0] };
    message('Now point at the gold mark at the top and hold still', 'step 2 of 3: move straight up');
    return;
  }
  if (phase === 'top') {
    const g = v3.sub(gyro, bias);
    turn.rot = v3.add(turn.rot, v3.mul(g, dt));             // degrees, sensor axes
    if (v3.norm(turn.rot) > 6) turn.moved = true;
    if (!turn.moved || !stillStep(acc, gyro, true)) return;
    const theta = v3.norm(turn.rot);
    const R = v3.unit(turn.rot);                              // the wand's "right", in sensor axes
    if (Math.abs(v3.dot(R, U0)) > 0.5) {                      // that was a sideways turn, not up
      turn = { rot: [0, 0, 0], moved: false }; phase = 'center';
      still = { n: 0, acc: [0, 0, 0], gyro: [0, 0, 0] };
      message('That went sideways. Point at the middle ring again and hold still', 'then move straight up to the mark');
      return;
    }
    turn.theta = theta;
    turn.guess = v3.unit(v3.cross(U0, R));                    // up × right ≈ the tip (exact only if it was level)
    halfV = theta * 0.5 / (0.5 - TOP_MARK);
    phase = 'twist';
    turn.S = [[0, 0, 0], [0, 0, 0], [0, 0, 0]]; turn.n = 0;
    still = { n: 0, acc: [0, 0, 0], gyro: [0, 0, 0] };
    message('Last one: keep pointing at the mark and twist the wand in your hand, like turning a key, back and forth', 'step 3 of 3, then hold still');
    return;
  }
  if (phase === 'twist') {
    const g = v3.sub(gyro, bias);
    if (v3.norm(g) > 40) {
      for (let i = 0; i < 3; i++) for (let j = 0; j < 3; j++) turn.S[i][j] += g[i] * g[j];
      turn.n++;
    }
    if (turn.n < rate * 1.0 || !stillStep(acc, gyro, true)) return;
    const e = eig3(turn.S);
    if (e[2].value < 4 * e[1].value) {                        // not a clean twist
      turn.S = [[0, 0, 0], [0, 0, 0], [0, 0, 0]]; turn.n = 0;
      message('That was more of a swing than a twist. Keep the tip on the mark and only turn your wrist, like a key', 'step 3 of 3');
      return;
    }
    A = e[2].vector;
    if (v3.dot(A, turn.guess) < 0) A = v3.mul(A, -1);
    ff.setAxis(A);
    ff.reset(v3.unit(still.acc));
    store.set(info.name, { A, halfV });
    saveAxisOnWand();                                         // from now on: only "hold still"
    console.log('config.h for this build:\n' + configLines());
    // it still points at the mark
    setRest(v3.unit(still.acc), [0, turn.theta]);
    phase = 'live';
    message('');
    status(`${info.name} · ${rate} Hz · calibrated (tip = sensor ${axisName(A)}, screen ±${Math.round(halfV)}°)`);
    return;
  }
  if (phase !== 'live') return;
  const g = v3.sub(gyro, bias);
  ff.update(acc, g, dt);                                      // keeps "up" known, for the next rest
  // The screen is a window fixed to where the wand last rested: the gyro turns the wand away
  // from that pose and the tip's direction is read in it. No gravity while drawing, so it works
  // the same pointing at the ceiling, the floor or a side wall, in any grip.
  turnBy(g, dt);
  const d = matVec(M, A);                                     // tip now, in the rest pose's axes
  const fwd = v3.dot(d, A), rx = v3.dot(d, rest.right), uy = v3.dot(d, rest.up);
  const yaw1 = Math.atan2(rx, fwd) / D2R + rest.off[0];
  const pitch1 = Math.atan2(uy, Math.hypot(fwd, rx)) / D2R + rest.off[1];
  const right = (yaw1 - rawYaw) / dt, up = (pitch1 - rawPitch) / dt;   // tip speed, deg/s
  rawYaw = yaw1; rawPitch = pitch1;
  const lim = 1.15;
  yaw = Math.max(-halfH() * lim, Math.min(halfH() * lim, yaw1));
  pitch = Math.max(-halfV * lim, Math.min(halfV * lim, pitch1));
  if (v3.norm(g) < 2.5) bias = v3.add(bias, v3.mul(g, 0.01));  // a still wand re-learns the gyro's zero
  addPoint();
  // not drawings: the roll about the wand's length (a key-turn) and the push along it (a poke)
  const roll = v3.dot(g, A);
  const tipSpeed = v3.norm(v3.sub(g, v3.mul(A, roll)));
  const gNow = matVec(matT(M), rest.grav || [0, 0, 1]);      // gravity in today's sensor axes
  const thrust = v3.dot(v3.sub(acc, gNow), A);                // g along the wand, gravity removed
  shapeStep(right, up, dt, roll, thrust, tipSpeed);
  autoCenterStep(acc, gyro, g, dt);
}

// ------------------------------------------------------------------ auto centre
// Kids turn round, twist and wander. Whenever the wand has moved and then is held still, that
// moment becomes the new centre: wherever it points now is the middle of the screen, "up" is
// read again from gravity and the gyro's zero is refreshed. It happens once per still moment,
// so a wand left on the table doesn't keep snapping.
const AUTO = { moveDps: 40, armDeg: 25, stillDps: 6, stillS: 0.6 };
let autoCenter = true;
let armed = false, movedDeg = 0;
let quiet = { t: 0, acc: [0, 0, 0], gyro: [0, 0, 0], n: 0 };
let centredAt = 0;              // performance.now() of the last auto centre (for the flash)
function autoCenterStep(acc, gyro, g, dt) {
  const speed = v3.norm(g);
  if (speed > AUTO.moveDps) { movedDeg += speed * dt; if (movedDeg > AUTO.armDeg) armed = true; }
  const isStill = speed < AUTO.stillDps && Math.abs(v3.norm(acc) - 1) < 0.05;
  if (!isStill) { quiet = { t: 0, acc: [0, 0, 0], gyro: [0, 0, 0], n: 0 }; return; }
  quiet.t += dt; quiet.n++;
  quiet.acc = v3.add(quiet.acc, acc); quiet.gyro = v3.add(quiet.gyro, gyro);
  if (!autoCenter || !armed || quiet.t < AUTO.stillS || mv) return;
  const U = v3.unit(quiet.acc);
  const zero = v3.mul(quiet.gyro, 1 / quiet.n);
  if (v3.norm(v3.sub(zero, bias)) < 3) bias = v3.add(v3.mul(bias, 0.5), v3.mul(zero, 0.5));
  ff.reset(U);
  recenterFrom(U);
  armed = false; movedDeg = 0;
  centredAt = performance.now();
  breakLines();
}
function breakLines() {                       // the jump to the centre isn't part of any drawing
  trail = []; cur = null;
  if (strokes.length) strokes[strokes.length - 1].done = true;
}

// ------------------------------------------------------------------ shapes
// The tip's path (degrees right/up, already independent of the grip) is cut into moves:
// faster than START until slower than STOP for a moment. Each move is named from its legs
// (stretches going mainly one way) and how much it turned.
const START = 60, STOP = 25;
let mv = null;                  // the move in progress
let lastShape = null;           // { name, at, pts (screen) }
const history = [];
function shapeStep(right, up, dt, roll = 0, thrust = 0, tipSpeed = Math.hypot(right, up)) {
  const busy = tipSpeed > START || Math.abs(roll) > 120 || Math.abs(thrust) > 0.5;
  if (!mv) {
    if (!busy) return;
    mv = { pts: [[rawYaw, rawPitch]], quiet: 0, scr: [target()], roll: 0, thrMax: 0, thrMin: 0, thrFirst: 0 };
  }
  mv.pts.push([rawYaw, rawPitch]);
  mv.scr.push(target());
  mv.roll += Math.abs(roll) * dt;
  mv.thrMax = Math.max(mv.thrMax, thrust); mv.thrMin = Math.min(mv.thrMin, thrust);
  if (!mv.thrFirst && Math.abs(thrust) > 0.6) mv.thrFirst = Math.sign(thrust);
  const calm = tipSpeed < STOP && Math.abs(roll) < 40 && Math.abs(thrust) < 0.25;
  mv.quiet = calm ? mv.quiet + dt : 0;
  if (mv.pts.length > rate * 5) { mv = null; return; }       // too long: not a spell
  if (mv.quiet < 0.2) return;
  const m = mv; mv = null;
  const name = classify(m.pts, m);
  if (!name) return;
  lastShape = { name, at: performance.now(), scr: m.scr };
  history.unshift(name); if (history.length > 6) history.pop();
}
function classify(pts, extra = {}) {
  // velocities between points, ignoring the slow tail
  const v = [];
  for (let i = 1; i < pts.length; i++) v.push([pts[i][0] - pts[i - 1][0], pts[i][1] - pts[i - 1][1]]);
  let len = 0, turn = 0, prev = null;
  let minX = Infinity, maxX = -Infinity, minY = Infinity, maxY = -Infinity;
  for (const p of pts) { minX = Math.min(minX, p[0]); maxX = Math.max(maxX, p[0]); minY = Math.min(minY, p[1]); maxY = Math.max(maxY, p[1]); }
  const legs = [];
  for (const d of v) {
    const n = Math.hypot(d[0], d[1]);
    len += n;
    if (n < 0.15) continue;                                    // ~7 deg/s at 50 Hz: too slow to count
    const a = Math.atan2(d[1], d[0]);
    if (prev != null) { let da = a - prev; while (da > Math.PI) da -= 2 * Math.PI; while (da < -Math.PI) da += 2 * Math.PI; turn += da; }
    prev = a;
    const dir = Math.abs(d[1]) >= Math.abs(d[0]) ? (d[1] > 0 ? 'U' : 'D') : (d[0] > 0 ? 'R' : 'L');
    const last = legs[legs.length - 1];
    if (last && last.dir === dir) last.deg += n; else legs.push({ dir, deg: n });
  }
  // same rules as the wand (trace.cpp): a twist turns about the wand's length, a poke pushes along it
  const thr = (extra.thrMax || 0) > -(extra.thrMin || 0) ? (extra.thrMax || 0) : (extra.thrMin || 0);
  if ((extra.roll || 0) > 90 && extra.roll > 1.5 * len) return 'Twist';
  if (Math.abs(thr) > 0.7 && len < 30 && (extra.roll || 0) < 60) return (extra.thrFirst || 1) >= 0 ? 'Thrust' : 'Pull';
  if (len < 12) return null;                                  // a twitch
  // merge tiny legs into their neighbours, then join equal neighbours
  const big = legs.filter((l) => l.deg >= Math.max(5, len * 0.12));
  const L = [];
  for (const l of big) { if (L.length && L[L.length - 1].dir === l.dir) L[L.length - 1].deg += l.deg; else L.push({ ...l }); }
  const w = maxX - minX, h = maxY - minY;
  const turned = Math.abs(turn) * 180 / Math.PI;
  // a small wobble at the start or the end (overshoot, settling back) doesn't change the name
  const top = Math.max(...L.map((l) => l.deg));
  while (L.length > 2 && L[L.length - 1].deg < 0.4 * top) L.pop();
  while (L.length > 2 && L[0].deg < 0.4 * top) L.shift();
  const seq = L.map((l) => l.dir).join('');
  if (/^(RLR|LRL)/.test(seq) || ((seq.match(/[LR]/g) || []).length >= 3 && h < 0.6 * w)) return 'ZigZag';
  if (turned >= 270 && Math.min(w, h) > 0.4 * Math.max(w, h)) return turn > 0 ? 'Circle ↺' : 'Circle ↻';
  if (seq === 'UD') return 'Up-down';
  if (seq === 'DU') return 'Down-up';
  if (seq === 'U') return 'Up';
  if (seq === 'D') return 'Down';
  if (seq === 'LR') return 'Left-right';
  if (seq === 'RL') return 'Right-left';
  if (seq === 'L' || seq === 'R') return seq === 'L' ? 'Left' : 'Right';
  return `? (${seq})`;
}
// ------------------------------------------------------------------ the rest pose
// M turns vectors from the sensor's axes now into its axes at the last rest (gyro only).
let M = [[1, 0, 0], [0, 1, 0], [0, 0, 1]];
let rest = { up: [0, 0, 1], right: [1, 0, 0], off: [0, 0] };
const matVec = (m, v) => [0, 1, 2].map((i) => m[i][0] * v[0] + m[i][1] * v[1] + m[i][2] * v[2]);
const matT = (m) => [0, 1, 2].map((i) => [m[0][i], m[1][i], m[2][i]]);
function turnBy(gDps, dt) {
  const w = v3.mul(gDps, D2R * dt), a = v3.norm(w);
  if (a < 1e-9) return;
  const [x, y, z] = v3.mul(w, 1 / a), c = Math.cos(a), s = Math.sin(a), t = 1 - c;
  const Rs = [[t * x * x + c, t * x * y - s * z, t * x * z + s * y],
              [t * x * y + s * z, t * y * y + c, t * y * z - s * x],
              [t * x * z - s * y, t * y * z + s * x, t * z * z + c]];
  M = [0, 1, 2].map((i) => [0, 1, 2].map((j) => M[i][0] * Rs[0][j] + M[i][1] * Rs[1][j] + M[i][2] * Rs[2][j]));
}
/** The wand rests: wherever it points now is the middle of the screen; "up" on the screen is
 *  gravity's up seen across the wand. Pointing almost straight up or down, gravity can't say
 *  which way is up on the screen, so the previous screen-up is carried along by the gyro. */
function setRest(U, off = [0, 0]) {
  let up = v3.sub(U, v3.mul(A, v3.dot(U, A)));
  if (v3.norm(up) < 0.35) {
    const carried = matVec(matT(M), rest.up);                // last screen-up, in today's sensor axes
    up = v3.sub(carried, v3.mul(A, v3.dot(carried, A)));
    if (v3.norm(up) < 0.1) up = v3.cross(A, Math.abs(A[0]) < 0.9 ? [1, 0, 0] : [0, 1, 0]);
  }
  up = v3.unit(up);
  rest = { up, right: v3.unit(v3.cross(A, up)), off, grav: v3.unit(U) };
  M = [[1, 0, 0], [0, 1, 0], [0, 0, 1]];
  yaw = rawYaw = off[0]; pitch = rawPitch = off[1];
}
const elevation = (up) => Math.asin(Math.max(-1, Math.min(1, v3.dot(A, up)))) / D2R;   // tip above the horizon, deg
function recenterFrom(up) { setRest(up); }
function recenter() { if (phase === 'live') { setRest(ff.up); centredAt = performance.now(); breakLines(); } }
const axisName = (a) => { const i = [0, 1, 2].reduce((m, k) => (Math.abs(a[k]) > Math.abs(a[m]) ? k : m), 0); return (a[i] > 0 ? '+' : '−') + 'XYZ'[i]; };

// ------------------------------------------------------------------ drawing
const cv = $('#cv'), cx = cv.getContext('2d');
let W = 0, H = 0, dpr = 1;
function resize() {
  dpr = window.devicePixelRatio || 1;
  W = cv.clientWidth; H = cv.clientHeight;
  cv.width = W * dpr; cv.height = H * dpr;
  cx.setTransform(dpr, 0, 0, dpr, 0, 0);
}
window.addEventListener('resize', resize);
const halfH = () => halfV * (W / Math.max(1, H));
let paint = false;
let trail = [];                    // [{ x, y, t, gap }]
const strokes = [];                // kept lines in paint mode
let cur = null;
function target() { return { x: W / 2 + (yaw / halfH()) * W / 2, y: H / 2 - (pitch / halfV) * H / 2 }; }
function addPoint() {
  const p = target();
  const now = performance.now();
  trail.push({ ...p, t: now });
  if (paint) {
    if (!strokes.length || strokes[strokes.length - 1].done) strokes.push({ pts: [], done: false });
    strokes[strokes.length - 1].pts.push(p);
  }
}
function frame() {
  const now = performance.now();
  cx.clearRect(0, 0, W, H);
  // calibration targets
  if (phase === 'center' || phase === 'top' || phase === 'twist') {
    ring(W / 2, H / 2, phase === 'center' ? 1 : 0.35);
    if (phase !== 'center') ring(W / 2, H * TOP_MARK, 1);
  }
  // kept strokes (paint mode)
  cx.lineCap = 'round'; cx.lineJoin = 'round';
  for (const s of strokes) {
    if (s.pts.length < 2) continue;
    cx.strokeStyle = '#e3bd62'; cx.lineWidth = 4; cx.shadowColor = '#e3bd62'; cx.shadowBlur = 8;
    cx.beginPath(); s.pts.forEach((p, i) => (i ? cx.lineTo(p.x, p.y) : cx.moveTo(p.x, p.y))); cx.stroke();
  }
  cx.shadowBlur = 0;
  // fading trail
  trail = trail.filter((p) => now - p.t < 1200);
  for (let i = 1; i < trail.length; i++) {
    const a = 1 - (now - trail[i].t) / 1200;
    cx.strokeStyle = `rgba(227,189,98,${(a * 0.8).toFixed(3)})`;
    cx.lineWidth = 2 + 6 * a;
    cx.beginPath(); cx.moveTo(trail[i - 1].x, trail[i - 1].y); cx.lineTo(trail[i].x, trail[i].y); cx.stroke();
  }
  // auto centre: a ring fills while the wand is held still, then flashes in the middle
  if (phase === 'live') {
    if (autoCenter && armed && quiet.t > 0.15) {
      const p = Math.min(1, quiet.t / AUTO.stillS);
      const t = target();
      cx.strokeStyle = 'rgba(227,189,98,0.85)'; cx.lineWidth = 3;
      cx.beginPath(); cx.arc(t.x, t.y, 34, -Math.PI / 2, -Math.PI / 2 + p * 2 * Math.PI); cx.stroke();
    }
    const fa = 1 - (now - centredAt) / 700;
    if (fa > 0) {
      cx.strokeStyle = `rgba(227,189,98,${fa})`; cx.lineWidth = 3;
      cx.beginPath(); cx.arc(W / 2, H / 2, 22 + (1 - fa) * 40, 0, Math.PI * 2); cx.stroke();
    }
  }
  // the dot (smoothed between sensor samples)
  if (phase === 'live') {
    const t = target();
    cur = cur ? { x: cur.x + (t.x - cur.x) * 0.45, y: cur.y + (t.y - cur.y) * 0.45 } : t;
    const g = cx.createRadialGradient(cur.x, cur.y, 0, cur.x, cur.y, 26);
    g.addColorStop(0, 'rgba(255,240,200,1)'); g.addColorStop(0.25, 'rgba(255,90,60,0.9)'); g.addColorStop(1, 'rgba(255,60,40,0)');
    cx.fillStyle = g; cx.beginPath(); cx.arc(cur.x, cur.y, 26, 0, Math.PI * 2); cx.fill();
  }
  // the last detected shape: its path in violet and its name, fading
  if (lastShape) {
    const age = (now - lastShape.at) / 2500;
    if (age < 1) {
      const a = 1 - age;
      cx.strokeStyle = `rgba(160,120,255,${a})`; cx.lineWidth = 5;
      cx.beginPath(); lastShape.scr.forEach((p, i) => (i ? cx.lineTo(p.x, p.y) : cx.moveTo(p.x, p.y))); cx.stroke();
      cx.fillStyle = `rgba(255,236,190,${a})`; cx.font = '600 44px Cinzel, Georgia, serif'; cx.textAlign = 'center';
      cx.fillText(lastShape.name, W / 2, 70);
    }
  }
  if (wandSays && now - wandSays.at < 2500) {
    cx.fillStyle = `rgba(160,220,170,${1 - (now - wandSays.at) / 2500})`; cx.font = '18px Georgia, serif'; cx.textAlign = 'center';
    cx.fillText('the wand says: ' + wandSays.text, W / 2, 100);
  }
  if (now - wandReadyAt < 400 && phase === 'live') {   // the wand's own "ready" blink
    const t = target(), a = 1 - (now - wandReadyAt) / 400;
    cx.strokeStyle = `rgba(255,214,120,${a})`; cx.lineWidth = 2; cx.beginPath(); cx.arc(t.x, t.y, 40, 0, Math.PI * 2); cx.stroke();
  }
  if (history.length) {
    cx.fillStyle = 'rgba(200,190,220,0.7)'; cx.font = '15px Georgia, serif'; cx.textAlign = 'left';
    cx.fillText('Moves: ' + history.join(' · '), 16, H - 18);
  }
  // demo: where the pretend wand really points
  if (DEMO && mouse) { cx.strokeStyle = '#8f6ad8'; cx.lineWidth = 1.5; cx.beginPath(); cx.arc(mouse.x, mouse.y, 10, 0, Math.PI * 2); cx.stroke(); }
  requestAnimationFrame(frame);
}
function ring(x, y, a) {
  cx.strokeStyle = `rgba(227,189,98,${a})`; cx.lineWidth = 3;
  cx.beginPath(); cx.arc(x, y, 22, 0, Math.PI * 2); cx.stroke();
  cx.beginPath(); cx.arc(x, y, 4, 0, Math.PI * 2); cx.fillStyle = `rgba(227,189,98,${a})`; cx.fill();
}

// ------------------------------------------------------------------ keep-alive / stream watchdog
// The wand sleeps when it hasn't been moved hard enough for a while; slow, careful pointing can
// stay under that line. While the page sees the wand in a hand (any turn, even slow), it says
// PING every 20 s, which keeps it awake. Left on the table, no pings: it sleeps as usual.
// And if the wand is connected but the stream stops, ask for it again (then HELLO).
let lastR = 0, lastHand = 0, lastPing = 0, streamNudges = 0;
setInterval(() => {
  if (!connected || !link || DEMO) return;
  const now = performance.now();
  if (lastHand && now - lastHand < 20000 && now - lastPing > 20000) { lastPing = now; link.send('PING'); }
  if (link.__info && lastR && now - lastR > 3000) {
    streamNudges++;
    console.log(`[pointer] no stream for ${((now - lastR) / 1000).toFixed(1)} s, asking again (${streamNudges})`);
    if (streamNudges <= 2) link.send(`STREAM ${rate === 50 ? 3 : 2}`);
    else if (streamNudges === 3) { link.__info = false; hello(link); }
    else if (streamNudges === 6) status('The wand is connected but sends nothing. Try Disconnect and Connect.');
    lastR = now;
  }
}, 1000);

// ------------------------------------------------------------------ wiring
$('#connectBtn').onclick = connect;
$('#centerBtn').onclick = recenter;
$('#calBtn').onclick = () => { if (connected && info) startCalibration(true); };
$('#paintBtn').onclick = () => togglePaint();
$('#clearBtn').onclick = () => { strokes.length = 0; trail = []; };
$('#autoBtn').onclick = () => toggleAuto();
function toggleAuto() {
  autoCenter = !autoCenter;
  $('#autoBtn').textContent = autoCenter ? 'Auto-centre: on' : 'Auto-centre: off';
}
function togglePaint() {
  paint = !paint;
  if (!paint && strokes.length) strokes[strokes.length - 1].done = true;
  $('#paintBtn').textContent = paint ? 'Paint' : 'Trail';
}
window.addEventListener('keydown', (e) => {
  if (e.target.closest('select, input')) return;
  const k = e.key.toLowerCase();
  if (k === 'c' || k === ' ') { recenter(); e.preventDefault(); }
  if (k === 'p') togglePaint();
  if (k === 'a') toggleAuto();
  if (k === 'x') { strokes.length = 0; trail = []; }
  if (k === 't' && DEMO) link?.twist?.();   // demo: twist the pretend wand
  const demoMoves = { 1: 'circle', 2: 'zigzag', 3: 'updown', 4: 'downup', 5: 'stroke', 6: 'tipup' };
  if (DEMO && demoMoves[k]) link?.perform?.(demoMoves[k]);   // demo: act out a spell
});
let mouse = null;
if (DEMO) {
  $('#demoCtl').hidden = false;
  $('#connectBtn').textContent = 'Connect demo wand';
  $('#simGrip').onchange = (e) => { if (link) link.grip = +e.target.value; };
  // the demo hand points where the mouse is: ±22° vertically across the stage
  $('#stage').addEventListener('mousemove', (e) => {
    const r = $('#stage').getBoundingClientRect();
    mouse = { x: e.clientX - r.left, y: e.clientY - r.top };
    const v = 22, h = v * r.width / r.height;
    link?.aim?.(((mouse.x / r.width) * 2 - 1) * h, (1 - (mouse.y / r.height) * 2) * v + 10);
  });
} else if (!bluetoothAvailable()) {
  status('This browser has no Web Bluetooth: use Chrome (or open pointer.html?demo).');
}
window.addEventListener('beforeunload', () => { if (connected) { link.send('STREAM 0'); link.send('PRACTICE 0'); } });
resize();
requestAnimationFrame(frame);
if (DEMO) window.__link = () => link;
window.__pointer = () => ({ drops, phase, yaw, pitch, halfV, A, history: [...history], centredAt, armed, ...(phase === 'live' ? target() : {}) });   // for tests
