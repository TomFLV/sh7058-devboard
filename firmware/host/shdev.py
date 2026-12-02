#!/usr/bin/env python3
"""shdev host CLI: SH7058 dev board rev D (RP2350B debug engine). Needs pyserial.

  shdev.py status
  shdev.py dump user out.bin          # reads the whole MAT twice, compares, writes .bin + .sha256
  shdev.py peek l FFFF8000            # AUD RAM-monitor read (b/w/l)
  shdev.py poke b FFFF8000 5A
  shdev.py idcode
  shdev.py raw "fstatus"
Port: --port, else $SHDEV_PORT, else the first ttyACM whose USB interface is "shdev control".
"""
import argparse, hashlib, os, sys, time, zlib

MAT_SIZE = {"user": 0x100000, "boot": 0x2000}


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


class Shdev:
    def __init__(self, port):
        import serial
        self.s = serial.Serial(port, 115200, timeout=60)
        self.s.reset_input_buffer()

    def lines(self, cmd):
        self.s.write((cmd + "\n").encode())
        while True:
            ln = self.s.readline().decode(errors="replace").strip()
            if not ln:
                raise ShdevError(f"timeout waiting for reply to {cmd!r}")
            yield ln
            if ln.startswith("OK") or ln.startswith("ERR"):
                return

    def cmd(self, cmd):
        last = list(self.lines(cmd))[-1]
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


def cmd_dump(dev, mat, path):
    st = parse_status(dev.cmd("status"))
    if st.get("mode") != "PROM" or st.get("fwe") != "0":
        raise ShdevError(f"switches read mode={st.get('mode')} fwe={st.get('fwe')}; need PROM with FWE off")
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
    with open(path, "wb") as f:
        f.write(passes[0][0])
    with open(path + ".sha256", "w") as f:
        f.write(f"{passes[0][1]}  {os.path.basename(path)}\n")
    print(f"OK {path}  sha256 {passes[0][1]}  (2 identical passes)")


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--port")
    sub = ap.add_subparsers(dest="op", required=True)
    sub.add_parser("status")
    d = sub.add_parser("dump"); d.add_argument("mat", choices=MAT_SIZE); d.add_argument("out")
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
        elif a.op == "dump":
            cmd_dump(dev, a.mat, a.out)
        elif a.op == "peek":
            print(dev.cmd(f"aud read {a.size} {a.addr}")[3:])
        elif a.op == "poke":
            dev.cmd(f"aud write {a.size} {a.addr} {a.value}"); print("OK")
        elif a.op == "idcode":
            v = int(dev.cmd("jtag idcode")[3:], 16)
            print(f"{v:08x}" + ("  (SH7058 SDIDR, as expected)" if v == 0x001D200F else "  (UNEXPECTED; SH7058 = 001d200f)"))
        elif a.op == "raw":
            for ln in dev.lines(a.line):
                print(ln)
    except ShdevError as e:
        print(f"error: {e}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
