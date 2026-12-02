#!/usr/bin/env python3
"""Step 1 of the PCB: project rules/net classes + bare 4-layer board + ImportNetlist.

Stackup (JLC-style 1.6 mm 4-layer): F.Cu signal | In1.Cu GND plane | In2.Cu +5V plane with
+3V3 island under the BGA | B.Cu signal.  Rules sized for a 1.0 mm-pitch BGA with one
0.127 mm track between 0.5 mm pads and 0.45/0.2 mm vias at the ball interstitials.
"""
import json
import subprocess
import os
import sys
import uuid
from pathlib import Path

sys.path.insert(0, os.environ.get("KICAD_MCP", str(Path.home() / "src/kicad-mcp")))
import kicad_mcp_server as m  # noqa: E402
from kipy.proto.board import board_commands_pb2 as bc  # noqa: E402

PROJ = Path(__file__).resolve().parents[1]
PRO = PROJ / "sh7058-devboard.kicad_pro"
PCB = PROJ / "sh7058-devboard.kicad_pcb"
NET = PROJ / "gen" / "board.net"
# rev C: board edges relative to the CPU centre (CPU is not centred; RP2350B zone on the west)
BL_, BT_, BR_, BB_ = -46.0, -28.0, 38.0, 24.0
W, H = BR_ - BL_, BB_ - BT_
OX, OY = 100.0, 100.0          # board top-left in sheet coordinates
CX, CY = OX - BL_, OY - BT_    # CPU centre in sheet coordinates


def rules():
    d = json.load(open(PRO))
    ns = d["net_settings"]
    base = dict(ns["classes"][0])
    default = dict(base, name="Default", clearance=0.127, track_width=0.127, via_diameter=0.45, via_drill=0.2)
    power = dict(base, name="Power", clearance=0.127, track_width=0.3, via_diameter=0.5, via_drill=0.25,
                 priority=0, pcb_color="rgba(0, 0, 0, 0.000)")
    usb = dict(base, name="USB", clearance=0.15, track_width=0.25, via_diameter=0.45, via_drill=0.2, priority=1,
               diff_pair_width=0.25, diff_pair_gap=0.2)
    hicur = dict(base, name="HiCur", clearance=0.2, track_width=0.5, via_diameter=0.6, via_drill=0.3, priority=0,
                 pcb_color="rgba(0, 0, 0, 0.000)")
    ns["classes"] = [default, power, hicur, usb]
    # rev D (V3): generated net names carry a sheet prefix ("/VBUS"), so match with wildcards
    ns["netclass_patterns"] = ([{"netclass": "HiCur", "pattern": p} for p in ("*VBUS", "*+5V_IN")] +
                               [{"netclass": "Power", "pattern": p} for p in
                                ("+5V", "+3V3", "GND", "*AVCC", "*PLLVCC", "*DVDD", "*VREG_AVDD")] +
                               [{"netclass": "USB", "pattern": p} for p in ("*USB_DP", "*USB_DM", "*RP_DP", "*RP_DM")])
    ds = d["board"].setdefault("design_settings", {})
    r = ds.setdefault("rules", {})
    r.update(min_clearance=0.1, min_track_width=0.1, min_via_diameter=0.4, min_via_annular_width=0.1,
             min_through_hole_diameter=0.2, min_hole_clearance=0.2, min_hole_to_hole=0.25,
             min_copper_edge_clearance=0.3, min_connection=0.1)
    ds["track_widths"] = [0.0, 0.127, 0.2, 0.25, 0.4, 0.6]
    ds["via_dimensions"] = [{"diameter": 0.0, "drill": 0.0}, {"diameter": 0.45, "drill": 0.2},
                            {"diameter": 0.6, "drill": 0.3}]
    json.dump(d, open(PRO, "w"), indent=2)


