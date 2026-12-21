"""Tests for scripts/check_ids.py. Run: python3 -m unittest discover -s scripts/tests"""

import os
import sys
import unittest

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))

import check_ids as c  # noqa: E402

REGISTER = """
# Register

## Blocks

| Family | Namespace | Messages | Services |
|---|---|---|---|
| Power | `punderworks.power` | 20600–20619 | 218–223 |
| Serial | `punderworks.serial` | 20640–20659 | 228–231 |
| Reserved | | 20720–20789, 20800–20999 | 200–209, 238–239 |

Some text.

## Assigned

| ID | Kind | Type | Signature | Since |
|---|---|---|---|---|
| 20600 | Message | `punderworks.power.Event` | `0x50A52C45A5503BD1` | v1 |
| 220 | Service | `punderworks.power.Command` | `0x53372AA63BFFA665` | v1 |

## Used upstream (avoid)
"""

EVENT = ("punderworks.power.Event", 20600, c.MESSAGE, 0x50A52C45A5503BD1)
COMMAND = ("punderworks.power.Command", 220, c.SERVICE, 0x53372AA63BFFA665)


class ParseTest(unittest.TestCase):
    def test_blocks_skip_the_reserved_row(self):
        blocks, _ = c.parse_register(REGISTER)
        self.assertEqual(sorted(blocks), ["punderworks.power", "punderworks.serial"])
        self.assertEqual(blocks["punderworks.power"][c.MESSAGE], [(20600, 20619)])
        self.assertEqual(blocks["punderworks.power"][c.SERVICE], [(218, 223)])

    def test_assigned_rows(self):
        _, assigned = c.parse_register(REGISTER)
        self.assertEqual(assigned, [
            (20600, c.MESSAGE, "punderworks.power.Event", 0x50A52C45A5503BD1),
            (220, c.SERVICE, "punderworks.power.Command", 0x53372AA63BFFA665),
        ])

    def test_ranges(self):
        self.assertEqual(c._ranges("200–209, 238–239"), [(200, 209), (238, 239)])
        self.assertEqual(c._ranges("200-209"), [(200, 209)])
        self.assertEqual(c._ranges("221"), [(221, 221)])

    def test_missing_section(self):
        with self.assertRaises(ValueError):
            c.parse_register("## Blocks\n")

    def test_real_register_parses(self):
        with open(c.REGISTER) as f:
            blocks, assigned = c.parse_register(f.read())
        self.assertIn("punderworks.power", blocks)
        # The frozen DroidPowerSense types are there, unchanged; rows for new
        # types come and go with their PRs.
        frozen = {
            (20600, "punderworks.power.Event", 0x50A52C45A5503BD1),
            (20601, "punderworks.power.BoardStatus", 0x1B0A60DB071677B7),
            (220, "punderworks.power.Command", 0x53372AA63BFFA665),
            (221, "punderworks.power.GetBatteryPreset", 0xEED447E0DF4DCAB3),
        }
        rows = {(i, name, sig) for i, _, name, sig in assigned}
        self.assertTrue(frozen <= rows, frozen - rows)


class CheckTest(unittest.TestCase):
    def setUp(self):
        self.blocks, self.assigned = c.parse_register(REGISTER)

    def errors(self, types, assigned=None):
        return c.check(types, self.blocks, self.assigned if assigned is None else assigned)

    def test_matching(self):
        self.assertEqual(self.errors([EVENT, COMMAND]), [])

    def test_changed_signature(self):
        errs = self.errors([EVENT[:3] + (0x1234,), COMMAND])
        self.assertEqual(len(errs), 1)
        self.assertIn("signature", errs[0])

    def test_unregistered_type(self):
        new = ("punderworks.power.Extra", 20602, c.MESSAGE, 1)
        errs = self.errors([EVENT, COMMAND, new])
        self.assertEqual(len(errs), 1)
        self.assertIn("no row", errs[0])

    def test_row_without_dsdl(self):
        errs = self.errors([EVENT])
        self.assertEqual(len(errs), 1)
        self.assertIn("no DSDL file", errs[0])

    def test_id_mismatch(self):
        errs = self.errors([("punderworks.power.Event", 20601, c.MESSAGE, EVENT[3]), COMMAND])
        self.assertEqual(len(errs), 1)
        self.assertIn("docs/ids.md says Message 20600", errs[0])

    def test_outside_block(self):
        t = ("punderworks.serial.Data", 20600, c.MESSAGE, 7)
        assigned = self.assigned + [(20600, c.MESSAGE, "punderworks.serial.Data", 7)]
        errs = self.errors([EVENT, COMMAND, t], assigned)
        self.assertTrue(any("outside the punderworks.serial block" in e for e in errs))
        self.assertTrue(any("registered twice" in e for e in errs))

    def test_unknown_namespace(self):
        t = ("punderworks.mystery.Thing", 20750, c.MESSAGE, 9)
        assigned = self.assigned + [(20750, c.MESSAGE, "punderworks.mystery.Thing", 9)]
        errs = self.errors([EVENT, COMMAND, t], assigned)
        self.assertEqual(len(errs), 1)
        self.assertIn("has no block", errs[0])

    def test_service_id_is_checked_against_service_block(self):
        t = ("punderworks.power.Other", 230, c.SERVICE, 5)
        assigned = self.assigned + [(230, c.SERVICE, "punderworks.power.Other", 5)]
        errs = self.errors([EVENT, COMMAND, t], assigned)
        self.assertEqual(len(errs), 1)
        self.assertIn("Service ID 230 is outside", errs[0])


