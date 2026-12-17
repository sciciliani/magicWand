"""Writes the v4 Gerbers, drill file, BOM/centroid (PCBWay + JLC) from board4 + routes.json. Same writer as v3."""
import os, zipfile, csv, json
import board4 as b
from gerber import G, FONT, text_strokes      # v3's writer and stroke font

OUT = "out"; os.makedirs(OUT, exist_ok=True)
NAME = "WandDriver_v4"
R = json.load(open("routes.json"))
TRACKS = [(n, l, w, [tuple(p) for p in pts]) for n, l, w, pts in R["tracks"]]
VIAS = [(tuple(p), n) for p, n in R["vias"]]
PLANE_CLEAR = 0.25

FONT.update({
 "M": [[(0,0),(0,1),(.35,.5),(.7,1),(.7,0)]],
 "O": [[(.15,0),(.55,0),(.7,.15),(.7,.85),(.55,1),(.15,1),(0,.85),(0,.15),(.15,0)]],
 "S": [[(.7,.85),(.55,1),(.15,1),(0,.85),(0,.6),(.15,.5),(.55,.5),(.7,.4),(.7,.15),(.55,0),(.15,0),(0,.15)]],
 "T": [[(0,1),(.7,1)], [(.35,1),(.35,0)]],
 "U": [[(0,1),(0,.15),(.15,0),(.55,0),(.7,.15),(.7,1)]],
 "C": [[(.7,.85),(.55,1),(.15,1),(0,.85),(0,.15),(.15,0),(.55,0),(.7,.15)]],
 "H": [[(0,0),(0,1)], [(.7,0),(.7,1)], [(0,.5),(.7,.5)]],
 "P": [[(0,0),(0,1),(.55,1),(.7,.85),(.7,.6),(.55,.5),(0,.5)]],
 "K": [[(0,0),(0,1)], [(.7,1),(0,.4)], [(.2,.55),(.7,0)]],
 "X": [[(0,0),(.7,1)], [(0,1),(.7,0)]],
 "0": [[(.15,0),(.55,0),(.7,.15),(.7,.85),(.55,1),(.15,1),(0,.85),(0,.15),(.15,0)], [(.1,.15),(.6,.85)]],
 "4": [[(.55,0),(.55,1),(0,.3),(.7,.3)]],
 "5": [[(.7,1),(.05,1),(0,.55),(.5,.6),(.7,.45),(.7,.15),(.55,0),(.1,0),(0,.1)]],
 "7": [[(0,1),(.7,1),(.25,0)]],
 "8": [[(.35,.5),(.1,.6),(.05,.85),(.2,1),(.5,1),(.65,.85),(.6,.6),(.35,.5),(.05,.35),(0,.15),(.15,0),(.55,0),(.7,.15),(.65,.35),(.35,.5)]],
 "9": [[(.65,.45),(.2,.45),(0,.6),(0,.85),(.15,1),(.55,1),(.7,.85),(.7,.2),(.5,0),(.15,0)]],
 ".": [[(.3,0),(.4,0)]],
})

import silk4
def silk_strokes(mirror):
    st = []
    for lab, x0, y0, h in (silk4.place_bottom() if mirror else silk4.place_top()[0]):
        st += text_strokes(lab, x0, y0, h, mirror=mirror)
    return st

