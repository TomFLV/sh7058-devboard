# shdev control protocol (USB CDC interface 0), firmware 0.3.0, board rev D

USB device `1209:0001` (pid.codes test PID, lab use only) is a composite of two CDC-ACM ports:

| Interface | Linux | Purpose |
|---|---|---|
| CDC0 "shdev control" | first `/dev/ttyACMn` | this line protocol |
| CDC1 "shdev SCI1 bridge" | second `/dev/ttyACMn` | **raw byte pass-through** to SH7058 SCI1. UART0 TX on GPIO44 → U12 → 1k → PC1/RxD1; RX on GPIO45 ← 10k/20k divider ← PC0/TxD1. Baud follows the host's line coding (or `baud`). The firmware never creates, reads or filters bridge bytes, so it cannot send a Renesas boot-mode command by itself. |

## Framing

* ASCII. One command per line, ending in `\n` or `\r`. At most 320 characters. Fields are separated by spaces.
* Numbers are **hex**, with an optional `0x`. This covers addresses, lengths, data and `reset` ms. Exceptions, both decimal: `baud` and the `nbits` field of `jtag shift`.
* Each command ends with exactly one final line: `OK [payload]` or `ERR <code> <text>`.
  * Some commands send other lines before it: `D …` for data, `# …` for help.
* Commands run one at a time. Wait for `OK`/`ERR` before sending the next one.

## Error codes

| code | meaning |
|---|---|
| 1 | bad arguments (also: AUD command error) |
| 2 | refused: the switches are not in the mode this command needs |
| 3 | refused: not armed. Needed for erase/prog; for reset/clk/aud write when FWE is high in mode 4/6/8; and for JTAG IR loads other than IDCODE/BYPASS/SAMPLE. |
| 4 | refused: RP_CLK is not what the command needs (6 MHz in programmer mode, running for AUD/JTAG), or a requested clock change was refused |
| 5 | timeout: the flash busy flag never ended, or the host stopped reading during a `read` |
| 6 | the flash reported an abnormal end (I/O7=1, I/O6=0) |
| 7 | the AUD never returned a valid Ready flag (nothing answered, or the lines read 1111 because nothing drives them) |
| 8 | address/length outside the MAT (user MAT 0–FFFFF, user-boot MAT 0–1FFF) |
| 9 | unknown command (a known command with the wrong number of arguments is code 1) |
| 10 | the AUD reported a bus error (misaligned access, or a forbidden area) |
| 11 | **busy**: the SH7058 reset has not been released and settled yet. Retry. The host and web retry for 3 s. |
| 12 | **mode not latched**: no reset since the RP2350 booted, or the switches changed since the last reset. Send `reset`. |
| 13 | **floating bus**: the data bus is not driven, so the SH7058 is not answering in programmer mode (no +5V, still in reset, bad contact) |

## Commands

