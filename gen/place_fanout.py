#!/usr/bin/env python3
"""Step 2 of the PCB (rev C): placement, BGA fanout (locked), plane zones, silkscreen.

Coordinates are mm relative to the CPU centre (y down).  Board edges: make_board.BL_/BT_/BR_/BB_.
rev C rules:
  * every part on F.Cu (the SH7058 is reflowed on a hot plate: the bottom must stay flat);
  * nothing but U1 inside the rework zone (+-RING mm square around the CPU centre);
  * BGA decoupling sits in a ring just outside the zone and reaches the balls through the planes;
  * In2: +3V3 everywhere west of x=X5 and under the CPU core/top band (REG3), +5V elsewhere.
"""
import json
import math
import re
import os
import sys
from pathlib import Path

sys.path.insert(0, os.environ.get("KICAD_MCP", str(Path.home() / "src/kicad-mcp")))
sys.path.insert(0, str(Path(__file__).parent))
import kicad_mcp_server as m  # noqa: E402
from kipy.board_types import BoardRectangle, BoardText, Net, Track, Via  # noqa: E402
from kipy.geometry import Angle  # noqa: E402
from kipy.proto.board import board_types_pb2 as bt  # noqa: E402
from kipy.proto.board.board_types_pb2 import BoardLayer as BL  # noqa: E402

import place_fanout_zone as pz  # noqa: E402
from make_board import BB_, BL_, BR_, BT_, PCB  # noqa: E402

v = pz.v
D = json.load(open(Path(__file__).parent / "design.json"))
ROWS = "ABCDEFGHJKLMNPRTUVWY"
NM = 1_000_000
VIA_D, VIA_DRILL, PAD_R, CLR = 0.45, 0.2, 0.25, 0.127
TRACK = 0.127
SUPPLY_NETS = {"GND", "+5V", "+3V3"}
RING = 15.5           # rework zone half-size: CPU body (+-10.5) + 5 mm
DEC = 17.3            # decoupling ring (cap centres)
X5 = -15.4            # In2: +5V region starts here (west of it is +3V3)
ISLAND = 6.3
MOD_X, MOD_Y = -51.0, -1.5        # Stamp XL centre; west edge leaves ~3.4 mm for escape vias
NOTCH = [(-8.2, -1.7, -6.0, -0.3), (-7.6, 5.4, -6.0, 6.6), (4.4, 6.0, 5.6, 7.6)]   # VCC balls J3, U4, U16
REG3 = [(-ISLAND, -ISLAND, ISLAND, ISLAND), (-16.0, -19.2, 10.8, -ISLAND), (ISLAND, -ISLAND, 10.8, -3.5)] + NOTCH
REG3_POLY = [(-16.0, -19.2), (10.8, -19.2), (10.8, -3.5), (ISLAND, -3.5), (ISLAND, ISLAND), (-ISLAND, ISLAND),
             (-ISLAND, -ISLAND), (-16.0, -ISLAND)]


def in_reg3(x, y, m_=0.0):
    return any(x1 - m_ < x < x2 + m_ and y1 - m_ < y < y2 + m_ for x1, y1, x2, y2 in REG3)


def plane_at(x, y):
    """Net of In2 at (x, y)."""
    return "+3V3" if (in_reg3(x, y) or x < X5) else "+5V"


by_ref = D["parts"]
P = {"U1": (0, 0, 0)}           # ref: (x, y, rot)


def note(r):
    return by_ref[r].get("note", "")


def grp(g):
    return [r for r, p in by_ref.items() if p["group"] == g and r not in P]


# ------------------------------------------------------------------ BGA decoupling ring
balls = json.load(open(Path(__file__).parent.parent / "lib" / "sh7058_bp272_balls.json"))


def ball_xy(b):
    r = ROWS.index(re.match(r"[A-Z]+", b).group())
    c = int(re.search(r"\d+", b).group()) - 1
    return c - 9.5, r - 9.5, r, c


def side_depth(b):
    x, y, r, c = ball_xy(b)
    d = {"N": r, "S": 19 - r, "W": c, "E": 19 - c}
    s = min(d, key=lambda k: (d[k], "NESW".index(k)))
    return s, d[s]


