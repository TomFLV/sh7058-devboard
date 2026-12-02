"""Offline tests for shdev.py parsing (no device). Run: python3 -m unittest host/test_shdev.py"""
import os, sys, unittest, zlib
sys.path.insert(0, os.path.dirname(__file__))
import shdev


def dlines(data, base=0):
    out = [f"D {base + i:08x} {data[i:i + 32].hex()}" for i in range(0, len(data), 32)]
    return out + [f"OK n={len(data):x} crc32={zlib.crc32(data):08x}"]


class T(unittest.TestCase):
    def test_status(self):
        st = shdev.parse_status("OK mode=PROM bits=0011 fwe=0 adc=846 err=3 clk=6000000 clksel=auto armed=0 uptime_ms=5")
        self.assertEqual((st["mode"], st["bits"], st["fwe"], st["clk"]), ("PROM", "0011", "0", "6000000"))
        with self.assertRaises(shdev.ShdevError):
            shdev.parse_status("ERR 9 unknown command")

    def test_assemble_ok(self):
        data = bytes(range(256)) * 3 + b"\x01\x02\x03"
        self.assertEqual(shdev.assemble(dlines(data, 0x1000), 0x1000, len(data)), data)

    def test_assemble_crc_mismatch(self):
        lines = dlines(b"\xff" * 64)
        lines[0] = lines[0][:-2] + "fe"
        with self.assertRaisesRegex(shdev.ShdevError, "CRC"):
            shdev.assemble(lines, 0, 64)

    def test_assemble_gap_and_short(self):
        lines = dlines(b"\x00" * 96)
        with self.assertRaisesRegex(shdev.ShdevError, "gap"):
            shdev.assemble([lines[0], lines[2], lines[3]], 0, 96)
        with self.assertRaisesRegex(shdev.ShdevError, "length"):
            shdev.assemble(dlines(b"\x00" * 64), 0, 96)

    def test_assemble_err(self):
        with self.assertRaisesRegex(shdev.ShdevError, "ERR 2"):
            shdev.assemble(["D 00000000 00", "ERR 2 refused"], 0, 1)

    def test_crc_matches_firmware(self):  # firmware test checks the same check value
        self.assertEqual(zlib.crc32(b"123456789"), 0xCBF43926)


    def test_assess(self):
        self.assertTrue(shdev.assess(b"\xff" * 4096))                      # floating with pull-ups / blank
        self.assertTrue(shdev.assess(b"\x00" * 4096))
        self.assertTrue(shdev.assess(bytes([0x12, 0x34]) * 2048))          # few distinct values
        stuck = bytes((i * 37) & 0x7F for i in range(4096))               # D7 never set
        self.assertTrue(any("D7=0" in r for r in shdev.assess(stuck)))
        import random
        random.seed(1)
        real = bytes(random.randrange(256) for _ in range(8192)) + b"\xff" * 100000
        self.assertEqual(shdev.assess(real), [])                          # sparse but real: plausible

    def test_check_dump_ready(self):
        ok = {"mode": "PROM", "fwe": "0", "clk": "6000000", "bits": "0011", "latched": "0011"}
        self.assertIsNone(shdev.check_dump_ready(ok))
        self.assertIn("6 MHz", shdev.check_dump_ready(dict(ok, clk="10000000")))
        self.assertIn("reset", shdev.check_dump_ready(dict(ok, latched="0110")))
        self.assertIn("FWE", shdev.check_dump_ready(dict(ok, fwe="1", bits="1011", latched="1011")))


if __name__ == "__main__":
    unittest.main()