| Command | Response | Notes |
|---|---|---|
| `ver` | `OK shdev <ver> sh7058-devboard revD` | |
| `help` | `# …` lines, then `OK` | |
| `status` | `OK mode=… bits=<FWE MD2 MD1 MD0 or ????> fwe=<0\|1\|-1> adc=<0-4095> err=<counts> latched=<bits at last reset or ????> ready_in_ms=<n, -1 = no reset yet> clk=<Hz> clksel=<auto\|10m\|6m\|off> armed=<0\|1\|2> reset_risky=<0\|1> uptime_ms=<n>` | `mode` is RUN, PROM, UPRG, UBOOT, BOOT, OTHER or UNKNOWN. The mode is decoded from GPIO46 (see below). `armed`: 0 = no, 1 = one action armed, 2 = a prog-only window is open. |
| `reset [ms]` | `OK` / `ERR 3` | Reset cycle; see "Reset cycle" below. `ms` = assert time, hex, default 0xA (10 ms), max 0x1000. |
| `clk auto\|10m\|6m\|off` | `OK` / `ERR 3` | Selects the RP_CLK (GPIO47 → EXTAL) frequency, then runs a reset cycle so the change happens only while RES is asserted. On ERR, the old selection is kept. `auto` = 6 MHz when the switches read PROM, otherwise 10 MHz. Auto is re-checked every 500 ms and applied by a reset cycle, but only when the reset is not risky; it never uses an arm. |
| `read <user\|boot> <addr> <len>` | many `D <addr8> <hex up to 32 B>`, then `OK n=<len> crc32=<8 hex>` | Programmer-mode memory read (H'00 = user MAT, H'05 = user-boot MAT). **Needs the latched mode = PROM with FWE = 0, the switches unchanged, the reset settled, and a 6 MHz clock.** A floating-bus check runs first and every 64 KB; the switches are re-checked every 4 KB. CRC32 is IEEE (zlib). Takes about 21 µs per byte, so the full 1 MB takes about 22 s. If the host accepts nothing for 2 s the read stops with the bus released (`ERR 5`); output is dropped until the next command arrives. |
| `arm I-ACCEPT-FLASH-WRITE` | `OK armed 30 s …` | Arms **one** action for 30 s. `erase`, a `reset`/`clk` that needed arming, an `aud write` with FWE high and a non-allowlisted JTAG IR load each **use it up**. The first `prog` page turns it into a prog-only window for that MAT: each successful page extends the window by 30 s, a failed page closes it, and no other command can use it. The arm is dropped when the host closes the port or USB disconnects. |
| `erase <user\|boot>` | `OK` / `ERR` | Auto-erase H'20 H'20 / H'25 H'25 (whole MAT). **Needs the latched PROM mode with FWE = 1, a 6 MHz clock, a driven bus, and arm.** Can take up to 40 s. |
| `prog <user\|boot> <addr> <256 hex>` | `OK` / `ERR` | Auto-program H'40/H'45 of one 128-byte page. `addr` must be a multiple of 0x80. Same preconditions as `erase`. Pad unused bytes with `ff`. Program each page only once after an erase. All 129 write cycles are spaced tnxtc ≥ 20 µs (Fig. 23.36). |
| `fstatus` | `OK <hex>` | Status-read H'71 H'71 (Table 23.16): **bit7 = 0 normal end / 1 abnormal end**, bit6 command error, bit5 programming error, bit4 erase error, bit1 count exceeded, bit0 invalid address. Needs the latched PROM mode (either FWE state) and a 6 MHz clock. |
| `aud reset` | `OK` | Tests an AUD session start (clocks, AUDRST high), then returns everything to idle. |
| `aud read <b\|w\|l> <addr>` | `OK <value hex>` | AUD RAM-monitor read. One complete session per command: GPIO37 (AUDRST + ~TRST) goes high, the frame runs, then GPIO37 goes low again. Word/long must be aligned. Needs the latched mode RUN/UPRG/UBOOT and a running clock. |
| `aud write <b\|w\|l> <addr> <value>` | `OK` | AUD RAM-monitor write. Same rules as `aud read`, **plus one arm per write when the latched FWE = 1** (modes 6 and 8). |
| `jtag idcode` | `OK <8 hex>` | Clocks 25 TCK with ~TRST low, releases ~TRST, TAP reset, shifts 32 DR bits, then TAP reset and ~TRST low again. Expected value is `001d200f` (SDIDR). Needs the latched mode RUN/UPRG/UBOOT/BOOT (**not PROM**). |
| `jtag shift <ir\|dr> <nbits> <hex>` | `OK <hex>` | Raw shift of 1–256 bits, LSB first. The hex has ceil(nbits/8) bytes, and byte 0 holds bits 0–7. Each command is a fresh session that starts and ends in TAP reset. **Shift-IR passes 32 bits (SDSR[0..15] then SDIR[0..15]). The last 4 bits shifted in become the instruction TS0..TS3 (Table 19.4).** IR shifts need nbits ≥ 4. Only IDCODE (1110), BYPASS (1111) and SAMPLE/PRELOAD (0100) are allowed without arm; EXTEST, CLAMP, HIGHZ, H-UDI interrupt and reserved codes need arm. |
| `baud <n>` | `OK` | Bridge baud rate, decimal, 300–1000000. |

