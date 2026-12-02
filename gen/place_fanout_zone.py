"""Zone helper shared by place_fanout.py and import_route.py (board-centre mm coordinates)."""
from kipy.board_types import Net, Zone
from kipy.geometry import PolygonWithHoles, PolyLine, PolyLineNode, Vector2
from kipy.proto.board import board_types_pb2 as bt

from make_board import CX, CY

NM = 1_000_000


def v(x, y):
    return Vector2.from_xy(round((CX + x) * NM), round((CY + y) * NM))


def zone(net, layer, outline_pts, holes=(), priority=0, name=""):
    z = Zone()
    z.layers = [layer]
    z.net = Net(name=net)
    z.priority = priority
    z.name = name
    cs = z.proto.copper_settings
    cs.connection.zone_connection = bt.ZCS_THERMAL
    cs.connection.thermal_spokes.width.value_nm = 400_000
    cs.connection.thermal_spokes.gap.value_nm = 300_000
    cs.connection.thermal_spokes.angle.value_degrees = 45
    cs.clearance.value_nm = 200_000
    cs.min_thickness.value_nm = 200_000
    cs.fill_mode = bt.ZFM_SOLID
    cs.island_mode = bt.IRM_ALWAYS
    poly = PolygonWithHoles()
    line = PolyLine()
    for x, y in outline_pts:
        line.append(PolyLineNode.from_point(v(x, y)))
    line.closed = True
    poly.outline = line
    for h in holes:
        hl = PolyLine()
        for x, y in h:
            hl.append(PolyLineNode.from_point(v(x, y)))
        hl.closed = True
        poly.add_hole(hl)
    z.outline = poly
    return z
