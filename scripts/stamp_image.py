#!/usr/bin/env python3
"""Stamps an STM32 bridge firmware image for its CAN bootloader
(docs/design.md, "The image CRC"): writes into the app descriptor's
reserved words

  reserved[0]  the image size in bytes
  reserved[1]  CRC-32 (zlib) of the whole image with reserved[0] and
               reserved[1] read as 0
  reserved[2]  0x53544D50 ("STMP")

Run it on the .bin after the build. Never on an ESP32 image: esptool's
appended SHA-256 covers the descriptor.

Usage: scripts/stamp_image.py IMAGE [-o OUT]   stamp (in place by default)
       scripts/stamp_image.py IMAGE --check    exit 1 unless stamped and intact
"""

import argparse
import struct
import sys

import count_descriptors as cd


class StampError(Exception):
    pass


def find_descriptor(data):
    found = cd.descriptors(data)
    if len(found) != 1:
        raise StampError(f"expected one app descriptor, found {len(found)}")
    return found[0][0]


def stamp(data):
    """Returns a stamped copy of the image bytes."""
    out = bytearray(data)
    off = find_descriptor(out)
    at = off + cd.RESERVED
    struct.pack_into("<III", out, at, 0, 0, cd.STAMP)
    crc = cd.image_crc(out, off)
    struct.pack_into("<II", out, at, len(out), crc)
    return bytes(out)


def check(data):
    """(ok, message) for an image that should be stamped."""
    try:
        off = find_descriptor(data)
    except StampError as e:
        return False, str(e)
    st = cd.stamp_status(data, off)
    if st is None:
        return False, "not stamped"
    size, crc, ok = st
    if not ok:
        return False, f"stamp doesn't match: size {size} (file {len(data)}), crc {crc:08x}"
    return True, f"stamped: size {size}, crc {crc:08x}"


def main(argv=None):
    ap = argparse.ArgumentParser()
    ap.add_argument("image")
    ap.add_argument("-o", "--output", help="write here instead of in place")
    ap.add_argument("--check", action="store_true", help="only check the stamp")
    args = ap.parse_args(argv)
    with open(args.image, "rb") as f:
        data = f.read()
    if args.check:
        ok, msg = check(data)
        print(msg, file=sys.stdout if ok else sys.stderr)
        return 0 if ok else 1
    try:
        out = stamp(data)
    except StampError as e:
        print(f"error: {e}", file=sys.stderr)
        return 1
    with open(args.output or args.image, "wb") as f:
        f.write(out)
    print(check(out)[1])
    return 0


if __name__ == "__main__":
    sys.exit(main())
