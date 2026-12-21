#!/usr/bin/env python3
"""
gen_dronecan.py: regenerates src/dronecan/, libcanard plus the C code for the
DroneCAN types PunderWorks boards use.

    pip install empy==3.3.4 pexpect
    python3 scripts/gen_dronecan.py

It fetches the pinned commits below, runs dronecan_dsdlc on this repo's
dsdl/punderworks namespace and the standard uavcan namespace, and copies
libcanard plus the generated code for TYPES (and the types they contain) into
src/dronecan/. Never edit that folder by hand: change dsdl/, a pin or TYPES
here and rerun. CI reruns this script and fails if the result differs from
what's committed.

TYPES is the union of what every board needs, so adding a board doesn't need
a regeneration. Boards link with --gc-sections, so unused encoders cost no
flash.
"""

import argparse
import os
import shutil
import subprocess
import sys
import tempfile

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(REPO, "src", "dronecan")
DSDL = os.path.join(REPO, "dsdl", "punderworks")

# name: (url, commit). dronecan_dsdlc expects pydronecan, DSDL and libcanard
# cloned beside it, under these names. The same pins as Amidala's generator.
PINS = {
    "dronecan_dsdlc": ("https://github.com/dronecan/dronecan_dsdlc.git",
                       "431170fa4bfe2212b516b8f33bdc796267907f1c"),
    "pydronecan": ("https://github.com/dronecan/pydronecan.git",
                   "092d09cb9e6b115e262efe4cb42f7b65e6054f26"),
    "DSDL": ("https://github.com/dronecan/DSDL.git",
             "a63c1cb6dc49d3950797f4eb61661f8f9677c0c2"),
    "libcanard": ("https://github.com/dronecan/libcanard.git",
                  "601ed35467e0ac38819df17cd7c918de19f62d58"),
}

# dsdlc adds the types these contain.
TYPES = [
    # Node basics
    "uavcan.protocol.NodeStatus",
    "uavcan.protocol.GetNodeInfo",
    "uavcan.protocol.RestartNode",
    "uavcan.protocol.param.GetSet",
    "uavcan.protocol.param.ExecuteOpcode",
    # Firmware update (docs/design.md, "Later")
    "uavcan.protocol.file.BeginFirmwareUpdate",
    "uavcan.protocol.file.GetInfo",
    "uavcan.protocol.file.Read",
    # Power (DroidPowerSense)
    "uavcan.equipment.power.BatteryInfo",
    "uavcan.equipment.power.CircuitStatus",
    "punderworks.power.Event",
    "punderworks.power.BoardStatus",
    "punderworks.power.Command",
    "punderworks.power.GetBatteryPreset",
    # Audio (Amidala)
    "punderworks.audio.Play",
    "punderworks.audio.Control",
    "punderworks.audio.Status",
    # Safety stop, text commands, serial bridging
    "punderworks.protocol.Safety",
    "punderworks.command.Text",
    "punderworks.serial.Data",
    "punderworks.serial.Credit",
    "punderworks.serial.Configure",
    "punderworks.serial.GetPortInfo",
    # Capabilities API (CAPI) lines
    "punderworks.capi.Exchange",
    # WirelessCAN gateways
    "punderworks.wireless.LinkStatus",
]

LIBCANARD_FILES = ["canard.c", "canard.h", "canard_internals.h"]


def run(cmd, cwd=None):
    subprocess.run(cmd, cwd=cwd, check=True)


def fetch(cache):
    """Checks out every pin under cache/, reusing clones from earlier runs."""
    for name, (url, commit) in PINS.items():
        path = os.path.join(cache, name)
        if not os.path.isdir(os.path.join(path, ".git")):
            run(["git", "init", "-q", path])
            run(["git", "remote", "add", "origin", url], cwd=path)
        have = subprocess.run(["git", "cat-file", "-e", commit + "^{commit}"], cwd=path,
                              capture_output=True).returncode == 0
        if not have:
            run(["git", "fetch", "-q", "--depth", "1", "origin", commit], cwd=path)
        run(["git", "checkout", "-q", "--force", commit], cwd=path)


