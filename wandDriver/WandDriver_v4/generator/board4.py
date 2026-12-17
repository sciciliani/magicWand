"""Wand driver board v4 — everything the XIAO MG24 drives, on one 42 x 17.8 mm board under the XIAO.

Coordinates: mm, x along the wand from the end face (x = 0, where the IR receiver and button look out) into the
handle; y across the board. "Top" = the component side, which faces AWAY from the XIAO (towards the wand axis).
All SMD parts on top; bottom = ground plane (+ a few short jumps). Plated 1.0 mm holes for every wire.

Blocks: power (reverse-battery FET, MAX16150A push on/off, load switch, LM66100 charge path), IR LED (v3's
constant-current sink), IR receiver filter, vibration motor, PAM8302A speaker amp, WS2812 strip switch.
"""
W, H = 42.0, 17.8
TH_D, TH_PAD = 1.0, 1.8
VIA_D, VIA_PAD = 0.3, 0.6
CLEAR = 0.2          # copper-copper clearance (PCBWay/JLC standard 0.15; we keep 0.2)

# ---------------------------------------------------------------- footprints (rot 0), pads: pin -> (dx, dy, wx, wy)
def _chip(p, w, h): return {1: (-p, 0, w, h), 2: (p, 0, w, h)}
FP = {
    "0603": _chip(0.825, 0.8, 0.95),
    "0805": _chip(0.95, 1.0, 1.45),
    "1206": _chip(1.4625, 1.125, 1.75),
    "SOD-123": _chip(1.65, 0.9, 1.2),                      # pin 1 = cathode
    "SOD-323": _chip(1.15, 0.65, 0.6),                     # pin 1 = cathode
    "JUMPER": _chip(0.6, 0.8, 1.0),                         # solder bridge, not assembled
    # SOT-23 (v3, as assembled): pin 3 top, 1 bottom-left, 2 bottom-right
    "SOT-23": {1: (-0.95, -1.1375, 0.6, 1.325), 2: (0.95, -1.1375, 0.6, 1.325), 3: (0, 1.1375, 0.6, 1.325)},
    # SOT-23-6: 1-2-3 bottom left->right, 4-5-6 top right->left
    "SOT-23-6": {1: (-0.95, -1.15, 0.6, 1.1), 2: (0, -1.15, 0.6, 1.1), 3: (0.95, -1.15, 0.6, 1.1),
                 4: (0.95, 1.15, 0.6, 1.1), 5: (0, 1.15, 0.6, 1.1), 6: (-0.95, 1.15, 0.6, 1.1)},
    "SC-70-6": {1: (-0.65, -0.95, 0.38, 0.8), 2: (0, -0.95, 0.38, 0.8), 3: (0.65, -0.95, 0.38, 0.8),
                4: (0.65, 0.95, 0.38, 0.8), 5: (0, 0.95, 0.38, 0.8), 6: (-0.65, 0.95, 0.38, 0.8)},
    "MSOP-8": {1: (-0.975, -2.15, 0.4, 1.3), 2: (-0.325, -2.15, 0.4, 1.3), 3: (0.325, -2.15, 0.4, 1.3), 4: (0.975, -2.15, 0.4, 1.3),
               5: (0.975, 2.15, 0.4, 1.3), 6: (0.325, 2.15, 0.4, 1.3), 7: (-0.325, 2.15, 0.4, 1.3), 8: (-0.975, 2.15, 0.4, 1.3)},
}
BODY = {"0603": (1.6, 0.8), "0805": (2.0, 1.25), "1206": (3.2, 1.6), "SOD-123": (2.7, 1.6), "SOD-323": (1.7, 1.25), "JUMPER": (2.0, 1.2),
        "SOT-23": (2.9, 1.3), "SOT-23-6": (2.9, 1.6), "SC-70-6": (2.0, 1.25), "MSOP-8": (3.0, 3.0)}