OUTV = {"N": (0, -1), "S": (0, 1), "W": (-1, 0), "E": (1, 0)}
ROT = {"N": 90, "S": 90, "W": 0, "E": 0}
PITCH = 1.6
# slot = (side, along); 3V3 caps go N/W (over +3V3), 5V caps go S/E (over +5V)
SLOTS = {"N": [round(-15.0 + PITCH * i, 2) for i in range(16)],      # x -15 .. +9
         "W": [round(-15.0 + PITCH * i, 2) for i in range(19)],      # y -15 .. +13.8
         "S": [round(-15.0 + PITCH * i, 2) for i in range(19)],
         "E": [round(-13.0 + PITCH * i, 2) for i in range(18)]}
used = set()


def slot_xy(side, along):
    ox, oy = OUTV[side]
    return (along if ox == 0 else ox * DEC), (along if oy == 0 else oy * DEC)


def take(sides, near):
    best = min(((s, a) for s in sides for a in SLOTS[s] if (s, a) not in used),
               key=lambda sa: math.dist(slot_xy(*sa), near))
    used.add(best)
    return best


plane_pad_nets = {}
caps = []
for r, p in by_ref.items():
    if not (p["group"] == "decouple" or (p["group"] == "analog" and r.startswith("C"))):
        continue
    n = note(r)
    mb = re.search(r"at ([A-Z]\d+)", n)
    caps.append((r, mb.group(1) if mb else None, p["pins"]["1"], n))

# VCL first, on their own side right at the ball
for r, ball, net, n in caps:
    if n.startswith("VCL"):
        s, _ = side_depth(ball)
        x, y, _, _ = ball_xy(ball)
        sa = take([s], (x, y))
        P[r] = (*slot_xy(*sa), ROT[s])
        plane_pad_nets[r] = {"GND"}
P[next(r for r in by_ref if note(r) == "VCC bulk")] = (-28.6, 16.6, 0)   # VCC bulk = LDO output cap
for r, ball, net, n in caps:
    if r in P:
        continue
    near = ball_xy(ball)[:2] if ball else (0, 0)
    if net == "+3V3":
        sides = ["N", "W"]
    elif net == "AVCC":
        sides = ["E"]
        near = (9.5, 6.5)
    else:
        sides = ["S", "E"]
    s, a = take(sides, near)
    P[r] = (*slot_xy(s, a), ROT[s])
    plane_pad_nets[r] = {"GND"} if net == "AVCC" else {net, "GND"}

# ------------------------------------------------------------------ fixed placement (all F.Cu)
P.update({
    # --- west: Solder Party RP2350 Stamp XL (rot 90: GPIO10-29 face the CPU, GPIO30-47 the west edge -> B.Cu under it)
    "U10": (MOD_X, MOD_Y, 270),
    "J5": (-24.4, BT_ + 3.65, 180), "U3": (-24.4, -17.3, 0),
    "F1": (-17.2, -24.5, 90), "U5": (-21.6, 14.0, 0),
    "U12": (-28.0, -6.0, 0), "U13": (-28.0, 1.8, 0), "U14": (-28.0, 5.6, 0),
    "U9": (-12.5, 21.2, 0), "U8": (-8.4, 21.2, 0),
    # --- north: clock, PLL, reset supervisor, mode straps
    "Y1": (4.0, -21.8, 0),
    "U2": (15.6, -21.4, 0), "Q1": (12.4, -25.6, 0),
    "SW1": (28.6, -22.6, 90), "J9": (35.6, -19.0, 0),
    # --- east: reset button, LEDs, CAN
    "SW2": (22.4, -13.0, 0),
    "U6": (27.0, -5.6, 0), "U7": (27.0, 5.4, 0), "J8": (36.0, -5.6, 0),
    "FB1": (21.0, 20.4, 0),
})
col_a = iter([(-34.6, -9.6 + 1.2 * i, 0) for i in range(12)])    # column between the module pads and U12
col_b = iter([(-22.6, -9.4 + 1.3 * i, 0) for i in range(12)])    # column between U12 and the rework zone
for r in sorted(grp("debug"), key=lambda r: (r[0], int(re.sub(r"\D", "", r)))):
    n = note(r)
    pos = {"Stamp +3V3 bulk": (-36.4, -7.4, 90), "Stamp +3V3": (-36.5, -4.9, 90),
           "U12 VCCA": (-30.6, -11.4, 0), "U12 VCCB": (-25.4, -11.4, 0),
           "U13 VCCA": (-31.4, 1.8, 90), "U13 VCCB": (-24.6, 1.8, 90),
           "U14 VCCA": (-31.4, 5.6, 90), "U14 VCCB": (-24.6, 5.6, 90),
           "MODE_SENSE filter": (-34.6, 12.0, 0), }.get(n)
    if pos is None and n == "contention limit":
        pos = next(col_b)
    elif pos is None and r.startswith("R") and "MODE_SENSE" not in n:
        pos = next(col_a)
    if pos:
        P[r] = pos
