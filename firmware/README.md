# shdev firmware: SH7058 dev board rev D (Solder Party RP2350 Stamp XL)

The on-board RP2350B does all of the following:
* drives the SH7058 EXTAL clock (GPIO47);
* reads the mode switches (GPIO46 ADC);
* dumps and programs the on-chip flash in programmer (PROM) mode;
* talks AUD RAM-monitor and H-UDI JTAG;
* bridges SCI1 to USB.

| Path | What |
|---|---|
| `src/` | firmware (pico-sdk 2.2.0) |
| `boards/shdev_stampxl.h` | board definition: Stamp XL = RP2350B, 16 MB flash, 12 MHz crystal (module LDO disabled; board +3V3) |
| `PROTOCOL.md` | CDC0 command protocol, error codes, MODE_SENSE table, interlocks |
| `host/shdev.py` | CLI (pyserial): `status`, `reset`, `clk`, `dump user out.bin` (reads twice, compares, refuses dumps that look like a floating bus, stuck data lines or a dead address line unless `--force`), `peek`, `poke`, `idcode`, `raw` (refuses arm/erase/prog) |
| `web/index.html` | Web Serial UI (Chrome/Edge, works from `file://`), no dependencies. Tabs for dumping, debugging and writing, each with a list of what the board still needs. `index.html?sim` runs the firmware in the page with no hardware. |
| `sim/` | simulator: the firmware sources built against a model of the board and the SH7058 (see `sim/README.md`); `web/sim/shdev-sim.js` is its browser build |
| `test/run_tests.sh` | host unit tests (built in a temp dir, non-zero exit on any failure): MODE_SENSE decoder with leakage/ADC model, CRC32, protocol parser, arm state and the JTAG IR allowlist (`test_host.c`); the reset and mode-latch interlocks of `src/board.c` against a simulated board (`test_board.c`, `stubs/`); host CLI parsing, dump plausibility and resynchronisation (`host/test_shdev.py`); the whole firmware end to end against the simulator (`test_sim.c`, Linux); web UI control-port logic, readiness lists and dump checks (`test_web.js`, needs Node.js) |
| `build/shdev.uf2` | built image. Flash it by holding BOOTSEL, plugging in USB, and copying the file to the RP2350 drive. |

## Build
```sh
export PICO_SDK_PATH=$HOME/pico-sdk   # pico-sdk 2.2.0
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
ninja -C build
```

## Typical dump session
1. Power off. Set the DIP to **PROM**: MD2 ON, MD1 OFF, MD0 ON, giving 0011. **Remove the FLASH WRITE shunt (J9).**
2. Power on. The firmware holds the SH7058 in reset, starts 6 MHz (auto), releases it, and becomes ready about 1.3 s after power-on (`ERR 11` until then; the tools retry).
3. Run `host/shdev.py status`. It should say `mode PROM`, `bits 0011`, `latched 0011`, `fwe 0`, `clk 6000000`.
   * If you changed the switches with the power on, `latched` differs. Run `host/shdev.py reset`.
4. Run `host/shdev.py dump user ddu_user.bin`. It takes about 45 s: two passes of about 22 s each.
   * It writes `.bin` and `.sha256` only if both passes match and the data doesn't look like a floating or stuck bus.
   * The firmware also refuses up front (`ERR 13`) if the data bus isn't driven.
5. Run `host/shdev.py dump boot ddu_userboot.bin` for the 8 KB user-boot MAT. A blank MAT is legitimately all FF; use `--force` there.

## Interlocks in one paragraph
* Every bus, AUD or JTAG operation needs a firmware reset since boot whose latched switch state still matches, plus a settled reset: release + 560 ms MAX811 maximum + margin.
* The PROM operations also need a 6 MHz clock and a driven data bus.
* Writes need FWE high plus `arm`. That covers `erase`/`prog`, and `aud write` in modes 6/8. An arm covers one
  action; a `prog` run keeps a prog-only window open. See PROTOCOL.md.
* So does a reset or clock change while FWE is high in a CPU-running mode.
* So does any JTAG instruction other than IDCODE/BYPASS/SAMPLE.
* `raw` in the CLI and web UI can't send `arm`; only the typed-confirmation paths can.
* See PROTOCOL.md for the full rules and pin states.

## Clock
* RP_CLK (GPIO47: fast slew, 12 mA) starts while the SH7058 is held in reset. Clock changes only ever happen inside a reset cycle.
* **With no RP firmware, or while the RP2350 is being reflashed or reset, the SH7058 has no clock.**
* The crystal fallback needs both jumpers XTAL and XTAL2 closed **and** RPCLK cut. The firmware cannot detect it, so **never program/erase with the crystal fallback fitted** (the 6 MHz interlock would be fooled).
