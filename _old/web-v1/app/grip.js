// grip.js — the Grip Lab (grip.html): does a move look the same however the wand is held?
//
// Left: what the wand itself computes (the F lines of STREAM, with its axis setting).
// Right: the same moves recomputed here from the raw sensor (R lines, STREAM 2, firmware
// 0.7.6) with a CANDIDATE axis: from "tip up" (gravity), from the moves themselves, or picked
// by hand. If the left side turns up-down into left-right when the wand is rolled and the right
// side doesn't, the candidate is the wand's real axis: save it (SET axis) and put it in config.h.
import { BleWand, bluetoothAvailable } from './wand-link.js';
import { SimWand } from './grip-sim.js';
import { FeatureFrame, AxisFinder, rollAround, nearestAxis, moveDirection, roundness, angleOff, Catcher, v3 } from './grip-math.js';

const $ = (s, r = document) => r.querySelector(s);
const $$ = (s, r = document) => [...r.querySelectorAll(s)];
const esc = (s) => String(s ?? '').replace(/[&<>"]/g, (c) => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;' })[c]);
const params = new URLSearchParams(location.search);
const DEMO = params.has('demo');
const TOL = 25;   // degrees: a move counts as "the same direction" within this

let link = null, connected = false, info = null, raw = false, fwOK = false;
let wandAxis = [1, 0, 0];
let tipUpAxis = null;
const finder = new AxisFinder();
const candFrame = new FeatureFrame([1, 0, 0]);
candFrame.gravAlpha = 0.08;   // the firmware's 0.02 at 100 Hz = 0.08 at the stream's 25 Hz
let candKey = 'wand', candManual = false;
let rollZero = null, rollNow = null;
const strip = { w: [], c: [] };
const catcher = new Catcher();
let pending = null;            // a sample waiting for its R line
const moves = [];
let lastAcc = null, lastGyro = null;
let tipUpRun = null;
let finderShown = 0;

// ------------------------------------------------------------------ connection
async function connect() {
  if (connected) { link?.send('STREAM 0'); link?.send('PRACTICE 0'); link?.disconnect(); return; }
  try {
    link = DEMO ? new SimWand({ mount: params.get('mount') || '+Y' }) : new BleWand(null);
    link.onLine(onLine);
    link.onClose(() => { connected = false; status('Disconnected'); $('#connectBtn').textContent = 'Connect wand'; });
    status('Connecting…');
    await link.connect((p) => status(p));
    connected = true;
    $('#connectBtn').textContent = 'Disconnect';
    link.send('HELLO');
  } catch (e) {
    if (e.name !== 'NotFoundError') status('Could not connect: ' + e.message);
    link = null;
  }
}
const status = (txt) => { $('#status').textContent = txt; };
const fwAtLeast = (fw, want) => {
  const a = String(fw || '').match(/(\d+)\.(\d+)\.(\d+)/); if (!a) return false;
  const b = want.split('.').map(Number);
  for (let i = 0; i < 3; i++) { if (+a[i + 1] !== b[i]) return +a[i + 1] > b[i]; }
  return true;
};
function startStreams() {
  fwOK = fwAtLeast(info?.fw, '0.7.6');
  raw = fwOK;
  link.send(`STREAM ${fwOK ? 2 : 1}`);
  link.send('PRACTICE 1');
  $('#noRaw').hidden = fwOK;
  if (fwOK) setTimeout(() => { if (!lastAcc) { raw = false; $('#noRaw').hidden = false; } }, 2500);
}

// ------------------------------------------------------------------ the wand's lines
function onLine(line) {
  if (line.startsWith('INFO ')) {
    try { info = JSON.parse(line.slice(5)); } catch { return; }
    wandAxis = v3.unit(info.axis || [1, 0, 0]);
    status(`${info.name} · firmware ${info.fw}`);
    renderAxes();
    startStreams();
    return;
  }
  if (line.startsWith('F ')) {
    if (pending) finish(pending);                 // its R line never came
    const n = line.slice(2).split(' ').map(Number);
    pending = { w: [n[0] / 100, n[1] / 100, n[2] / 100], e: n[4], c: null, roll: null };
    if (!raw) { finish(pending); pending = null; }
    return;
  }
  if (line.startsWith('R ')) {
    const n = line.slice(2).split(' ').map(Number);
    const acc = [n[0] / 1000, n[1] / 1000, n[2] / 1000], gyro = [n[3] / 10, n[4] / 10, n[5] / 10];
    lastAcc = acc; lastGyro = gyro;
    const out = candFrame.update(acc, gyro, 0.04);
    finder.push(gyro, out.energy);
    rollNow = rollAround(candFrame.axis, acc);
    if (tipUpRun) tipUpStep(acc, gyro);
    if (pending) { pending.c = out.f; pending.roll = rollNow; finish(pending); pending = null; }
    return;
  }
  let m = line.match(/^MATCH (-?\d+) ([\d.]+) ([\d.]+) (\d)/);
  if (m) {
    const mv = moves[moves.length - 1];
    if (mv && !mv.match && performance.now() - mv.at < 2500) { mv.match = { g: +m[1], dist: +m[2], ok: m[4] === '1' }; renderMoveRow(mv); }
    return;
  }
  m = line.match(/^(?:OK SET axis|CAL ok) (\S+) (\S+) (\S+)/);
  if (m) {
    wandAxis = v3.unit([+m[1], +m[2], +m[3]]);
    $('#saveMsg').textContent = `✓ The wand now uses ${fmtAxis(wandAxis)}. Record your spells again: they were learned with the old axis.`;
    renderAxes();
    return;
  }
  if (line.startsWith('CAL hold')) { $('#saveMsg').textContent = 'Hold the wand still, tip straight up, for a second…'; return; }
  m = line.match(/^IMU ok acc (\S+) (\S+) (\S+)/);
  if (m && tipUpRun?.imu) tipUpRun.imu.push([+m[1], +m[2], +m[3]]);
}

// one stream sample (25 Hz): strip charts, live trace, move catching
function finish(s) {
  strip.w.push(s.w); if (strip.w.length > 100) strip.w.shift();
  strip.c.push(s.c || [0, 0, 0]); if (strip.c.length > 100) strip.c.shift();
  drawStrip($('#stripW'), strip.w);
  if (raw) drawStrip($('#stripC'), strip.c);
  dial();
  const rows = catcher.push(s, s.e);
  if (catcher.active) {
    drawTrace($('#traceW'), catcher.rows.map((x) => x.w));
    if (raw) drawTrace($('#traceC'), catcher.rows.filter((x) => x.c).map((x) => x.c));
  }
  if (rows) onMove(rows);
  if (finder.n - finderShown >= 10) { finderShown = finder.n; renderFinder(); }
}

// ------------------------------------------------------------------ a whole move
function onMove(rows) {
  const w = rows.map((x) => x.w), c = rows.filter((x) => x.c).map((x) => x.c);
  const rolls = rows.map((x) => x.roll).filter((x) => x != null);
  const mv = {
    n: moves.length + 1, at: performance.now(), w, c,
    dirW: moveDirection(w), dirC: c.length ? moveDirection(c) : null,
    rndW: roundness(w), rndC: c.length ? roundness(c) : 0,
    roll: rolls.length ? relRoll(rolls[0]) : null, match: null,
  };
  moves.push(mv);
  const exp = test ? test.expect : null;
  drawTrace($('#traceW'), w, mv.rndW > 0.35 ? null : mv.dirW);
  showDir($('#dirW'), mv.dirW, exp, mv.rndW);
  if (raw) { drawTrace($('#traceC'), c, mv.rndC > 0.35 ? null : mv.dirC); showDir($('#dirC'), mv.dirC, exp, mv.rndC); }
  renderMoveRow(mv);
  if (test) testMove(mv);
}
const relRoll = (r) => (rollZero == null ? r : ((r - rollZero + 540) % 360) - 180);
function dirName(d, rnd = 0) {
  if (d == null) return '—';
  if (rnd > 0.35) return `round · ${Math.round(rnd * 100)}%`;
  if (angleOff(d, 90) <= TOL) return `up-down · ${Math.round(d)}°`;
  if (angleOff(d, 0) <= TOL) return `left-right · ${Math.round(d)}°`;
  return `diagonal · ${Math.round(d)}°`;
}
function showDir(el, d, expect, rnd = 0) {
  el.textContent = dirName(d, rnd);
  el.className = 'dir' + (expect == null || d == null ? '' : angleOff(d, expect) <= TOL && rnd <= 0.35 ? ' ok' : ' bad');
}

// ------------------------------------------------------------------ drawing
function tracePoints(rows, size = 200, pad = 30) {
  let x = 0, y = 0;
  const pts = [[0, 0]];
  for (const [r, u] of rows) { x += r; y += u; pts.push([x, y]); }
  const xs = pts.map((p) => p[0]), ys = pts.map((p) => p[1]);
  const span = Math.max(Math.max(...xs) - Math.min(...xs), Math.max(...ys) - Math.min(...ys), 3);
  const sc = (size - 2 * pad) / span;
  const cx = (Math.max(...xs) + Math.min(...xs)) / 2, cy = (Math.max(...ys) + Math.min(...ys)) / 2;
  return pts.map(([a, b]) => [size / 2 + (a - cx) * sc, size / 2 - (b - cy) * sc]);
}
function drawTrace(svg, rows, dir = null) {
  const P = rows.length ? tracePoints(rows) : [];
  const last = P[P.length - 1];
  let arrow = '';
  if (dir != null) {
    const a = dir * Math.PI / 180, L = 70;
    arrow = `<line class="arrow" x1="${100 - L * Math.cos(a)}" y1="${100 + L * Math.sin(a)}" x2="${100 + L * Math.cos(a)}" y2="${100 - L * Math.sin(a)}" />`;
  }
  svg.innerHTML = `<defs><marker id="ah" viewBox="0 0 10 10" refX="8" refY="5" markerWidth="5" markerHeight="5" orient="auto-start-reverse"><path d="M0 0 L10 5 L0 10 z" fill="#7fa8ff"/></marker></defs>
    <rect class="bg" x="1" y="1" width="198" height="198" rx="14" />
    <line class="cross" x1="100" y1="10" x2="100" y2="190" /><line class="cross" x1="10" y1="100" x2="190" y2="100" />
    <text x="100" y="14" text-anchor="middle">up</text><text x="100" y="196" text-anchor="middle">down</text>
    <text x="8" y="104">left</text><text x="192" y="104" text-anchor="end">right</text>
    ${arrow}
    ${P.length ? `<polyline class="line" points="${P.map((p) => p.map((v) => v.toFixed(1)).join(',')).join(' ')}" /><circle class="dot" r="5" cx="${last[0].toFixed(1)}" cy="${last[1].toFixed(1)}" />` : ''}`;
}
function thumb(rows) {
  if (!rows?.length) return '<svg class="thumb" viewBox="0 0 60 60"></svg>';
  const P = tracePoints(rows, 60, 8);
  return `<svg class="thumb" viewBox="0 0 60 60"><polyline points="${P.map((p) => p.map((v) => v.toFixed(1)).join(',')).join(' ')}" /></svg>`;
}
function drawStrip(cv, data) {
  const g = cv.getContext('2d'), W = cv.width, H = cv.height;
  g.clearRect(0, 0, W, H);
  g.strokeStyle = '#ffffff14'; g.beginPath(); g.moveTo(0, H / 2); g.lineTo(W, H / 2); g.stroke();
  const cols = ['#7fa8ff', '#e3bd62', '#7cc38a'];
  for (let k = 0; k < 3; k++) {
    g.strokeStyle = cols[k]; g.lineWidth = 2.5; g.beginPath();
    data.forEach((s, i) => { const x = i * W / 99, y = H / 2 - Math.max(-1, Math.min(1, s[k] / 3)) * (H / 2 - 4); i ? g.lineTo(x, y) : g.moveTo(x, y); });
    g.stroke();
  }
}
function dial() {
  const r = rollNow == null ? null : relRoll(rollNow);
  $('#needle').style.transform = `rotate(${r ?? 0}deg)`;
  $('#rollTxt').textContent = r == null ? (raw ? 'tip up?' : '—') : `${Math.round(r)}°`;
}

// ------------------------------------------------------------------ the axis
const fmtAxis = (a) => { const n = nearestAxis(a); return `${n.name}${n.off > 3 ? ` (${Math.round(n.off)}° off)` : ''} [${a.map((x) => x.toFixed(2)).join(', ')}]`; };
function candidates() {
  const list = [{ key: 'wand', label: 'Wand’s setting', axis: wandAxis }];
  if (tipUpAxis) list.push({ key: 'tipup', label: 'Tip up', axis: tipUpAxis });
  const fr = finder.result(tipUpAxis || wandAxis);
  if (fr) list.push({ key: 'moves', label: `From moves (${Math.round(fr.confidence * 100)}% sure)`, axis: fr.axis });
  for (const n of ['+X', '-X', '+Y', '-Y', '+Z', '-Z']) {
    const e = [0, 0, 0]; e['XYZ'.indexOf(n[1])] = n[0] === '+' ? 1 : -1;
    list.push({ key: n, label: n, axis: e });
  }
  return list;
}
function candAxis() { return (candidates().find((c) => c.key === candKey) || candidates()[0]).axis; }
function renderAxes() {
  const list = candidates();
  if (!candManual) candKey = tipUpAxis ? 'tipup' : list.some((c) => c.key === 'moves' && finder.result()?.confidence > 0.6) ? 'moves' : 'wand';
  if (!list.some((c) => c.key === candKey)) candKey = 'wand';
  $('#axisPick').innerHTML = list.map((c) => `<label><input type="radio" name="cand" value="${c.key}" ${c.key === candKey ? 'checked' : ''} />${esc(c.label)}</label>`).join('');
  const A = candAxis();
  candFrame.setAxis(A);
  $('#axisNow').textContent = `its axis setting: ${fmtAxis(wandAxis)}`;
  $('#axisCand').textContent = `candidate: ${fmtAxis(A)}`;
  const n = nearestAxis(A);
  $('#cfg').textContent = `// firmware/MagicWand/config.h — the wand's long axis (handle -> tip) in sensor axes\n#define WAND_AXIS_X ${A[0].toFixed(3)}f\n#define WAND_AXIS_Y ${A[1].toFixed(3)}f\n#define WAND_AXIS_Z ${A[2].toFixed(3)}f   // ≈ ${n.name}`;
  // verdict: the wand's setting against the best evidence
  const ev = tipUpAxis || finder.result(wandAxis)?.axis;
  let html = '';
  if (ev) {
    const off = Math.acos(Math.min(1, Math.abs(v3.dot(v3.unit(ev), wandAxis)))) * 180 / Math.PI;
    const src = tipUpAxis ? 'the tip-up test' : 'your moves';
    html = off <= 15
      ? `<div class="verdict ok">The wand’s setting matches where it really points (${Math.round(off)}° off, from ${src}). Grips should not change the moves.</div>`
      : `<div class="verdict bad">The wand’s setting (${nearestAxis(wandAxis).name}) is <b>${Math.round(off)}°</b> away from where it really points (${nearestAxis(ev).name}, from ${src}). That is why a move changes with the grip: up-down turns into left-right when you roll it.</div>`;
  } else {
    html = `<div class="verdict info">Do the tip-up test, or draw a dozen moves in different grips, and the page tells you where the wand really points.</div>`;
  }
  $('#axisVerdict').innerHTML = html;
}
function renderFinder() {
  const fr = finder.result(tipUpAxis || wandAxis);
  $('#finderKv').innerHTML = `<dt>moving samples</dt><dd>${finder.n}</dd>` + (fr
    ? `<dt>long axis</dt><dd>${esc(fmtAxis(fr.axis))}</dd><dt>sure</dt><dd>${Math.round(fr.confidence * 100)}%</dd>`
    : `<dt>long axis</dt><dd>draw a few moves…</dd>`);
  const had = candidates().map((c) => c.key).join();
  if (fr && !candManual) renderAxes();
  else if (!had.includes('moves') && fr) renderAxes();
}

// tip-up test: the average of still raw readings (or of IMU replies on older firmware)
function tipUp() {
  if (!connected) return;
  $('#tipUpMsg').textContent = 'Point the tip straight at the ceiling and hold still…';
  if (DEMO) link.pointUp(2600);
  if (raw) { tipUpRun = { sum: [0, 0, 0], n: 0, until: performance.now() + 8000 }; return; }
  tipUpRun = { imu: [] };
  let k = 0;
  const iv = setInterval(() => {
    link.send('IMU');
    if (++k >= 14) {
      clearInterval(iv);
      const a = tipUpRun.imu.slice(4);
      tipUpRun = null;
      if (a.length < 5) { $('#tipUpMsg').textContent = 'The wand did not answer IMU.'; return; }
      tipUpDone(a.reduce((s, x) => v3.add(s, x), [0, 0, 0]));
    }
  }, 120);
}
function tipUpStep(acc, gyro) {
  const r = tipUpRun;
  if (v3.norm(gyro) < 12 && Math.abs(v3.norm(acc) - 1) < 0.08) { r.sum = v3.add(r.sum, acc); r.n++; } else { r.sum = [0, 0, 0]; r.n = 0; }
  if (r.n >= 30) { tipUpRun = null; tipUpDone(r.sum); }
  else if (performance.now() > r.until) { tipUpRun = null; $('#tipUpMsg').textContent = 'It never held still for a second. Try again, resting your elbow.'; }
}
function tipUpDone(sum) {
  tipUpAxis = v3.unit(sum);
  const n = nearestAxis(tipUpAxis);
  $('#tipUpMsg').innerHTML = `The wand points <b>${n.name}</b> in the sensor’s axes${n.off > 3 ? ` (${Math.round(n.off)}° off the axis: the board sits a little tilted)` : ''}. [${tipUpAxis.map((x) => x.toFixed(3)).join(', ')}]`;
  candManual = false;
  renderAxes();
}

// ------------------------------------------------------------------ grip test
const GRIPS = ['As usual', 'Quarter turn', 'Upside down', 'Quarter turn back'];
const PER = 2;
let test = null;
function testStart() {
  test = { expect: +$('#testMove').value, step: 0, got: 0, rows: [], from: performance.now() + 1200 };   // a move already under way doesn't count
  rollZero = rollNow;
  $('#testTable').hidden = false;
  $('#testTable tbody').innerHTML = '';
  $('#testVerdict').innerHTML = '';
  $('#testStart').hidden = true; $('#testStop').hidden = false;
  testPrompt();
}
function testPrompt() {
  $('#steps').innerHTML = GRIPS.map((g, i) => `<span class="${i < test.step ? 'done' : i === test.step ? 'now' : ''}">${i + 1}. ${g}</span>`).join('');
  const what = test.expect === 90 ? 'up-down' : 'left-right';
  $('#testMsg').textContent = test.step === 0
    ? `Hold the wand as usual, pointing forward, and draw ${what} ${PER} times.`
    : `Now roll the wand in your hand: ${GRIPS[test.step].toLowerCase()} (keep pointing forward), and draw ${what} ${PER} times.`;
}
function testMove(mv) {
  if (mv.at < test.from) return;
  const okW = mv.dirW != null && angleOff(mv.dirW, test.expect) <= TOL && mv.rndW <= 0.35;
  const okC = mv.dirC != null && angleOff(mv.dirC, test.expect) <= TOL && mv.rndC <= 0.35;
  test.rows.push({ step: test.step, okW, okC, hasC: mv.dirC != null });
  $('#testTable tbody').insertAdjacentHTML('beforeend', `<tr><td>${GRIPS[test.step]}</td><td>${mv.roll == null ? '—' : Math.round(mv.roll) + '°'}</td>
    <td>${thumb(mv.w)} ${dirName(mv.dirW, mv.rndW)}</td><td class="${okW ? 'ok' : 'bad'}">${okW ? '✓' : '✗'}</td>
    <td>${raw ? thumb(mv.c) + ' ' + dirName(mv.dirC, mv.rndC) : '—'}</td><td class="${okC ? 'ok' : 'bad'}">${raw ? (okC ? '✓' : '✗') : ''}</td></tr>`);
  if (++test.got >= PER) { test.got = 0; test.step++; }
  if (test.step >= GRIPS.length) return testEnd();
  testPrompt();
}
function testEnd() {
  const allW = test.rows.every((r) => r.okW), allC = test.rows.every((r) => r.okC), anyC = test.rows.some((r) => r.hasC);
  $('#steps').innerHTML = GRIPS.map((g, i) => `<span class="done">${i + 1}. ${g}</span>`).join('');
  $('#testMsg').textContent = 'Done.';
  $('#testVerdict').innerHTML = allW
    ? `<div class="verdict ok">The wand saw the move the same way in all four grips. Grip doesn’t matter.</div>`
    : anyC && allC
      ? `<div class="verdict bad">The wand mixed the move up when rolled, but with the candidate axis (${esc(nearestAxis(candAxis()).name)}) every grip came out right. Save the candidate on the wand and put it in config.h.</div>`
      : `<div class="verdict bad">The wand mixed the move up when rolled${anyC ? ', and the candidate axis did too. Do the tip-up test and try again with that candidate' : '. Flash firmware 0.7.6 to compare with a candidate axis, or do the tip-up test'}.</div>`;
  $('#testStart').hidden = false; $('#testStop').hidden = true;
  test = null;
}

// ------------------------------------------------------------------ moves list
function renderMoveRow(mv) {
  const name = mv.match ? (info?.g?.[mv.match.g]?.n || `#${mv.match.g}`) : '';
  const spell = !mv.match ? '<span class="muted">…</span>'
    : mv.match.ok ? `<span class="ok">✓ ${esc(name)}</span> <span class="muted">${mv.match.dist.toFixed(2)}</span>`
      : `<span class="bad">✗</span> <span class="muted">${esc(name)} ${mv.match.dist.toFixed(2)}</span>`;
  const html = `<td>${mv.n}</td><td>${mv.roll == null ? '—' : Math.round(mv.roll) + '°'}</td><td>${thumb(mv.w)} ${dirName(mv.dirW, mv.rndW)}</td>
    <td>${raw ? thumb(mv.c) + ' ' + dirName(mv.dirC, mv.rndC) : '—'}</td><td>${spell}</td>`;
  let tr = $(`#movesTable tr[data-n="${mv.n}"]`);
  if (!tr) { tr = document.createElement('tr'); tr.dataset.n = mv.n; $('#movesTable tbody').prepend(tr); }
  tr.innerHTML = html;
  const rows = $$('#movesTable tbody tr');
  if (rows.length > 30) rows[rows.length - 1].remove();
}

// ------------------------------------------------------------------ wiring
$('#connectBtn').onclick = connect;
$('#tipUpBtn').onclick = tipUp;
$('#finderReset').onclick = () => { finder.reset(); finderShown = 0; renderFinder(); renderAxes(); };
$('#zeroBtn').onclick = () => { rollZero = rollNow; dial(); };
$('#axisPick').onchange = (e) => { candKey = e.target.value; candManual = true; renderAxes(); };
$('#saveAxis').onclick = () => {
  if (!connected) return;
  if (!fwOK) { $('#saveMsg').textContent = 'This firmware has no SET axis (0.7.6). Use CAL: hold the tip straight up.'; return; }
  const A = candAxis();
  link.send(`SET axis ${A.map((x) => x.toFixed(3)).join(' ')}`);
};
$('#calBtn').onclick = () => { if (connected) { link.send('CAL'); if (DEMO) link.pointUp(2600); } };
$('#testStart').onclick = () => { if (connected) testStart(); };
$('#testStop').onclick = () => { test = null; $('#testStart').hidden = false; $('#testStop').hidden = true; $('#testMsg').textContent = 'Stopped.'; };
window.addEventListener('beforeunload', () => { if (connected) { link.send('STREAM 0'); link.send('PRACTICE 0'); } });

if (DEMO) {
  $('#demoBar').hidden = false;
  $('#simMount').value = params.get('mount') || '+Y';
  $('#simMount').onchange = (e) => { if (link) link.mount = e.target.value; };
  $('#simGrip').onchange = (e) => { if (link) link.grip = +e.target.value; };
  $('#demoBar').addEventListener('click', (e) => {
    const k = e.target.closest('[data-sim]')?.dataset.sim;
    if (!k || !link) return;
    if (k === 'pointup') link.pointUp(2400); else link.perform(k);
  });
  $('#connectBtn').textContent = 'Connect demo wand';
} else if (!bluetoothAvailable()) {
  status('This browser has no Web Bluetooth: use Chrome (or open grip.html?demo).');
}
drawTrace($('#traceW'), []); drawTrace($('#traceC'), []);
renderAxes();