TCK and AUDCK run at about 250 kHz with a 50 % duty cycle. The manual requires TCK slower than Pφ (§19.6); Pφ is at least 6 MHz in any mode here.

## Reset cycle and timing interlocks

The SH7058 latches its operating mode (MD0–2) at reset release, and the mode pins must not change while it runs. The firmware therefore gates every bus, AUD and JTAG operation on its own last reset.

1. **Reset cycle (`reset`, `clk`, auto clock, boot):**
   * GPIO43 RST_DRV goes HIGH: Q1 pulls MAX811 ~MR low and RES is asserted.
   * The clock is set to what the selection wants for the current switches.
   * Wait `ms`.
   * Record the switch reading ("latched").
   * GPIO43 goes LOW (released) and stays driven low.
   * The wait keeps USB and the UART bridge serviced, so a long `reset` does not stall the host.
2. **Ready time:**
   * The SH7058 is considered usable only at max(release, 700 ms after RP2350 boot) + 560 ms + 50 ms. In that formula:
     * 560 ms is the MAX811L reset timeout tRP maximum.
     * 700 ms is twice the ~350 ms MCP100 delay before +5V reaches the MAX811.
     * 50 ms is the programmer-mode setup tbmv ≥ 10 ms, plus margin.
   * Before that, operations return `ERR 11`. After an RP2350 power-on this means about 1.3 s.
   * There is no RES sense line. A press of the board RESET button is not seen by the firmware, though the latch check still holds.
3. **Mode latch:** operations need a firmware reset since boot, and current switches == latched switches. Otherwise they return `ERR 12`.
4. **Risky reset:** if FWE reads high in a CPU-running mode (BOOT/UPRG/UBOOT/OTHER), or the switches are unreadable, the CPU might be writing its own flash.
   * `reset` and `clk` then refuse (`ERR 3`) unless armed, and the arm is used up.
   * The boot reset and auto-clock never use an arm: when the reset is risky they do nothing.
   * The host CLI and web UI ask for a typed confirmation before arming.
5. **Boot:**
   * GPIO43 is not driven until the switches have been read (the 100k pull-down keeps the SH7058 out of reset). Nothing in the start-up code can assert the reset.
   * The same rule applies to every boot, because the firmware cannot reliably tell a power-on from an RP2350-only restart (RUN pin, BOOTSEL reflash, watchdog): the boot reset runs only if it is not risky.
   * If it is risky, GPIO43 is driven low, the clock is restored without a reset, and the mode stays unlatched (`ERR 12`) until an armed `reset`. This also applies to a power-on with FWE high in mode 4/6/8.
   * **Reflashing or resetting the RP2350 stops RP_CLK, and with it the SH7058, for that time.**

## Pin states (rev D: Stamp XL + SN74LVC8T245 U12 + SN74LVC2T45 U13/U14)