for r in grp("usb"):
    if "CC1" in by_ref[r]["pins"].values():
        P[r] = (-28.4, -17.3, 90)
    elif "CC2" in by_ref[r]["pins"].values():
        P[r] = (-20.3, -17.3, 90)
for r in grp("power"):
    nets_ = set(by_ref[r]["pins"].values())
    n = note(r)
    P[r] = ((-21.6, 19.2, 0) if "AP7361C" in n else (-12.5, 18.6, 0) if "U9 CIN" in n
            else (-4.8, 21.2, 90))                                       # LDO input / U9 input / +5V bulk
for r in grp("clock"):
    n = note(r)
    P[r] = {"CL2": (0.2, -21.8, 90), "CL1": (7.7, -21.8, 90), "Rp": (10.3, -21.4, 90),
            "CPB at A17": (12.0, -21.4, 90), "RP_CLK source termination": (-36.1, 3.5, 0)}.get(n) or \
        ((-1.6, -21.8, 90) if by_ref[r]["value"] == "XTAL" else (5.0, -25.6, 0) if by_ref[r]["value"] == "XTAL2"
         else (-4.3, -21.8, 90))
mode_r = sorted((r for r in grp("mode") if r.startswith("R")), key=lambda r: int(r[1:]))
for i, r in enumerate(mode_r):
    P[r] = (-14.6 + 1.4 * i, -25.8, 90)
for r in grp("reset"):
    if r.startswith("C"):
        P[r] = (18.4, -21.4, 90)
    elif r.startswith("R") and note(r) == "Q1 off while RP2350 not driving":
        P[r] = (12.4, -23.2, 0)
    elif r.startswith("R"):
        P[r] = (20.0, -21.4, 90)
def led_pair(d_note):
    d_ = next(r for r in by_ref if r[0] == "D" and note(r) == d_note)
    a_ = set(by_ref[d_]["pins"].values()) - {"+3V3", "+5V", "GND", "FWE", "WDTOVF"}
    return d_, next(r for r in by_ref if r[0] == "R" and r != d_ and a_ & set(by_ref[r]["pins"].values()))


leds = [(*led_pair("3V3 present"), (26.3, -14.2), (26.3, -11.4)),
        (*led_pair("lit on WDT overflow"), (28.5, -14.2), (28.5, -11.4)),
        (*led_pair("flash writable"), (30.7, -14.2), (30.7, -11.4))]
for i, n in enumerate(("MODE_SENSE weight 8 (1%)", "MODE_SENSE weight 4 (1%)", "MODE_SENSE weight 2 (1%)",
                       "MODE_SENSE weight 1 (1%)", "MODE_SENSE filter")):
    # weights in a column between the reset parts and the DIP (short FWE/MD stubs); filter cap at the RP2350
    if i < 4:
        P[next(r for r in by_ref if note(r) == n)] = (22.0, -24.6 + 1.4 * i, 0)
for i, (x, y) in enumerate(((-33.7, BT_ + 3.5), (BR_ - 2.9, -11.0), (BR_ - 3.5, BB_ - 3.5),
                            (-33.7, BB_ - 3.5))):   # west corners are the module; NE is the mode DIP + FWE shunt
    P[f"H{i + 1}"] = (x, y, 0)
for d, r, pd, pr in leds:
    P[d] = (*pd, 90)
    P[r] = (*pr, 90)
