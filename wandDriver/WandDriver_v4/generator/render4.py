"""Photo-style preview rendered from the Gerber files themselves (what the fab will make)."""
import numpy as np, contextlib, io, sys
import matplotlib; matplotlib.use("Agg"); import matplotlib.pyplot as plt
with contextlib.redirect_stdout(io.StringIO()):
    import drc4 as d
N = "out/WandDriver_v4"
def drills():
    out = []; t = {}; cur = None
    for line in open(N + ".DRL"):
        line = line.strip()
        if line.startswith("T") and "C" in line: t[line.split("C")[0]] = float(line.split("C")[1])
        elif line.startswith("T"): cur = t[line]
        elif line.startswith("X"):
            x, y = line[1:].split("Y"); out.append((float(x), float(y), cur))
    return out
def side(cu, mask, silk, flip):
    img = np.zeros(cu.shape + (3,)); img[:] = (0.05, 0.30, 0.17)                     # board under mask
    img[cu] = (0.12, 0.45, 0.25)                                                    # copper under mask
    img[cu & mask] = (0.85, 0.70, 0.30)                                            # exposed (ENIG/HASL)
    img[silk & ~mask] = (0.97, 0.97, 0.97)
    for x, y, dia in drills():
        img[(d.X - x) ** 2 + (d.Y - y) ** 2 <= (dia / 2) ** 2] = (0.1, 0.1, 0.1)
    return img[:, ::-1] if flip else img
top = side(d.raster(N + ".GTL"), d.raster(N + ".GTS"), d.raster(N + ".GTO"), False)
bot = side(d.raster(N + ".GBL"), d.raster(N + ".GBS"), d.raster(N + ".GBO"), True)
fig, ax = plt.subplots(2, 1, figsize=(15, 13.5), dpi=110)
for a, im, t in ((ax[0], top, "TOP — parts and wire side (wires solder here)"), (ax[1], bot, "BOTTOM — ground plane, faces the XIAO (seen from below, mirrored)")):
    a.imshow(im, origin="lower", extent=[0, d.b.W, 0, d.b.H], interpolation="nearest"); a.set_title(t, fontsize=12); a.set_xticks(range(0, 43, 2)); a.set_yticks(range(0, 18, 2)); a.tick_params(labelsize=7)
plt.tight_layout(); plt.savefig(sys.argv[1] if len(sys.argv) > 1 else "out/WandDriver_v4_preview.png")
