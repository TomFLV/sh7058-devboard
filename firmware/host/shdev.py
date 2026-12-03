#!/usr/bin/env python3
"""shdev host CLI: SH7058 dev board rev D (RP2350B debug engine). Needs pyserial.

  shdev.py status
  shdev.py dump user out.bin          # reads the whole MAT twice, compares, writes .bin + .sha256
  shdev.py peek l FFFF8000            # AUD RAM-monitor read (b/w/l)
  shdev.py poke b FFFF8000 5A
  shdev.py idcode
  shdev.py reset                      # firmware reset; asks for typed confirmation if FWE is high in mode 4/6/8
  shdev.py clk auto|10m|6m|off
  shdev.py raw "fstatus"              # raw refuses arm/erase/prog: no destructive path without confirmation
Port: --port, else $SHDEV_PORT, else the first ttyACM whose USB interface is "shdev control".
"""
import argparse, hashlib, math, os, sys, time, zlib

MAT_SIZE = {"user": 0x100000, "boot": 0x2000}
ARM_TOKEN = "I-ACCEPT-FLASH-WRITE"
RAW_FORBIDDEN = ("arm", "erase", "prog")


class ShdevError(Exception):
    pass


def parse_status(line):
    """'OK mode=PROM bits=0011 ...' -> dict"""
    if not line.startswith("OK "):
        raise ShdevError(line)
    return dict(kv.split("=", 1) for kv in line[3:].split() if "=" in kv)


def parse_data_line(line):
    """'D 0001f000 a1b2...' -> (addr, bytes)"""
    _, a, h = line.split(" ", 2)
    return int(a, 16), bytes.fromhex(h)


def assemble(lines, base, length):
    """Turn D-lines + final OK line into bytes; check addresses, length and CRC."""
    buf = bytearray()
    final = None
    for ln in lines:
        if ln.startswith("D "):
            a, d = parse_data_line(ln)
            if a != base + len(buf):
                raise ShdevError(f"address gap: got {a:x}, expected {base + len(buf):x}")
            buf += d
        elif ln.startswith("OK") or ln.startswith("ERR"):
            final = ln
    if final is None or not final.startswith("OK"):
        raise ShdevError(final or "no final line")
    kv = dict(x.split("=") for x in final.split()[1:])
    if len(buf) != length or int(kv["n"], 16) != length:
        raise ShdevError(f"length {len(buf):x} != {length:x}")
    if int(kv["crc32"], 16) != zlib.crc32(buf):
        raise ShdevError(f"CRC mismatch: device {kv['crc32']} host {zlib.crc32(buf):08x}")
    return bytes(buf)


def dead_address_lines(data):
    """Address bits that make no difference: data[i] == data[i ^ (1 << k)] for every i.

    An open or stuck address ball on the BGA returns the same half of the MAT twice. Both passes then match and
    the CRC is consistent, so only this check can tell. Real firmware never repeats like that. The length must
    be a power of two (both MATs are)."""
    n = len(data)
    if n < 2 or n & (n - 1):
        return []
    dead = []
    for k in range(n.bit_length() - 1):
        step = 1 << k
        if all(data[j:j + step] == data[j + step:j + 2 * step] for j in range(0, n, 2 * step)):
            dead.append(k)
    return dead


def assess(data):
    """Reasons a dump looks like a faulty bus rather than real flash contents (empty list = plausible)."""
    reasons = []
    if not data:
        return ["empty"]
    hist = [0] * 256
    for b in data:
        hist[b] += 1
    distinct = sum(1 for h in hist if h)
    if distinct == 1:
        reasons.append(f"every byte is 0x{data[0]:02x} (floating/undriven bus, or a blank MAT)")
    elif distinct < 16:
        reasons.append(f"only {distinct} distinct byte values")
    if distinct > 1:
        orv = andv = data[0]
        for b in data:
            orv |= b
            andv &= b
        stuck = [f"D{i}={1 if andv >> i & 1 else 0}" for i in range(8) if (orv ^ andv) >> i & 1 == 0]
        if stuck:
            reasons.append("data line(s) never change: " + ", ".join(stuck))
        dead = dead_address_lines(data)
        if dead:
            reasons.append("address line(s) have no effect, the image repeats: " + ", ".join(f"A{k}" for k in dead))
    return reasons


def entropy(data):
    hist = [0] * 256
    for b in data:
        hist[b] += 1
    n = len(data)
    return -sum(h / n * math.log2(h / n) for h in hist if h)


