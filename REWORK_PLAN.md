# SH7058 dev board, rev A → rev B rework plan

Board purpose (revised): host an SH7058 **pulled from a DDU, still holding Marelli firmware**.
Priority 1 is never losing that flash. Priority 2 is a non-destructive dump. Priority 3 is running and
debugging the original firmware, then our own code.

Sources: HW manual REJ09B0046-0300H (§4, §19, §20, §21, §23, §27, App. A, Tables 1.2/1.3) and
`DDU2xx_H_v47.bin` (static scan). The PCB is not routed yet, so every change below is still cheap.

## Findings that drive the rework

| # | Finding | Source | Consequence for rev A |
|---|---|---|---|
| F1 | **The DDU runs MCU-expanded mode 2** (FWE=0 MD2=1 MD1=1 MD0=0). The firmware loads/stores into CS0 (0x200000–0x209FFF, 0x277000–0x27CFFF) and makes **24 jsr/jmp calls into CS0 (0x2044A8–0x209660)**, so external code memory sits on CS0 (most likely the NOR; the user confirms **no external RAM**). It also references CS1 (0x400000) and CS2 (0x800000). It writes no BSC registers, so it relies on reset defaults. | fw scan, BSC §9 | Rev A forces MD0=1 (single-chip): wrong mode for the firmware. |
| F2 | PVCC1 (ports E/F/H, the bus) must be **3.3 V** in modes 0,1,2,4,6,8 and in programmer mode. It must be **5 V** only in single-chip modes 3,5,7,9. When PVCC1 is 3.3 V, VCC = PVCC1. | Table 4.1, 27.3, 27.4 | Rev A ties PVCC1 to 5 V. |
| F3 | **Programmer mode memory-read** (MD2..0 = 011) reads the user MAT and user-boot MAT byte by byte. No CPU code runs and there is no read protection. With FWE=0 nothing can be erased. | §23.9, Table 23.13/14 | Rev A treats this as a mode to avoid. It is the safest dump path. |
| F4 | Programmer-mode pins are A0–A19 = PE0–15/PF0–3, D0–D7 = PH0–7, CE = PL2, OE = PL12, WE = PL9, and it specifies a **6 MHz** input clock. Port inputs are TTL (VIH 2.2 V) even at PVCC2 = 5 V, so a 3.3 V reader works. | Table 1.3, 27.4 | Rev A has only a 10 MHz crystal. |
| F5 | **Boot mode** does not erase on entry. It erases both MATs as soon as the host sends the programming-state transition command. Its memory-read only works after that erase. | §23.5.1 | It must be the hardest mode to enter by accident. |
| F6 | **AUD RAM-monitor mode** reads and writes any address while the CPU runs. It works in user modes only, not boot or programmer. AUDMD=H selects RAM monitor. AUDRST/AUDMD need VIH ≥ PVCC2−0.5 (4.5 V), so the adapter needs 5 V I/O. Firmware can disable AUD via SYSCR1.AUDSRST or SYSCR2.MSTOP3. **DDU2xx v47 never touches SYSCR1/2/SBYCR.** A WDT power-on reset re-initialises AUD. | §20, 27.4, fw scan | Rev A pulls AUDMD low (branch trace). |
| F7 | **Power sequencing**: VCC/PLLVCC must reach their minimum before PVCC1/PVCC2 rise, and PVCC must go down first. | §27.3.1 Fig 27.1 | Rev A makes 3V3 from 5V, so 5 V comes up first. That is backwards. |
| F8 | PF8 comes out of reset as **WAIT** in expanded mode (PFCRH.PF8MD init = 1). A floating WAIT can stall external accesses. | §21 PFCRH | Rev A leaves PF8 floating. |
| F9 | Mode pins must not change while running. They need ≥30 ms setup (tMDS1) before RES rises. Undefined combinations are not guaranteed. | §4.1, 27.6.2 | Change the mode only with power off. 140 ms supervisor delay is OK. |
| F10 | TRST must be driven low at every reset, whether or not H-UDI is used. H-UDI is boundary scan only. | §19.6 | Rev A's 10k pull-down is correct. |
| F11 | In mode 2, PH15 is **D15 of the data bus**. | Table 1.3, §21 | The user LED sits on a bus line. |

**Ball corrections for `SH7058_repair_reference.md`** (these errors would mislead ring-out):
- TDO is **H1** (not G1). TRST is **J1** (not H1). TMS is **K3** (not J3; J3 is a VCC ball).
- AUDCK is **D1**, AUDATA0–3 are **G1, F1, G2, E1**, AUDMD is **H3**.
- PVCC1 is **C6, C11, D16, F18**. Manual Table 1.2 misprints C11 as V11; V11 is PC0/TxD1.

## Dump paths on this board, in order of preference

1. **Programmer-mode read (PROM mode).** No firmware executes and FWE is low, so the flash cannot be erased.
   Needs about 31 lines at 3.3 V: A0–A19 and D0–D7 on J1, CE/OE/WE on J4. Readers: FT2232H in MPSSE (32 GPIO),
   RP2350B Pico, or Teensy 4.1. The user MAT is readable right after power-up. The user-boot MAT needs command H'05.
   Read each image at least twice and compare MD5s. The manual specifies 6 MHz. Try 10 MHz first (reading is
   harmless), and fall back to the 6 MHz oscillator option if reads are unstable.
   The internal flash holds only part of the firmware. The CS0 external code memory must be dumped separately on the DDU.
