# Rev C validation (2026-12-02)

Method:
- Checked every net in the KiCad netlist export (`gen/netdump.txt`, with pin functions) against:
  - the SH7058 HW manual (Tables 1.3, 23.13, 27.2, 27.4; Figs 5.9, 23.25);
  - the TXB0108 datasheet (SCES643L), TJA1051 datasheet and "Hardware design with RP2350";
  - layout geometry read back from the routed board through the KiCad API.
- DRC (0 errors / 0 unconnected) only proves the board matches its own rules, not that the design is good.

## Verified correct
| Area | Check | Source |
|---|---|---|
| Programmer-mode pins | A0-19 = PE0-15/PF0-3, D0-7 = PH0-7, CE = PL2 (P1), OE = PL12 (K2), WE = PL9 (L3) | Table 1.3 |
| Unused balls | Renesas' own PROM socket adapter leaves every non-listed pin open ("Other: NC (OPEN)") | Fig 23.25 |
| H-UDI levels | TMS/TDI/TCK/TRST/TDO are VCC (3.3 V) domain, so they go direct to the RP2350, which is correct | Tables 27.2, 27.4 |
| AUD levels | AUD pins are PVCC2 (5 V) domain; AUDRST/AUDMD need VIH >= PVCC2-0.5. TXB0108 + pull-up to 5 V | Tables 27.2, 27.4 |
| Mode/FWE/RES/NMI/HSTBY | VIH = VCC-0.5 (2.8 V): 3.3 V pull-ups are fine; MAX811 5 V into RES is within the 5.8 V max | Table 27.4 |
| CAN RX | PG0/PL11 need 0.7 x PVCC2 = 3.5 V: TJA1051 at 5 V is fine; S (pin 8) = GND = normal mode | Table 27.4, TJA1051 §7.1.1 |
| PLL | PLLCAP to PLLVSS, Rp 200 R from VCC to PLLVCC, CPB 100 n | Fig 5.9 |
| WDTOVF LED | WDTOVF is a PVCC2 output, so the LED from +5V is correct | Table 27.2 |
| TRST | has an internal pull-up; the 10k pull-down overrides it, keeping the TAP in reset (required) | §19.2.5 |
| TXB pulls | AUDRST 100k pull-down satisfies the ">50 kΩ" rule | TXB0108 §8 |
| RP2350 support parts | values per the RP design guide; QSPI, BOOTSEL, RUN, USB 27 R | RP-008280-DS-2 |
| Power order | 3V3 -> MCP100 (+350 ms) -> AP22804 -> +5V -> MAX811 (+140 ms) -> RES. On power-down 5V and 3V3 fall together, with VCCA <= VCCB held | §27.3.1 |