if __name__ == "__main__":
    unittest.main()


RUST = """
impl Message for Event {
    const NAME: &'static str = "punderworks.power.Event";
    const ID: u16 = 20600;
    const SIGNATURE: u64 = 0x50A5_2C45_A550_3BD1;
}

impl Payload for Event {
    const MAX_SIZE: usize = 4;
}

impl Service for Command {
    const NAME: &'static str = "punderworks.power.Command";
    const ID: u8 = 220;
    const SIGNATURE: u64 = 0x5337_2AA6_3BFF_A665;
    type Request = CommandRequest;
    type Response = CommandResponse;
}
"""


class RustTest(unittest.TestCase):
    def setUp(self):
        _, self.assigned = c.parse_register(REGISTER)

    def test_parses_impls_with_underscored_hex(self):
        self.assertEqual(c.parse_rust(RUST), [EVENT, COMMAND])

    def test_matching_types_pass(self):
        self.assertEqual(c.check_rust(c.parse_rust(RUST), self.assigned), [])

    def test_a_subset_of_the_register_is_fine(self):
        self.assertEqual(c.check_rust([EVENT], self.assigned), [])

    def test_wrong_signature_id_or_kind(self):
        bad_sig = ("punderworks.power.Event", 20600, c.MESSAGE, 1)
        self.assertIn("signature", c.check_rust([bad_sig], self.assigned)[0])
        bad_id = ("punderworks.power.Event", 20601, c.MESSAGE, EVENT[3])
        self.assertIn("20601", c.check_rust([bad_id], self.assigned)[0])
        bad_kind = ("punderworks.power.Command", 220, c.MESSAGE, COMMAND[3])
        self.assertIn("Message 220", c.check_rust([bad_kind], self.assigned)[0])

    def test_unregistered_type(self):
        extra = ("punderworks.serial.Data", 20640, c.MESSAGE, 5)
        self.assertIn("no row", c.check_rust([extra], self.assigned)[0])

    def test_an_impl_missing_a_constant_is_an_error(self):
        with self.assertRaises(ValueError):
            c.parse_rust("impl Message for X {\n    const ID: u16 = 1;\n}\n")

    def test_the_real_crate_parses(self):
        names = [t[0] for t in c.load_rust_types()]
        self.assertIn("punderworks.power.Event", names)


class FakeType:
    KIND_MESSAGE = 0
    KIND_SERVICE = 1

    def __init__(self, full_name, dtid, kind, signature):
        self.full_name = full_name
        self.default_dtid = dtid
        self.kind = kind
        self._signature = signature

    def get_data_type_signature(self):
        return self._signature


class NestedTypeTest(unittest.TestCase):
    def test_types_without_an_id_are_skipped(self):
        # A nested-only type (no ID in its file name) used to crash the check.
        parsed = [
            FakeType("punderworks.power.Event", 20600, FakeType.KIND_MESSAGE, EVENT[3]),
            FakeType("punderworks.wireless.Peer", None, FakeType.KIND_MESSAGE, 7),
            FakeType("punderworks.power.Command", 220, FakeType.KIND_SERVICE, COMMAND[3]),
        ]
        self.assertEqual(c.with_ids(parsed), [EVENT, COMMAND])
