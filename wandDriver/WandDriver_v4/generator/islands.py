"""Find ground-plane pieces not tied to any GND hole/via and save them as rectangles to clear (islands.json)."""
import numpy as np, json, contextlib, io
from scipy import ndimage
with contextlib.redirect_stdout(io.StringIO()):
    import drc4 as d
g = d.bot_d["GND"]; lab, k = ndimage.label(g)
fed = {lab[i, j] for i, j in (d.ij(x, y) for x, y, n in d.holes if n == "GND")}
dead = np.isin(lab, [i for i in range(1, k + 1) if i not in fed])
dead = ndimage.binary_dilation(dead, iterations=3) & ~ndimage.binary_dilation(np.isin(lab, list(fed - {0})), iterations=1)
rects, open_ = [], {}
R = d.RES
for i in range(dead.shape[0] + 1):
    runs = set()
    if i < dead.shape[0]:
        row = np.r_[0, dead[i].astype(int), 0]; dif = np.diff(row)
        runs = set(zip(np.nonzero(dif == 1)[0], np.nonzero(dif == -1)[0]))
    for r in list(open_):
        if r not in runs: rects.append((r[0] * R - R / 2, open_.pop(r) * R - R / 2, r[1] * R - R / 2, i * R - R / 2))
    for r in runs:
        open_.setdefault(r, i)
json.dump(rects, open("islands.json", "w")); print(len(rects), "clear rectangles")
