#!/usr/bin/env python3
"""Counts PunderWorks app descriptors in a firmware image, as Amidala and
the updating node will: the magic "PWAppDsc" at a 4-byte-aligned offset,
followed by layout 1 and a NUL-terminated, non-empty board name.

Usage: scripts/count_descriptors.py IMAGE [--expect N]

Prints each descriptor found. With --expect, exits 1 unless exactly N were
found (CI checks an example image has exactly one: the linker kept it, and
the scanner's own code didn't add a second magic).
"""

import argparse
import struct
import sys

MAGIC = b"PWAppDsc"
SIZE = 80


def descriptors(data):
    out = []
    i = data.find(MAGIC)
    while i != -1:
        if i % 4 == 0 and i + SIZE <= len(data):
            d = data[i:i + SIZE]
            layout, hw_major, hw_min, hw_max, sw_major, sw_minor, sw_patch = d[8:15]
            (vcs,) = struct.unpack_from("<I", d, 16)
            board = d[32:80]
            if layout == 1 and board[0] != 0 and b"\0" in board:
                out.append((i, board.split(b"\0")[0].decode(errors="replace"),
                            f"hw {hw_major}.{hw_min}-{hw_max}", f"sw {sw_major}.{sw_minor}.{sw_patch}",
                            f"vcs {vcs:08x}"))
        i = data.find(MAGIC, i + 1)
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("image")
    ap.add_argument("--expect", type=int)
    args = ap.parse_args()
    with open(args.image, "rb") as f:
        found = descriptors(f.read())
    for off, *fields in found:
        print(f"0x{off:x}: " + ", ".join(fields))
    print(f"{len(found)} descriptor(s)")
    if args.expect is not None and len(found) != args.expect:
        print(f"error: expected {args.expect}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
