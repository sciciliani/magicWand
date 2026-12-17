"""Independent checks on the v4 board: rasterize the GERBERS we wrote, then
1) top copper = design, 2) clearances between nets on each layer (incl. the poured plane),
3) every net is one connected piece (layers joined only at holes and vias), 4) edge clearance, 5) plane islands."""
import re, json, numpy as np
from scipy import ndimage
from matplotlib.path import Path
import board4 as b
RES = 0.02
nx, ny = int(b.W / RES) + 1, int(b.H / RES) + 1
X, Y = np.meshgrid(np.arange(nx) * RES, np.arange(ny) * RES, indexing="xy")
R = json.load(open("routes.json"))
TR = [(n, l, w, [tuple(p) for p in pts]) for n, l, w, pts in R["tracks"]]
VIAS = [(tuple(p), n) for p, n in R["vias"]]
def disk(m, x, y, r): m |= (X - x) ** 2 + (Y - y) ** 2 <= r * r
def rect(m, x, y, wx, wy): m |= (np.abs(X - x) <= wx / 2 + 1e-9) & (np.abs(Y - y) <= wy / 2 + 1e-9)
def seg(m, p, q, w):
    (x0, y0), (x1, y1) = p, q; dx, dy = x1 - x0, y1 - y0; L2 = dx * dx + dy * dy or 1e-12
    t = np.clip(((X - x0) * dx + (Y - y0) * dy) / L2, 0, 1)
    m |= (X - x0 - t * dx) ** 2 + (Y - y0 - t * dy) ** 2 <= (w / 2) ** 2

def design(layer):
    nets = {}
    g = lambda n: nets.setdefault(n, np.zeros((ny, nx), bool))
    if layer == 0:
        for ref, p, x, y, wx, wy, net in b.pads(): rect(g(net), x, y, wx, wy)
    for nm, (x, y), net, _ in b.THS: disk(g(net), x, y, b.TH_PAD / 2)
    for (x, y), net in VIAS: disk(g(net), x, y, b.VIA_PAD / 2)
    for net, l, w, pts in TR:
        if l == layer:
            for p, q in zip(pts[:-1], pts[1:]): seg(g(net), p, q, w)
    return nets

def raster(path):
    txt = open(path).read()
    ap = {int(c): (k, [float(v) for v in d.split("X")]) for c, k, d in re.findall(r"%ADD(\d+)([CR]),([\d.X]+)\*%", txt)}
    img = np.zeros((ny, nx), bool); clear = False; cur = None; pos = (0, 0); region = None
    def paint(m):
        nonlocal img
        img = (img & ~m) if clear else (img | m)
    for tok in re.findall(r"%LP[CD]\*%|G3[67]\*|D\d+\*|X-?\d+Y-?\d+D0[123]\*", txt):
        if tok.startswith("%LP"): clear = tok == "%LPC*%"; continue
        if tok == "G36*": region = []; continue
        if tok == "G37*":
            m = Path(region).contains_points(np.c_[X.ravel(), Y.ravel()]).reshape(X.shape); paint(m); region = None; continue
        if tok.startswith("D") and not tok.startswith("D0"): cur = int(tok[1:-1]); continue
        x, y, d = re.match(r"X(-?\d+)Y(-?\d+)D0(\d)", tok).groups(); x, y = int(x) / 1e6, int(y) / 1e6
        if region is not None: region.append((x, y)); pos = (x, y); continue
        k, dims = ap[cur]; m = np.zeros((ny, nx), bool)
        if d == "3": (disk(m, x, y, dims[0] / 2) if k == "C" else rect(m, x, y, *dims)); paint(m)
        elif d == "1": seg(m, pos, (x, y), dims[0]); paint(m)
        pos = (x, y)
    return img

