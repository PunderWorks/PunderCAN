# PunderCAN

[![CI](https://github.com/PunderWorks/PunderCAN/actions/workflows/ci.yml/badge.svg)](https://github.com/PunderWorks/PunderCAN/actions/workflows/ci.yml)

The shared DroneCAN library for PunderWorks boards. It holds what every PunderWorks device on the
CAN bus needs to agree on, so no board repo keeps its own copy of the protocol.

## Status

**Early.** The repository has a test and CI skeleton. The design is in
[docs/design.md](docs/design.md), and the work lands as separate PRs:

1. Skeleton: library manifest, native tests, CI *(this)*
2. DSDL and generated code: the `punderworks.*` types move here from DroidPowerSense
3. Node core: NodeStatus, GetNodeInfo, a node table, a request client, subscription routing
4. ESP32 TWAI adapter with bus stats and the standard bit timing
5. Later: firmware update over CAN, serial bridging, text commands, safety stop

## The PunderWorks CAN bus

| | |
|---|---|
| Protocol | DroneCAN (UAVCAN v0) over libcanard |
| Physical | Classic CAN 2.0B, 29-bit IDs, 1 Mbit/s, no CAN FD |
| Sample point | 80 %. Per-MCU settings are in [docs/design.md](docs/design.md#bit-timing). |
| Node IDs | Static for now: Amidala 10, DroidPowerSense 60 + circuit |
| Vendor IDs | Assigned in [docs/ids.md](docs/ids.md) |

## Users

| Repo | Board | Uses CAN for |
|---|---|---|
| [Amidala](https://github.com/PunderWorks/Amidala) | ESP32-S3 droid controller (V2 and later) | Talks to power boards and other nodes; will serve firmware updates |
| [DroidPowerSense](https://github.com/PunderWorks/DroidPowerSense) | ESP32-C5 battery monitor and cutoff (Rust) | Takes its DSDL from here |
| R2D2BodyController | ESP32-C3 body controller | Receives commands from Amidala |
| [WirelessCAN](https://github.com/PunderWorks/WirelessCAN) | ESP32-C3 CAN-over-ESP-NOW bridge | Forwards frames between buses |
| [DroidCANBridge](https://github.com/PunderWorks/DroidCANBridge) | STM32C092 CAN-to-UART bridge | Gives serial-only devices a CAN endpoint |

## Using it

Not ready to depend on yet. Once there is a release, add it to a PlatformIO environment with a
pinned tag:

```ini
lib_deps =
	https://github.com/PunderWorks/PunderCAN.git#v0.1.0
```

## Changing a definition

Any change to a DSDL field (not to comments or constants) changes the type's data type signature,
which seeds the multi-frame transfer CRC. Every board that sends or receives that type must update
together, or receivers silently drop its multi-frame transfers. IDs that have shipped never change.

## Development

Requires [PlatformIO](https://platformio.org/) Core, and [gcovr](https://gcovr.com/) for coverage.

```bash
# Unit tests (no hardware), with AddressSanitizer and UndefinedBehaviorSanitizer
pio test -e native

# The same with a coverage report in coverage/ (CI fails below 80 % of lines)
scripts/coverage.sh --fail-under 80
```

## Repository layout

| Path | Contents |
|---|---|
| [`src/punder_can/`](src/punder_can) | The library |
| [`test/`](test) | Native unit tests |
| [`docs/`](docs) | Design and the ID register |
| [`scripts/`](scripts) | Test, coverage and (later) code-generation scripts |

## License

MIT. See [LICENSE](LICENSE). Bundled third-party code (libcanard, generated DroneCAN types) keeps
its own license notices.
