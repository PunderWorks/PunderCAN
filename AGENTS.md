# PunderCAN — Agent Notes

## Purpose

PunderCAN is the shared DroneCAN library for every PunderWorks board on the CAN bus: Amidala,
DroidPowerSense, the body controller, WirelessCAN and DroidCANBridge. It owns the PunderWorks
DSDL types, the code generated from them, a small node core and thin bus adapters, so that the
boards cannot drift apart. Rust boards (DroidPowerSense, WirelessCAN) use the `pundercan` crate in
`rust/`, which carries the same types and firmware-update logic.

Read [docs/design.md](docs/design.md) before changing anything. It records the layers, the API and
the decisions (license, bit timing, ID blocks). Add to it rather than re-deciding something
settled there. Vendor IDs are assigned only in [docs/ids.md](docs/ids.md).

## Design principles

- **One source of truth.** The PunderWorks DSDL definitions live here. Board repos consume this
  library instead of keeping their own copies of the types or generated code.
- **Portable core.** The library runs on ESP32-S3, ESP32-C3 and STM32C092. Nothing outside an
  adapter folder may include Arduino, ESP-IDF or STM32 HAL headers. Adapters are thin, with no
  logic worth testing. The logic lives in the core, which is compiled and tested natively.
- **No heap after init.** Storage comes from template sizes or caller-provided buffers. The node
  must fit the STM32C092.
- **Wire compatibility matters most.** A field change in a DSDL file changes the type's data type
  signature. Every board that sends or receives that type must move together, or receivers drop
  its multi-frame transfers. Treat such changes as breaking: bump the library version and say so
  in the PR. Changes to comments or constants don't change the signature.
- **Shipped IDs are permanent.** Never reuse or renumber a data type ID that has shipped. Add a new
  type instead.
- **Feature parity between C++ and Rust** (Jessica, 2026-12-21). Anything added to one library is
  added to the other in the same PR, with tests on both sides: a type, a helper, a node feature,
  a fix to shared logic. The only exceptions are chip adapters (the ESP32 TWAI wrapper, a board's
  flash glue), which aren't features. The gaps from before the rule are listed in
  [docs/design.md](docs/design.md), "C++ and Rust parity". Close one there when you fill it, and
  never add to that list.
- Prefer small, focused classes and functions with clear responsibilities.

## Other repos

A separate Claude session in `~/repos/Amidala` coordinates the overall CAN plan. Don't edit other
repos from here: read them, and report what they need to that session.

## DSDL and generated code

`dsdl/punderworks/` is the source of truth for every PunderWorks type. `src/dronecan/`
(dronecan_dsdlc output plus vendored libcanard) is generated from it and never edited by hand:
change `dsdl/`, or a pin or `TYPES` in `scripts/gen_dronecan.py`, and rerun

```
pip install empy==3.3.4 pexpect      # CI uses Python 3.11
python3 scripts/gen_dronecan.py
python3 scripts/check_ids.py
```

`check_ids.py` checks every type against [docs/ids.md](docs/ids.md): its ID, its family's block
and its signature. A new type's register row goes in the same PR. CI regenerates, fails on any
diff, and runs the check; `scripts/tests/` holds the check's own tests
(`python3 -m unittest discover -s scripts/tests`).

Generated headers are included by flat name (`<canard.h>`, `<uavcan.protocol.NodeStatus.h>`):
`library.json` exports `src/dronecan` as the include directory.

libcanard frees a multi-frame transfer's buffers when its receive callback returns. Decode inside
the handler and never keep the `CanardRxTransfer` pointer.

## Rust crate

`rust/` is the `pundercan` crate: `no_std`, no heap, `sha2` its only dependency, MIT. Its types are
written by hand, each with `NAME`, `ID` and `SIGNATURE` constants. A DSDL change here means
changing the Rust type too: `rust/tests/dsdl_signatures.rs` recomputes every signature from
`dsdl/`, and `check_ids.py` checks the Rust PunderWorks types against the register. Its version
in `rust/Cargo.toml` always equals `library.json`'s (a test checks), and it ships in the same tag.