can_caps = iter([(22.6, -5.6), (22.6, 5.4)])
for r in sorted(grp("can"), key=lambda r: (r[0], int(re.sub(r"\D", "", r)))):
    p = by_ref[r]
    if r.startswith("C"):
        P[r] = (*next(can_caps), 90)
    elif r.startswith("JP") and "SEL" in p["value"]:
        P[r] = (24.0, 12.6 if "TX" in p["value"] else 15.6, 0)
    elif r.startswith("JP"):
        P[r] = (32.4, -3.6 if p["value"] == "TERM0" else 7.4, 90)
    elif p["value"] == "120":
        P[r] = (32.4, -6.6 if "CAN0H" in p["pins"].values() else 3.4, 90)

missing = [r for r in by_ref if r not in P]
assert not missing, missing

# ------------------------------------------------------------------ BGA fanout
pads = {b: ball_xy(b)[:2] for b in balls}
pads.update({b: ball_xy(b)[:2] for b in ("A1", "A20", "Y1", "Y20")})
u1 = by_ref["U1"]["pins"]
vias, fan_vias, fan_tracks = [], [], []


def ok_site(x, y, own):
    for b, (px, py) in pads.items():
        if b != own and math.hypot(px - x, py - y) < PAD_R + VIA_D / 2 + CLR - 1e-9:
            return False
    for vx, vy in vias:
        if math.hypot(vx - x, vy - y) < VIA_D + CLR - 1e-9:
            return False
    return max(abs(x), abs(y)) <= 10.2


def depth_of(x, y, s):
    return {"N": y + 9.5, "S": 9.5 - y, "W": x + 9.5, "E": 9.5 - x}[s]


CENTER = {b for b in balls if balls[b] == "Vss" and max(abs(pads[b][0]), abs(pads[b][1])) < 2}
center_vias = [(x, y) for x in (-1, 0, 1) for y in (-1, 0, 1)]
for x, y in center_vias:
    vias.append((x, y))
    fan_vias.append((x, y, "GND"))
for b in sorted(CENTER):
    bx, by_ = pads[b]
    tx, ty = min(center_vias, key=lambda c: math.hypot(c[0] - bx, c[1] - by_))
    fan_tracks.append((bx, by_, tx, ty, "GND"))

order = sorted((b for b in balls if b not in CENTER and u1.get(b)), key=lambda b: side_depth(b)[1], reverse=True)
no_site = []
for b in order:
    net = u1[b]
    s, d = side_depth(b)
    if net not in SUPPLY_NETS and d < 2:
        continue                       # rows 0/1 signals escape on F.Cu (router)
    bx, by_ = pads[b]
    cands = [(bx + dx, by_ + dy) for dx in (-0.5, 0.5) for dy in (-0.5, 0.5)]
    ox, oy = OUTV[s]
    cands += [(bx - ox * 0.72, by_ - oy * 0.72), (bx + ox * 0.72, by_ + oy * 0.72)]
    good = [c for c in cands if ok_site(c[0], c[1], b)]
    if net in ("+3V3", "+5V"):
        good = [c for c in good if plane_at(c[0], c[1]) == net and plane_at(c[0], c[1]) ==
                plane_at(c[0] + 0.35, c[1]) == plane_at(c[0] - 0.35, c[1]) ==
                plane_at(c[0], c[1] + 0.35) == plane_at(c[0], c[1] - 0.35)]
    if not good:
        no_site.append(b)
        continue
    if net in SUPPLY_NETS:
        c = max(good, key=lambda c: (-depth_of(c[0], c[1], s)) if d <= 1 else depth_of(c[0], c[1], s))
    else:
        c = max(good, key=lambda c: depth_of(c[0], c[1], s))
    vias.append(c)
    fan_vias.append((c[0], c[1], net))
    fan_tracks.append((bx, by_, c[0], c[1], net))
print(f"fanout: {len(fan_vias)} vias, {len(fan_tracks)} stubs; no site for: {no_site}")
assert not [b for b in no_site if u1[b] in SUPPLY_NETS], no_site