## Problems found
| # | Severity | Problem | Fix |
|---|---|---|---|
| V1 | **High** | **RP2350 regulator routed as signal traces.** VREG_LX: 9 mm of 0.127 mm with 2 vias. DVDD: 48 mm of 0.127 mm. A switching regulator needs a tight, wide L1/C loop (RP datasheet layout section); this will likely be noisy or unstable. | Hand-route and lock VREG_LX/DVDD/VREG_VIN/PGND with wide copper; tight placement per the RP minimal design. |
| V2 | **High** | **RP2350 exposed pad (main GND) has 1 via.** | Use the `_ThermalVias` QFN-80 footprint (3x3 vias). |
| V3 | **High** | **Power traces are 0.127 mm.** Net-class patterns `VBUS`, `+5V_IN`, `AVCC`, `PLLVCC` never matched, because the real net names have a `/` prefix (`/VBUS`). VBUS and +5V_IN carry up to 500 mA over ~30 mm. | Patterns `*VBUS`, `*+5V_IN` etc.; VBUS/+5V_IN at 0.5 mm, DVDD/VREG at 0.4 mm. |
| V4 | **High** | **The RP2350 cannot see the mode switches.** In mode 2 the SH7058 drives the A/D bus, so if firmware drives the PROM bus in the wrong mode there is bus contention. Firmware has no way to check. | Use GPIO46 as an analog mode sense: resistor-weighted sum of FWE, MD2, MD1, MD0 (100k/200k/402k/806k + 10 nF). One ADC read gives the exact mode, and FWE sense is kept. |
| V5 | **High** | **Programmer-mode programming needs a 6 MHz clock** (Table 23.13). The board runs 10 MHz, with a DNP oscillator and solder jumpers as the only way to change it. Programming/erasing at the wrong clock gives wrong flash timing. | GPIO47 (status LED) becomes **RP_CLK**: PIO clock to EXTAL, sysclk 120 MHz gives 10 MHz (/12) for run modes and 6 MHz (/20) for PROM mode, picked automatically from V4. The crystal stays as a solder-jumper fallback. X1, C32 and the status LED are removed. |
| V6 | Medium | **TXB0108 OE tied to 3.3 V.** TI: "OE must be tied to GND through a pulldown resistor and must not be enabled until VCCA and VCCB are fully ramped". 5 V comes up 350 ms after 3.3 V. | OE = PWR_EN through 10k / 1 µF (about 10 ms after 5 V is enabled). |
| V7 | Medium | **SH crystal traces are 17-18 mm with vias** (crystal outside the 5 mm rework ring). The manual says place it as close as possible, with no signals crossing. | Fixed by V5 (EXTAL driven by RP_CLK by default). Crystal is a fallback only. |
| V8 | Medium | **RP2350 crystal routed with vias, 9 mm**, when Y2 sits 5 mm from XIN/XOUT. | Hand-route Y2 on F.Cu. |
| V9 | Low | USB D+/D- 30 mm, not routed as a pair, vias on DM. Full-speed tolerates it. | Hand-route the pair F.Cu from J5 -> U3 -> 27 R -> RP. |
| V10 | Low | No mounting holes. | Add 4 x M3 at the corners. |
| V11 | Low | BOM has no manufacturer/LCSC part numbers. | Add MPNs before ordering. |
| V12 | Info | Inductor L1 polarity: the footprint does not mark which way the dot goes relative to the RP2350. | Check against the RP2350 datasheet layout figure and mark it on silk. |
| V13 | Info | Unverified from datasheets (page not reachable): AP22804AW5 SOT-25 pinout and MCP100 output type. Taken from the KiCad library symbols. | Check before ordering. |

Not a problem: 11 fanout vias that only touch F.Cu (stubs), silk overlaps, lib_footprint_mismatch on the solder jumpers.

## Rev D status (2026-12-02)
| # | Status | What was done |
|---|---|---|
| V1 | Fixed | Regulator copper (L1, CIN, COUT, CFILT/RFILT, F.Cu pours, vias, FB track, inner-layer cutout under LX) copied from Raspberry Pi's RP2350A Minimal R4 layout (MIT; `gen/rp_vreg_ref.json`), rotated 180° about U10 pin 63. Locked. |
| V2 | Fixed | `QFN-80-1EP_10x10mm_P0.4mm_EP3.4x3.4mm_ThermalVias`. |
| V3 | Fixed | Net-class wildcards; new HiCur class (0.5 mm) for VBUS/+5V_IN; Power 0.3 mm incl. DVDD/VREG_AVDD. |
| V4 | Fixed | MODE_SENSE on GPIO46/ADC6: FWE 100k, MD2 200k, MD1 402k, MD0 806k (1 %) + 10 nF. Decoder in `firmware/src/modesense.c` models the 10k straps; 50k-trial Monte Carlo passes. |
| V5 | Fixed | GPIO47 = RP_CLK -> 33 R -> JP2 (bridged) -> EXTAL. 10 MHz run / 6 MHz PROM. JP1 (crystal) open by default. Silk note: a blank RP2350 gives no CPU clock (close XTAL, cut RPCLK). |
| V6 | Fixed | TXB0108 OE = PWR_EN via 10k / 1 µF. |
| V7 | Fixed by V5 | |
| V8 | Improved | Y2 rotated 180° and load caps / XOUT resistor swapped sides so XIN/XOUT no longer cross. |
| V9 | Partly | 27 R pair now sits at the RP2350 pins (reference layout); connector side left to the router. |
| V10 | Fixed | 4 × M3 (NE hole moved to y = -11 because of the mode DIP and FWE shunt). |
| V11 | Open | MPNs still to add before ordering. |
| V12 | Fixed | L1 uses Raspberry Pi's footprint, so pad 1 (dot) = DVDD as in their layout. |
| V13 | Verified | AP22804 SOT-25: 1 OUT, 2 GND, 3 FLG, 4 EN (active high, "A"), 5 IN. MCP100 SOT-23-3: 1 RST (push-pull, active low), 2 VDD, 3 VSS. Both match the schematic. |