def build():
    pads = b.pads()
    # ---------------- top copper
    t = G("Copper,L1,Top")
    for ref, p, x, y, wx, wy, net in pads: t.flash(t.aperture("R", wx, wy), x, y)
    for nm, (x, y), net, _ in b.THS: t.flash(t.aperture("C", b.TH_PAD), x, y)
    for (x, y), net in VIAS: t.flash(t.aperture("C", b.VIA_PAD), x, y)
    for net, l, w, pts in TRACKS:
        if l == 0: t.line(t.aperture("C", w), pts)
    t.save(f"{OUT}/{NAME}.GTL")
    # ---------------- bottom copper: GND plane, cut around every non-GND item, then the items themselves
    bt = G("Copper,L2,Bot")
    m = 0.4
    bt.region([(m, m), (b.W - m, m), (b.W - m, b.H - m), (m, b.H - m)])
    bt.polarity(True)
    for nm, (x, y), net, _ in b.THS:
        if net != "GND": bt.flash(bt.aperture("C", b.TH_PAD + 2 * PLANE_CLEAR), x, y)
    for (x, y), net in VIAS:
        if net != "GND": bt.flash(bt.aperture("C", b.VIA_PAD + 2 * PLANE_CLEAR), x, y)
    for net, l, w, pts in TRACKS:
        if l == 1 and net != "GND": bt.line(bt.aperture("C", w + 2 * PLANE_CLEAR), pts)
    if os.path.exists("islands.json"):            # ground pieces not tied to ground: removed
        for x0, y0, x1, y1 in json.load(open("islands.json")):
            bt.region([(x0, y0), (x1, y0), (x1, y1), (x0, y1)])
    bt.polarity(False)
    for nm, (x, y), net, _ in b.THS: bt.flash(bt.aperture("C", b.TH_PAD), x, y)
    for (x, y), net in VIAS: bt.flash(bt.aperture("C", b.VIA_PAD), x, y)
    for net, l, w, pts in TRACKS:
        if l == 1: bt.line(bt.aperture("C", w), pts)
    bt.save(f"{OUT}/{NAME}.GBL")
    # ---------------- solder masks (SMD pads + holes open, vias tented)
    for side, ext in (("Top", "GTS"), ("Bot", "GBS")):
        mk = G(f"Soldermask,{side}")
        if side == "Top":
            for ref, p, x, y, wx, wy, net in pads: mk.flash(mk.aperture("R", wx + 0.1, wy + 0.1), x, y)
        for nm, (x, y), net, _ in b.THS: mk.flash(mk.aperture("C", b.TH_PAD + 0.1), x, y)
        mk.save(f"{OUT}/{NAME}.{ext}")
    # ---------------- silkscreen: wire labels both sides, title and part outlines on top
    for side, ext, mirror in (("Top", "GTO", False), ("Bot", "GBO", True)):
        sk = G(f"Legend,{side}")
        a = sk.aperture("C", 0.13)
        for s in silk_strokes(mirror): sk.line(a, s)
        if side == "Bot":
            for s in text_strokes("WAND DRV V4", 23.0, 8.6, 0.7, mirror=True): sk.line(a, s)
            for s in text_strokes("XIAO SIDE", 24.0, 7.2, 0.55, mirror=True): sk.line(a, s)
        sk.save(f"{OUT}/{NAME}.{ext}")
    # ---------------- outline
    o = G("Profile,NP")
    o.line(o.aperture("C", 0.1), [(0, 0), (b.W, 0), (b.W, b.H), (0, b.H), (0, 0)])
    o.save(f"{OUT}/{NAME}.GKO")
    # ---------------- drill (all plated)
    dr = ["M48", "; Wand driver v4 - plated holes", "FMAT,2", "METRIC,TZ", f"T1C{b.TH_D:.3f}", f"T2C{b.VIA_D:.3f}", "%", "G90", "G05", "T1"]
    dr += [f"X{x:.3f}Y{y:.3f}" for nm, (x, y), n, _ in b.THS]
    dr += ["T2"] + [f"X{x:.3f}Y{y:.3f}" for (x, y), n in VIAS] + ["M30"]
    open(f"{OUT}/{NAME}.DRL", "w").write("\n".join(dr) + "\n")
    with zipfile.ZipFile(f"{OUT}/{NAME}_gerbers.zip", "w", zipfile.ZIP_DEFLATED) as z:
        for ext in ("GTL", "GBL", "GTS", "GBS", "GTO", "GBO", "GKO", "DRL"):
            z.write(f"{OUT}/{NAME}.{ext}", f"{NAME}.{ext}")

if __name__ == "__main__":
    build(); print(sorted(os.listdir(OUT)))
