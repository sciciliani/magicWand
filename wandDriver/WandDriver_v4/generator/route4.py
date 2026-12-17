"""Grid router for the v4 board: 0.05 mm grid, 2 layers (0 = top, 1 = bottom), 8 directions, vias.
Output: TRACKS [(net, layer, width, [(x, y), ...])], VIAS [((x, y), net)].
GND: every GND SMD pad gets a short stub + via to the bottom ground plane (poured later in gerber4)."""
import heapq, json, sys
import numpy as np
from scipy import ndimage
import board4 as b

RES = 0.05
NX, NY = int(round(b.W / RES)) + 1, int(round(b.H / RES)) + 1
X, Y = np.meshgrid(np.arange(NX) * RES, np.arange(NY) * RES, indexing="xy")
EDGE = 0.35
b.CLEAR = 0.23   # route with margin so grid rounding never drops below ~0.18 mm
NETID = {n: i + 1 for i, n in enumerate(b.NETS)}
GND = NETID["GND"]

def cell(x, y): return int(round(y / RES)), int(round(x / RES))

class Copper:
    def __init__(self):
        self.L = [np.zeros((NY, NX), np.int16) for _ in range(2)]     # net id per cell, 0 = empty
    def rect(self, l, x, y, wx, wy, nid):
        m = (np.abs(X - x) <= wx / 2) & (np.abs(Y - y) <= wy / 2); self.L[l][m] = nid
    def disk(self, l, x, y, r, nid):
        m = (X - x) ** 2 + (Y - y) ** 2 <= r * r; self.L[l][m] = nid
    def seg(self, l, p, q, w, nid):
        (x0, y0), (x1, y1) = p, q
        x_lo, x_hi = min(x0, x1) - w, max(x0, x1) + w; y_lo, y_hi = min(y0, y1) - w, max(y0, y1) + w
        i0, i1 = max(0, int(y_lo / RES)), min(NY, int(y_hi / RES) + 2); j0, j1 = max(0, int(x_lo / RES)), min(NX, int(x_hi / RES) + 2)
        Xs, Ys = X[i0:i1, j0:j1], Y[i0:i1, j0:j1]
        dx, dy = x1 - x0, y1 - y0; L2 = dx * dx + dy * dy or 1e-12
        t = np.clip(((Xs - x0) * dx + (Ys - y0) * dy) / L2, 0, 1)
        m = (Xs - x0 - t * dx) ** 2 + (Ys - y0 - t * dy) ** 2 <= (w / 2) ** 2
        self.L[l][i0:i1, j0:j1][m] = nid

def fixed_copper():
    cu = Copper()
    for ref, p, x, y, wx, wy, net in b.pads(): cu.rect(0, x, y, wx, wy, NETID[net])
    for name, (x, y), net, _ in b.THS:
        for l in (0, 1): cu.disk(l, x, y, b.TH_PAD / 2, NETID[net])
    return cu

def blocked(cu, l, nid, half):
    """Cells where a track (half width) of net nid would come too close to other copper or the edge."""
    other = (cu.L[l] != 0) & (cu.L[l] != nid)
    if l == 1: other |= (cu.L[1] == 0) & False
    d = ndimage.distance_transform_edt(~other) * RES
    m = d < b.CLEAR + half
    e = EDGE + half
    m[:, : int(e / RES) + 1] = True; m[:, -int(e / RES) - 1:] = True; m[: int(e / RES) + 1, :] = True; m[-int(e / RES) - 1:, :] = True
    return m

DIRS = [(1, 0, 1.0), (-1, 0, 1.0), (0, 1, 1.0), (0, -1, 1.0), (1, 1, 1.414), (1, -1, 1.414), (-1, 1, 1.414), (-1, -1, 1.414)]