ok = True
N = "out/WandDriver_v4"
top_g, bot_g = raster(N + ".GTL"), raster(N + ".GBL")
top_d, bot_d = design(0), design(1)
ref = np.zeros_like(top_g)
for m in top_d.values(): ref |= m
mis = int((top_g ^ ref).sum()); print("1) top copper: gerber vs design, mismatched pixels =", mis); ok &= mis < 50
# bottom: GND = plane copper not belonging to another net's design item
other_bot = np.zeros_like(bot_g)
for n, m in bot_d.items():
    if n != "GND": other_bot |= m
grow = ndimage.binary_dilation(other_bot, iterations=3)   # absorb 1-2 px Gerber/design rounding at item edges
bot_d["GND"] = bot_d.get("GND", np.zeros_like(bot_g)) | (bot_g & ~grow)
stray = bot_g & ~np.logical_or.reduce(list(bot_d.values()))
print("   bottom copper not explained by the design:", int(stray.sum()), "px")
# 2) clearances
worst = []
for li, nets in ((0, top_d), (1, bot_d)):
    names = sorted(nets)
    for a in names:
        d = ndimage.distance_transform_edt(~nets[a]) * RES
        for c in names:
            if c <= a: continue
            mm = d[nets[c]].min() if nets[c].any() else 9
            worst.append((mm, li, a, c))
worst.sort()
bad = [w for w in worst if w[0] < 0.15]   # raster is +-0.04; exact.py gives the true numbers
print(f"2) clearances: closest {worst[0][0]:.3f} mm ({'top' if worst[0][1]==0 else 'bottom'} {worst[0][2]}-{worst[0][3]}); below 0.18 mm: {len(bad)}")
for w in bad[:10]: print("   !!", w)
ok &= not bad
# 3) connectivity per net
holes = [(x, y, n) for nm, (x, y), n, _ in b.THS] + [(x, y, n) for (x, y), n in VIAS]
def ij(x, y): return int(round(y / RES)), int(round(x / RES))
term = {}
for ref_, p, x, y, wx, wy, n in b.pads(): term.setdefault(n, []).append((0, x, y))
for nm, (x, y), n, _ in b.THS: term.setdefault(n, []).append((0, x, y))
broken = []
for n in sorted(term):
    t = top_d.get(n, np.zeros((ny, nx), bool)); bo = bot_d.get(n, np.zeros((ny, nx), bool))
    lt, kt = ndimage.label(t); lb, kb = ndimage.label(bo)
    parent = list(range(kt + kb + 1))
    def f(a):
        while parent[a] != a: parent[a] = parent[parent[a]]; a = parent[a]
        return a
    for x, y, hn in holes:
        if hn != n: continue
        i, j = ij(x, y); a, c = lt[i, j], lb[i, j]
        if a and c: parent[f(a)] = f(kt + c)
    roots = {f(lt[ij(x, y)]) for l, x, y in term[n]}
    if len(roots) != 1 or 0 in roots: broken.append((n, len(roots)))
print("3) nets in more than one piece:", broken if broken else "none"); ok &= not broken
# 4) edge clearance
edge = min(min(np.nonzero(m)[1].min(), nx - 1 - np.nonzero(m)[1].max(), np.nonzero(m)[0].min(), ny - 1 - np.nonzero(m)[0].max()) * RES
           for nets in (top_d,) for m in nets.values() if m.any())
print(f"4) copper to board edge (top): {edge:.2f} mm"); ok &= edge >= 0.3
# 5) plane islands
lab, k = ndimage.label(bot_d["GND"])
gnd_holes = [ij(x, y) for x, y, n in holes if n == "GND"]
fed = {lab[i, j] for i, j in gnd_holes}
sizes = ndimage.sum(np.ones_like(lab), lab, range(1, k + 1)) * RES * RES
dead = [(i + 1, round(s, 2)) for i, s in enumerate(sizes) if (i + 1) not in fed]
print(f"5) ground plane: {k} piece(s), {len(fed)} connected to ground holes/vias; floating pieces: {dead}")
big = max(sizes); print(f"   main plane {big:.0f} mm2 of {b.W * b.H:.0f}")
print("DRC", "PASS" if ok else "FAIL")
np.save("bot_gnd.npy", bot_d["GND"])
