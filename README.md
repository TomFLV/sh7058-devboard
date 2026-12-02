# SH7058 dev / dump board

A 4-layer, 84 × 52 mm carrier board for a Renesas **SH7058** (HD64F7058, BP-272 BGA, SH-2E with 1 MB flash),
built to host a chip that was removed from an automotive dashboard and **still holds its original firmware**.
Priorities, in order: never lose that flash, dump it non-destructively, then run and debug it.

- **Rework-friendly:** every part is on the top side (hot-plate reflow), and nothing but the BGA is inside a
  31 × 31 mm keep-out ("REWORK ZONE").
- **One USB-C, one debug engine:** an RP2350B does everything:
  - programmer-mode (PROM) dump and program of the user MAT / user-boot MAT;
  - AUD RAM-monitor peek/poke;
  - H-UDI JTAG;
  - the SCI1 boot-mode UART;
  - generating the CPU clock: 10 MHz in run modes, 6 MHz in PROM mode.
- **Safety in hardware:** FWE is pulled low and needs a shunt (red LED when writable). The mode DIP's
  all-off position is the DDU-native mode 2. The RP2350 reads FWE/MD2..0 through a resistor-weighted ADC input
  and refuses to drive the bus outside PROM mode.
- Only the balls needed to dump/program are connected. The rest are left open, exactly as Renesas' own PROM
  socket adapter does.

## Layout of this repo
| Path | What |
|---|---|
| `gen/design.py` | **Source of truth**: every part and net. Generates `design.json`. |
| `gen/make_sch.py` | Builds `sh7058-devboard.kicad_sch` from the design through the KiCad IPC API. |
| `gen/make_board.py`, `gen/place_fanout.py` | New board, net classes, netlist import, placement, BGA fanout, planes, silk. |
| `gen/import_route.py` | Imports the Freerouting `.ses`, adds outer GND pours. |
| `gen/verify_netlist.py` | Checks the generated schematic netlist against the design (expects 0 mismatches). |
| `lib/` | SH7058 symbol + BP-272 footprint (generated from the HW manual tables); `rp_ref.pretty` = footprints copied from Raspberry Pi's RP2350 Minimal design (MIT, licence included). |
| `REWORK_PLAN.md` | Why the board is the way it is (manual references, mode table, dump-path ranking). |
| `VALIDATION_revC.md` | Full design review of rev C and the fixes that became rev D. |
| `firmware/` | RP2350 firmware, Python host CLI and a single-file Web Serial UI. |
| `fab/` | Gerbers/drill zip, BOM, pick-and-place for the last routed revision. |
| `renders/` | Board renders. |

## Rebuilding
You need KiCad 10.99/11 (master) with the IPC API, plus [kicad-mcp](https://github.com/) helpers (set
`KICAD_MCP` to their path) and Freerouting 2.6 (Java 25).
```
cd gen
python3 design.py && python3 make_sch.py && python3 verify_netlist.py
python3 make_board.py && python3 place_fanout.py
kicad-cli pcb export specctra -o ../route/sh7058-devboard.dsn ../sh7058-devboard.kicad_pcb
java -jar freerouting-2.6.0.jar --gui.enabled=false -de ../route/sh7058-devboard.dsn -do ../route/sh7058-devboard.ses -mp 60 -mt 8
python3 import_route.py
```
The Renesas hardware manual is not included (copyright). `lib/parse_balls.py` reads a `pdftotext -layout`
extract of REJ09B0046-0300H, named by `SH7058_MANUAL_TXT`.

## Status
Rev D is in progress. Rev C was routed and DRC-clean, but the design review found problems that rev D fixes
(see `VALIDATION_revC.md`). **Not fabricated or tested yet.**
