"""PCBWay BOM (xlsx) + Centroid (csv) in the v3 format, plus JLC BOM/CPL. Pin-1 from the real pad positions."""
import csv, collections, board4 as b
from openpyxl import Workbook
from openpyxl.styles import Font, PatternFill, Alignment
NAME = "WandDriver_v4"; OUT = "out"
MFR = {"AO3401A": "Alpha & Omega Semiconductor", "AO3400A": "Alpha & Omega Semiconductor", "2N7002": "Jiangsu Changjing (or any 2N7002)",
       "MMBT3904LT1G": "onsemi", "MAX16150AUT+T": "Analog Devices / Maxim", "LM66100DCKR": "Texas Instruments", "PAM8302AASCR": "Diodes Inc.",
       "1N4148WS": "Changjiang (or any 1N4148WS)", "RC1206FR-072R2L": "YAGEO"}
DESC = {
 "AO3401A": "P-channel MOSFET -30V -4A, logic level", "AO3400A": "N-channel MOSFET 30V 5.7A, logic level", "2N7002": "N-channel MOSFET 60V 300mA",
 "MMBT3904LT1G": "NPN transistor 40V 200mA", "MAX16150AUT+T": "Push-button on/off controller, version A (8 s long press = off)",
 "LM66100DCKR": "Ideal diode 5.5V 1.5A (charge path XIAO BAT -> battery)", "PAM8302AASCR": "2.5W mono class-D audio amplifier",
 "1N4148WS": "Switching diode 100V 150mA (motor flyback)"}
NOTE_POL = "Polarized: pin 1 per assembly drawing / centroid"
VERIFY = {"C844225", "C2869734", "C3688042"}
def kind(v, pkg):
    if pkg in ("0603", "0805", "1206") and v.endswith(("F", "nF", "uF")) or "uF" in v or "nF" in v: return "cap"
    if pkg in ("0603", "1206"): return "res"
    return "ic"
def describe(val, pkg, mpn):
    if mpn in DESC: return DESC[mpn]
    if "uF" in val or "nF" in val: return f"Capacitor MLCC {val.split()[0]} X5R/X7R >=6.3V"
    return f"Resistor {val.split()[0].replace('R', ' Ohm') if val.endswith('R') else val.split()[0]} 1% thick film" + (" 1/4W (sets IR LED current)" if pkg == "1206" else " 1/10W")
pads = b.pads()
def pin1(ref):
    for r, p, x, y, wx, wy, n in pads:
        if r == ref and str(p) == "1": return x, y
groups = collections.OrderedDict()
for ref, pkg, (x, y), rot, nets, val, mpn, lcsc, asm in b.PARTS:
    if not asm: continue
    groups.setdefault((mpn, val, pkg), []).append(ref)
def natkey(r): return (r[0][0], int("".join(c for c in r[0] if c.isdigit())))
rows = sorted(groups.items(), key=lambda kv: ({"U": 0, "Q": 1, "D": 2, "C": 3, "R": 4}[kv[1][0][0]], natkey(kv[1])))
# ---------- PCBWay BOM
wb = Workbook(); ws = wb.active; ws.title = "BOM"
hdr = ["Item #", "Designator", "Qty", "Manufacturer", "Mfg Part #", "Description / Value", "Package / Footprint", "Type", "LCSC # (reference)", "Notes"]
ws.append(hdr)
for c in ws[1]: c.font = Font(b=True); c.fill = PatternFill("solid", fgColor="DDEBF7")
for i, ((mpn, val, pkg), refs) in enumerate(rows, 1):
    refs = sorted(refs, key=lambda r: int("".join(ch for ch in r if ch.isdigit())))
    lcsc = next(p[7] for p in b.PARTS if p[0] == refs[0])
    passive = refs[0][0] in "RC"
    mfr = MFR.get(mpn, "Samsung Electro-Mechanics" if refs[0][0] == "C" else "UNI-ROYAL (Uniroyal)")
    note = "Equivalent part OK (same value, package, >= rating)" if passive else NOTE_POL
    if lcsc in VERIFY: note += "; confirm stock/part number at order"
    if mpn == "MAX16150AUT+T": note = "MUST be version A (AUT, 50 ms / 8 s). " + NOTE_POL + "; confirm stock at order"
    if mpn == "LM66100DCKR": note = "Pin 5 (ST) intentionally unconnected. " + NOTE_POL + "; confirm stock at order"
    ws.append([i, ", ".join(refs), len(refs), mfr, mpn, describe(val, pkg, mpn), pkg, "SMD", lcsc, note])
ws.append([])
ws.append([None, "Do NOT populate: JP1 is a solder jumper, leave OPEN (bridging it ties the XIAO straight to the battery and defeats the on/off button; emergency bypass only if charging through U2 fails)."])
ws.append([None, "Do NOT populate: all 30 through-holes are wire pads (no parts): OUT, G, VS, SW x2, S-, S+, D0, D2-D10, BAT, GND x5, LV, DI, B+, B-, M+, M-, L+, L-."])
for col, w in zip("ABCDEFGHIJ", [7, 26, 5, 28, 20, 52, 13, 6, 12, 60]): ws.column_dimensions[col].width = w
for r in ws.iter_rows(min_row=2):
    for c in r: c.alignment = Alignment(wrap_text=True, vertical="top")
wb.save(f"{OUT}/{NAME}_PCBWay_BOM.xlsx")
# ---------- PCBWay centroid (v3 columns) + JLC CPL
with open(f"{OUT}/{NAME}_PCBWay_Centroid.csv", "w", newline="") as f, open(f"{OUT}/{NAME}_JLC_CPL.csv", "w", newline="") as g:
    w = csv.writer(f); w.writerow(["Designator", "Footprint", "Mid X(mm)", "Mid Y(mm)", "Layer", "Rotation", "Pin1 X(mm)", "Pin1 Y(mm)", "Comment"])
    j = csv.writer(g); j.writerow(["Designator", "Mid X", "Mid Y", "Layer", "Rotation"])
    for ref, pkg, (x, y), rot, nets, val, mpn, lcsc, asm in b.PARTS:
        if not asm: continue
        px, py = pin1(ref)
        w.writerow([ref, pkg, f"{x:.3f}", f"{y:.3f}", "Top", rot % 360, f"{px:.3f}", f"{py:.3f}", mpn])
        j.writerow([ref, f"{x:.3f}mm", f"{y:.3f}mm", "Top", rot % 360])
with open(f"{OUT}/{NAME}_JLC_BOM.csv", "w", newline="") as g:
    j = csv.writer(g); j.writerow(["Comment", "Designator", "Footprint", "LCSC Part #"])
    for (mpn, val, pkg), refs in rows:
        lcsc = next(p[7] for p in b.PARTS if p[0] == refs[0])
        j.writerow([val if refs[0][0] in "RC" else mpn, ",".join(refs), pkg, lcsc])
n = sum(len(r) for _, r in rows); print(len(rows), "BOM lines,", n, "parts placed")
