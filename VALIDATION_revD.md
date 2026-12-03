# Rev D validation (2026-12-02)

Rev D was reviewed by three independent reviewers. Each was given only the primary sources and the design files, not the
designer's notes, and every finding had to cite a table or page:

1. **SH7058 side.** Checked against the Renesas HW manual REJ09B0046-0300H Rev 3.00 only.
2. **Every other IC.** Checked against the vendor datasheets.
3. **Firmware.** Checked against the board netlist, the SH7058 manual and the RP2350 datasheet.

The design was then changed (bare RP2350B replaced by the Solder Party RP2350 Stamp XL), and the new parts were
checked against their datasheets as well. ERC/DRC passing proves only that the board matches its own rules. This file
lists what the sources were checked for.

## Confirmed correct (with source)
| Area | Result | Source |
|---|---|---|
| SH7058 ball map | All 272 balls in symbol, footprint and netlist match. Table 1.3 was checked independently against Figure 1.3: 239 balls with numbers, 33 Vss, 4 NC corners. | Table 1.2/1.3, Fig. 1.3 |
| BP-272 footprint | 1.0 mm pitch, 20×20, rows skip I/O/Q/S/X, A1 at top-left in top view, not mirrored. Ø0.50 pads for Ø0.63 balls. | Fig. D.2 (p.1086) |
| Supply balls | 8 VCC + 4 PVCC1 on +3V3, 6 PVCC2 on +5V, AVcc/AVref on AVCC, all Vss on GND, none open. VCC = PVCC1 = 3.3 V with PVCC2 = 5 V is a legal combination for modes 2/4/6/8 and programmer mode. | Tables 1.2, 4.1, 27.3, 27.4 |
| VCL / PLL | 470 nF per VCL ball. Rp 200 Ω, CPB 100 nF, PLLCAP to PLLVSS. | Table 27.1, Fig. 5.9 |
| Programmer-mode bus | A0-19 = PE0-15/PF0-3, D0-7 = PH0-7 (PVCC1, so 3.3 V direct). CE = PL2 (P1), OE = PL12 (K2), WE = PL9 (L3) are PVCC2 Schmitt inputs, so they are driven at 5 V. | Table 1.3, 27.2, 27.4 |
| Mode table | 0110 = mode 2 (all DIP off), 0011/1011 = programmer, 1110 = 6, 1000 = 8, 1100 = 4. | Tables 4.1, 23.1, 23.13 |
| Pin domains | H-UDI = VCC (3.3 V direct). AUD = PVCC2 (5 V via translators). PC0/PC1 SCI1, PB10/11, PD13, PG0, PL10/11 CAN = PVCC2, so the TJA1051T at 5 V is correct both ways. | Table 27.2 |
| MAX811L | 1 GND, 2 RESET, 3 MR, 4 VCC. Trips 4.50-4.75 V over temperature, so RES is only released with PVCC2 ≥ 4.5 V. MR pull-up 10-30 kΩ, MR VIL 0.8 V. | MAX811 datasheet Rev 5 |
| AP7361C-33E-13 | SOT223 "E": 1 IN, 2 GND (tab), 3 OUT. CIN/COUT 4.7 µF. | Diodes AP7361C, ordering table |
| AP22804AW5 | 1 OUT, 2 GND, 3 FLG, 4 EN (active high), 5 IN. | Diodes DS39137 |
| MCP100-300 | SOT-23: 1 RST (push-pull, active low), 2 VDD, 3 VSS; 350 ms. | Microchip DS11187 |
| SN74LVC8T245 | 1 VCCA, 2 DIR, 3-10 A1-8, 11-13 GND, 14-21 B8-B1, 22 OE, 23-24 VCCB. DIR referenced to VCCA. Outputs are Hi-Z when either supply is off. | TI SCES584D |
| SN74LVC2T45 DCU | 1 VCCA, 2 A1, 3 A2, 4 GND, 5 DIR, 6 B2, 7 B1, 8 VCCB. VCC isolation. | TI SCES516N |
| 2N7002 | SOT-23 G1 S2 D3. VGS(th) ≤ 2.5 V, so a 3.3 V gate sinks the 0.25 mA MR pull-up easily. | Diodes 2N7002 |
| Stamp XL pads | 1-30 = GPIO0-29, 31 GND, 32 VBAT, 33 5V, 34 3.3V, 35 D-, 36 D+, 37 SWDIO, 38 SWCLK, 39 RESET, 40 BOOTSEL, 41-58 = GPIO30-47, 59 BAT_STAT, 60 LDO_EN. Taken from the module's own PCB and cross-checked against Solder Party's symbol and the printed pin labels in the 3D model. | solderparty/rp2350_stamp_xl_hw, rp2xxx_stamp_footprints |
| Stamp XL power | ME6211 LDO: EN has a 100k pull-up to VIN; VIN comes from 5V through a Schottky. Abs max VOUT ≤ VIN + 0.3 V, so the module 5V pad is fed from +5V_IN and LDO_EN = GND. The board +3V3 (U5) powers the module through its 3.3V pad, giving one rail with no back-powering between the RP2350 and the SH7058. | module schematic, ME6211 datasheet V20 |
| TJA1051T, USBLC6, USB-C, CAN termination, DIP polarity, LEDs, SH-side straps | Pinouts and circuits match. | reviewer 2 report |
| RP2350 ADC / UART | GPIO40-47 = ADC0-7 on RP2350B (MODE_SENSE = GPIO46 = ADC6). UART0 TX/RX = GPIO44/45 (F2). | RP2350 DS §12.4, Table 3 |

