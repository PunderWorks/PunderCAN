#!/usr/bin/env python3
"""
check_ids.py: checks dsdl/punderworks/ and the Rust crate against the ID
register, docs/ids.md.

    python3 scripts/gen_dronecan.py      # fetches pydronecan into the cache
    python3 scripts/check_ids.py

Every PunderWorks type must have a row in the register's "Assigned" table
with the same ID, kind and data type signature, and its ID must lie in its
namespace's block ("Blocks" table). A row with no DSDL file, or two types
sharing an ID, fails too. Since signatures are computed from the DSDL text
(with pydronecan, the same code the generator uses), editing a field of a
registered type fails this check until the register row changes as well,
which is the point: shipped signatures don't change.

The Rust crate (rust/) declares its PunderWorks types by hand, each with a
NAME, ID and SIGNATURE constant. Each one must match its register row too;
the crate may implement fewer types than the register lists.
"""

import argparse
import os
import re
import sys

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
REGISTER = os.path.join(REPO, "docs", "ids.md")
DSDL = os.path.join(REPO, "dsdl", "punderworks")
RUST_TYPES = os.path.join(REPO, "rust", "src", "dronecan", "types", "punderworks")

MESSAGE = "Message"
SERVICE = "Service"


def _table_rows(text, heading):
    """The cells of each body row of the first table under `## heading`."""
    m = re.search(r"^## " + re.escape(heading) + r"\s*$", text, re.M)
    if not m:
        raise ValueError("docs/ids.md has no '## %s' section" % heading)
    rows = []
    in_table = False
    for line in text[m.end():].splitlines():
        if line.startswith("## "):
            break
        if line.startswith("|"):
            in_table = True
            cells = [c.strip() for c in line.strip().strip("|").split("|")]
            rows.append(cells)
        elif in_table:
            break
    # Drop the header and the |---| separator.
    return [r for r in rows[2:]]


def _ranges(cell):
    """'20600–20619' or '200–209, 238–239' to [(20600, 20619)] etc."""
    out = []
    for part in cell.split(","):
        part = part.strip()
        if not part:
            continue
        lo, sep, hi = part.replace("-", "–").partition("–")
        out.append((int(lo), int(hi) if sep else int(lo)))
    return out


def _unquote(cell):
    return cell.strip().strip("`")


def parse_register(text):
    """Returns (blocks, assigned).

    blocks: {namespace: {MESSAGE: [(lo, hi)], SERVICE: [(lo, hi)]}}
    assigned: [(id, kind, full_name, signature)]
    """
    blocks = {}
    for cells in _table_rows(text, "Blocks"):
        ns = _unquote(cells[1])
        if not ns:
            continue  # the reserved row
        blocks[ns] = {MESSAGE: _ranges(cells[2]), SERVICE: _ranges(cells[3])}
    assigned = []
    for cells in _table_rows(text, "Assigned"):
        assigned.append((int(cells[0]), cells[1], _unquote(cells[2]), int(_unquote(cells[3]), 16)))
    return blocks, assigned


def namespace(full_name):
    """punderworks.power.Event -> punderworks.power"""
    return full_name.rsplit(".", 1)[0]


def check(types, blocks, assigned):
    """types: [(full_name, id, kind, signature)] from the DSDL. Returns a list of errors."""
    errors = []
    rows = {name: (dtid, kind, sig) for dtid, kind, name, sig in assigned}

    seen = {}
    for dtid, kind, name, _ in assigned:
        if (kind, dtid) in seen:
            errors.append("%s ID %d is registered twice: %s and %s" % (kind, dtid, seen[(kind, dtid)], name))
        seen[(kind, dtid)] = name

    names = set()
    for name, dtid, kind, sig in types:
        names.add(name)
        row = rows.get(name)
        if row is None:
            errors.append("%s (%s %d) has no row in docs/ids.md" % (name, kind, dtid))
            continue
        if row[0] != dtid or row[1] != kind:
            errors.append("%s: the DSDL says %s %d, docs/ids.md says %s %d" % (name, kind, dtid, row[1], row[0]))
        if row[2] != sig:
            errors.append("%s: signature is 0x%016X, docs/ids.md says 0x%016X. A shipped type's fields "
                          "never change: add a new type instead" % (name, sig, row[2]))
        block = blocks.get(namespace(name))
        if block is None:
            errors.append("%s: namespace %s has no block in docs/ids.md" % (name, namespace(name)))
        elif not any(lo <= dtid <= hi for lo, hi in block[kind]):
            errors.append("%s: %s ID %d is outside the %s block" % (name, kind, dtid, namespace(name)))

    for name in rows:
        if name not in names:
            errors.append("%s is in docs/ids.md but has no DSDL file" % name)
    return errors


