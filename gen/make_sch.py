#!/usr/bin/env python3
"""Generate sh7058-devboard.kicad_sch from design.json through the KiCad IPC API (headless).

Every pin gets a 2.54 mm stub ending in a net label, a power symbol (GND/+5V/+3V3), or a
no-connect flag; nets are therefore defined by name only.  Parts are shelf-packed by group.
"""
import json
import os
import sys
import uuid
from collections import defaultdict
from pathlib import Path

sys.path.insert(0, os.environ.get("KICAD_MCP", str(Path.home() / "src/kicad-mcp")))
import kicad_mcp_server as m  # noqa: E402  (reuses the bridge's headless session helpers)
from kipy.geometry import Vector2  # noqa: E402
from kipy.proto.schematic import schematic_types_pb2 as st  # noqa: E402
from kipy.schematic_types import LocalLabel, NoConnectMarker, SchematicLine  # noqa: E402

PROJ = Path(__file__).resolve().parents[1]
SCH = PROJ / "sh7058-devboard.kicad_sch"
D = json.load(open(PROJ / "gen" / "design.json"))
G = 1.27
STUB = 2.54
POWER_SYMS = {"GND": "power:GND", "+5V": "power:+5V", "+3V3": "power:+3V3"}
FLAG_NETS = ["GND", "+5V_IN", "AVCC", "PLLVCC"]
PAPER = ("A1", 841.0, 594.0)
GROUP_ORDER = ["mcu", "decouple", "power", "usb", "reset", "mode", "clock", "debug", "can",
               "analog", "led", "mech"]
NM = 1_000_000


def snap(v):
    return round(round(v / G) * G, 4)


def vec(x, y):
    return Vector2.from_xy(round(snap(x) * NM), round(snap(y) * NM))


# outward direction (away from the body) for each pin orientation; KiCad: SPO_RIGHT = the pin
# extends to the right of its connection point, so the free end faces left.
OUT = {st.SPO_RIGHT: (-1, 0), st.SPO_LEFT: (1, 0), st.SPO_UP: (0, 1), st.SPO_DOWN: (0, -1)}
SPIN = {(-1, 0): st.SLSS_LEFT, (1, 0): st.SLSS_RIGHT, (0, -1): st.SLSS_UP, (0, 1): st.SLSS_BOTTOM}
# rotation (CCW, deg) for power symbols so the graphic points outward
ROT_GND = {(0, 1): 0, (1, 0): 90, (0, -1): 180, (-1, 0): 270}
ROT_SUP = {(0, -1): 0, (-1, 0): 90, (0, 1): 180, (1, 0): 270}


def new_file():
    if SCH.exists():
        SCH.unlink()
    SCH.write_text(
        f'(kicad_sch (version 20250114) (generator "eeschema") (generator_version "9.0") '
        f'(uuid "{uuid.uuid4()}") (paper "{PAPER[0]}") '
        '(title_block (title "SH7058 dev board") (rev "D") '
        '(comment 1 "HD64F7058BP80 BP-272, 4-layer, generated from gen/design.py") '
        '(comment 2 "rev B: VCC=PVCC1 3.3 V; PVCC2/AVCC switched 5 V after 3.3 V (27.3.1)")) '
        '(lib_symbols) (sheet_instances (path "/" (page "1"))))\n')


def unit_pins(inst):
    """[(number, name, (dx,dy) mm relative to symbol origin, outward dir)] for this unit."""
    out = []
    for c in inst.definition.items:
        if c.kind != "SchematicPin" or c.unit not in (None, 0, inst.unit):
            continue
        p = c.item
        out.append((p.number, p.name, (p.position.x / NM, p.position.y / NM), OUT[p.proto.orientation]))
    return out