## Defects found and fixed in rev D
| # | Defect | Source | Fix |
|---|---|---|---|
| D1 | PF11/CS1 and PF12/CS2 must be Vcc and PF13/CS3 Vss in programmer mode, but all three were open. | Table 1.3 programmer column (p.20), Fig. 23.25 | 10k pull-up / pull-up / pull-down |
| D2 | NMI must be Vss in programmer mode, but it was pulled up. | Table 1.3 (FP 84) | 10k pull-down (NMI is edge-triggered, so a constant low is harmless in MCU modes) |
| D3 | XTAL must be open (≤ 10 pF) with an external clock, but the crystal and 20 pF stayed on it. | §5.3.2, Fig. 5.6 | Second solder jumper XTAL2 on the XTAL side, open by default |
| D4 | The 10k TRST pull-down loses against the internal pull-up of up to 350 µA (VIL 0.5 V). | Table 27.4 | 1k |
| D5 | The TXB0108 cannot hold AUD levels against the SH7058's AUD pulls of up to 800 µA, and AUDRST needs VIH ≥ 4.5 V. | Table 27.4; TI SCES643L §7.3.5 | Push-pull SN74LVC8T245 (fixed direction) + 2× SN74LVC2T45 for AUDATA with DIR on GPIO42 |
| D6 | GPIO43 (ADC pad, not 5 V tolerant) was pulled above IOVDD + 0.5 by the MAX811's 5 V MR pull-up through the BAT54. | RP2350 Tables 1674/1680; MAX811 | 2N7002 open drain, GPIO drives the gate |
| D7 | Reset threshold 4.38 V (M) is below the PVCC2 minimum of 4.5 V. | Table 27.4; MAX811 | MAX811L (4.50-4.75 V) |
| D8 | AP2112K in SOT-23-5 would dissipate about 0.34 W at the worst-case load. | SH7058 ICC 150 mA max | AP7361C in SOT-223 |
| D9 | U5 and U9 shared one 1 µF input capacitor. | Diodes datasheets | 4.7 µF for U5, its own 1 µF for U9 |
| D10 | TXB0108 unused channels were floating. | TI SCES643L §5.3 | TXBs removed; SN74LVC8T245 unused A8 tied to GND |
| D11 | (bare RP2350B regulator, crystal, flash and USB layout risks V1/V2/V8/V9/V12) | rev C review | Replaced by the Stamp XL module |
| D12 | CE/OE/WE floated, or were pulled low by RP2350 pads during RP reset. | RP2350 §9.3 | 10k pull-ups on the A side; translator outputs pass them as high |
| D13 | PL2/PL9/PL12/PC1 may be SH7058 outputs in MCU modes, so push-pull translators could fight them. | | 1k series on those four outputs |

## Firmware defects (being fixed; see firmware/ and its report)
- **Critical:** the post-reset wait did not cover the MAX811 timeout (140-560 ms) or the +5V delay (350 ms). That could
  start a program burst while RES was still low; two 0x20/0x25 bytes then mean MAT auto-erase.
- **Critical:** the bus could be driven when the switches were changed without a reset (the mode is latched at reset).
- **High:** a floating-bus dump could be saved as "two identical passes".
- **Other items:** reads at 10 MHz, JTAG EXTEST/CLAMP/HIGHZ unprotected, clock changes without reset, AUD write in
  FWE = 1 modes, the mode-sense leakage model, AUD release after use, and documentation errors.

## Firmware 0.3.0: second code review (2026-12-02)
A read of the firmware, host CLI and web UI against PROTOCOL.md found the following; all are fixed in 0.3.0.

