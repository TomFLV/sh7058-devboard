# shdev firmware: SH7058 dev board rev D (RP2350B)

The on-board RP2350B does all of the following:
* drives the SH7058 EXTAL clock (GPIO47);
* reads the mode switches (GPIO46 ADC);
* dumps and programs the on-chip flash in programmer (PROM) mode;
* talks AUD RAM-monitor and H-UDI JTAG;
* bridges SCI1 to USB.

| Path | What |
|---|---|
| `src/` | firmware (pico-sdk 2.2.0) |
| `boards/shdev_rp2350b.h` | board definition: RP2350B, 2 MB W25Q16, 12 MHz crystal |
| `PROTOCOL.md` | CDC0 command protocol, error codes, MODE_SENSE table, interlocks |
| `host/shdev.py` | CLI (pyserial): `status`, `dump user out.bin` (reads twice and compares), `peek`, `poke`, `idcode`, `raw` |
| `web/index.html` | Web Serial UI (Chrome/Edge, works from `file://`), no dependencies |
| `test/run_tests.sh` | host unit tests: MODE_SENSE decoder, CRC32, protocol parser and interlocks (mock board), host CLI parsing |
| `build/shdev.uf2` | built image. Flash it by holding BOOTSEL, plugging in USB, and copying the file to the RP2350 drive. |

## Build (Atlas)
```sh
export PICO_SDK_PATH=$HOME/pico-sdk   # pico-sdk 2.2.0
taskset -c 0-7 nice -n 19 cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
taskset -c 0-7 nice -n 19 ninja -C build -j8      # never more: see atlas-heavy-jobs
```

## Typical dump session
1. Power off. Set the DIP to **PROM**: MD2 ON, MD1 OFF, MD0 ON, giving 0011. **Remove the FLASH WRITE shunt (J9).**
2. Power on and run `host/shdev.py status`.
   * It should say `mode PROM`, `bits 0011`, `fwe 0`, `clk 6000000`.
   * The clock switches to 6 MHz by itself and pulses reset.
3. Run `host/shdev.py dump user ddu_user.bin`. It takes about 45 s: two passes of about 22 s each. It writes `.bin` and `.sha256` only if both passes match.
4. Run `host/shdev.py dump boot ddu_userboot.bin` for the 8 KB user-boot MAT.

## Clock behaviour
* RP_CLK starts first thing in `main()`. The SH7058 RES releases about 490 ms after 3V3, so the clock is stable long before that.
* The firmware then pulses reset once anyway.
* **With no RP firmware (blank or BOOTSEL), the SH7058 has no clock** unless the crystal solder jumper is fitted. This is intended.