def check_dump_ready(st):
    """Return None if the status allows a programmer-mode read, else the reason."""
    if st.get("mode") != "PROM" or st.get("fwe") != "0":
        return f"switches read mode={st.get('mode')} fwe={st.get('fwe')}; need PROM with FWE off"
    if st.get("clk") != "6000000":
        return f"clock is {st.get('clk')} Hz; programmer mode needs 6 MHz (clk auto or clk 6m)"
    if st.get("latched") != st.get("bits"):
        return f"switches {st.get('bits')} differ from those latched at the last reset ({st.get('latched')}): run 'reset'"
    return None


def find_port():
    if os.environ.get("SHDEV_PORT"):
        return os.environ["SHDEV_PORT"]
    from serial.tools import list_ports
    for p in list_ports.comports():
        if p.vid == 0x1209 and p.pid == 0x0001 and (p.interface or "").startswith("shdev control"):
            return p.device
    for p in list_ports.comports():  # fallback: lowest-numbered interface of the device
        if p.vid == 0x1209 and p.pid == 0x0001 and (p.location or "").endswith(".0"):
            return p.device
    raise ShdevError("shdev not found (use --port)")


def check_command(cmd):
    """One call sends exactly one command line: no control characters, so nothing can be smuggled in after it."""
    if not cmd.strip() or any(ord(c) < 0x20 or ord(c) == 0x7F for c in cmd):
        raise ShdevError("command must be one non-empty line without control characters")
    return cmd


class Shdev:
    RESYNC_QUIET_S = 0.5       # the device is idle once it has sent nothing for this long
    RESYNC_MAX_S = 120         # an abandoned 1 MB read keeps streaming for about a minute

    def __init__(self, port):
        import serial
        self.s = serial.Serial(port, 115200, timeout=60)
        self.dirty = True      # unknown state on connect: drain before the first command

    def _resync(self):
        """Discard whatever an abandoned command is still sending, so replies cannot be attributed to the wrong
        command."""
        old, self.s.timeout = self.s.timeout, self.RESYNC_QUIET_S
        try:
            end = time.time() + self.RESYNC_MAX_S
            while self.s.read(4096):
                if time.time() > end:
                    raise ShdevError("device keeps sending; cannot resynchronise")
        finally:
            self.s.timeout = old
        self.dirty = False

    def lines(self, cmd):
        check_command(cmd)
        if self.dirty:
            self._resync()
        self.dirty = True      # stays set if the caller stops before the final line, or on timeout
        self.s.write((cmd + "\n").encode())
        while True:
            ln = self.s.readline().decode(errors="replace").strip()
            if not ln:
                raise ShdevError(f"timeout waiting for reply to {cmd!r}")
            if ln.startswith("OK") or ln.startswith("ERR"):
                self.dirty = False
                yield ln
                return
            yield ln

    def cmd(self, cmd, busy_wait_s=3.0):
        end = time.time() + busy_wait_s
        while True:
            last = list(self.lines(cmd))[-1]
            if last.startswith("ERR 11 ") and time.time() < end:   # SH7058 still coming out of reset
                time.sleep(0.2)
                continue
            if last.startswith("ERR"):
                raise ShdevError(last)
            return last

    def read(self, mat, addr, length, progress=None):
        out = []
        for ln in self.lines(f"read {mat} {addr:x} {length:x}"):
            out.append(ln)
            if progress and ln.startswith("D ") and len(out) % 512 == 0:
                progress(len(out) * 32)
        return assemble(out, addr, length)


def cmd_dump(dev, mat, path, force=False):
    st = parse_status(dev.cmd("status"))
    why = check_dump_ready(st)
    if why:
        raise ShdevError(why)
    if int(st.get("ready_in_ms", "0")) > 0:
        time.sleep(int(st["ready_in_ms"]) / 1000 + 0.05)
    n = MAT_SIZE[mat]
    passes = []
    for i in (1, 2):
        t = time.time()
        data = dev.read(mat, 0, n, lambda k: print(f"\r  pass {i}: {k * 100 // n:3d} %", end="", file=sys.stderr))
        h = hashlib.sha256(data).hexdigest()
        print(f"\r  pass {i}: {len(data)} bytes in {time.time() - t:.1f} s  sha256 {h}", file=sys.stderr)
        passes.append((data, h))
    if passes[0][1] != passes[1][1]:
        bad = next(i for i, (a, b) in enumerate(zip(passes[0][0], passes[1][0])) if a != b)
        with open(path + ".pass1", "wb") as f:
            f.write(passes[0][0])
        with open(path + ".pass2", "wb") as f:
            f.write(passes[1][0])
        raise ShdevError(f"passes DIFFER (first at {bad:#x}); both saved as {path}.pass1/.pass2. Check contacts/clock.")
    data, h = passes[0]
    bad = assess(data)
    if bad:
        print("!" * 72 + "\nWARNING: this dump does NOT look like real flash contents:", file=sys.stderr)
        for r in bad:
            print("  - " + r, file=sys.stderr)
        print(f"  (entropy {entropy(data):.2f} bits/byte)\n" + "!" * 72, file=sys.stderr)
        if not force:
            with open(path + ".suspect", "wb") as f:
                f.write(data)
            raise ShdevError(f"refused to save as good; raw data kept in {path}.suspect (use --force only if the "
                             f"MAT really is blank; a repeating image means a bad address-ball joint)")
    with open(path, "wb") as f:
        f.write(data)
    with open(path + ".sha256", "w") as f:
        f.write(f"{h}  {os.path.basename(path)}" + ("  # FORCED: failed plausibility check" if bad else "") + "\n")
    print(f"OK {path}  sha256 {h}  (2 identical passes, entropy {entropy(data):.2f} bits/byte)"
          + ("  [FORCED, see warnings]" if bad else ""))