| # | Defect | Fix |
|---|---|---|
| F1 | `board_init()` drove RST_DRV high before `main()` decided whether a reset was safe, so an RP2350-only restart reset an SH7058 running with FWE high. The POR flag it relied on could not be shown to distinguish the cases. | RST_DRV is left undriven during start-up. Every boot runs the reset only if it is not risky; otherwise the clock is restored and the mode stays unlatched. `test_board.c` checks that the line is never asserted. |
| F2 | The dump checks looked only at data lines. An open or stuck address ball gives a repeating image that passes two-pass compare and CRC. | Host CLI and web UI flag any address bit that makes no difference (`dead_address_lines`). |
| F3 | `shdev.py raw` checked only the first word, so an embedded newline could carry `arm` and `erase`. | Every command is one line without control characters, checked before anything is sent (CLI and web). |
| F4 | One `arm` covered erase, prog, risky reset, AUD write and JTAG; several did not consume it; it survived a USB disconnect and could revive after the millisecond counter wrapped. | An arm covers one action. A `prog` run converts it to a prog-only window for that MAT. It is dropped on disconnect and cleared on expiry. Boot and auto-clock can never spend it. |
| F5 | `out_line()` looped forever if the host stopped reading, with A0-A19 driven during a `read`. | 2 s stall timeout; the read releases the bus and returns `ERR 5`. |
| F6 | Web UI: a dropped port left the command queue blocked; after an aborted command, late output could be taken as the next reply (also in the CLI). | Pending command is rejected on disconnect or 60 s of silence; both hosts wait for the line to go quiet before the next command. |
| F7 | Device-supplied text was inserted into the page as HTML. | Escaped. |
| F8 | `test/run_tests.sh` had CRLF endings on Windows checkouts and discarded the Python result, so it exited 0 without running anything. | `.gitattributes` keeps `*.sh` LF; the script fails on any error. |
| F9 | MODE_SENSE conversions ran back to back (about 500 kS/s), so both reads of a "stable" check fitted inside one filter time constant. | Conversions are spaced about 22 us apart; one burst is about 0.8 ms. |
| F10 | Auto-program data cycles were 2 us apart. | 20 us: tnxtc applies between the data bytes too (Fig. 23.36). |
| F11 | Smaller items: `ERR 9` for known commands with wrong arguments; any nibble with bit 0 set counted as AUD Ready (a floating bus reads 1111); `clk_set_hz` stopped the clock before validating; a long `reset` stalled USB; ready time wrapped after 24.8 days. | Fixed; see `PROTOCOL.md`. |

Verification: firmware builds with pico-sdk 2.2.0 without warnings in `src/`; `test/run_tests.sh` passes. It
includes `test_sim.c`, which runs the whole firmware (`prom.c`, `aud.c` and `clk.c` included) against the simulated
board and SH7058 in `firmware/sim`. That model was written from the same manual sections as the firmware, so it
checks the logic and the protocol, not the firmware's reading of the manual. None of this has run on hardware.

## Known limits (accepted or not checkable from documents)
- **Unused I/O left open.** In MCU modes (2/4/6/8), 108 port pins and 32 AN pins float until firmware configures
  them. The manual's general precautions ask for unused inputs to be fixed. Programmer mode explicitly allows them
  open (Fig. 23.25). The user chose "leave open" for rework clearance. Running the DDU firmware on this board
  therefore carries some extra supply current and noise risk until that firmware sets its pins.
- **"NC" in the programmer-mode column.** The manual doesn't say whether pins that are still loaded in programmer
  mode count as a violation: H-UDI/AUD pins, CAN RXD into PL11/PB11.
- **TRST VIH.** Printed as "PVCC − 0.5", presumably meaning VCC − 0.5; 3.3 V drive meets that reading.
- **USB VBUS sag.** On a weak USB port +5V can sag below 4.5 V. The MAX811L then holds the SH7058 in reset, which is
  the safe failure; use a powered hub.
- **Needs a scope on real hardware:**
  - AUD timing (which AUDCK edge latches data, ready nibbles);
  - EXTAL edge time (≤ 8 ns, Table 27.7; GPIO47 set to 12 mA fast slew);
  - programmer-mode write-cycle gaps.
- **Assembly order.** Reflow the SH7058 on the hot plate first, then hand-solder the Stamp XL (castellated). The silk
  says so.
- **Before ordering:** MPNs for Y1 (10 MHz, CL to match the 20 pF), F1 and the LEDs (V11).
