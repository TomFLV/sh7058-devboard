# AGENTS.md: guide for AI agents working in this repo

## What this is
This repo holds a dev / dump board for a **Renesas SH7058**: HD64F7058BP80, a 272-ball BGA, SH-2E core, 1 MB on-chip
flash. The chip was taken from an automotive dashboard and **still holds its original firmware, which cannot be
replaced**. Everything here serves these goals, in priority order:

1. **Never erase or corrupt the SH7058 flash.**
2. Dump it without changing anything: programmer (PROM) mode, read twice and compared.
3. Then run and debug it: AUD RAM monitor, H-UDI JTAG, the SCI1 boot UART.

The debug engine is a **Solder Party RP2350 Stamp XL** module (RP2350B). It is soldered on the board and connects
over one USB-C port. This repo contains:
- the KiCad 4-layer board;
- the RP2350 firmware;
- a Python host CLI;
- a single-file Web Serial UI.

Status: rev D is routed. DRC and schematic parity are clean, and the design was reviewed against the datasheets.
**It has not been fabricated or tested on hardware yet.**

## Hard rules
- **Never weaken a flash-safety interlock** in the firmware, host tool or web UI unless a person explicitly asks for
  it. The interlocks are:
  - FWE gating and `arm`;
  - the reset/mode latch;
  - the 6 MHz programmer-mode clock check;
  - the floating-bus check;
  - the JTAG IR allowlist (IDCODE / BYPASS / SAMPLE only);
  - dump plausibility checks.

  Each one exists because a specific failure would erase the irreplaceable flash; see `VALIDATION_revD.md`. Two stray
  0x20/0x25 bytes in programmer mode start an auto-erase.
- **Edit `gen/design.py`, not the generated KiCad files.** The `.kicad_sch` and `.kicad_pcb` files are generated from
  it, and hand edits are lost on the next rebuild. Placement lives in `gen/place_fanout.py`.
- **Don't change a hardware part without a datasheet source.** Every electrical decision in `VALIDATION_revD.md` cites
  a table or page in the vendor documentation. Keep doing that.
- **Don't commit:**
  - the Renesas hardware manual (copyright);
  - firmware images or dumps read from a chip;
  - credentials;
  - local machine paths or internal network addresses.
- **Keep JLCPCB sourcing working.** Every part except U1 (the SH7058) and U10 (the Stamp XL) must be an in-stock JLCPCB
  part, and its LCSC number must be in `gen/jlc_bom.py`. That script asserts if any part has no match. If you add or
  change a part, check JLCPCB stock first and prefer **basic** parts.
- All parts go on the **top side**. Keep the 31 × 31 mm "REWORK ZONE" around the BGA clear. Unused SH7058 balls stay
  unconnected; this is deliberate, and Renesas' own PROM socket adapter does the same.

## Where things are
| Path | What |
|---|---|
| `gen/design.py` | Source of truth: every part, value, footprint and net. Run it to get `design.json`, which isn't committed. |
| `gen/make_sch.py` | Builds the schematic through the KiCad IPC API. |
| `gen/make_board.py`, `gen/place_fanout.py`, `gen/place_fanout_zone.py` | Board outline, net classes, placement, BGA fanout, planes, silk. |
| `gen/import_route.py` | Imports the Freerouting session and adds the GND pours. |
| `gen/verify_netlist.py` | Checks the schematic netlist against the design. It must report 0 mismatches. |
| `gen/jlc_bom.py` | LCSC part table. Writes `fab/*-jlc-bom.csv` and `fab/*-jlc-cpl.csv`. |
| `lib/` | The SH7058 symbol and BP-272 footprint, generated from the manual's ball tables (`sh7058_bp272_balls.json`), plus the Stamp XL footprint and symbol (Solder Party, CC0). |
| `firmware/src/board.h` | The RP2350 GPIO map. **It must match `gen/design.py`**: GPIO n is on Stamp XL pad n+1 for GPIO0–29 and pad n+11 for GPIO30–47. |
| `firmware/PROTOCOL.md` | USB CDC command protocol, error codes, mode-sense table and interlocks. |
| `firmware/host/shdev.py` | Host CLI: `status`, `reset`, `clk`, `dump`, `peek`/`poke`, `idcode`. |
| `firmware/web/index.html` | Web Serial UI with no dependencies. `?sim` loads `web/sim/shdev-sim.js`. |
| `firmware/sim/` | Simulator: the unmodified firmware sources against a model of the board and SH7058. Used by `test/test_sim.c` and by the web UI's `?sim` mode. **Rebuild `web/sim/shdev-sim.js` with `sim/build_wasm.sh` after changing `src/` or `sim/`.** It is a functional model, not proof of hardware behaviour. |
| `REWORK_PLAN.md` | Design rationale: manual references, the mode table, and the dump paths ranked. |
| `VALIDATION_revD.md` | The current review: confirmed facts, defects fixed, and known limits that still need a scope. |
| `fab/` | Gerbers and drill files (zip), KiCad BOM and placement, and the JLCPCB BOM and CPL. |