def confirm_typed(phrase):
    try:
        got = input(f"Type exactly '{phrase}' to continue: ")
    except EOFError:
        return False
    return got.strip() == phrase


def cmd_resetlike(dev, line):
    try:
        dev.cmd(line)
    except ShdevError as e:
        if not str(e).startswith("ERR 3 "):
            raise
        print("FWE is HIGH in a CPU-running mode (4/6/8): a reset/clock change could interrupt the SH7058 while it "
              "writes its own flash.", file=sys.stderr)
        if not confirm_typed("RESET WITH FWE HIGH"):
            raise ShdevError("not confirmed")
        dev.cmd("arm " + ARM_TOKEN)
        dev.cmd(line)
    print("OK")


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--port")
    sub = ap.add_subparsers(dest="op", required=True)
    sub.add_parser("status")
    d = sub.add_parser("dump"); d.add_argument("mat", choices=MAT_SIZE); d.add_argument("out")
    d.add_argument("--force", action="store_true", help="save even if the dump fails the plausibility checks")
    rs = sub.add_parser("reset"); rs.add_argument("ms", nargs="?", default="a")
    ck = sub.add_parser("clk"); ck.add_argument("sel", choices=["auto", "10m", "6m", "off"])
    p = sub.add_parser("peek"); p.add_argument("size", choices="bwl"); p.add_argument("addr")
    q = sub.add_parser("poke"); q.add_argument("size", choices="bwl"); q.add_argument("addr"); q.add_argument("value")
    sub.add_parser("idcode")
    r = sub.add_parser("raw"); r.add_argument("line")
    a = ap.parse_args(argv)
    try:
        dev = Shdev(a.port or find_port())
        if a.op == "status":
            st = parse_status(dev.cmd("status"))
            for k, v in st.items():
                print(f"{k:10} {v}")
            if st.get("fwe") == "1":
                print("WARNING: FWE is HIGH - flash is writable", file=sys.stderr)
            if st.get("latched") != st.get("bits"):
                print("NOTE: switches differ from the mode latched at the last reset - run 'reset'", file=sys.stderr)
            print("NOTE: the clock shown is RP_CLK. If the XTAL+XTAL2 jumpers are closed and RPCLK is cut, the "
                  "SH7058 runs from the 10 MHz crystal and the 6 MHz interlock cannot see it.", file=sys.stderr)
        elif a.op == "dump":
            cmd_dump(dev, a.mat, a.out, a.force)
        elif a.op == "reset":
            cmd_resetlike(dev, f"reset {a.ms}")
        elif a.op == "clk":
            cmd_resetlike(dev, f"clk {a.sel}")
        elif a.op == "peek":
            print(dev.cmd(f"aud read {a.size} {a.addr}")[3:])
        elif a.op == "poke":
            dev.cmd(f"aud write {a.size} {a.addr} {a.value}"); print("OK")
        elif a.op == "idcode":
            v = int(dev.cmd("jtag idcode")[3:], 16)
            print(f"{v:08x}" + ("  (SH7058 SDIDR, as expected)" if v == 0x001D200F else "  (UNEXPECTED; SH7058 = 001d200f)"))
        elif a.op == "raw":
            if check_command(a.line).split()[0].lower() in RAW_FORBIDDEN:
                raise ShdevError("raw refuses arm/erase/prog: use the web UI (typed confirmation) for flash writes")
            for ln in dev.lines(a.line):
                print(ln)
    except ShdevError as e:
        print(f"error: {e}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