def check_empy():
    try:
        import em  # noqa: F401
        import pexpect  # noqa: F401  (dronecan_dsdlc imports it)
    except ImportError:
        sys.exit("gen_dronecan.py needs empy 3.3.4 and pexpect: pip install empy==3.3.4 pexpect")
    version = getattr(sys.modules["em"], "__version__", "?")
    if version != "3.3.4":
        sys.exit("gen_dronecan.py needs empy 3.3.4 (found %s): pip install empy==3.3.4" % version)


def generate(cache, gen):
    cmd = [sys.executable, os.path.join(cache, "dronecan_dsdlc", "dronecan_dsdlc.py"), "-O", gen, "-j", "1"]
    for t in TYPES:
        cmd += ["--build", t]
    cmd += [DSDL, os.path.join(cache, "DSDL", "uavcan")]
    subprocess.run(cmd, check=True, stdout=subprocess.DEVNULL)


def copy_tree(cache, gen):
    if os.path.isdir(OUT):
        shutil.rmtree(OUT)
    os.makedirs(OUT)
    for f in LIBCANARD_FILES:
        shutil.copy(os.path.join(cache, "libcanard", f), OUT)
    for sub in ("include", "src"):
        for f in sorted(os.listdir(os.path.join(gen, sub))):
            if f.endswith((".h", ".c")):
                shutil.copy(os.path.join(gen, sub, f), OUT)

    shutil.copy(os.path.join(cache, "libcanard", "LICENSE"), os.path.join(OUT, "LICENSE-libcanard"))
    shutil.copy(os.path.join(cache, "DSDL", "LICENSE"), os.path.join(OUT, "LICENSE-DSDL"))
    # The generator is (L)GPLv3, but its output is MIT under the exception at
    # the top of COPYING; that notice has to travel with the generated code.
    with open(os.path.join(cache, "dronecan_dsdlc", "COPYING")) as f:
        copying = f.read()
    start = copying.index("Exception to the (L)GPL v.3")
    end = copying.index("=====", start)
    with open(os.path.join(OUT, "LICENSE-generated"), "w") as f:
        f.write("Generated by dronecan_dsdlc (" + PINS["dronecan_dsdlc"][1] + ").\n\n")
        f.write(copying[start:end].rstrip() + "\n")

    lines = [
        "# dronecan",
        "",
        "Generated by `scripts/gen_dronecan.py`. Do not edit: change `dsdl/` or the script and rerun it.",
        "",
        "libcanard and the C code for the DroneCAN types PunderWorks boards use. The PunderWorks",
        "types come from this repo's `dsdl/punderworks/`.",
        "",
        "| Source | Commit |",
        "|---|---|",
    ]
    for name, (url, commit) in PINS.items():
        lines.append("| [%s](%s) | `%s` |" % (name, url[:-4], commit))
    lines += ["", "Types (plus the types they contain):", ""]
    lines += ["- `%s`" % t for t in TYPES]
    lines += [
        "",
        "Licences: libcanard and the DSDL definitions are MIT (`LICENSE-libcanard`,",
        "`LICENSE-DSDL`). The generator is (L)GPLv3, but its output is MIT under the",
        "exception in `LICENSE-generated`.",
        "",
    ]
    with open(os.path.join(OUT, "README.md"), "w") as f:
        f.write("\n".join(lines))


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("--cache", default=os.path.join(REPO, ".pio", "dronecan-gen"),
                        help="where to keep the upstream clones (default .pio/dronecan-gen)")
    args = parser.parse_args()

    check_empy()
    cache = os.path.abspath(args.cache)
    os.makedirs(cache, exist_ok=True)
    fetch(cache)
    with tempfile.TemporaryDirectory() as gen:
        generate(cache, gen)
        copy_tree(cache, gen)
    print("Wrote " + os.path.relpath(OUT, REPO))


if __name__ == "__main__":
    main()
