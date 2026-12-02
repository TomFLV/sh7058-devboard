"""JLCPCB BOM + CPL. Stock checked 2026-12-02 on jlcpcb.com (B = basic, E = extended).
U1 (SH7058, from the DDU) and U10 (Stamp XL) are excluded: fitted by hand after JLC assembly."""
import csv, json
from pathlib import Path
HERE = Path(__file__).parent
EXCLUDE = {"U1", "U10"}
LCSC = {  # (value, footprint suffix) -> (LCSC, MPN, lib, stock on 2026-12-02)
    ("100n", "C_0402"): ("C1525", "CL05B104KO5NNNC", "B", 36060470),
    ("470n", "C_0402"): ("C47339", "CL05A474KP5NNNC", "E", 461228),
    ("20p", "C_0402"): ("C1554", "0402CG200J500NT", "B", 1071924),
    ("10n", "C_0402"): ("C15195", "CL05B103KB5NNNC", "B", 7289254),
    ("1u", "C_0402"): ("C52923", "CL05A105KA5NQNC", "B", 9785565),
    ("10u", "C_0603"): ("C19702", "CL10A106KP8NNNC", "B", 11065460),
    ("4.7u", "C_0603"): ("C19666", "CL10A475KO8NNNC", "B", 2786028),
    ("200", "R_0402"): ("C25087", "0402WGF2000TCE", "B", 1309809),
    ("33", "R_0402"): ("C25105", "0402WGF330JTCE", "B", 4681244),
    ("10k", "R_0402"): ("C25744", "0402WGF1002TCE", "B", 27337088),
    ("100k", "R_0402"): ("C25741", "0402WGF1003TCE", "B", 10128309),
    ("200k", "R_0402"): ("C25764", "0402WGF2003TCE", "B", 2914404),
    ("402k", "R_0402"): ("C25785", "0402WGF4023TCE", "E", 128613),
    ("806k", "R_0402"): ("C29263", "0402WGF8063TCE", "E", 38280),
    ("1k", "R_0402"): ("C11702", "0402WGF1001TCE", "B", 25742828),
    ("20k", "R_0402"): ("C25765", "0402WGF2002TCE", "B", 2946872),
    ("5k1", "R_0402"): ("C25905", "0402WGF5101TCE", "B", 4474808),
    ("120", "R_0402"): ("C25079", "0402WGF1200TCE", "B", 3010133),
    ("2k2", "R_0402"): ("C25879", "0402WGF2201TCE", "B", 3668436),
    ("red", "LED_0603"): ("C2286", "KT-0603R", "B", 8013559),
    ("600R@100MHz", "L_0603"): ("C1002", "GZ1608D601TF", "B", 1163285),
    ("10MHz", "Crystal_SMD_5032-4Pin"): ("C251595", "SJK 7I10000F20UCG (CL 20 pF)", "E", 1970),
    ("500mA", "Fuse_1206"): ("C43379", "SMD1206P050TF/13.2 (PTC, 0.5 A hold)", "E", 12175),
    ("CAN", "PinHeader_1x05"): ("C32713271", "HX PZ2.54-1x5P ZZ", "E", 44026),
    ("FLASH WRITE", "PinHeader_1x02"): ("C32713268", "HX PZ2.54-1x2P ZZ", "E", 145007),
    ("TJA1051T", "SOIC-8"): ("C18387", "TJA1051T,118", "E", 3203),
    ("MAX811LEUS-T", "SOT-143"): ("C409752", "MAX811LEUS+T", "E", 1141),
    ("AP7361C-33E-13", "SOT-223"): ("C500795", "AP7361C-33E-13", "E", 2989),
    ("2N7002", "SOT-23"): ("C8545", "2N7002", "B", 5422061),
    ("MCP100T-300I/TT", "SOT-23"): ("C625122", "MCP100T-300I/TT", "E", 1174),
    ("AP22804AW5", "SOT-23-5"): ("C3001659", "AP22804AW5-7", "E", 12740),
    ("USBLC6-2SC6", "SOT-23-6"): ("C7519", "USBLC6-2SC6", "E", 19337),
    ("MODE", "SW_DIP_SPSTx03"): ("C3012353", "CTS 219-3MSTR", "E", 1002),
    ("RESET", "SW_SPST_PTS810"): ("C221895", "PTS810SJG250SMTRLFS", "E", 9569),
    ("SN74LVC8T245PWR", "TSSOP-24"): ("C27643", "SN74LVC8T245PWR", "E", 57332),
    ("SN74LVC2T45DCUR", "VSSOP-8"): ("C15741", "SN74LVC2T45DCUR", "E", 45550),
    ("USB-C", "USB_C_Receptacle_HRO_TYPE-C-31-M-12"): ("C165948", "HRO TYPE-C-31-M-12", "E", 367854),
}
NOPART = ("MountingHole", "SolderJumper")

def lookup(p):
    fp = p["fp"].split(":")[-1]
    hits = [v for (val, f), v in LCSC.items() if val == p["value"] and fp.startswith(f)]
    return hits[0] if len(hits) == 1 else None

if __name__ == "__main__":
    parts = json.load(open(HERE / "design.json"))["parts"]
    rows, missing = {}, []
    for ref, p in parts.items():
        if ref in EXCLUDE or any(k in p["fp"] for k in NOPART):
            continue
        hit = lookup(p)
        if not hit:
            missing.append(ref); continue
        rows.setdefault((p["value"], p["fp"].split(":")[-1], hit), []).append(ref)
    assert not missing, f"no LCSC part for {missing}"
    out = HERE.parent / "fab"
    with open(out / "sh7058-devboard-jlc-bom.csv", "w", newline="") as f:
        w = csv.writer(f); w.writerow(["Comment", "Designator", "Footprint", "LCSC Part #", "MPN", "Library", "Stock 2026-12-02"])
        for (val, fp, (lc, mpn, lib, st)), refs in sorted(rows.items(), key=lambda r: r[0][2][0]):
            refs.sort(key=lambda r: (r.rstrip("0123456789"), int("0" + "".join(c for c in r if c.isdigit()))))
            w.writerow([val, ",".join(refs), fp, lc, mpn, lib, st])
    keep = {r for refs in rows.values() for r in refs}
    pos = list(csv.DictReader(open(out / "sh7058-devboard-revD-pos.csv")))
    with open(out / "sh7058-devboard-jlc-cpl.csv", "w", newline="") as f:
        w = csv.writer(f); w.writerow(["Designator", "Mid X", "Mid Y", "Layer", "Rotation"])
        for r in pos:
            if r["Ref"] in keep:
                w.writerow([r["Ref"], r["PosX"] + "mm", r["PosY"] + "mm", "Top" if r["Side"] == "top" else "Bottom", r["Rot"]])
    print(f"{len(rows)} BOM lines, {len(keep)} placements; basic {sum(1 for k in rows if k[2][2]=='B')}, extended {sum(1 for k in rows if k[2][2]=='E')}")
