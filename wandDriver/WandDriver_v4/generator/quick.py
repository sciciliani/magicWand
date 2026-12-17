import json, sys, numpy as np, matplotlib; matplotlib.use("Agg"); import matplotlib.pyplot as plt
from matplotlib.patches import Rectangle, Circle
import board4 as b
fig, ax = plt.subplots(figsize=(17, 7.8))
ax.add_patch(Rectangle((0, 0), b.W, b.H, fc="#1E5E3A", ec="k"))
try:
    R = json.load(open("routes.json"))
    for net, l, w, pts in R["tracks"]:
        xs, ys = zip(*pts); ax.plot(xs, ys, color=("#d9b44a" if l == 0 else "#4a90d9"), lw=w * 72 / 25.4 * 2.05, alpha=.8, solid_capstyle="round")
    for (x, y), n in R["vias"]: ax.add_patch(Circle((x, y), b.VIA_PAD / 2, fc="#aaa", ec="k", lw=.3))
except Exception: pass
for ref, pkg, (cx, cy), rot, nets, val, *_ in b.PARTS:
    bw, bh = b.BODY[pkg]
    if rot % 180: bw, bh = bh, bw
    ax.add_patch(Rectangle((cx - bw / 2, cy - bh / 2), bw, bh, fc="none", ec="w", lw=.6, ls="--"))
    ax.text(cx, cy, ref, color="w", fontsize=6.5, ha="center", va="center", weight="bold")
for ref, p, x, y, wx, wy, net in b.pads():
    ax.add_patch(Rectangle((x - wx / 2, y - wy / 2), wx, wy, fc="#e8c25a", ec="none", alpha=.9))
    ax.text(x, y, net, fontsize=3.2, ha="center", va="center", color="k")
for name, (x, y), net, lab in b.THS:
    ax.add_patch(Circle((x, y), b.TH_PAD / 2, fc="#e8c25a")); ax.add_patch(Circle((x, y), b.TH_D / 2, fc="#222"))
    ax.text(x, y + 1.05 if y < 9 else y - 1.15, name, fontsize=5.5, ha="center", color="#ffe")
ax.set_xlim(-0.5, b.W + .5); ax.set_ylim(-0.5, b.H + .5); ax.set_aspect("equal"); ax.grid(alpha=.15)
plt.tight_layout(); plt.savefig(sys.argv[1] if len(sys.argv) > 1 else "quick.png", dpi=110)
