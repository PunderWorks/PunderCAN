"""Tests for scripts/stamp_image.py and the stamp report in
count_descriptors.py. Run: python3 -m unittest discover -s scripts/tests"""

import os
import struct
import sys
import tempfile
import unittest
import zlib

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))

import count_descriptors as cd  # noqa: E402
import stamp_image as si  # noqa: E402


def descriptor(board=b"com.punderworks.bridge", sw=(1, 1, 0), vcs=0x2222):
    return (b"PWAppDsc" + bytes([1, 1, 0, 3, *sw, 0]) + struct.pack("<IIII", vcs, 0, 0, 0)
            + board.ljust(48, b"\0"))


def image(size=5000, at=0x200, desc=None):
    """The same bytes as image(kNew, size) in test/test_bootloader, unstamped."""
    data = bytearray((i * 37 + 11) & 0xFF for i in range(size))
    d = desc or descriptor()
    data[at:at + len(d)] = d
    return bytes(data)


class StampTest(unittest.TestCase):
    def test_stamp_writes_size_crc_and_mark(self):
        out = si.stamp(image())
        size, crc, mark = struct.unpack_from("<III", out, 0x200 + 20)
        self.assertEqual(size, 5000)
        self.assertEqual(mark, 0x53544D50)
        zeroed = bytearray(out)
        zeroed[0x200 + 20:0x200 + 28] = bytes(8)
        self.assertEqual(crc, zlib.crc32(bytes(zeroed)))
        # Only those 12 bytes changed.
        diff = [i for i in range(len(out)) if out[i] != image()[i]]
        self.assertTrue(all(0x200 + 20 <= i < 0x200 + 32 for i in diff))

    def test_crc_matches_the_cpp_test(self):
        out = si.stamp(image())
        (crc,) = struct.unpack_from("<I", out, 0x200 + 24)
        # The same bytes give the same CRC in test/test_bootloader
        # (test_crc_matches_stamp_image): the C++ and Python sides agree.
        self.assertEqual(crc, 0x394F0D63)

    def test_stamping_twice_is_the_same(self):
        once = si.stamp(image())
        self.assertEqual(si.stamp(once), once)

    def test_check(self):
        out = si.stamp(image())
        self.assertEqual(si.check(out), (True, "stamped: size 5000, crc 394f0d63"))
        self.assertFalse(si.check(image())[0])  # not stamped
        bad = bytearray(out)
        bad[4000] ^= 1
        self.assertFalse(si.check(bytes(bad))[0])
        self.assertFalse(si.check(out + b"\xff")[0])  # padded after stamping

    def test_needs_exactly_one_descriptor(self):
        with self.assertRaises(si.StampError):
            si.stamp(bytes(4096))
        two = bytearray(image())
        two[0x800:0x800 + 80] = descriptor()
        with self.assertRaises(si.StampError):
            si.stamp(bytes(two))
        self.assertFalse(si.check(bytes(4096))[0])

    def test_count_descriptors_reports_the_stamp(self):
        found = cd.descriptors(si.stamp(image()))
        self.assertEqual(len(found), 1)
        self.assertIn("stamped size 5000", found[0][-1])
        self.assertIn("(ok)", found[0][-1])
        self.assertNotIn("stamped", " ".join(cd.descriptors(image())[0][1:]))

    def test_main_stamps_in_place_and_checks(self):
        with tempfile.TemporaryDirectory() as d:
            path = os.path.join(d, "app.bin")
            with open(path, "wb") as f:
                f.write(image())
            self.assertEqual(si.main([path, "--check"]), 1)
            other = os.path.join(d, "out.bin")
            self.assertEqual(si.main([path, "-o", other]), 0)
            self.assertEqual(si.main([path, "--check"]), 1)  # -o left it alone
            self.assertEqual(si.main([other, "--check"]), 0)
            self.assertEqual(si.main([path]), 0)
            self.assertEqual(si.main([path, "--check"]), 0)
            with open(path, "wb") as f:
                f.write(bytes(100))
            self.assertEqual(si.main([path]), 1)


if __name__ == "__main__":
    unittest.main()
