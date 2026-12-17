import json, numpy as np, matplotlib; matplotlib.use("Agg")
import matplotlib.pyplot as plt
from matplotlib.backends.backend_pdf import PdfPages
from matplotlib.patches import Rectangle, Circle
import board4 as b
NAME = "WandDriver_v4"
R = json.load(open("routes.json"))
pads = b.pads()
VAL = {p[0]: p[5] for p in b.PARTS}
with PdfPages(f"out/{NAME}_Assembly_Drawing.pdf") as pdf:
    # ---------------- page 1: placement
    fig = plt.figure(figsize=(16.54, 11.69))
    ax = fig.add_axes([0.03, 0.2, 0.94, 0.72])
    ax.add_patch(Rectangle((0, 0), b.W, b.H, fc="#f4f4ef", ec="k", lw=1.5))
    for net, l, w, pts in R["tracks"]:
        if l == 0: ax.plot(*zip(*pts), color="#e6dcc0", lw=w * 30, solid_capstyle="round", zorder=1)
    for ref, p, x, y, wx, wy, n in pads:
        ax.add_patch(Rectangle((x - wx / 2, y - wy / 2), wx, wy, fc="#c9a24a", ec="none", zorder=2))
    for nm, (x, y), n, lab in b.THS:
        ax.add_patch(Circle((x, y), b.TH_PAD / 2, fc="#c9a24a", zorder=2)); ax.add_patch(Circle((x, y), b.TH_D / 2, fc="w", ec="k", lw=.5, zorder=3))
        ax.text(x, y, lab, ha="center", va="center", fontsize=6.5, weight="bold", zorder=4)
    for ref, pkg, (cx, cy), rot, nets, val, mpn, lcsc, asm in b.PARTS:
        bw, bh = b.BODY[pkg]
        if rot % 180: bw, bh = bh, bw
        ax.add_patch(Rectangle((cx - bw / 2, cy - bh / 2), bw, bh, fc="none", ec=("#1a4f9c" if asm else "#c03030"), lw=1.1, ls="-" if asm else "--", zorder=5))
        ax.text(cx, cy, ref, ha="center", va="center", fontsize=8, weight="bold", color=("#1a4f9c" if asm else "#c03030"), zorder=6,
                bbox=dict(fc="w", ec="none", alpha=.7, pad=0.3))
        if asm and pkg not in ("0603", "0805", "1206", "JUMPER") or ref == "D1":
            p1 = next((x, y) for r, p, x, y, wx, wy, n in pads if r == ref and str(p) == "1")
            ax.add_patch(Circle(p1, 0.18, fc="#d01010", zorder=7))
    ax.set_xlim(-0.6, b.W + 0.6); ax.set_ylim(-0.6, b.H + 0.6); ax.set_aspect("equal")
    ax.set_xticks(range(0, 43, 2)); ax.set_yticks(range(0, 19, 2)); ax.tick_params(labelsize=8); ax.grid(alpha=.15)
    fig.text(0.03, 0.95, f"{NAME} — Assembly drawing, TOP side (all SMD parts on top)   |   board 42.0 × 17.8 mm, 2 layers, 1.0 mm FR-4 suggested, 1 oz",
             fontsize=14, weight="bold")
    fig.text(0.03, 0.925, "Red dot = pin 1 (ICs, transistors) / cathode (D1).  Dashed red = DO NOT populate (JP1 solder jumper, leave open).  "
             "Gold circles = wire pads, label = signal.  Coordinates in mm from the lower-left corner.", fontsize=10)
    notes = ("Pin-1 orientation: SOT-23 pin 1 = gate/base (bottom-left in rot 0), SOT-23-6 / SC-70-6 / MSOP-8 pin 1 = first pin of the bottom row in rot 0. "
             "Rotations in the centroid file are counter-clockwise about the part centre, viewed from the top.\n"
             "D1 (1N4148WS): pin 1 = cathode band, faces VSYS. U1 must be MAX16150AUT+T (version A). U2 pin 5 (ST) intentionally unconnected.\n"
             "Bottom side: no parts. Solid ground pour; all bottom vias tented.")
    fig.text(0.03, 0.08, notes, fontsize=10, va="top", wrap=True)
    pdf.savefig(fig); plt.close(fig)
    # ---------------- page 2: wire map
    fig = plt.figure(figsize=(16.54, 11.69)); fig.text(0.04, 0.95, "Wire pads — what to solder where", fontsize=16, weight="bold")
    groups = [
     ("XIAO MG24 (wired, not stacked)", [("BAT", "XIAO BAT pad (+). Switched rail VSYS; the XIAO charges the battery back through U2."),
        ("GND / GND2 / GND3 / GND4", "XIAO GND (any of them)"), ("D0", "XIAO D0 — audio PWM into the amp"), ("D2", "XIAO D2 — vibration motor gate"),
        ("D3", "XIAO D3 — IR receiver output (also passed to OUT pad)"), ("D4", "XIAO D4 — amp enable (HIGH = on)"),
        ("D5", "XIAO D5 — power off: drive LOW to turn everything off; otherwise leave as input"), ("D6", "XIAO D6 — IR LED (HIGH = on, 280 mA constant current)"),
        ("D7", "XIAO D7 — IR receiver power"), ("D8", "XIAO D8 — LED ring data"), ("D9", "XIAO D9 — button events (MAX16150 INT, open drain; enable pull-up)"),
        ("D10", "XIAO D10 — LED ring power (HIGH = on)")]),
     ("Parts in the end cap (left column)", [("OUT / G / VS", "IR receiver (TSOP style): OUT, GND, VS — straight into the 3 holes, dome through the tray window"),
        ("SW / SW", "6×6 tactile button (2 legs, either way round)")]),
     ("Off-board parts (top row / bottom row / right column)", [("S+ / S-", "Speaker 8 Ω (or 4 Ω)"), ("LV / DI", "LED ring + (switched) and data in; ring − to any GND"),
        ("B+ / B-", "Battery + / − (reverse-protected by Q1)"), ("M+ / M-", "Vibration motor red / black"), ("L+ / L-", "IR LED anode / cathode")]),
    ]
    y = 0.89
    for title, rows in groups:
        fig.text(0.04, y, title, fontsize=13, weight="bold", color="#1a4f9c"); y -= 0.032
        for k, v in rows:
            fig.text(0.06, y, k, fontsize=11, weight="bold", family="monospace"); fig.text(0.26, y, v, fontsize=11); y -= 0.028
        y -= 0.015
    fig.text(0.04, y - 0.01, "Behaviour", fontsize=13, weight="bold", color="#1a4f9c")
    beh = ["Short press (any state): wakes / turns on. Firmware sees presses on D9.",
           "Hold 8 s: hard off by the MAX16150 itself (works even if the firmware hangs).",
           "Firmware off: D5 LOW pulls CLR low → MAX16150 opens Q2 → everything except the button chip (~20 nA) is unpowered.",
           "First battery connection: the on/off state is random (datasheet); if it comes up on, the firmware turns it off with D5.",
           "Off + USB plugged: XIAO runs from USB and charges the battery through U2 (ideal diode); the rest of the board stays off until switched on."]
    for i, t in enumerate(beh): fig.text(0.06, y - 0.04 - i * 0.028, "• " + t, fontsize=11)
    pdf.savefig(fig); plt.close(fig)
print("ok")