_RUST_IMPL = re.compile(
    r"impl\s+(Message|Service)\s+for\s+(\w+)\s*\{(.*?)\n\}", re.S)
_RUST_CONST = re.compile(r"const\s+(NAME|ID|SIGNATURE)\s*:\s*[^=]+=\s*([^;]+);")


def parse_rust(text):
    """Each `impl Message|Service for T { const NAME ...; const ID ...; const SIGNATURE ...; }`
    in Rust source, as (full_name, id, kind, signature). Raises ValueError for an impl missing
    one of the three."""
    out = []
    for kind, rust_name, body in _RUST_IMPL.findall(text):
        consts = dict(_RUST_CONST.findall(body))
        missing = [k for k in ("NAME", "ID", "SIGNATURE") if k not in consts]
        if missing:
            raise ValueError("impl %s for %s has no %s" % (kind, rust_name, ", ".join(missing)))
        name = consts["NAME"].strip().strip('"')
        dtid = int(consts["ID"].replace("_", ""), 0)
        sig = int(consts["SIGNATURE"].replace("_", ""), 0)
        out.append((name, dtid, kind, sig))
    return out


def check_rust(rust_types, assigned):
    """rust_types: [(full_name, id, kind, signature)] from the crate. Returns a list of errors."""
    errors = []
    rows = {name: (dtid, kind, sig) for dtid, kind, name, sig in assigned}
    for name, dtid, kind, sig in rust_types:
        row = rows.get(name)
        if row is None:
            errors.append("rust: %s (%s %d) has no row in docs/ids.md" % (name, kind, dtid))
            continue
        if row[0] != dtid or row[1] != kind:
            errors.append("rust: %s is %s %d, docs/ids.md says %s %d" % (name, kind, dtid, row[1], row[0]))
        if row[2] != sig:
            errors.append("rust: %s signature is 0x%016X, docs/ids.md says 0x%016X"
                          % (name, sig, row[2]))
    return errors


def load_rust_types(root=RUST_TYPES):
    out = []
    for dirpath, _, files in os.walk(root):
        for f in sorted(files):
            if f.endswith(".rs"):
                with open(os.path.join(dirpath, f)) as fh:
                    out.extend(parse_rust(fh.read()))
    return out


def with_ids(parsed):
    """The types that have a data type ID, as (full_name, id, kind, signature). A type without one
    (a file named without an ID, like punderworks.wireless.Peer) is only ever nested in another, has
    no register row, and reaches the wire only through its parent's signature, so it is skipped."""
    out = []
    for t in parsed:
        if t.default_dtid is None:
            continue
        kind = MESSAGE if t.kind == t.KIND_MESSAGE else SERVICE
        out.append((t.full_name, t.default_dtid, kind, t.get_data_type_signature()))
    return out


def load_types(cache):
    sys.path.insert(0, os.path.join(cache, "pydronecan"))
    import dronecan.dsdl as dsdl  # noqa: E402  (from the generator's pinned checkout)
    return with_ids(dsdl.parse_namespaces([DSDL], [os.path.join(cache, "DSDL", "uavcan")]))


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("--cache", default=os.path.join(REPO, ".pio", "dronecan-gen"),
                        help="the generator's clone cache (default .pio/dronecan-gen)")
    args = parser.parse_args()
    cache = os.path.abspath(args.cache)
    if not os.path.isdir(os.path.join(cache, "pydronecan")):
        sys.exit("No pydronecan in %s: run scripts/gen_dronecan.py first" % cache)

    with open(REGISTER) as f:
        blocks, assigned = parse_register(f.read())
    types = load_types(cache)
    rust_types = load_rust_types()
    errors = check(types, blocks, assigned) + check_rust(rust_types, assigned)
    for e in errors:
        print("error: " + e)
    if errors:
        sys.exit(1)
    print("%d types match docs/ids.md (%d of them in the Rust crate)" % (len(types), len(rust_types)))


if __name__ == "__main__":
    main()