| GPIO | Idle state | Notes |
|---|---|---|
| 0–19 A, 20–27 D | input, no pulls, input buffer off (erratum E9) | driven only inside `read`/`erase`/`prog`/`fstatus` |
| 28–30 CE/OE/WE | **output HIGH** | U12 is a fixed, always-enabled A→B buffer, so the SH side (via 1k) gets the same level whether the GPIO is high or high-Z with its 10k pull-up. Driving it removes the dependence on the pull-up. Outside PROM mode PL2/PL9/PL12 are SH port pins; the 1k limits any contention to ≤ 5 mA in either case. |
| 31 AUDCK | output low | 100k pull-down on board |
| 32 AUDSYNC | output high (negated) | 10k pull-up on board |
| 33–36 AUDATA | input, buffer off | **AUD_DIR (42) low = SH→RP.** To drive: AUD_DIR high first, then outputs. To receive: inputs first, then AUD_DIR low. |
| 37 ~TRST + AUDRST | **output low** | TAP and AUD in reset. High only during one AUD or JTAG command. 1k pull-down on board. |
| 38 TCK / 39 TMS / 40 TDI | output low / high / high | |
| 41 TDO | input | |
| 42 AUD_DIR | output low | 100k pull-down on board |
| 43 RST_DRV | output low = released; high = SH7058 in reset | 100k pull-down on board |
| 44/45 | UART0 | |
| 46 | ADC6, single conversions about 22 µs apart, 4 discarded + 32 averaged (one burst ≈ 0.8 ms) | a stable reading needs two bursts that agree |
| 47 RP_CLK | PIO, fast slew, 12 mA | EXTAL edges ≤ 8 ns (Table 27.7) |

## MODE_SENSE decoding

* GPIO46 / ADC6 reads a resistor-weighted sum of the strap nodes: FWE 100k, MD2 200k, MD1 402k, MD0 806k (10 nF to GND).
* The expected 12-bit code for each pattern comes from the exact network, including the 10k strap resistors (`src/modesense.c`):

| bits | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 | 9 | A | B | C | D | E | F |
|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
| ADC | 0 | 285 | 560 | 846 | 1110 | 1398 | 1682 | 1970 | 2188 | 2458 | 2728 | 2998 | 3272 | 3544 | 3822 | 4095 |

* Codes are **≥ 218 counts apart**.
* The firmware takes the nearest code. It rejects the reading (`UNKNOWN`) if that code is more than 80 counts away, so a wrong decode needs an error ≥ 138 counts.
* Error budget, worst case:
  * pin leakage ≤ 1 µA into 53 kΩ: ±66 counts;
  * ADC sample-cap charge sharing (from RIN_ADC ≥ 100 kΩ): ≤ ±8 counts;
  * resistors: about ±25 counts;
  * noise: ±10 counts.
* Simulated (`test/run_tests.sh`):

| Leakage | UNKNOWN | Wrong decodes |
|---|---|---|
| 0.1 µA | 0 | 0 |
| 1 µA (spec max) | 0.5 % | 0 |
| 1.3 µA | 10 % | 0 |
| 3 µA (3× spec) | — | **do occur** |

* The ADC reference is the board +3V3 (the Stamp XL LDO is disabled), so the reading is ratiometric.
* Strap model: 10k pull-up on MD2 and MD1, 10k pull-down on MD0 and FWE. The DIP switches and the J9 shunt short to the rail.

| bits | mode | name |
|---|---|---|
| 0110 | RUN | mode 2 |
| 0011 | PROM | PROM read |
| 1011 | PROM | PROM program/erase |
| 1110 | UPRG | mode 6 |
| 1000 | UBOOT | mode 8 |
| 1100 | BOOT | mode 4, Renesas boot. **Do not use the bridge with a Renesas boot tool unless you intend to erase the chip.** |

## Clock source caveat

* RP_CLK reaches EXTAL through the bridged RPCLK jumper.
* The 10 MHz crystal fallback needs **both** XTAL and XTAL2 closed **and** RPCLK cut. In that configuration:
  * `clk` still reports the RP_CLK frequency, but **the 6 MHz programmer-mode interlock cannot detect the crystal**;
  * the SH7058 runs at 10 MHz;
  * programmer-mode program/erase would run at the wrong clock, so **never program/erase with the crystal fallback fitted.**
* With no RP firmware (blank or BOOTSEL), the SH7058 has no clock unless the fallback is fitted.

## Board straps relevant to programmer mode (no firmware impact)

* NMI is pulled down (10k), as programmer mode requires (Table 1.3).
* PF11 and PF12 are pulled up; PF13 is pulled down.
