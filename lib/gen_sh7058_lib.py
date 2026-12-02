#!/usr/bin/env python3
"""Generate the SH7058 (HD64F7058BP80, BP-272) KiCad symbol and footprint.

Source of truth: sh7058_bp272_balls.json, parsed by parse_balls.py from the Renesas
SH7058 Hardware Manual REJ09B0046-0300H Rev.3.00 (Table 1.3, Vss list from Table 1.2),
cross-checked against Figure 1.3. Package (Fig. D.2): 21.0x21.0 mm, 20x20 grid at
1.00 mm, 272 x 0.63 mm balls. Corners A1/A20/Y1/Y20 are populated but unassigned -> NC.
The footprint is derived from the official BGA-400_21.0x21.0mm_Layout20x20_P1.0mm.
"""
import json
import os
import re
import uuid
from pathlib import Path

HERE = Path(__file__).resolve().parent
BALLS = json.load(open(HERE / "sh7058_bp272_balls.json"))
ROWS = "ABCDEFGHJKLMNPRTUVWY"
NC_BALLS = ["A1", "A20", "Y1", "Y20"]
TEMPLATE = Path(os.environ.get("KICAD_FOOTPRINTS", "/usr/share/kicad/footprints")) / ("Package_BGA.pretty/"
                "BGA-400_21.0x21.0mm_Layout20x20_P1.0mm.kicad_mod")
FP_NAME = "Renesas_BP-272_21.0x21.0mm_Layout20x20_P1.0mm"
LIB = "SH7058"
G = 2.54  # pin pitch on the symbol (100 mil)
PL = 5.08  # pin length: room for 3-char ball numbers

for b in NC_BALLS:
    assert b not in BALLS
    BALLS[b] = "NC"
assert len(BALLS) == 272


# ------------------------------------------------------------------ pin typing
def etype(name: str) -> str:
    if name == "NC":
        return "no_connect"
    if re.fullmatch(r"(P|A|PLL)?V(cc|ss)\d?|AVref", name):
        return "power_in"
    if name in ("VCL", "PLLCAP"):
        return "passive"          # internal-regulator / PLL filter caps, never driven
    if name in ("EXTAL", "XTAL"):
        return "passive"          # crystal pins
    if name in ("CK", "WDTOVF", "TDO"):
        return "output"
    if name in ("RES", "HSTBY", "NMI", "MD0", "MD1", "MD2", "FWE",
                "TCK", "TMS", "TDI", "TRST", "AUDRST", "AUDMD"):
        return "input"
    if name.startswith("AN"):
        return "input"
    return "bidirectional"        # port pins and AUDCK/AUDSYNC/AUDATAn


def natkey(name: str):
    return [int(t) if t.isdigit() else t for t in re.split(r"(\d+)", name)]


def balls_where(pred):
    return sorted(((b, n) for b, n in BALLS.items() if pred(n)), key=lambda x: (natkey(x[1]), natkey(x[0])))


port = lambda letters: (lambda n: re.match(rf"P[{letters}]\d", n) is not None)

# Each unit: (name, left pins, right pins). Pins are (ball, name).
power_pos = lambda n: re.fullmatch(r"(P?Vcc\d?|AVcc|AVref|PLLVcc)", n) is not None
UNITS = [
    ("Power",
     balls_where(lambda n: n in ("Vcc",)) + balls_where(lambda n: n == "PVcc1")
     + balls_where(lambda n: n == "PVcc2") + balls_where(lambda n: n in ("AVcc", "AVref", "PLLVcc"))
     + balls_where(lambda n: n in ("VCL", "PLLCAP")),
     balls_where(lambda n: n == "Vss") + balls_where(lambda n: n in ("AVss", "PLLVss"))
     + balls_where(lambda n: n == "NC")),
    ("System",
     [(b, n) for n in ("EXTAL", "XTAL", "CK", "RES", "HSTBY", "NMI", "MD0", "MD1", "MD2", "FWE", "WDTOVF")
      for b, nn in BALLS.items() if nn == n],
     [(b, n) for n in ("TCK", "TMS", "TDI", "TDO", "TRST", "AUDCK", "AUDMD", "AUDRST", "AUDSYNC",
                       "AUDATA0", "AUDATA1", "AUDATA2", "AUDATA3")
      for b, nn in BALLS.items() if nn == n]),
    ("Ports_A_B", balls_where(port("A")), balls_where(port("B"))),
    ("Ports_C_D_G", balls_where(port("CG")), balls_where(port("D"))),
    ("Bus_E_F", balls_where(port("E")), balls_where(port("F"))),
    ("Bus_H_Ports_L", balls_where(port("H")), balls_where(port("L"))),
    ("Ports_J_K", balls_where(port("J")), balls_where(port("K"))),
    ("Analog",
     balls_where(lambda n: re.fullmatch(r"AN([0-9]|1[0-5])", n) is not None),
     balls_where(lambda n: re.fullmatch(r"AN(1[6-9]|2[0-9]|3[01])", n) is not None)),
]
placed = [b for _, l, r in UNITS for b, _ in l + r]
assert len(placed) == len(set(placed)) == 272, (len(placed), len(set(placed)))


# ------------------------------------------------------------------ symbol
def q(s):
    return '"' + s.replace("\\", "\\\\").replace('"', '\\"') + '"'


def font(size=1.27, hide=False, justify=None):
    j = f" (justify {justify})" if justify else ""
    h = " (hide yes)" if hide else ""
    return f"(effects (font (size {size} {size})){j}{h})"


def r(x):
    return round(x, 4)