```
cd rust
cargo fmt --check
cargo clippy --all-targets -- -D warnings
cargo test
```

The toolchain is pinned in `rust/rust-toolchain.toml`. The crate builds for the ESP32-C5
(`riscv32imac-unknown-none-elf`) and ESP32-C3 (`riscv32imc-unknown-none-elf`), and CI builds both.
`test/fixtures/app_descriptor.hex` is decoded by both the C++ and the Rust tests: never change it.

## Testing

```
pio test -e native
scripts/coverage.sh --fail-under 80
```

- All new logic gets unit tests in `test/`, on the native PlatformIO environment, with no hardware.
  Don't add test dependencies that need Arduino or physical devices.
- The native envs build with AddressSanitizer and UndefinedBehaviorSanitizer
  (`scripts/native_sanitizers.py`). A suite that dies as `ERRORED` (on Linux, `signal SIGHUP`) is
  usually a sanitizer finding: run `.pio/build/native/program` to see the report. Set
  `PUNDERCAN_NO_SANITIZERS=1` to build without them.
- GCC's UBSan (CI runs on Linux) checks a few things macOS clang's doesn't, such as `memcpy` from a
  null pointer even for 0 bytes, so a CI-only finding is possible. When CI's report steps show no
  sanitizer log, the "Rerun each suite directly" step prints each test program's own output.
- Every bug fix gets a regression test that would have caught it.
- CI fails below 80 % line coverage of `src/` (excluding generated code). The threshold catches
  regressions and is not a target. Don't lower it to get a PR through.

## CI

`.github/workflows/ci.yml`. The only required check on `main` is `CI Result`, a final job that
passes only if every other job succeeded or was skipped. Add any new job to its `needs` list, or
that job won't block merges. Pin PlatformIO platforms by exact release URL: unpinned platforms
share one cache slot on Jessica's machine.

## Releases

**Every release has an entry in `CHANGELOG.md`, and that entry is its release notes**: the tag's
message and the GitHub release page carry it. One tag covers the C++ library and the Rust crate.
Lead each entry with a "Compatibility" section: whether boards on the previous version still talk
to this one (any changed signature, and which boards must move together), and any source change a
board must make to bump. Then Added, Changed, Fixed, with PR numbers.

CI's `changelog` job fails a PR if `library.json` names a version with no dated entry
(`python3 scripts/changelog.py check`). So a version bump brings its entry in the same PR. There's
no `## Unreleased` section (the check refuses one): the changelog only lists what shipped.
Whoever bumps the version writes the entry from the PRs since the last release
(`git log --oneline vX.Y.Z..HEAD`).

To cut a release:
1. Open a PR that bumps `library.json` and `rust/Cargo.toml` (then `cargo update -p pundercan
   --offline` in `rust/` for `Cargo.lock`), the README's tag pins and roadmap, and adds the
   entry, newest first, as `## [X.Y.Z](https://github.com/PunderWorks/PunderCAN/releases/tag/vX.Y.Z) - YYYY-MM-DD`.
2. Once it lands, tag that commit with the entry as the message, push the tag, and publish the
   release from it:
   ```
   git tag -a vX.Y.Z -m "vX.Y.Z: <one line>" -m "$(python3 scripts/changelog.py notes X.Y.Z)"
   git push thePunderWoman vX.Y.Z
   gh release create vX.Y.Z --verify-tag --title vX.Y.Z --notes-file <(python3 scripts/changelog.py notes X.Y.Z)
   ```
3. Tell the board sessions that pin PunderCAN to bump (see "Other repos").
4. Fix a typo in a published release's notes in `CHANGELOG.md` too
   (`gh release edit vX.Y.Z --notes-file ...`), so the file and the release page agree.

## Git workflow

**All changes go through pull requests — never push directly to `main`.** History is linear:
rebase, never merge. Land PRs with `gh pr merge --rebase`. The remote is `thePunderWoman`
(`PunderWorks/PunderCAN`).

Because PRs land by rebase, `git branch -d` and `--merged` won't recognize a landed branch. Confirm
via `git log --oneline` or `gh pr view <branch> --json state`, then `git branch -D <branch>`.