def astar(starts, targets, blk, via_ok, layer_cost=(1.0, 6.0), via_cost=60.0):
    """starts/targets: sets of (l, i, j). Returns list of (l, i, j)."""
    tl = np.array([(i, j) for _, i, j in targets])
    def h(i, j): return np.min(np.hypot(tl[:, 0] - i, tl[:, 1] - j)) * layer_cost[0]
    tset = set(targets)
    openq = []; g = {}; came = {}
    for s in starts:
        g[s] = 0.0; heapq.heappush(openq, (h(s[1], s[2]), 0.0, s))
    while openq:
        f, gc, cur = heapq.heappop(openq)
        if cur in tset:
            path = [cur]
            while path[-1] in came: path.append(came[path[-1]])
            return path[::-1]
        if gc > g.get(cur, 1e18): continue
        l, i, j = cur
        cand = []
        for di, dj, c in DIRS:
            ni, nj = i + di, j + dj
            if 0 <= ni < NY and 0 <= nj < NX and not blk[l][ni, nj]:
                cand.append(((l, ni, nj), c * layer_cost[l]))
        if via_ok[i, j]: cand.append(((1 - l, i, j), via_cost))
        for nxt, c in cand:
            prev = came.get(cur)
            if prev and prev[0] == l and nxt[0] == l:          # bend penalty keeps tracks straight
                if (nxt[1] - i, nxt[2] - j) != (i - prev[1], j - prev[2]): c += 0.6
            ng = gc + c
            if ng < g.get(nxt, 1e18):
                g[nxt] = ng; came[nxt] = cur
                heapq.heappush(openq, (ng + h(nxt[1], nxt[2]), ng, nxt))
    return None

def simplify(path):
    """Cell path -> per-layer polylines (mm) and via positions."""
    runs, vias = [], []
    cur = [path[0]]
    for a in path[1:]:
        if a[0] != cur[-1][0]:
            runs.append(cur); vias.append((a[2] * RES, a[1] * RES)); cur = [a]
        else: cur.append(a)
    runs.append(cur)
    out = []
    for r in runs:
        pts = [(r[0][2] * RES, r[0][1] * RES)]
        for k in range(1, len(r) - 1):
            d1 = (r[k][1] - r[k - 1][1], r[k][2] - r[k - 1][2]); d2 = (r[k + 1][1] - r[k][1], r[k + 1][2] - r[k][2])
            if d1 != d2: pts.append((r[k][2] * RES, r[k][1] * RES))
        pts.append((r[-1][2] * RES, r[-1][1] * RES))
        if len(pts) >= 2 and pts[0] != pts[-1] or len(pts) > 2: out.append((r[0][0], [(round(x, 3), round(y, 3)) for x, y in pts]))
    return out, [(round(x, 3), round(y, 3)) for x, y in vias]

def terminals(net):
    t = [((x, y), (0,)) for ref, p, x, y, wx, wy, n in b.pads() if n == net]
    t += [((x, y), (0, 1)) for name, (x, y), n, _ in b.THS if n == net]
    return t

def no_via_mask(vr):
    """No via (any net) within 0.12 mm of an SMD pad: solder would drain into it at reflow."""
    yy, xx = np.mgrid[0:NY, 0:NX] * RES
    m = np.zeros((NY, NX), bool)
    for ref, p, x, y, wx, wy, n in b.pads():
        m |= (np.abs(xx - x) < wx / 2 + vr) & (np.abs(yy - y) < wy / 2 + vr)
    return m

