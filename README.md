# SH7058 dev / dump board

A 4-layer, 105.5 × 52 mm carrier board for a Renesas **SH7058** (HD64F7058, BP-272 BGA, SH-2E with 1 MB flash),
built to host a chip that was removed from an automotive dashboard and **still holds its original firmware**.
Priorities, in order: never lose that flash, dump it non-destructively, then run and debug it.

- **Rework-friendly:** every part is on the top side (hot-plate reflow), and nothing but the BGA is inside a
  31 × 31 mm keep-out ("REWORK ZONE"). Assembly order: reflow the SH7058 first, then hand-solder the Stamp XL.
- **One USB-C, one debug engine:** a Solder Party **RP2350 Stamp XL** module (RP2350B, castellated) does everything:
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

AI agents: read `AGENTS.md` first.

## Layout of this repo
| Path | What |
|---|---|
| `gen/design.py` | **Source of truth**: every part and net. Generates `design.json` (not committed). |
| `gen/make_sch.py` | Builds `sh7058-devboard.kicad_sch` from the design through the KiCad IPC API. |
| `gen/make_board.py`, `gen/place_fanout.py` | New board, net classes, netlist import, placement, BGA fanout, planes, silk. |
| `gen/import_route.py` | Imports the Freerouting `.ses`, adds outer GND pours. |
| `gen/verify_netlist.py` | Checks the generated schematic netlist against the design (expects 0 mismatches). |
| `lib/` | SH7058 symbol + BP-272 footprint (generated from the HW manual tables); `stamp.pretty` + `RP2xxx_Stamp.kicad_sym` = Solder Party Stamp footprint/symbol (CC0). |
| `REWORK_PLAN.md` | Why the board is the way it is (manual references, mode table, dump-path ranking). |
| `VALIDATION_revC.md` | Design review of rev C and the fixes that became rev D. |
| `VALIDATION_revD.md` | Independent rev D review against the primary datasheets (every finding cited), defects fixed, known limits. |
| `firmware/` | RP2350 firmware, Python host CLI and a single-file Web Serial UI. |
| `fab/` | Gerbers/drill zip, BOM, pick-and-place, and JLCPCB BOM/CPL for the current routed board. |
| `renders/` | Renders of the current routed board. Earlier revisions are in the git history. |

## Rebuilding
You need KiCad 10.99/11 (master) with the IPC API, plus a small KiCad IPC helper module,
`kicad_mcp_server.py` (not included; set `KICAD_MCP` to its directory) and Freerouting 2.6 (Java 25). Routing used `-mt 32`, pinned to 36 threads.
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
Rev D: routed, DRC clean, schematic parity clean, reviewed against the datasheets (see `VALIDATION_revD.md`).
**Not fabricated or tested yet.** Scope checks still needed on real hardware: AUD timing, EXTAL edges, PROM write-cycle gaps.

## Licences
SH7058 symbol/footprint and generators: this repo. Stamp XL footprint/symbol: Solder Party, CC0. Stamp XL module design
(used for its pad map only): CERN-OHL.

## Ordering from JLCPCB
Upload these three files from `fab/`:
- `sh7058-devboard-revD-gerbers.zip`: the board itself, 4 layers.
- `sh7058-devboard-jlc-bom.csv`: the parts list.
- `sh7058-devboard-jlc-cpl.csv`: where each part goes.

Every part except U1 (the SH7058) and U10 (the RP2350 Stamp XL) is a JLCPCB part that was in stock on 2026-12-02:
37 parts, 19 of them basic. Stock changes, so check it again when you order. The table of LCSC numbers is in
`gen/jlc_bom.py`.

In JLCPCB's placement preview, check the rotation of the ICs, the USB-C socket and the DIP switch. Their CPL angles
come straight from KiCad, and JLCPCB's part models are sometimes rotated differently.

U1 and U10 are fitted by hand: reflow the SH7058 on the hot plate, then hand-solder the Stamp XL. The hot plate also
re-melts the parts JLCPCB fitted, so keep it at the profile limit and don't touch the board while it cools.

The 10 MHz crystal is only a fallback; it is not used by default. Its load capacitance is 20 pF and C31/C32 are
20 pF, which is in the range the SH7058 manual recommends. The frequency may sit a few tens of ppm high, which does
not matter here.
