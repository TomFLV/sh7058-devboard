# shdev control protocol (USB CDC interface 0)

USB device `1209:0001` (pid.codes test PID, lab use only) is a composite of two CDC-ACM ports:

| Interface | Linux | Purpose |
|---|---|---|
| CDC0 "shdev control" | first `/dev/ttyACMn` | this line protocol |
| CDC1 "shdev SCI1 bridge" | second `/dev/ttyACMn` | **raw byte pass-through** to SH7058 SCI1 (UART0 on GPIO44/45). Baud follows the host's line coding (or `baud`). The firmware never creates, reads or filters bridge bytes, so it cannot send a Renesas boot-mode command by itself. |

## Framing

* ASCII. One command per line, ending in `\n` or `\r`. At most 320 characters. Fields are separated by spaces.
* Numbers are **hex**, with an optional `0x` (addresses, lengths, data, `reset` ms). Exceptions, both decimal: `baud` and the `nbits` field of `jtag shift`.
* Each command ends with exactly one final line: `OK [payload]` or `ERR <code> <text>`.
  * Some commands send other lines before it: `D …` for data, `# …` for help.
* Commands run one at a time. Wait for `OK`/`ERR` before sending the next one.

## Error codes

| code | meaning |
|---|---|
| 1 | bad arguments |
| 2 | refused: the mode switches (MODE_SENSE) are not in the mode this command needs |
| 3 | refused: not armed |
| 4 | refused: CPU clock is wrong (off, or not 6 MHz for program/erase) |
| 5 | timeout (flash busy flag never ended) |
| 6 | the flash reported an abnormal end (I/O7=1, I/O6=0) |
| 7 | the AUD never returned Ready |
| 8 | address/length outside the MAT (user MAT 0–FFFFF, user-boot MAT 0–1FFF) |
| 9 | unknown command |
| 10 | the AUD reported a bus error (misaligned access, or a forbidden area) |

## Commands

| Command | Response | Notes |
|---|---|---|
| `ver` | `OK shdev <ver> sh7058-devboard revD` | |
| `help` | `# …` lines, then `OK` | |
| `status` | `OK mode=<RUN\|PROM\|UPRG\|UBOOT\|BOOT\|OTHER\|UNKNOWN> bits=<FWE MD2 MD1 MD0 or ????> fwe=<0\|1\|-1> adc=<0-4095> err=<counts> clk=<Hz> clksel=<auto\|10m\|6m\|off> armed=<0\|1> uptime_ms=<n>` | Mode is decoded from GPIO46 (see below) |
| `clk auto\|10m\|6m\|off` | `OK` | Sets the clock on GPIO47 → EXTAL, then **pulses reset (20 ms)** so the SH7058 never keeps running on a changed clock. `auto` = 6 MHz when the switches read PROM, otherwise 10 MHz. Auto is re-checked every 500 ms. |
| `reset [ms]` | `OK` | Pulls ~MR low for `ms` (hex, default 0xA = 10 ms, max 0x1000). The MAX811 then holds RES about 140 ms longer. |
| `read <user\|boot> <addr> <len>` | many `D <addr8> <hex up to 32 B>`, then `OK n=<len> crc32=<8 hex>` | Programmer-mode memory read (H'00 = user MAT, H'05 = user-boot MAT). **Needs mode = PROM with FWE = 0.** Mode is checked again every 4 KB; if it changes, the reply is `ERR 2`. CRC32 is IEEE (zlib). About 21 µs per byte, so the full 1 MB takes about 22 s. |
| `arm I-ACCEPT-FLASH-WRITE` | `OK armed for 30 s, one operation` | Arms program/erase for 30 s. `erase` uses up the arm. A run of `prog` pages can use the same 30 s window. |
| `erase <user\|boot>` | `OK` / `ERR` | Auto-erase H'20 H'20 / H'25 H'25 (whole MAT). **Needs PROM + FWE = 1 + clk = 6 MHz + armed.** Can take up to 40 s. |
| `prog <user\|boot> <addr> <256 hex>` | `OK` / `ERR` | Auto-program H'40/H'45 of one 128-byte page. `addr` must be a multiple of 0x80. Same preconditions as `erase`. Pad unused bytes with `ff`. Program each page only once after an erase. |
| `fstatus` | `OK <hex>` | Status-read H'71 H'71: bit7 normal end, bit6 command error, bit5 program error, bit4 erase error, bit1 count exceeded, bit0 invalid address. Needs PROM (either FWE state). |
| `aud reset` | `OK` | Clocks AUDCK, then releases AUDRST (it is held low while idle). Needs mode RUN/UPRG/UBOOT and the clock running. |
| `aud read <b\|w\|l> <addr>` | `OK <value hex>` | AUD RAM-monitor read. Word/long accesses must be aligned. |
| `aud write <b\|w\|l> <addr> <value>` | `OK` | AUD RAM-monitor write. |
| `jtag idcode` | `OK <8 hex>` | TRST high, TAP reset, shift 32 DR bits. Expected value is `001d200f` (SDIDR, section 19). TRST then goes low again and the pins are released. |
| `jtag shift <ir\|dr> <nbits> <hex>` | `OK <hex>` | Raw shift of 1–256 bits, LSB first. The hex has ceil(nbits/8) bytes, and byte 0 holds bits 0–7. Starts from a fresh TAP reset and ends in Run-Test/Idle. The SH7058 IR is 4 bits. |
| `baud <n>` | `OK` | Bridge baud rate, decimal, 300–1000000. A CDC1 line-coding change from the host also sets it. |

## MODE_SENSE decoding

* GPIO46 / ADC6 reads a resistor-weighted sum of the strap nodes: FWE 100k, MD2 200k, MD1 402k, MD0 806k (10 nF to GND).
* The expected 12-bit code for each pattern comes from the exact network, including the 10k strap resistors (`src/modesense.c`):

| bits | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 | 9 | A | B | C | D | E | F |
|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
| ADC | 0 | 285 | 560 | 846 | 1110 | 1398 | 1682 | 1970 | 2188 | 2458 | 2728 | 2998 | 3272 | 3544 | 3822 | 4095 |

* The firmware takes the nearest code.
  * It rejects the reading (`UNKNOWN`) if that code is more than 80 counts away. Codes are at least 218 apart.
  * Before any bus access it needs two matching reads, 200 µs apart.
* Mode table:

| bits | mode | name |
|---|---|---|
| 0110 | RUN | mode 2 |
| 0011 | PROM | PROM read |
| 1011 | PROM | PROM program/erase |
| 1110 | UPRG | mode 6 |
| 1000 | UBOOT | mode 8 |
| 1100 | BOOT | mode 4, Renesas boot. The firmware does nothing special here. **Do not use the bridge with a Renesas boot tool unless you intend to erase the chip.** |

## Safety interlocks (all in firmware)

1. At boot, every pin facing the SH7058 is an input with pulls disabled and the input buffer off (RP2350 erratum E9). Exceptions:
   * GPIO43 reset: high-Z, except while pulsing.
   * GPIO47 clock.
   * UART0.
2. The A/D/CE/OE/WE bus is driven only inside `read`/`erase`/`prog`/`fstatus`, after a stable PROM decode, and is released before the reply.
3. `erase`/`prog` additionally need FWE = 1, a 6 MHz clock and the arm token. `read` needs FWE = 0.
4. AUD pins are driven only in RUN/UPRG/UBOOT. While idle, AUDRST is held low (AUD in reset).
5. JTAG leaves TRST low when it finishes (the board's 10k pull-down also holds it low).
