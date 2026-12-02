import re, json, sys
from collections import Counter
import os
T=open(os.environ.get("SH7058_MANUAL_TXT", "SH7058_HW_Manual_REJ09B0046-0300H_Rev3.00.txt")).read().splitlines()
start=[i for i,l in enumerate(T) if re.search(r'Table 1\.3\s+Pin Assignments', l) and i>1000][0]
rows={}
for l in T[start:start+800]:
    m=re.match(r'^\s*(\d{1,3})\s+([A-Y]\d{1,2}|\*)\s+(\S+)', l)
    if m:
        pin=int(m.group(1))
        if 1<=pin<=256 and pin not in rows: rows[pin]=(m.group(2), m.group(3))
miss=[p for p in range(1,257) if p not in rows]
print("rows parsed:", len(rows), "missing:", miss)
balls={}
for pin,(b,fn) in sorted(rows.items()):
    if b!='*':
        if b in balls: print("DUP", b, balls[b], fn)
        balls[b]=fn
vss="A9 B13 B15 D7 D11 F19 G3 G17 J4 M1 P4 T18 U5 U9 V6 V16 W11".split()+[f"{r}{c}" for r in "JKLM" for c in range(9,13)]
for b in vss:
    if b in balls: print("Vss conflict", b, balls[b])
    balls[b]="Vss"
rowsL="ABCDEFGHJKLMNPRTUVWY"
grid=[f"{r}{c}" for r in rowsL for c in range(1,21)]
empty=[g for g in grid if g not in balls]
outer=[g for g in empty if not (5<=rowsL.index(g[0])+1<=16 and 5<=int(g[1:])<=16)]
print("total balls:", len(balls), "| unpopulated outside centre:", outer)
print(Counter(v for v in balls.values() if re.match(r'^(A?V|PV|VCL|PLLV)', v)))
json.dump(balls, open("lib/sh7058_bp272_balls.json","w"), indent=0, sort_keys=True)
