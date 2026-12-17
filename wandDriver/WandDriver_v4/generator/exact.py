"""Exact (non-raster) clearance between copper of different nets on each layer."""
import json, math, itertools, board4 as b
R = json.load(open("routes.json"))
def segd(p, q, r, s):
    def pd(a, c, d):
        cx, cy = d[0]-c[0], d[1]-c[1]; L = cx*cx+cy*cy
        t = 0 if L == 0 else max(0, min(1, ((a[0]-c[0])*cx+(a[1]-c[1])*cy)/L))
        return math.hypot(a[0]-c[0]-t*cx, a[1]-c[1]-t*cy)
    def cross(o, a, c): return (a[0]-o[0])*(c[1]-o[1])-(a[1]-o[1])*(c[0]-o[0])
    d1, d2, d3, d4 = cross(p,q,r), cross(p,q,s), cross(r,s,p), cross(r,s,q)
    if d1*d2 < 0 and d3*d4 < 0: return 0.0
    return min(pd(p,r,s), pd(q,r,s), pd(r,p,q), pd(s,p,q))
# shape = (net, kind, data) ; kind 'cap': (p,q,rad) ; 'rect': (x,y,wx,wy)
def shapes(layer):
    S = []
    if layer == 0:
        for ref, p, x, y, wx, wy, n in b.pads(): S.append((n, "rect", (x, y, wx, wy), f"{ref}.{p}"))
    for nm, (x, y), n, _ in b.THS: S.append((n, "cap", ((x, y), (x, y), b.TH_PAD/2), nm))
    for (x, y), n in R["vias"]: S.append((n, "cap", ((x, y), (x, y), b.VIA_PAD/2), f"via{n}@{x},{y}"))
    for n, l, w, pts in R["tracks"]:
        if l == layer:
            for p, q in zip(pts[:-1], pts[1:]): S.append((n, "cap", (tuple(p), tuple(q), w/2), f"trk{n}@{p}"))
    return S
def edges(x, y, wx, wy):
    c = [(x-wx/2, y-wy/2), (x+wx/2, y-wy/2), (x+wx/2, y+wy/2), (x-wx/2, y+wy/2)]
    return [(c[i], c[(i+1) % 4]) for i in range(4)]
def inside(pt, r): return abs(pt[0]-r[0]) <= r[2]/2 and abs(pt[1]-r[1]) <= r[3]/2
def dist(a, c):
    if a[1] == "rect" and c[1] == "rect":
        ra, rc = a[2], c[2]
        dx = max(0, abs(ra[0]-rc[0]) - (ra[2]+rc[2])/2); dy = max(0, abs(ra[1]-rc[1]) - (ra[3]+rc[3])/2)
        return math.hypot(dx, dy)
    if a[1] == "rect": a, c = c, a
    p, q, r = a[2]
    if c[1] == "cap":
        r2, s2, rr = c[2]; return segd(p, q, r2, s2) - r - rr
    if inside(p, c[2]) or inside(q, c[2]): return -r
    return min(segd(p, q, e0, e1) for e0, e1 in edges(*c[2])) - r
if __name__ == "__main__":
    import sys
    lim = float(sys.argv[1]) if len(sys.argv) > 1 else 0.2
    worst = []
    for layer in (0, 1):
        S = shapes(layer)
        for a, c in itertools.combinations(S, 2):
            if a[0] == c[0]: continue
            d = dist(a, c)
            if d < lim: worst.append((round(d, 3), layer, a[3], c[3]))
    worst.sort()
    print(f"pairs under {lim} mm: {len(worst)}")
    for w in worst[:40]: print(w)