def route(order=None, verbose=True):
    cu = fixed_copper()
    vr = b.VIA_PAD / 2
    NOVIA = no_via_mask(vr)
    TRACKS, VIAS, FAIL = [], [], []
    # ---- GND stubs + vias (first: one short stub + via per GND pad)
    for ref, p, x, y, wx, wy, net in b.pads():
        if net != "GND": continue
        ok_top = ~blocked(cu, 0, GND, vr) & ~NOVIA; ok_bot = ~blocked(cu, 1, GND, vr)
        stub_ok = ~blocked(cu, 0, GND, 0.2)
        best = None
        for r in np.arange(0.0, 4.0, 0.1):
            for a in np.linspace(0, 2 * np.pi, 32, endpoint=False):
                vx, vy = x + r * np.cos(a), y + r * np.sin(a)
                i, j = cell(vx, vy)
                if not (0 <= i < NY and 0 <= j < NX) or not (ok_top[i, j] and ok_bot[i, j]): continue
                if abs(vx - x) < wx / 2 + vr + 0.1 and abs(vy - y) < wy / 2 + vr + 0.1: continue   # never a via in an SMD pad
                # stub path clear?
                n = max(2, int(r / RES) + 1)
                good = all(stub_ok[cell(x + (vx - x) * k / n, y + (vy - y) * k / n)] or
                           (abs(x + (vx - x) * k / n - x) <= wx / 2 and abs(y + (vy - y) * k / n - y) <= wy / 2) for k in range(n + 1))
                if good: best = (round(vx, 3), round(vy, 3)); break
            if best: break
        if not best:   # no via spot in reach of a straight stub: route a thin stub to the nearest free via spot
            blk = [blocked(cu, 0, GND, 0.15), np.ones((NY, NX), bool)]
            blk[0][cu.L[0] == GND] = False
            spot = ok_top & ok_bot
            ii, jj = np.nonzero(spot)
            keep = ~((np.abs(jj * RES - x) < wx / 2 + vr + 0.1) & (np.abs(ii * RES - y) < wy / 2 + vr + 0.1))
            tgt = {(0, i, j) for i, j in zip(ii[keep], jj[keep]) if (i - cell(x, y)[0]) ** 2 + (j - cell(x, y)[1]) ** 2 < (8 / RES) ** 2}
            path = astar({(0,) + cell(x, y)}, tgt, blk, np.zeros((NY, NX), bool)) if tgt else None
            if path is None: FAIL.append(f"GND via for {ref}.{p}"); continue
            runs, _ = simplify(path)
            end = runs[-1][1][-1]
            for l, pts in runs:
                TRACKS.append(("GND", l, 0.3, pts))
                for a_, c_ in zip(pts[:-1], pts[1:]): cu.seg(l, a_, c_, 0.3, GND)
            VIAS.append((end, "GND"))
            for l in (0, 1): cu.disk(l, *end, vr, GND)
            continue
        VIAS.append((best, "GND"))
        for l in (0, 1): cu.disk(l, *best, vr, GND)
        if best != (x, y):
            TRACKS.append(("GND", 0, 0.4, [(x, y), best])); cu.seg(0, (x, y), best, 0.4, GND)
    # ---- signal nets
    nets = order or [n for n in b.NETS if n != "GND"]
    for net in nets:
        nid = NETID[net]; w = b.width(net); half = w / 2
        terms = terminals(net)
        if len(terms) < 2: continue
        blk = [blocked(cu, 0, nid, half), blocked(cu, 1, nid, half)]
        vb = [blocked(cu, 0, nid, vr), blocked(cu, 1, nid, vr)]
        via_ok = ~vb[0] & ~vb[1] & ~NOVIA
        # own copper is always walkable
        for l in (0, 1): blk[l][cu.L[l] == nid] = False
        tree = set()
        (x0, y0), ls = terms[0]
        for l in ls: tree.add((l,) + cell(x0, y0))
        for (x, y), ls in terms[1:]:
            starts = {(l,) + cell(x, y) for l in ls}
            if starts & tree: continue
            path = astar(starts, tree, blk, via_ok)
            if path is None: FAIL.append(f"{net} to ({x:.1f},{y:.1f})"); continue
            runs, vias = simplify(path)
            for l, pts in runs:
                TRACKS.append((net, l, w, pts))
                for p, q in zip(pts[:-1], pts[1:]): cu.seg(l, p, q, w, nid)
            for v in vias:
                VIAS.append((v, net))
                for l in (0, 1): cu.disk(l, *v, vr, nid)
            # whole path joins the tree
            for c in path: tree.add(c)
            for l, pts in runs:
                for p, q in zip(pts[:-1], pts[1:]):
                    n = int(np.hypot(q[0] - p[0], q[1] - p[1]) / RES) + 1
                    for k in range(n + 1): tree.add((l,) + cell(p[0] + (q[0] - p[0]) * k / n, p[1] + (q[1] - p[1]) * k / n))
            blk = [blocked(cu, 0, nid, half), blocked(cu, 1, nid, half)]
            for l in (0, 1): blk[l][cu.L[l] == nid] = False
            vb = [blocked(cu, 0, nid, vr), blocked(cu, 1, nid, vr)]; via_ok = ~vb[0] & ~vb[1] & ~NOVIA
        if verbose: print(f"  routed {net}", flush=True)
    return TRACKS, VIAS, FAIL, cu

ORDER = ["BATP", "VBAT", "SPKN", "SPKP", "D3", "VSYS", "LEDK", "IRS", "MOTK", "STRV", "IRG", "IRB", "MG", "D2", "GSW", "SWD", "ON", "CLR",
         "BTN", "D9", "D5", "GLS", "LSD", "LSE", "D10", "D8", "DINR", "D6", "D0", "AIN1", "AINP", "AINN", "AIN2",
         "D4", "SD", "D7", "VRX"]

if __name__ == "__main__":
    tr, vi, fail, cu = route(ORDER)
    json.dump({"tracks": tr, "vias": vi}, open("routes.json", "w"))
    print(len(tr), "tracks", len(vi), "vias")
    print("FAILED:", fail if fail else "none")