def unit_block(idx, uname, left, right):
    n = max(len(left), len(right))
    ln = [len(nm) for _, nm in left] + [0] * (n - len(left))
    rn = [len(nm) for _, nm in right] + [0] * (n - len(right))
    widest_row = max(a + b for a, b in zip(ln, rn))       # names facing each other on one row
    CHAR = 1.15                                            # mm per char at 1.27 mm text
    half_w = max(7.62, -(-(widest_row * CHAR + 5.08) / 2 // G) * G)
    top = -(-(n * G) / 2 // G) * G                         # half height, rounded up to grid
    bottom = top - (n + 1) * G                             # one grid below the last pin
    body = f'\t\t(symbol {q(f"{LIB}_{idx}_1")}\n'
    body += (f"\t\t\t(rectangle (start {r(-half_w)} {r(top)}) (end {r(half_w)} {r(bottom)})"
             f" (stroke (width 0.254) (type default)) (fill (type background)))\n")
    body += f"\t\t\t(text {q(uname)} (at 0 {r(top + 1.27)} 0) {font(1.27)})\n"

    def pin(ball, name, x, y, ang):
        hidden = ""
        return (f"\t\t\t(pin {etype(name)} line (at {r(x)} {r(y)} {ang}) (length {PL}){hidden}"
                f" (name {q(name)} {font()}) (number {q(ball)} {font()}))\n")

    for i, (b, nm) in enumerate(left):
        body += pin(b, nm, -half_w - PL, top - G - i * G, 0)
    for i, (b, nm) in enumerate(right):
        body += pin(b, nm, half_w + PL, top - G - i * G, 180)
    body += "\t\t)\n"
    return body, top, bottom


def prop(name, value, x, y, hide=False):
    return f"\t\t(property {q(name)} {q(value)} (at {x} {y} 0) {font(1.27, hide)})\n"


units_txt, tops = "", []
for i, (uname, left, right) in enumerate(UNITS, start=1):
    t, top, bottom = unit_block(i, uname, left, right)
    units_txt += t
    tops.append((top, bottom))

sym = "(kicad_symbol_lib\n\t(version 20251024)\n\t(generator \"sh7058_gen\")\n\t(generator_version \"10.99\")\n"
sym += f"\t(symbol {q(LIB)}\n\t\t(exclude_from_sim no)\n\t\t(in_bom yes)\n\t\t(on_board yes)\n"
sym += prop("Reference", "U", 0, r(tops[0][0] + 3.81))
sym += prop("Value", "HD64F7058BP80", 0, r(tops[0][1] - 2.54))
sym += prop("Footprint", f"{LIB}:{FP_NAME}", 0, r(tops[0][1] - 5.08), hide=True)
sym += prop("Datasheet", "https://www.renesas.com/en/document/mah/sh7058-group-hardware-manual", 0, 0, hide=True)
sym += prop("Description",
            "Renesas SH7058 SuperH SH-2E 32-bit MCU, 1 MB flash, 48 KB RAM, 80 MHz, BP-272 BGA "
            "(HD64F7058BP80). Pin map from HW manual REJ09B0046-0300H Rev.3.00 Table 1.3.", 0, 0, hide=True)
sym += prop("ki_keywords", "SH7058 SH-2E SuperH Renesas Hitachi MCU ECU automotive", 0, 0, hide=True)
sym += prop("ki_fp_filters", "Renesas*BP?272*", 0, 0, hide=True)
sym += units_txt
sym += "\t\t(embedded_fonts no)\n\t)\n)\n"
(HERE / f"{LIB}.kicad_sym").write_text(sym)

# ------------------------------------------------------------------ footprint
src = TEMPLATE.read_text()
# drop every pad that the BP-272 does not populate, and the 400-ball 3D model
pad_re = re.compile(r'\t\(pad "([A-Z]+\d+)" smd circle\n.*?\n\t\)\n', re.S)
removed = []


def keep(m):
    if m.group(1) in BALLS:
        return m.group(0)
    removed.append(m.group(1))
    return ""


fp = pad_re.sub(keep, src)
fp = re.sub(r'\t\(model .*?\n\t\)\n', "", fp, flags=re.S)
fp = fp.replace("BGA-400_21.0x21.0mm_Layout20x20_P1.0mm", FP_NAME)
fp = re.sub(r'\(descr "[^"]*"\)',
            '(descr "Renesas BP-272 (SH7058 HD64F7058BP80), 21.0x21.0mm, 20x20 grid P1.0mm, 272 balls d0.63mm, '
            'perimeter 4 rows + centre 4x4 Vss; derived from BGA-400_21.0x21.0mm_Layout20x20_P1.0mm; '
            'pkg per SH7058 HW manual REJ09B0046-0300H Fig. D.2")', fp)
fp = re.sub(r'\(tags "[^"]*"\)', '(tags "BGA-272 BP-272 SH7058 Renesas")', fp)
fp = re.sub(r'\(generator "[^"]*"\)', '(generator "sh7058_gen")', fp)
fp = re.sub(r'\(uuid "[0-9a-f-]+"\)', lambda _: f'(uuid "{uuid.uuid4()}")', fp)
npads = len(re.findall(r'\(pad "', fp))
assert npads == 272, npads
assert len(removed) == 128
pretty = HERE / f"{LIB}.pretty"
pretty.mkdir(exist_ok=True)
(pretty / f"{FP_NAME}.kicad_mod").write_text(fp)

print(f"symbol: {len(UNITS)} units, {len(placed)} pins; footprint: {npads} pads")
for (u, l, rr) in UNITS:
    print(f"  {u:14s} {len(l):3d} + {len(rr):3d}")