# ------------------------------------------------------------------ apply to the board
k = m._start(str(PCB))
b = k.get_board()
fps = {fp.reference_field.text.value: fp for fp in b.get_footprints()}
assert not [fp for fp in fps.values() if fp.layer != BL.BL_F_Cu]
for ref, (x, y, rot) in P.items():
    fp = fps[ref]
    fp.position = v(x, y)
    fp.orientation = Angle.from_degrees(rot)
    fp.locked = ref in ("U1", "J5", "U10")
b.update_items(list(fps.values()))

# rework-zone check: nothing but U1 may have a pad inside the ring
fps = {fp.reference_field.text.value: fp for fp in b.get_footprints()}
bad = []
for ref, fp in fps.items():
    if ref == "U1":
        continue
    for pd in fp.definition.pads:
        px, py = pd.position.x / NM - pz.CX, pd.position.y / NM - pz.CY
        if max(abs(px), abs(py)) < RING:
            bad.append(ref)
            break
assert not bad, f"parts inside the rework zone: {bad}"

items = []
for x1, y1, x2, y2, net in fan_tracks:
    t = Track()
    t.start, t.end = v(x1, y1), v(x2, y2)
    t.width = round((0.2 if net in SUPPLY_NETS else TRACK) * NM)
    t.layer = BL.BL_F_Cu
    t.net = Net(name=net)
    t.locked = True
    items.append(t)
plane_vias, plane_warn = [], []
for ref, nets_ in plane_pad_nets.items():
    fp = fps[ref]
    cx_, cy_ = fp.position.x / NM - pz.CX, fp.position.y / NM - pz.CY
    for pd in fp.definition.pads:
        if pd.net.name not in nets_:
            continue
        px, py = pd.position.x / NM - pz.CX, pd.position.y / NM - pz.CY
        dx, dy = px - cx_, py - cy_
        dl = math.hypot(dx, dy) or 1
        reach = 0.67 if abs(dl) < 0.6 else 0.80          # 0402 vs 0603
        vx, vy = px + dx / dl * reach, py + dy / dl * reach
        if pd.net.name != "GND" and plane_at(vx, vy) != pd.net.name:
            plane_warn.append((ref, pd.net.name, round(vx, 2), round(vy, 2)))
        plane_vias.append((vx, vy, pd.net.name))
        t = Track()
        t.start, t.end = v(px, py), v(vx, vy)
        t.width = round(0.25 * NM)
        t.layer = BL.BL_F_Cu
        t.net = Net(name=pd.net.name)
        t.locked = True
        items.append(t)
assert not plane_warn, plane_warn
for x, y, net in fan_vias + plane_vias:
    via = Via()
    via.position = v(x, y)
    via.diameter = round(VIA_D * NM)
    via.drill_diameter = round(VIA_DRILL * NM)
    via.net = Net(name=net)
    via.locked = True
    items.append(via)
# keep our copper off the module's underside (it may carry exposed test pads): F.Cu tracks/vias stay out
# of the area inside its castellated pads
mk = pz.zone("GND", BL.BL_F_Cu, [(MOD_X - 9.9, MOD_Y - 19.9), (MOD_X + 9.9, MOD_Y - 19.9),
                                 (MOD_X + 9.9, MOD_Y + 19.9), (MOD_X - 9.9, MOD_Y + 19.9)], name="under Stamp XL")
mk.proto.type = bt.ZT_RULE_AREA
mk.proto.ClearField("copper_settings")
ra_ = mk.proto.rule_area_settings
ra_.keepout_tracks, ra_.keepout_vias, ra_.keepout_copper = True, True, True
items.append(mk)
b.create_items(items)


def silk(text, x, y, angle=0, h=0.8, w=0.55, layer=BL.BL_F_SilkS, center=True):
    s_ = BoardText()
    p_ = s_.proto
    p_.text.position.x_nm, p_.text.position.y_nm = round((pz.CX + x) * NM), round((pz.CY + y) * NM)
    p_.text.text = text
    a_ = p_.text.attributes
    a_.size.x_nm, a_.size.y_nm = round(w * NM), round(h * NM)
    a_.stroke_width.value_nm = 120_000
    a_.angle.value_degrees = angle
    a_.horizontal_alignment = 2 if center else 1
    a_.vertical_alignment = 2
    a_.visible = True
    a_.mirrored = layer == BL.BL_B_SilkS
    p_.layer = layer
    return s_


