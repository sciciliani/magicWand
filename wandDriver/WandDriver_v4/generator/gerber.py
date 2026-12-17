import os, zipfile, csv
import board as b

OUT = "out"; os.makedirs(OUT, exist_ok=True)
NAME = "WandIR_Driver_v3"
f6 = lambda v: f"{int(round(v * 1e6))}"

class G:
    def __init__(self, func):
        self.lines = ["%FSLAX46Y46*%", "%MOMM*%", f"%TF.FileFunction,{func}*%", "%LPD*%"]
        self.ap = {}; self.cur = None
    def aperture(self, kind, *dims):
        key = (kind,) + tuple(round(d, 4) for d in dims)
        if key not in self.ap:
            code = 10 + len(self.ap)
            self.ap[key] = code
            spec = "X".join(f"{d:.4f}" for d in dims)
            self.lines.insert(3 + len(self.ap) - 1, f"%ADD{code}{kind},{spec}*%")
        return self.ap[key]
    def use(self, code):
        if self.cur != code: self.lines.append(f"D{code}*"); self.cur = code
    def flash(self, code, x, y): self.use(code); self.lines.append(f"X{f6(x)}Y{f6(y)}D03*")
    def line(self, code, pts):
        self.use(code)
        self.lines.append(f"X{f6(pts[0][0])}Y{f6(pts[0][1])}D02*")
        for x, y in pts[1:]: self.lines.append(f"X{f6(x)}Y{f6(y)}D01*")
    def region(self, pts):
        self.lines += ["G36*", f"X{f6(pts[0][0])}Y{f6(pts[0][1])}D02*"]
        self.lines += [f"X{f6(x)}Y{f6(y)}D01*" for x, y in pts[1:] + [pts[0]]]
        self.lines.append("G37*")
    def polarity(self, clear): self.lines.append("%LPC*%" if clear else "%LPD*%")
    def save(self, path):
        self.lines.append("M02*")
        open(path, "w").write("\n".join(self.lines) + "\n")

# ---------- stroke font ----------
FONT = {
 "B": [[(0,0),(0,1),(.5,1),(.65,.9),(.65,.6),(.5,.5),(0,.5)], [(.5,.5),(.7,.4),(.7,.1),(.55,0),(0,0)]],
 "G": [[(.7,.85),(.55,1),(.15,1),(0,.85),(0,.15),(.15,0),(.55,0),(.7,.15),(.7,.45),(.4,.45)]],
 "N": [[(0,0),(0,1),(.7,0),(.7,1)]],
 "D": [[(0,0),(0,1),(.45,1),(.7,.75),(.7,.25),(.45,0),(0,0)]],
 "L": [[(0,1),(0,0),(.7,0)]],
 "E": [[(.7,1),(0,1),(0,0),(.7,0)], [(0,.5),(.5,.5)]],
 "W": [[(0,1),(.15,0),(.35,.6),(.55,0),(.7,1)]],
 "A": [[(0,0),(.35,1),(.7,0)], [(.15,.4),(.55,.4)]],
 "I": [[(.35,0),(.35,1)], [(.15,0),(.55,0)], [(.15,1),(.55,1)]],
 "R": [[(0,0),(0,1),(.5,1),(.7,.85),(.7,.65),(.5,.5),(0,.5)], [(.35,.5),(.7,0)]],
 "V": [[(0,1),(.35,0),(.7,1)]],
 "1": [[(.15,.8),(.4,1),(.4,0)], [(.15,0),(.65,0)]],
 "2": [[(0,.8),(.15,1),(.55,1),(.7,.85),(.7,.6),(0,0),(.7,0)]],
 "3": [[(0,.85),(.15,1),(.55,1),(.7,.85),(.7,.65),(.5,.5),(.25,.5)], [(.5,.5),(.7,.35),(.7,.15),(.55,0),(.15,0),(0,.15)]],
 "6": [[(.65,.9),(.5,1),(.2,1),(0,.8),(0,.2),(.2,0),(.5,0),(.7,.2),(.7,.4),(.5,.55),(.2,.55),(0,.4)]],
 "+": [[(.35,.2),(.35,.8)], [(.05,.5),(.65,.5)]],
 "-": [[(.1,.5),(.6,.5)]],
 " ": [],
}
def text_strokes(s, x0, y0, h, mirror=False):
    out = []; adv = 0.95 * h
    for i, ch in enumerate(s):
        for st in FONT[ch]:
            pts = [(x0 + (i * 0.95 + px) * h, y0 + py * h) for px, py in st]
            out.append(pts)
    if mirror:   # bottom silk is viewed from below: mirror about the text's own centre
        xc = x0 + (len(s) * 0.95 - 0.25) * h / 2
        out = [[(2 * xc - x, y) for x, y in st] for st in out]
    return out