def main():
    new_file()
    k = m._start(str(SCH))
    m._ensure_libs()
    s = k.get_schematic()

    # ---- jobs: (ref, lib, unit, value, fp, pins{num: net}, group)
    MULTI_UNIT = {"U1": 8, "U10": 2}      # SH7058 (8 units), RP2350 Stamp XL (2 units)
    jobs = []
    for ref, p in D["parts"].items():
        if ref in MULTI_UNIT:
            for unit in range(1, MULTI_UNIT[ref] + 1):
                jobs.append((ref, p, unit))
        else:
            jobs.append((ref, p, 0))

    # ---- probe geometry for each (lib, unit)
    geo = {}
    for ref, p, unit in jobs:
        key = (p["lib"], unit)
        if key in geo:
            continue
        inst = s.place_symbol_from_library(p["lib"], vec(0, 0), unit=unit or None)
        geo[key] = unit_pins(inst)
        s.remove_items(inst)

    # ---- size of each cell: pin extents + stub + label text on the outward side
    def cell(ref, p, unit):
        pins = geo[(p["lib"], unit)]
        xs = [dx for _, _, (dx, dy), _ in pins] or [0]
        ys = [dy for _, _, (dx, dy), _ in pins] or [0]
        l, r, t, b = min(xs), max(xs), min(ys), max(ys)
        lab = lambda num: len(p["pins"].get(num) or "") * 1.05 + 3  # noqa: E731
        for num, _, (dx, dy), (ox, oy) in pins:
            ext = STUB + (lab(num) if (p["pins"].get(num) not in POWER_SYMS) else 4)
            l = min(l, dx + ox * ext) if ox < 0 else l
            r = max(r, dx + ox * ext) if ox > 0 else r
            t = min(t, dy + oy * ext) if oy < 0 else t
            b = max(b, dy + oy * ext) if oy > 0 else b
        return l - 2.54, r + 2.54, t - 5.08, b + 5.08   # margin + room for ref/value text

    # ---- shelf packing, groups in order
    x0, y0, xmax = 25.4, 25.4, PAPER[1] - 25.4
    x, y, shelf_h = x0, y0, 0
    placed = []
    by_group = defaultdict(list)
    for j in jobs:
        by_group[j[1]["group"]].append(j)
    for gname in GROUP_ORDER:
        if gname not in by_group:
            continue
        if x > x0 and gname in ("mcu", "decouple", "debug"):
            x, y, shelf_h = x0, y + shelf_h, 0
        for ref, p, unit in by_group[gname]:
            l, r, t, b = cell(ref, p, unit)
            w, h = r - l, b - t
            if x + w > xmax:
                x, y, shelf_h = x0, y + shelf_h, 0
            placed.append((ref, p, unit, snap(x - l), snap(y - t)))
            x += w
            shelf_h = max(shelf_h, h)
    print(f"layout height {y + shelf_h:.0f} mm of {PAPER[2]}", file=sys.stderr)
    if y + shelf_h > PAPER[2] - 20:
        raise SystemExit("does not fit the sheet; enlarge PAPER")

    # ---- place symbols, then stubs/labels/power/no-connects
    flagged = set()
    for ref, p, unit, sx, sy in placed:
        inst = s.place_symbol_from_library(p["lib"], vec(sx, sy), unit=unit or None, reference=ref)
        inst.value = p["value"]                  # every unit: KiCad checks that units agree
        if p["fp"]:
            inst.footprint_field.text.value = p["fp"]
        m._update_symbol(inst)
        items = []
        for num, _, (dx, dy), (ox, oy) in geo[(p["lib"], unit)]:
            px, py = sx + dx, sy + dy
            net = p["pins"].get(num, "__missing__")
            if net == "__missing__":
                raise SystemExit(f"{ref} pin {num} not in design")
            if net is None:
                nc = NoConnectMarker()
                nc.position = vec(px, py)
                items.append(nc)
                continue
            ex, ey = px + ox * STUB, py + oy * STUB
            w = SchematicLine()
            w._proto.type = st.SLT_WIRE
            w.start, w.end = vec(px, py), vec(ex, ey)
            items.append(w)
            if net in POWER_SYMS:
                rot = (ROT_GND if net == "GND" else ROT_SUP)[(ox, oy)]
                orient = {0: st.SSO_0, 90: st.SSO_90, 180: st.SSO_180, 270: st.SSO_270}[rot]
                s.place_symbol_from_library(POWER_SYMS[net], vec(ex, ey), orientation=orient)
            else:
                lbl = LocalLabel()
                lbl.text.value = net
                lbl.position = vec(ex, ey)
                lbl.spin_style = SPIN[(ox, oy)]
                items.append(lbl)
            if net in FLAG_NETS and net not in flagged:
                s.place_symbol_from_library("power:PWR_FLAG", vec(ex, ey))
                flagged.add(net)
        if items:
            s.create_items(items)
    missing = set(FLAG_NETS) - flagged
    assert not missing, missing
    s.save()
    k.close()
    print("saved", SCH)


if __name__ == "__main__":
    main()
