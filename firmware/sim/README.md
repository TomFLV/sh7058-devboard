# Simulator

The firmware's own source files, compiled to run on a PC or in a browser against a model of the board and the
SH7058. It exists so the firmware, the host CLI protocol and the web UI can be exercised, and watched, before any
hardware exists.

**What it is:** `src/main.c`, `board.c`, `prom.c`, `aud.c`, `clk.c`, `proto.c`, `modesense.c` and `crc32.c`,
unmodified, built against stand-in headers (`include/`) for the pico-sdk and TinyUSB calls they use. `sim.c`
implements those calls and the world behind them.

**What it is not:** an emulator of the RP2350. No ARM instructions run, there is no PIO, no real USB stack and no
real timing. A pass here shows that the firmware's logic and the protocol are right against this model. It says
nothing about pad timing, signal integrity, the translators or the real chip. `src/bridge.c` (SCI1 UART) and
`usb_descriptors.c` are not part of it.

## The model (`sim.c`)

| Part | Behaviour |
|---|---|
| Mode switches, MODE_SENSE | The ADC returns the ideal code for the switch setting plus a few counts of noise. |
| Reset | +5 V arrives 350 ms after power-on; the MAX811 releases RES 240 ms after +5 V is up and ~MR (RST_DRV or the RESET button) is released. The SH7058 latches the switches at that moment. |
| Clock | Frequency from the PIO divider `clk.c` programs. Programmer mode only answers at exactly 6 MHz. |
| Programmer mode | Memory read (H'00 / H'05), auto-program (H'40 / H'45, 128 bytes), auto-erase (H'20 H'20 / H'25 H'25), status read (H'71 H'71), busy and end flags on I/O7 and I/O6. Program and erase are refused unless FWE was high at the reset. Data is latched on the rising edge of WE. |
| AUD | RAM-monitor frames as `aud.c` sends them: not-ready, ready flag with command and bus error bits, data low nibble first. Flash is readable, RAM at H'FFFF0000 is read/write, other addresses give a bus error. |
| H-UDI | TAP state machine with IDCODE H'001D200F and BYPASS. |
| Faults | No +5 V, an open data ball, an open address ball, a PC that stops reading. |

The flash starts with a made-up image (a vector table, pseudo-random "code", a marker string, an erased tail). It is
not real firmware.

## Use

- **Tests:** `test/run_tests.sh` builds the firmware with the simulator and runs `test/test_sim.c`, which plays the
  PC: a full 1 MB dump compared byte for byte, erase, program and read-back, AUD, JTAG, the faults and the
  interlocks.
- **Browser:** open `web/index.html?sim` (from `file://` or a local web server) and press **Start simulator**. The
  page talks to the firmware through the same command protocol as to a real board. The panel on the right sets the
  switches and faults, slows the bus down, and shows the pins, a waveform of recent pin changes and a log of what
  the simulated board saw.

## Building the browser file

`web/sim/shdev-sim.js` is a build product that is committed so the page works without a toolchain. Rebuild it
after changing anything in `src/` or `sim/`:

```sh
sh sim/build_wasm.sh        # needs Emscripten (tested with 3.1.69)
```
