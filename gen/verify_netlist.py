#!/usr/bin/env python3
"""Compare a KiCad netlist (kicadsexpr) against design.json: every pin on the intended net."""
import json
import re
import subprocess
import sys
from pathlib import Path

PROJ = Path(__file__).resolve().parents[1]
D = json.load(open(PROJ / "gen" / "design.json"))
src = sys.argv[1] if len(sys.argv) > 1 else str(PROJ / "sh7058-devboard.kicad_sch")
out = PROJ / "gen" / "check.net"
subprocess.run(["/opt/kicad-nightly/bin/kicad-cli", "sch", "export", "netlist", "--format", "kicadsexpr",
                "-o", str(out), src], check=True, capture_output=True)
t = re.sub(r"\s+", " ", out.read_text())

actual = {}   # (ref, pin) -> net name (leading '/' stripped)
for m in re.finditer(r'\(net \(code "?\d+"?\) \(name "((?:[^"\\]|\\.)*)"\)(.*?)\)\s*(?=\(net |\)\s*\)\s*$)', t, re.S):
    name = m.group(1).replace('\\"', '"').lstrip("/")
    for ref, pin in re.findall(r'\(node \(ref "([^"]+)"\) \(pin "([^"]+)"\)', m.group(2)):
        actual[(ref, pin)] = name

expect = {}
for ref, p in D["parts"].items():
    for pin, net in p["pins"].items():
        expect[(ref, pin)] = net

bad = []
for key, net in expect.items():
    got = actual.get(key)
    if net is None:
        if got and not got.startswith("unconnected-"):
            bad.append((key, "NC expected", got))
    elif got != net:
        bad.append((key, net, got))
extra = [k for k in actual if k not in expect]
comps = set(re.findall(r'\(comp \(ref "([^"]+)"\)', t))
print(f"components in netlist: {len(comps)} (design {len(D['parts'])}); pins checked {len(expect)}")
print(f"mismatches: {len(bad)}; pins not in design: {len(extra)}")
for b in bad[:25]:
    print("  ", b)
for e in extra[:10]:
    print("   extra", e, actual[e])
sys.exit(1 if bad or extra or len(comps) != len(D["parts"]) else 0)
