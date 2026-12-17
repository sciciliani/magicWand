#!/usr/bin/env python3
"""Replay a record.html recording through the firmware spell reader and score it.

  python3 test/v2_replay.py wand-moves-....json [--sens 5] [--fw firmware/MagicWand-v2-test] [--traces]

Builds build/v2_replay from the chosen firmware's spells.cpp, feeds it the raw stream, and lines each
replayed move up with the take you labelled. Prints, per move: how often the replay names it right,
how often the wand itself did (live), and the numbers each take produced, to tune the rules on."""
import argparse, collections, json, os, subprocess, sys

ap = argparse.ArgumentParser()
ap.add_argument('files', nargs='+')
ap.add_argument('--sens', type=int)
ap.add_argument('--fw', default='firmware/MagicWand-v2-test')
ap.add_argument('--traces', action='store_true', help='print each take\'s tip trace (degrees)')
ap.add_argument('--check', action='store_true', help='fail unless every core spell (Circle, Strike, ZigZag) is >= 85%% right and no Nothing move casts')
a = ap.parse_args()

root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
exe = os.path.join(root, 'build', 'v2_replay')
os.makedirs(os.path.dirname(exe), exist_ok=True)
subprocess.run(['g++', '-O2', '-std=c++17', '-I' + os.path.join(root, a.fw), os.path.join(root, 'test/v2_replay.cpp'),
                os.path.join(root, a.fw, 'spells.cpp'), '-o', exe], check=True)

rows = []
for f in a.files:
    d = json.load(open(f))
    info = d.get('info') or {}
    axis = info.get('axis', [0, 1, 0]); sens = a.sens or info.get('sens', 5)
    rate = d.get('rate', 50)
    seqs = [s[7] for s in d['samples'] if len(s) > 7]
    if seqs: print(f'{os.path.basename(f)}: {len(d["samples"])} samples at {rate} Hz, {sum(((b - a) & 0xFFFF) - 1 for a, b in zip(seqs, seqs[1:]) if 1 < ((b - a) & 0xFFFF) < 50)} dropped')
    inp = [f'A {axis[0]} {axis[1]} {axis[2]}', f'K {sens}', f'D {1 / rate}'] + [f'S {" ".join(map(str, s))}' for s in d['samples']]
    out = subprocess.run([exe], input='\n'.join(inp) + '\n', capture_output=True, text=True, check=True).stdout.split('\n')
    moves = []
    for l in out:
        p = l.split(' ')
        if p[0] == 'MOVE':
            moves.append(dict(t=float(p[1]), spell=p[2], legs=p[3], path=float(p[4]), turn=float(p[5]), roll=float(p[6]),
                              thrust=float(p[7]), best=p[9], score=float(p[10]), next=p[11], nextScore=float(p[12]),
                              trace=[tuple(map(float, q.split(','))) for q in (p[13] if len(p) > 13 else '').split(';') if q]))
    takes = [t for t in d.get('takes', []) if not t.get('dropped')]
    used = set()
    for tk in takes:
        best = None
        for i, m in enumerate(moves):   # the replay's move that ended nearest the wand's own SPELL line
            if i in used: continue
            dtm = abs(m['t'] - tk['t'])
            if dtm < 1500 and (best is None or dtm < best[0]): best = (dtm, i)
        m = moves[best[1]] if best else None
        if best: used.add(best[1])
        rows.append(dict(file=os.path.basename(f), doing=tk['doing'], live=tk['said'], replay=m['spell'] if m else '(none)', m=m))

names = ['ZigZag', 'CircleCW', 'CircleCW', 'CircleCCW', 'Strike', 'Attack', 'Arch', 'Lunge', 'Hook', 'Nothing']
names = list(dict.fromkeys(names))
def right(doing, said): return said in ('?', '(none)', '(missed)') if doing == 'Nothing' else said == doing
print(f'{"move":10} {"takes":>5} {"replay ok":>10} {"wand ok":>8}   replay said')
for n in names:
    mine = [r for r in rows if r['doing'] == n]
    if not mine: continue
    c = collections.Counter(r['replay'] for r in mine)
    print(f'{n:10} {len(mine):5} {sum(right(n, r["replay"]) for r in mine):6}/{len(mine):<3} {sum(right(n, r["live"]) for r in mine):4}/{len(mine):<3}   ' +
          ', '.join(f'{k} {v}' for k, v in c.most_common()))
tot = len(rows); print(f'all        {tot:5} {sum(right(r["doing"], r["replay"]) for r in rows):6}/{tot:<3} {sum(right(r["doing"], r["live"]) for r in rows):4}/{tot:<3}')
print('\nper take: doing -> replay (live) | closest shape score, next | legs path turn roll thrust | start->top->end (deg)')
for r in rows:
    m = r['m']
    if not m: print(f'  {r["doing"]:9} -> (none) ({r["live"]})'); continue
    tr = m['trace'] or [(0, 0)]
    top = max(tr, key=lambda p: p[1]); lo = min(tr, key=lambda p: p[1])
    sh = f'{m["best"]} {m["score"]:.3f}, {m["next"]} {m["nextScore"]:.3f}' if m['score'] < 9 else '-'
    print(f'  {r["doing"]:9} -> {m["spell"]:9} ({r["live"]:9}) | {sh:28} | {m["legs"]:6} {m["path"]:4.0f} {m["turn"]:5.0f} {m["roll"]:4.0f} {m["thrust"]:5.2f} | '
          f'({tr[0][0]:.0f},{tr[0][1]:.0f})->({top[0]:.0f},{top[1]:.0f})->({tr[-1][0]:.0f},{tr[-1][1]:.0f}) low ({lo[0]:.0f},{lo[1]:.0f})')
    if a.traces: print('     ' + ' '.join(f'{x:.0f},{y:.0f}' for x, y in tr))

if a.check:
    CORE = ['CircleCW', 'CircleCCW', 'Strike', 'ZigZag', 'Attack']
    bad = []
    for n in CORE + ['Nothing']:
        mine = [r for r in rows if r['doing'] == n]
        if not mine: continue
        ok = sum(right(n, r['replay']) for r in mine)
        if (n == 'Nothing' and ok < len(mine)) or ok < 0.84 * len(mine): bad.append(f'{n} {ok}/{len(mine)}')
    print('check:', 'OK' if not bad else 'FAILED ' + ', '.join(bad))
    sys.exit(1 if bad else 0)