2. **AUD RAM monitor** (audprog, FT232R at VCCIO = 5 V) in mode 2 with the firmware running. On the dev board the
   firmware calls into an empty CS0 and will crash. A WDT reset loop would keep resetting AUD, so treat this as second choice.
   It is the main tool for live RAM inspection.
3. **TMTP over CAN** (Marelli's own path). This needs the firmware fully running, which needs the external bus
   devices. Do it on the real DDU.
4. **Never** use Renesas boot mode for reading.

## Rework items

### R1 Mode and flash protection (replaces SW1 logic)
- PVCC1 goes **permanently to +3V3** (new net PVCC1 = +3V3). All needed modes run at 3.3 V: 2, 4, 6, 8 and PROM.
- **FWE** moves off the DIP to a separate 2-pin shunt header, **JP_FWE "FLASH WRITE"**. A 10k pull-down holds it low.
  Add a **red LED "FWE"** that lights when flash is writable.
- **DIP SW1 (3 positions) becomes MD2, MD1, MD0.** The all-off position must be DDU mode 2:
  - MD2: 10k pull-up, switch ON = 0.
  - MD1: 10k pull-up, switch ON = 0.
  - MD0: 10k pull-down, switch ON = 1.

| Mode | FWE shunt | DIP ON | FWE MD2 MD1 MD0 | Use |
|---|---|---|---|---|
| **2 RUN** (DDU native) | off | none | 0 1 1 0 | Default. Flash is hardware-locked. |
| **PROM read** | **off** | MD2+MD0 | 0 0 1 1 | Flash dump. Cannot erase. |
| 6 User program | ON | none | 1 1 1 0 | DDU "ENCP" reflash (TMTP). The firmware may write flash. |
| 8 User boot | ON | MD2+MD1 | 1 0 0 0 | Runs the 8 KB user-boot MAT. |
| 4 Boot (Renesas) | ON | MD1 | 1 1 0 0 | ⚠ The host tool erases ALL flash. |

  All other combinations are unspecified or need PVCC1 = 5 V. Silkscreen: "ONLY THESE 5 ROWS, POWER OFF TO CHANGE".
  Single-chip modes 3/5/7/9 are given up on purpose (5 V bus I/O is not needed).
- Plane change: In2 +3V3 area grows to cover the BGA's top band (PVCC1 balls C6/C11/D16/F18, rows C–F).
  Check that every PVCC2/AVCC via stays inside +5V. PVCC1 decoupling caps move from the +5V corner clusters to +3V3.

### R2 Power sequencing (F7)
- Rails: VBUS → F1 → **+5V_IN** → U5 LDO → **+3V3**.
- **+3V3 → MCP100-300D (push-pull, ~350 ms) → EN of AP22804AW5 load switch: +5V_IN → +5V.**
- **U2 becomes MAX811MEUS-T (4.38 V), monitoring +5V.** RES is released 140 ms after PVCC is good.
  Its push-pull 5 V output into RES is in spec (VIH max 5.8 V).
- The switched +5V feeds PVCC2, AVCC (via FB1), the CAN transceivers, CH340C, the AUD header and all header 5V pins,
  so nothing can back-power the MCU before VCC. When power is removed, 5 V collapses first because the LDO drops out.

### R3 Clock (F4)
- Keep Y1 at 10 MHz (DDU native; boot autobaud is fine at 5–10 MHz).
- Add a **DNP ASE 3.3 V oscillator footprint (6.000 MHz)**. Its output reaches EXTAL through **JP_OSC (open)**.
  The crystal reaches EXTAL through **JP_XTAL (bridged, cut to use the oscillator)**. XTAL stays open in oscillator mode.

### R4 AUD (F6)
- AUDMD becomes a **10k pull-up to +5V** (RAM monitor by default); the adapter can pull it low for branch trace.
  AUDRST keeps its 10k pull-down, so AUD stays held unless an adapter drives it.
- Re-pin J7 for a direct ribbon to an **FT232R breakout at VCCIO = 5 V** (audprog mapping: D1 AUDATA1, D2 AUDATA0,
  D3 AUDSYNC, D4 AUDRST, D5 AUDATA3, D6 AUDCK, D7 AUDATA2), plus a +5V reference and GND.
- Add 47 Ω series resistors on AUDCK and AUDATA0–3 (protection and ringing).

### R5 Bus hygiene (F8, F11)
- 10k pull-ups to +3V3 on **PF8/WAIT** and **PF15/BREQ**.
- **User LED moves off PH15** to a 5 V-domain port pin that is not a bus line (picked during placement, port J/K).
  The anode goes through a **cut-jumper (SolderJumper_2_Bridged)**, which you approved.
- Silkscreen: "PE/PF/PH = 3.3 V I/O" at J1.

### R6 Documentation on the board
- Back silk: the mode table from R1, plus "PROM: A0-19/D0-7 on J1, CE=PL2 OE=PL12 WE=PL9 on J4".

### Kept as is
- 10 MHz Rd=0, PLL filter, VCL 470 nF, TRST pull-down, HSTBY/NMI pull-ups.
- SCI1 ↔ CH340C. It doubles as a sniffer for the DDU's RS232 debug output if it uses SCI1.
- The CAN jumper options (ring out which HCAN pins the DDU uses).
- JTAG 2x5.

### Later / open
- Running the original firmware on the dev board would need an image of the DDU's CS0 code memory (e.g. a NOR on a J1
  mezzanine). Not planned. J1 carries all PE/PF/PH lines and CS0/RD/WRL/WRH/WAIT if that is ever wanted.