def bare_board():
    x2, y2 = OX + W, OY + H
    PCB.write_text(f"""(kicad_pcb (version 20241229) (generator "pcbnew") (generator_version "9.0")
  (general (thickness 1.6) (legacy_teardrops no))
  (paper "A4")
  (title_block (title "SH7058 dev board") (rev "D") (comment 1 "4-layer: F sig | In1 GND | In2 +3V3/+5V split | B sig"))
  (layers
    (0 "F.Cu" signal) (4 "In1.Cu" power "GND") (6 "In2.Cu" power "PWR") (2 "B.Cu" signal)
    (9 "F.Adhes" user "F.Adhesive") (11 "B.Adhes" user "B.Adhesive")
    (13 "F.Paste" user) (15 "B.Paste" user)
    (5 "F.SilkS" user "F.Silkscreen") (7 "B.SilkS" user "B.Silkscreen")
    (1 "F.Mask" user) (3 "B.Mask" user)
    (17 "Dwgs.User" user "User.Drawings") (19 "Cmts.User" user "User.Comments")
    (25 "Edge.Cuts" user) (27 "Margin" user)
    (31 "F.CrtYd" user "F.Courtyard") (29 "B.CrtYd" user "B.Courtyard")
    (35 "F.Fab" user) (33 "B.Fab" user))
  (setup
    (stackup
      (layer "F.SilkS" (type "Top Silk Screen")) (layer "F.Paste" (type "Top Solder Paste"))
      (layer "F.Mask" (type "Top Solder Mask") (thickness 0.01))
      (layer "F.Cu" (type "copper") (thickness 0.035))
      (layer "dielectric 1" (type "prepreg") (thickness 0.2104) (material "FR4") (epsilon_r 4.4) (loss_tangent 0.02))
      (layer "In1.Cu" (type "copper") (thickness 0.0152))
      (layer "dielectric 2" (type "core") (thickness 1.065) (material "FR4") (epsilon_r 4.6) (loss_tangent 0.02))
      (layer "In2.Cu" (type "copper") (thickness 0.0152))
      (layer "dielectric 3" (type "prepreg") (thickness 0.2104) (material "FR4") (epsilon_r 4.4) (loss_tangent 0.02))
      (layer "B.Cu" (type "copper") (thickness 0.035))
      (layer "B.Mask" (type "Bottom Solder Mask") (thickness 0.01))
      (layer "B.Paste" (type "Bottom Solder Paste")) (layer "B.SilkS" (type "Bottom Silk Screen"))
      (copper_finish "ENIG") (dielectric_constraints no))
    (pad_to_mask_clearance 0.05)
    (allow_soldermask_bridges_in_footprints no)
    (pcbplotparams (layerselection 0x00000000_00000000_55555555_5755f5ff) (outputformat 1) (outputdirectory "fab/")))
  (net 0 "")
  (gr_rect (start {OX} {OY}) (end {x2} {y2}) (stroke (width 0.1) (type default)) (fill no) (layer "Edge.Cuts")
    (uuid "{uuid.uuid4()}"))
)
""")


def import_netlist():
    subprocess.run(["/opt/kicad-nightly/bin/kicad-cli", "sch", "export", "netlist", "--format", "kicadsexpr",
                    "-o", str(NET), str(PROJ / "sh7058-devboard.kicad_sch")], check=True, capture_output=True)
    k = m._start(str(PCB))
    b = k.get_board()
    r = k._client.send(bc.ImportNetlist(board=b.document, netlist_path=str(NET), match_mode=bc.NMM_REFERENCE,
                                        delete_extra_footprints=True, update_footprints=True),
                       bc.ImportNetlistResponse)
    print(f"import: {r.new_footprint_count} new, {r.error_count} errors, {r.warning_count} warnings")
    if r.error_count or r.warning_count:
        print(r.report[:3000])
    b.save()
    print("footprints on board:", len(b.get_footprints()))
    k.close()


if __name__ == "__main__":
    rules()
    bare_board()
    import_netlist()