def build():
    pads = b.pads()
    # ---- top copper
    t = G("Copper,L1,Top")
    for ref, p, x, y, wx, wy, net in pads: t.flash(t.aperture("R", wx, wy), x, y)
    for nm, (x, y), net in b.THS: t.flash(t.aperture("C", b.TH_PAD), x, y)
    for (x, y), net in b.VIAS: t.flash(t.aperture("C", b.VIA_PAD), x, y)
    for net, w, pts in b.TR: t.line(t.aperture("C", w), pts)
    t.save(f"{OUT}/{NAME}.GTL")
    # ---- bottom copper: GND plane with clearances around non-GND holes
    bt = G("Copper,L2,Bot")
    m = 0.4
    bt.region([(m, m), (b.W - m, m), (b.W - m, b.H - m), (m, b.H - m)])
    bt.polarity(True)
    for nm, (x, y), net in b.THS:
        if net != "GND": bt.flash(bt.aperture("C", b.TH_PAD + 0.7), x, y)
    bt.polarity(False)
    for nm, (x, y), net in b.THS: bt.flash(bt.aperture("C", b.TH_PAD), x, y)
    for (x, y), net in b.VIAS: bt.flash(bt.aperture("C", b.VIA_PAD), x, y)
    bt.save(f"{OUT}/{NAME}.GBL")
    # ---- masks (pads + TH open, vias tented)
    for side, ext in (("Top", "GTS"), ("Bot", "GBS")):
        mk = G(f"Soldermask,{side}")
        if side == "Top":
            for ref, p, x, y, wx, wy, net in pads: mk.flash(mk.aperture("R", wx + 0.1, wy + 0.1), x, y)
        for nm, (x, y), net in b.THS: mk.flash(mk.aperture("C", b.TH_PAD + 0.1), x, y)
        mk.save(f"{OUT}/{NAME}.{ext}")
    # ---- silkscreen
    st = G("Legend,Top")
    a = st.aperture("C", 0.15)
    for s in text_strokes("+", 22.95, 8.0 + b.DY, 0.7) + text_strokes("-", 22.95, 3.2 + b.DY, 0.7): st.line(a, s)
    # part outline marks around Q1/Q2 pin-1 dots are not needed for assembly; small title
    for s in text_strokes("IR V3", 19.0, 6.6 + b.DY, 0.6) + text_strokes("GND", 15.0, 8.8 + b.DY, 0.6): st.line(a, s)
    st.save(f"{OUT}/{NAME}.GTO")
    sb = G("Legend,Bot")
    a = sb.aperture("C", 0.15)
    labels = [(t, x, y + b.DY) for t, x, y in [("B+", 2.9, 8.6), ("GND", 2.9, 6.1), ("D6", 2.9, 3.6), ("LED+", 19.6, 6.85), ("LED-", 19.6, 4.3), ("GND", 15.0, 8.75)]]
    for s_, x, y in labels:
        for s in text_strokes(s_, x, y, 0.8, mirror=True): sb.line(a, s)
    for s in text_strokes("WAND IR DRV V3", 9.0, 5.3 + b.DY, 0.6, mirror=True): sb.line(a, s)
    sb.save(f"{OUT}/{NAME}.GBO")
    # ---- outline
    o = G("Profile,NP")
    o.line(o.aperture("C", 0.1), [(0, 0), (b.W, 0), (b.W, b.H), (0, b.H), (0, 0)])
    o.save(f"{OUT}/{NAME}.GKO")
    # ---- drill (plated)
    dr = ["M48", "; WandIR driver v3 - plated holes", "FMAT,2", "METRIC,TZ", f"T1C{b.TH_D:.3f}", f"T2C{b.VIA_D:.3f}", "%", "G90", "G05", "T1"]
    dr += [f"X{x:.3f}Y{y:.3f}" for nm, (x, y), n in b.THS]
    dr += ["T2"] + [f"X{x:.3f}Y{y:.3f}" for (x, y), n in b.VIAS] + ["M30"]
    open(f"{OUT}/{NAME}.DRL", "w").write("\n".join(dr) + "\n")
    # ---- JLC assembly files
    with open(f"{OUT}/{NAME}_BOM.csv", "w", newline="") as fh:
        w = csv.writer(fh); w.writerow(["Comment", "Designator", "Footprint", "LCSC Part #"])
        for ref, fp, c, rot, nets, val, pkg, lcsc in b.PARTS: w.writerow([val, ref, pkg, lcsc])
    with open(f"{OUT}/{NAME}_CPL.csv", "w", newline="") as fh:
        w = csv.writer(fh); w.writerow(["Designator", "Mid X", "Mid Y", "Layer", "Rotation"])
        for ref, fp, (x, y), rot, *_ in b.PARTS: w.writerow([ref, f"{x:.3f}mm", f"{y:.3f}mm", "Top", rot])
    with zipfile.ZipFile(f"{OUT}/{NAME}_gerbers.zip", "w", zipfile.ZIP_DEFLATED) as z:
        for ext in ("GTL", "GBL", "GTS", "GBS", "GTO", "GBO", "GKO", "DRL"):
            z.write(f"{OUT}/{NAME}.{ext}", f"{NAME}.{ext}")

if __name__ == "__main__":
    build(); print(sorted(os.listdir(OUT)))