## Key facts (don't re-derive)
- **Supplies:** the SH7058 core and PVCC1 run at 3.3 V, and **PVCC2 runs at 5 V**. The CAN, SCI and port-L pins (CE,
  OE and WE in PROM mode) and the AUD pins are therefore 5 V, and they go through the SN74LVC8T245 / SN74LVC2T45
  translators. The H-UDI pins are 3.3 V and connect directly.
- **Programmer mode:** MD2..0 = 011 (DIP: MD2 ON, MD1 OFF, MD0 ON). PF11 and PF12 are pulled high; PF13 and NMI are
  pulled low.
  - The address bus is PE0–15 plus PF0–3, and the data bus is PH0–7.
  - CE = PL2, OE = PL12, WE = PL9.
  - The clock must be **6 MHz**, driven into EXTAL by RP2350 GPIO47. Run modes use 10 MHz.
- **DIP all off = mode 2**, the dashboard's native mode. FWE is low unless the J9 shunt is fitted.
- **MODE_SENSE** is GPIO46 (ADC6). It reads FWE, MD2, MD1 and MD0 through 100k / 200k / 402k / 806k resistors with a
  10 nF capacitor.
- **Power:** the Stamp XL's own LDO is disabled (LDO_EN = GND). The board regulator U5 (AP7361C) feeds the module's
  3.3V pad. The MAX811L holds the SH7058 in reset until +5 V is at least 4.5 V.
- **RP2350B GPIO40–47 are not 5 V tolerant.** Never pull them toward 5 V.

## Rebuilding
You need:
- KiCad 10.99/11 (master) with the IPC API enabled;
- the helper module `kicad_mcp_server.py`. It is **not in this repo**: set `KICAD_MCP` to its directory, or work on
  the committed `.kicad_*` files directly with KiCad and `kicad-cli`;
- Freerouting 2.6 (Java 25);
- pico-sdk 2.2.0 for the firmware.

```sh
cd gen
python3 design.py && python3 make_sch.py && python3 verify_netlist.py
python3 make_board.py && python3 place_fanout.py
kicad-cli pcb export specctra -o ../route/sh7058-devboard.dsn ../sh7058-devboard.kicad_pcb
java -jar freerouting-2.6.0.jar --gui.enabled=false -de ../route/sh7058-devboard.dsn -do ../route/sh7058-devboard.ses -mp 60 -mt 8
python3 import_route.py
cd .. && kicad-cli pcb drc --refill-zones --save-board --schematic-parity sh7058-devboard.kicad_pcb
python3 gen/jlc_bom.py   # after: kicad-cli pcb export pos --format csv --units mm --side front -o fab/sh7058-devboard-revD-pos.csv sh7058-devboard.kicad_pcb
```
These are heavy jobs, especially routing and `kicad-cli pcb render`, which uses every core. On a shared machine, limit
them with `taskset`/`nice`.

**Check the router's output in KiCad.** Freerouting can report "0 violations" while KiCad DRC still finds
board-edge or clearance errors. If that happens, rip up the affected nets and re-route only those.

Firmware:
```sh
cd firmware && export PICO_SDK_PATH=/path/to/pico-sdk
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release && ninja -C build   # gives build/shdev.uf2
test/run_tests.sh                                                             # host unit tests
python3 host/test_shdev.py
```

## Acceptance checks before you call a change done
- ERC shows only two known, intentional items:
  - a pin-to-pin item between U5 VO and the Stamp's 3.3V pin, because the module LDO is disabled;
  - the U12 A8 tie to GND.
- `verify_netlist.py` reports 0 mismatches.
- DRC: 0 errors, 0 unconnected, and schematic parity 0.
- The firmware pin map in `board.h` still matches the netlist, and the firmware tests pass.
- `jlc_bom.py` runs without an assertion.
- If an electrical decision changed, `VALIDATION_revD.md` is updated with its source.

## Still open (needs real hardware)
- **Scope checks:** AUD timing, EXTAL edge time (≤ 8 ns), and the gaps between PROM write cycles.
- **Order of fitting:** JLCPCB fits everything except U1 and U10. Then reflow the SH7058 on a hot plate, then
  hand-solder the Stamp XL.
- **Before ordering:** recheck JLCPCB stock, and check the CPL rotations in JLCPCB's preview.
