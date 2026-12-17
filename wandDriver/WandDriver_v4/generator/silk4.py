"""Place top-side wire labels where they don't hit exposed pads or part bodies. Bottom gets every label."""
import numpy as np, board4 as b
from gerber import text_strokes
RES = 0.05
nx, ny = int(b.W / RES) + 1, int(b.H / RES) + 1
X, Y = np.meshgrid(np.arange(nx) * RES, np.arange(ny) * RES)
def keepout_top():
    m = np.zeros((ny, nx), bool)
    for ref, p, x, y, wx, wy, n in b.pads(): m |= (abs(X - x) < wx / 2 + 0.2) & (abs(Y - y) < wy / 2 + 0.2)
    for nm, (x, y), n, _ in b.THS: m |= (X - x) ** 2 + (Y - y) ** 2 < (b.TH_PAD / 2 + 0.2) ** 2
    for ref, pkg, (cx, cy), rot, *_ in b.PARTS:
        bw, bh = b.BODY[pkg]
        if rot % 180: bw, bh = bh, bw
        m |= (abs(X - cx) < bw / 2 + 0.1) & (abs(Y - cy) < bh / 2 + 0.1)
    m |= (X < 0.35) | (X > b.W - 0.35) | (Y < 0.35) | (Y > b.H - 0.35)
    return m
def box(lab, x0, y0, h): return x0, y0, x0 + (len(lab) * 0.95 - 0.25) * h, y0 + h
def free(m, bx):
    x0, y0, x1, y1 = bx
    sel = (X >= x0 - 0.1) & (X <= x1 + 0.1) & (Y >= y0 - 0.1) & (Y <= y1 + 0.1)
    return not (m & sel).any()
def candidates(lab, x, y):
    for h in (0.62, 0.52, 0.45):
        w = (len(lab) * 0.95 - 0.25) * h
        if x < 3:            # left column: to the right, then above/below
            for dy in (-h / 2, -h / 2 + 0.2, -h / 2 - 0.2): yield h, x + 1.25, y + dy
        elif x > 39:         # right column: to the left
            for dy in (-h / 2, -h / 2 + 0.2, -h / 2 - 0.2): yield h, x - 1.25 - w, y + dy
        else:                # rows: toward the board centre
            for dx in (0, -0.3, 0.3, -0.6, 0.6):
                yield h, x - w / 2 + dx, (y - 1.2 - h if y > 9 else y + 1.2)
def place_top():
    m = keepout_top(); out, skipped = [], []
    for nm, (x, y), n, lab in b.THS:
        for h, x0, y0 in candidates(lab, x, y):
            bx = box(lab, x0, y0, h)
            if free(m, bx):
                out.append((lab, x0, y0, h)); m |= (X >= bx[0] - 0.15) & (X <= bx[2] + 0.15) & (Y >= bx[1] - 0.15) & (Y <= bx[3] + 0.15); break
        else: skipped.append(nm)
    return out, skipped
def place_bottom():
    out = []
    for nm, (x, y), n, lab in b.THS:
        h = 0.62; w = (len(lab) * 0.95 - 0.25) * h
        if x < 3: out.append((lab, x + 1.1, y - h / 2, h))
        elif x > 39: out.append((lab, x - 1.1 - w, y - h / 2, h))
        else: out.append((lab, x - w / 2, (y - 1.2 - h if y > 9 else y + 1.2), h))
    return out
if __name__ == "__main__":
    t, s = place_top(); print(len(t), "top labels; skipped on top:", s)
