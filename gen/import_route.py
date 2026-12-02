#!/usr/bin/env python3
"""Step 3 of the PCB: import the Freerouting session, add F/B GND pours, refill, save.

Start from gen/board_placed.kicad_pcb (the board the DSN was exported from).
"""
import shutil
import os
import sys
from pathlib import Path

sys.path.insert(0, os.environ.get("KICAD_MCP", str(Path.home() / "src/kicad-mcp")))
sys.path.insert(0, str(Path(__file__).parent))
import kicad_mcp_server as m  # noqa: E402
from kipy.proto.board import board_commands_pb2 as bc  # noqa: E402
from kipy.proto.board.board_types_pb2 import BoardLayer as BL  # noqa: E402

from make_board import PCB  # noqa: E402

HERE = Path(__file__).parent
SES = HERE.parent / "route" / "sh7058-devboard.ses"

shutil.copyfile(HERE / "board_placed.kicad_pcb", PCB)
k = m._start(str(PCB))
b = k.get_board()
r = k._client.send(bc.ImportSpecctraSession(board=b.document, session_path=str(SES)), bc.ImportSpecctraSessionResponse)
print(f"session import: skipped {r.skipped_count}")
if r.report:
    print(r.report[:2000])

# temporary autorouter keep-outs over the hand-placed regulator copper (place_fanout.py) go away now
tmp = [z for z in b.get_zones() if z.name == "ROUTE-KEEPOUT"]
b.remove_items(tmp)
print(f"removed {len(tmp)} route keep-outs")

# outer-layer GND pours (lowest priority, so they flow around everything else)
import place_fanout_zone as pz  # noqa: E402
from make_board import BL_, BT_, BR_, BB_  # noqa: E402
g = 0.4
sq = [(BL_ + g, BT_ + g), (BR_ - g, BT_ + g), (BR_ - g, BB_ - g), (BL_ + g, BB_ - g)]
b.create_items([pz.zone("GND", BL.BL_F_Cu, sq, priority=0, name="GND top"),
                pz.zone("GND", BL.BL_B_Cu, sq, priority=0, name="GND bottom")])
b.refill_zones()
b.save()
k.close()
print("saved", PCB)