texts = []
ring = BoardRectangle()
ring.top_left, ring.bottom_right = v(-RING, -RING), v(RING, RING)
ring.layer = BL.BL_F_SilkS
ring.attributes.stroke.width = round(0.15 * NM)
texts.append(ring)
for x, y, s, a in ((0, -13.6, "REWORK ZONE - KEEP CLEAR", 0), (28.6, -16.6, "1=MD2 2=MD1 3=MD0", 0),
                   (35.6, -21.0, "FWE", 0), (MOD_X, MOD_Y, "RP2350 STAMP XL - SOLDER AFTER CPU REFLOW", 90),
                   (22.4, -10.6, "RESET", 0), (-25.0, -22.0, "USB", 0), (36.0, -8.6, "CAN", 0),
                   (26.3, -9.4, "3V3", 90), (28.5, -9.4, "WDT", 90), (30.7, -9.4, "FWE", 90)):
    texts.append(silk(s, x, y, a, h=0.8, w=0.6))
for i, s in enumerate(("C0H", "C0L", "GND", "C1H", "C1L")):
    texts.append(silk(s, 33.6, -5.6 + 2.54 * i, 0, h=0.8, w=0.55, layer=BL.BL_B_SilkS))
texts.append(silk("SH7058 DEV BOARD  rev D", -30.0, 6.0, 0, h=1.5, w=1.2, layer=BL.BL_B_SilkS))
texts.append(silk("all parts top side: hot-plate safe", -30.0, 8.2, 0, h=0.8, w=0.7, layer=BL.BL_B_SilkS))
texts.append(silk("CPU CLK = RP2350 GPIO47. BLANK RP2350: CLOSE XTAL + XTAL2, CUT RPCLK", -14.0, 12.0, 0, h=0.8,
                  w=0.6, layer=BL.BL_B_SilkS))
for i, s in enumerate(("FWE MD2 MD1 MD0  MODE", " 0   1   1   0   2 RUN (DDU), flash locked",
                       " 0   0   1   1   PROM read (RP2350), cannot erase", " 1   1   1   0   6 user program",
                       " 1   0   0   0   8 user boot", " 1   1   0   0   4 BOOT: host ERASES ALL",
                       "POWER OFF TO CHANGE.  PVCC1 = VCC = 3.3 V")):
    texts.append(silk(s, 37.0, 10.0 + 1.1 * i, 0, h=0.8, w=0.6, layer=BL.BL_B_SilkS, center=False))
b.create_items(texts)
SHOW = {"U1", "U12", "U13", "U14", "J5", "J8", "SW1", "SW2", "Y1", "U5"}
for ref, fp in fps.items():
    fp.reference_field.visible = ref in SHOW
b.update_items(list(fps.values()))

# ------------------------------------------------------------------ planes
g = 0.4
board_sq = [(BL_ + g, BT_ + g), (BR_ - g, BT_ + g), (BR_ - g, BB_ - g), (BL_ + g, BB_ - g)]
r5 = [(X5, BT_ + g), (BR_ - g, BT_ + g), (BR_ - g, BB_ - g), (X5, BB_ - g)]
b.create_items([
    pz.zone("GND", BL.BL_In1_Cu, board_sq, name="GND plane"),
    pz.zone("+3V3", BL.BL_In2_Cu, board_sq, priority=0, name="+3V3 plane"),
    pz.zone("+5V", BL.BL_In2_Cu, r5, priority=1, name="+5V region"),
    pz.zone("+3V3", BL.BL_In2_Cu, REG3_POLY, priority=2, name="+3V3 CPU core/top band"),
] + [
    pz.zone("+3V3", BL.BL_In2_Cu, [(x1, y1), (x2, y1), (x2, y2), (x1, y2)], priority=2, name=f"+3V3 notch {i}")
    for i, (x1, y1, x2, y2) in enumerate(NOTCH)
])
b.refill_zones()
b.save()
k.close()
json.dump({"placement": P, "fan_vias": fan_vias, "no_site": no_site}, open(Path(__file__).parent / "placement.json", "w"),
          indent=0)
print("placed", len(P), "parts")