def rot_pt(x, y, r):
    for _ in range((r // 90) % 4): x, y = -y, x
    return x, y

# ---------------------------------------------------------------- parts
# ref, package, (x, y), rot, {pin: net}, value, mfr part, lcsc, assembled?
PARTS = [
    # --- power (right-hand end, next to the battery pads)
    ("Q1", "SOT-23", (37.4, 4.6), 270, {1: "GND", 2: "VBAT", 3: "BATP"}, "AO3401A", "AO3401A", "C15127", True),   # reverse-battery
    ("C1", "0805", (34.6, 1.6), 0, {1: "VBAT", 2: "GND"}, "10uF", "CL21A106KAYNNNE", "C15850", True),
    ("U1", "SOT-23-6", (31.0, 3.4), 0, {1: "BTN", 2: "GND", 3: "VBAT", 4: "ON", 5: "D9", 6: "CLR"}, "MAX16150AUT+T", "MAX16150AUT+T", "C3688042", True),
    ("C2", "0603", (33.4, 4.0), 90, {1: "VBAT", 2: "GND"}, "100nF", "CL10B104KB8NNNC", "C14663", True),
    ("R1", "0603", (31.0, 6.4), 180, {1: "ON", 2: "CLR"}, "100k", "0603WAF1003T5E", "C25803", True),
    ("C3", "0603", (28.6, 4.6), 90, {1: "CLR", 2: "GND"}, "100nF", "CL10B104KB8NNNC", "C14663", True),
    ("R2", "0603", (28.6, 7.8), 270, {1: "D5", 2: "CLR"}, "1k", "0603WAF1001T5E", "C21190", True),
    ("Q3", "SOT-23", (31.8, 9.2), 0, {1: "ON", 2: "GND", 3: "SWD"}, "2N7002", "2N7002", "C8545", True),
    ("R4", "0603", (31.8, 12.4), 270, {1: "GSW", 2: "SWD"}, "47k", "0603WAF4702T5E", "C25819", True),
    ("Q2", "SOT-23", (35.0, 10.4), 0, {1: "GSW", 2: "VBAT", 3: "VSYS"}, "AO3401A", "AO3401A", "C15127", True),     # load switch
    ("R3", "0603", (33.4, 13.0), 90, {1: "GSW", 2: "VBAT"}, "1M", "0603WAF1004T5E", "C22935", True),
    ("C4", "0603", (30.2, 12.4), 90, {1: "GSW", 2: "VBAT"}, "22nF", "CL10B223KB8NNNC", "C21122", True),           # soft start
    ("U2", "SC-70-6", (34.2, 15.9), 0, {1: "VSYS", 2: "GND", 3: "GND", 4: "NC1", 5: "ST", 6: "VBAT"}, "LM66100DCKR", "LM66100DCKR", "C2869734", True),
    ("JP1", "JUMPER", (37.0, 15.9), 0, {1: "VSYS", 2: "VBAT"}, "bridge = no charge path", "", "", False),
    ("C6", "0805", (38.4, 12.4), 90, {1: "GND", 2: "VSYS"}, "47uF 6.3V", "CL21A476MQYNNNE", "C16780", True),
    # --- vibration motor (next to its pads)
    ("Q6", "SOT-23", (38.0, 8.4), 0, {1: "MG", 2: "GND", 3: "MOTK"}, "AO3400A", "AO3400A", "C20917", True),
    ("R11", "0603", (35.6, 7.0), 0, {1: "MG", 2: "GND"}, "100k", "0603WAF1003T5E", "C25803", True),
    ("R10", "0603", (26.4, 7.8), 90, {1: "D2", 2: "MG"}, "100R", "0603WAF1000T5E", "C22775", True),
    ("D1", "SOD-323", (37.6, 1.8), 0, {1: "VSYS", 2: "MOTK"}, "1N4148WS", "1N4148WS", "C2128", True),
    ("C8", "0603", (35.4, 5.2), 90, {1: "VSYS", 2: "MOTK"}, "100nF", "CL10B104KB8NNNC", "C14663", True),
    # --- IR LED (v3 constant-current sink)
    ("Q4", "SOT-23", (25.0, 12.4), 0, {1: "IRG", 2: "IRS", 3: "LEDK"}, "AO3400A", "AO3400A", "C20917", True),
    ("Q5", "SOT-23", (21.0, 12.4), 0, {1: "IRB", 2: "GND", 3: "IRG"}, "MMBT3904", "MMBT3904LT1G", "C20526", True),
    ("R5", "0603", (18.6, 12.8), 90, {1: "IRG", 2: "D6"}, "220R", "0603WAF2200T5E", "C22962", True),
    ("R6", "0603", (22.4, 14.6), 0, {1: "IRG", 2: "GND"}, "100k", "0603WAF1003T5E", "C25803", True),
    ("R7", "0603", (23.6, 9.6), 0, {1: "IRB", 2: "IRS"}, "1k", "0603WAF1001T5E", "C21190", True),
    ("R8", "1206", (27.6, 11.6), 90, {1: "IRS", 2: "GND"}, "2.2R 1% 1/4W", "RC1206FR-072R2L", "C844225", True),
    # --- IR receiver supply filter (left end, by the receiver)
    ("R9", "0603", (4.0, 8.2), 90, {1: "D7", 2: "VRX"}, "100R", "0603WAF1000T5E", "C22775", True),
    ("C7", "0603", (4.0, 11.2), 90, {1: "VRX", 2: "GND"}, "4.7uF", "CL10A475KO8NNNC", "C19666", True),
    # --- speaker amp
    ("U3", "MSOP-8", (11.0, 9.0), 0, {1: "SD", 2: "NC2", 3: "AINP", 4: "AINN", 5: "SPKP", 6: "VSYS", 7: "GND", 8: "SPKN"}, "PAM8302AASCR", "PAM8302AASCR", "C113367", True),
    ("C9", "0603", (11.0, 13.2), 180, {1: "VSYS", 2: "GND"}, "1uF", "CL10A105KB8NNNC", "C15849", True),
    ("C10", "0805", (14.4, 13.2), 0, {1: "VSYS", 2: "GND"}, "10uF", "CL21A106KAYNNNE", "C15850", True),
    ("R12", "0603", (8.4, 4.4), 90, {1: "AIN1", 2: "AINP"}, "150k", "0603WAF1503T5E", "C22807", True),
    ("C11", "0603", (10.0, 4.4), 90, {1: "D0", 2: "AIN1"}, "100nF", "CL10B104KB8NNNC", "C14663", True),
    ("C12", "0603", (12.0, 4.4), 270, {1: "AINN", 2: "AIN2"}, "100nF", "CL10B104KB8NNNC", "C14663", True),
    ("R13", "0603", (13.6, 4.4), 90, {1: "AIN2", 2: "GND"}, "150k", "0603WAF1503T5E", "C22807", True),
    ("R14", "0603", (7.6, 7.4), 0, {1: "D4", 2: "SD"}, "1k", "0603WAF1001T5E", "C21190", True),
    ("R15", "0603", (7.6, 9.4), 180, {1: "SD", 2: "GND"}, "100k", "0603WAF1003T5E", "C25803", True),
    # --- LED strip
    ("Q7", "SOT-23", (18.4, 4.4), 0, {1: "GLS", 2: "VSYS", 3: "STRV"}, "AO3401A", "AO3401A", "C15127", True),
    ("R16", "0603", (16.0, 4.4), 90, {1: "GLS", 2: "VSYS"}, "100k", "0603WAF1003T5E", "C25803", True),
    ("C13", "0603", (20.8, 4.4), 90, {1: "GLS", 2: "VSYS"}, "22nF", "CL10B223KB8NNNC", "C21122", True),
    ("R17", "0603", (16.6, 7.6), 0, {1: "GLS", 2: "LSD"}, "47k", "0603WAF4702T5E", "C25819", True),
    ("Q8", "SOT-23", (19.8, 8.2), 0, {1: "LSE", 2: "GND", 3: "LSD"}, "2N7002", "2N7002", "C8545", True),
    ("R18", "0603", (22.6, 6.8), 90, {1: "D10", 2: "LSE"}, "1k", "0603WAF1001T5E", "C21190", True),
    ("R19", "0603", (16.6, 9.8), 0, {1: "LSE", 2: "GND"}, "100k", "0603WAF1003T5E", "C25803", True),
    ("C14", "1206", (24.8, 4.6), 90, {1: "GND", 2: "STRV"}, "47uF", "CL31A476MQHNNNE", "C96123", True),
    ("C15", "0603", (22.8, 3.6), 90, {1: "GND", 2: "STRV"}, "100nF", "CL10B104KB8NNNC", "C14663", True),
    ("R20", "0603", (26.6, 4.6), 90, {1: "D8", 2: "DINR"}, "330R", "0603WAF3300T5E", "C23138", True),
]

# ---------------------------------------------------------------- plated holes: name, (x, y), net, silk label
_t = lambda k: 7.0 + 2.54 * k
THS = [
    # IR receiver (legs bent 90deg, dome out through the end face) and the push button
    ("RX_OUT", (1.4, 14.5), "D3", "OUT"), ("RX_GND", (1.4, 11.96), "GND", "G"), ("RX_VS", (1.4, 9.42), "VRX", "VS"),
    ("BTN", (1.4, 6.65), "BTN", "SW"), ("BTN_G", (1.4, 2.15), "GND", "SW"),
    # wires to the XIAO (any pad order works: wires are flexible; each pad sits next to the circuit it feeds)
    ("SPK-", (_t(0), 16.3), "SPKN", "S-"), ("D3", (_t(1), 16.3), "D3", "D3"), ("SPK+", (_t(2), 16.3), "SPKP", "S+"),
    ("GND3", (_t(3), 16.3), "GND", "GND"), ("BAT", (_t(4), 16.3), "VSYS", "BAT"), ("D6", (_t(5), 16.3), "D6", "D6"),
    ("GND2", (_t(6), 16.3), "GND", "GND"), ("GND", (_t(7), 16.3), "GND", "GND"), ("D2", (_t(8), 16.3), "D2", "D2"),
    ("D7", (_t(0), 1.5), "D7", "D7"), ("GND4", (_t(1), 1.5), "GND", "GND"), ("D4", (_t(2), 1.5), "D4", "D4"),
    ("D0", (_t(3), 1.5), "D0", "D0"), ("D10", (_t(4), 1.5), "D10", "D10"), ("S_V", (_t(5), 1.5), "STRV", "LV"),
    ("S_DIN", (_t(6), 1.5), "DINR", "DI"), ("D8", (_t(7), 1.5), "D8", "D8"), ("D5", (_t(8), 1.5), "D5", "D5"),
    ("D9", (_t(9), 1.5), "D9", "D9"),
    # wires out: battery, motor, IR LED at the far end (speaker and LED strip pads are in the rows above)
    ("BAT-", (40.6, 1.6), "GND", "B-"), ("BAT+", (40.6, 4.5), "BATP", "B+"), ("MOT-", (40.6, 7.4), "MOTK", "M-"),
    ("MOT+", (40.6, 10.3), "VSYS", "M+"), ("LED-", (40.6, 13.2), "LEDK", "L-"), ("LED+", (40.6, 16.1), "VSYS", "L+"),
]

# positions from place.py (edited with the overlap check)
from place import POS
PARTS = [(r, pk, POS[r][:2], POS[r][2], n, v, m, l, a) for r, pk, _c, _rot, n, v, m, l, a in PARTS]

# ---------------------------------------------------------------- derived
def pads():
    """All SMD pads: (ref, pin, x, y, wx, wy, net)."""
    out = []
    for ref, pkg, (cx, cy), rot, nets, *_ in PARTS:
        for p, (dx, dy, wx, wy) in FP[pkg].items():
            dx, dy = rot_pt(dx, dy, rot)
            if rot % 180: wx, wy = wy, wx
            out.append((ref, p, round(cx + dx, 4), round(cy + dy, 4), wx, wy, nets[p]))
    return out

NETS = sorted({n for *_, n in pads()} | {n for _, _, n, _ in THS})
TRACE_W = {"VSYS": 0.4, "VBAT": 0.5, "BATP": 0.8, "LEDK": 0.6, "MOTK": 0.5, "STRV": 0.5, "SPKP": 0.5, "SPKN": 0.5,
           "IRS": 0.6, "GND": 0.5}
def width(net): return TRACE_W.get(net, 0.3)