- Trace **IN_ENCP (DDU pin 37)** on the stripped board. Expected to drive FWE (mode 2 → 6). If it is a port pin
  instead, strap it on the header.
- Ring out which HCAN pins and SCI channel the DDU uses, and set the JP_CAN0 jumpers to match.

## Execution order (once approved)
1. `design.py`: nets (+5V_IN, PVCC1→+3V3), parts (U8 AP22804, U9 MCP100, U2→MAX811M, JP_FWE, FWE LED, oscillator +
   2 jumpers, pull-ups, AUD resistors, LED move + jumper, J7 re-pin, MD pulls).
2. Regenerate the schematic, run ERC, verify the netlist (expect 0 mismatches).
3. Re-import the netlist into a fresh board. Update `place_fanout.py` (new parts, In2 split, PVCC1 vias to +3V3,
   new silk table).
4. DRC to 0 errors, export the DSN, then route with Freerouting (still waiting for your approval).

---

# Rev C (2026-12-02): integrated debug engine, rework-friendly layout

User requests: room around the CPU for reflow (hot plate, so bottom must be flat), AUD + JTAG hardware on board,
only the pins needed to dump/program broken out. Rev B files kept as `gen/*_revB.py`, `gen/board_revB_routed.kicad_pcb`.

## What changed
- **No breakout headers (J1-J4), no CH340C, no external AUD/JTAG headers.** One USB-C goes to an **RP2350B** (U10)
  that does all four jobs: PROM-mode dump/program, AUD RAM monitor, H-UDI JTAG, and the SCI1 boot-mode UART.
- **Connected CPU balls** (127 of 272): supplies, PE0-15/PF0-3/PH0-7 (PROM A0-19, D0-7), PL2/PL12/PL9 (CE/OE/WE),
  AUD (D1, E1, F1, F2, G1, G2, H2, H3), JTAG (H1, J1, J2, K3, K4), SCI1 (PC0/PC1), CAN (PB10/11, PD13, PG0, PL10/11),
  mode/FWE, RES, NMI, HSTBY, WDTOVF, PF8, PF15, crystal, PLL, VCL. **Unused balls are left open** (user decision;
  manual §"Treatment of unused input pins" recommends fixing them, accepted for a bench board).
- RP2350B GPIO map: 0-19 = A0-A19, 20-27 = D0-D7 (3.3 V direct), 28-30 = CE/OE/WE and 44/45 = UART via **U13 TXB0108**
  (5 V side), 31-37 = AUDCK/SYNC/DATA0-3/RST via **U12 TXB0108** (AUDRST needs ≥ 4.5 V), 38-42 = TCK/TMS/TDI/TDO/TRST
  (3.3 V direct), 43 = reset (BAT54 to ~MR), 46 = FWE sense, 47 = status LED.
- Straps changed for the TXB0108 (needs pulls ≥ 50k on its I/O): AUDRST 100k pull-down; TRST keeps 10k (direct GPIO).
- RP2350 support circuit per "Hardware design with RP2350" (RP-008280-DS-2): AOTA-B201610S3R3-101-T 3.3 µH
  (**polarity dot matters**), 33 Ω + 4.7 µF on VREG_AVDD, 4.7 µF on VREG_VIN and DVDD, 100 nF per supply pin,
  ABM8-272-T3 12 MHz with 15 pF and 1 kΩ on XOUT, 27 Ω USB series, W25Q16 flash, BOOTSEL (1 kΩ on QSPI_SS) and RUN buttons.
- **Layout:** 84 × 52 mm, 4 layers. **Every part on the top side.** Nothing but the SH7058 inside a 31 × 31 mm
  square (silk outline "REWORK ZONE"): 5 mm clear on every side of the BGA body. The BGA decoupling sits in a ring
  just outside and reaches the balls through the planes (vias next to each ball). This is a compromise in decoupling
  quality for reworkability.
- In2: +3V3 under the west half (RP2350 side), under the CPU core and its top band (PVCC1); +5V elsewhere.

## Firmware still to write (RP2350B)
- PROM-mode reader/programmer (FWE stays off for reads), AUD RAM-monitor bit-bang, JTAG (boundary scan / IDCODE),
  USB-CDC bridge to SCI1 for Renesas boot mode. **Until the RP2350 firmware exists it must keep all CPU-facing pins
  as inputs** (default after reset).
