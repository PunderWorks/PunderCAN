# PunderCAN

[![CI](https://github.com/PunderWorks/PunderCAN/actions/workflows/ci.yml/badge.svg)](https://github.com/PunderWorks/PunderCAN/actions/workflows/ci.yml)

The shared DroneCAN library for PunderWorks boards. It holds what every PunderWorks device on the
CAN bus needs to agree on, so no board repo keeps its own copy of the protocol.

## Status

**In use from v0.1.0.** The DSDL, the generated code, the node core, the ESP32 adapter, firmware
update over CAN, the safety stop, text commands, serial bridging, the STM32 bridge bootloader's
core, the CAPI exchange, serial port info and the Rust crate are here. The design is in [docs/design.md](docs/design.md), and the
work lands as separate PRs:

1. Skeleton: library manifest, native tests, CI *(done)*
2. DSDL and generated code: the `punderworks.*` types move here from DroidPowerSense *(done)*
3. Node core: NodeStatus, GetNodeInfo, a node table, a request client, subscription routing *(done)*
4. ESP32 TWAI adapter with bus stats and the standard bit timing *(done, v0.1.0)*
5. Firmware update over CAN: app descriptor, file server, updatee with rollback, updater *(done, v0.2.0)*
6. Safety stop: `SafetyPublisher` (Amidala) and `SafetyMonitor` (boards) *(done, v0.3.0)*
7. Text commands: `TextCommandServer` and `TextCommandSender` *(done, v0.3.0)*
8. Serial bridging: `SerialBridge` (DroidCANBridge) and `SerialLink` (host) *(done, v0.3.0)*
9. STM32 bridge CAN bootloader: image stamp and check, handoff, boot decision *(core done, v0.3.0;
   the STM32 adapters live in DroidCANBridge)*
10. CAPI exchange: `CapiExchangeServer` and `CapiExchangeClient`, CAPI lines over CAN *(done, v0.4.0;
    used by CapabilitiesAPI v0.1.0 and later)*
11. Serial port info: a bridge port's label and device profile (`punderworks.serial.GetPortInfo`),
    and the static node IDs in `punder_can/node_ids.h` *(done, v0.5.0)*
12. Rust crate: `pundercan` in [rust/](rust), the types, wire encoding and firmware-update logic for
    Rust boards, moved from DroidPowerSense *(done, v0.6.0)*
13. Wireless link status: `punderworks.wireless.LinkStatus`, in C and Rust *(done, v0.7.0)*
14. Sizes the board picks: StaticNode's `MaxPins`, `StaticSerialHost<MaxLinks, InfoSlots>`, and an
    `AmidalaNode` that tracks a full bus *(done, v0.8.0)*
15. NodeStatus read from its frame, so it holds no libcanard pool on a full bus *(done, v0.8.1)*
16. GetNodeInfo asks spread by node ID, and requests answered without libcanard, so a full bus can
    start together *(done, v0.8.2)*
17. CAPI exchange in the Rust crate: `punderworks.capi.Exchange` *(done, v0.9.0)*
18. Every PunderWorks type in Rust: serial, Safety, Text and audio *(done, v0.10.0)*
19. Feature parity between the libraries: the node core, service helpers, serial bridging,
    bootloader core and firmware-update server in Rust; the param server, ESP image check and
    update marker in C++ *(done, v0.11.0)*
20. Vocalizer CAN's node ID: `node_ids::kVocalizer` (C++) and `node_ids::VOCALIZER` (Rust), 50
    *(done, v0.12.0)*
21. MaestroCAN's node IDs: 100–119, `node_ids::isMaestro()` (C++) and `node_ids::is_maestro()` (Rust)
    *(done, v0.13.0)*

## The PunderWorks CAN bus

| | |
|---|---|
| Protocol | DroneCAN (UAVCAN v0) over libcanard |
| Physical | Classic CAN 2.0B, 29-bit IDs, 1 Mbit/s, no CAN FD |
| Sample point | 80 %. Per-MCU settings are in [docs/design.md](docs/design.md#bit-timing). |
| Node IDs | Static for now: Amidala 10, WirelessCAN 40–49, Vocalizer CAN 50, DroidPowerSense 60 + circuit, DroidCANBridge 70–99, MaestroCAN 100–119 (each picks its own) |
| Vendor IDs | Assigned in [docs/ids.md](docs/ids.md) |

## Users

| Repo | Board | Uses CAN for |
|---|---|---|
| [Amidala](https://github.com/PunderWorks/Amidala) | ESP32-S3 droid controller (V2 and later) | Talks to power boards and other nodes; will serve firmware updates |
| [DroidPowerSense](https://github.com/PunderWorks/DroidPowerSense) | ESP32-C5 battery monitor and cutoff (Rust) | The Rust crate |
| R2D2BodyController | ESP32-C3 body controller | Receives commands from Amidala |
| [WirelessCAN](https://github.com/PunderWorks/WirelessCAN) | ESP32-C3 CAN-over-ESP-NOW bridge (Rust) | The Rust crate for its own node; forwards frames between buses |
| [DroidCANBridge](https://github.com/PunderWorks/DroidCANBridge) | STM32C092 CAN-to-UART bridge | Gives serial-only devices a CAN endpoint |
| [CapabilitiesAPI](https://github.com/PunderWorks/CapabilitiesAPI) | Library (v0.1.0 and later) | Carries CAPI lines over CAN with `punderworks.capi.Exchange` |

## Using it

Add it to a PlatformIO environment with a pinned tag. What changed in each release, and whether
boards on different versions still talk to each other, is in [CHANGELOG.md](CHANGELOG.md).

```ini
lib_deps =
	https://github.com/PunderWorks/PunderCAN.git#v0.13.0
```

A board that speaks CAPI over CAN also adds CapabilitiesAPI and includes its CAN adapter,
`capabilities/pundercan/exchange.h`, explicitly (it isn't part of `CapabilitiesAPI.h`):

```ini
lib_deps =
	https://github.com/PunderWorks/PunderCAN.git#v0.13.0
	https://github.com/PunderWorks/CapabilitiesAPI.git#v0.2.0
```

PunderCAN itself doesn't depend on CapabilitiesAPI: the adapter depends on PunderCAN, and boards
without CAPI don't pull it in.

A board builds one node, hands it every received frame, and ticks it from its loop:

```cpp
#include <punder_can/esp32/esp32_twai_bus.h>
#include <punder_can/static_node.h>
#include <punderworks.power.Event.h>

punder_can::Esp32TwaiBus bus;
punder_can::SmallNode node;   // or AmidalaNode; all storage inside, no heap

void onEvent(void *, punder_can::Node &, const CanardRxTransfer &t) {
  punderworks_power_Event e;
  if (!punderworks_power_Event_decode(&t, &e)) { /* react */ }   // decode before returning
}

void setup() {
  punder_can::Identity id;
  id.name = "com.punderworks.body";
  node.setIdentity(id);
  punder_can::Subscription s;
  s.type = CanardTransferTypeBroadcast;
  s.dataTypeId = PUNDERWORKS_POWER_EVENT_ID;
  s.signature = PUNDERWORKS_POWER_EVENT_SIGNATURE;
  s.handler = onEvent;
  node.subscribe(s);
  punder_can::Esp32TwaiConfig cfg;   // 1 Mbit/s, 80 % sample point
  cfg.txPin = 5;
  cfg.rxPin = 4;
  bus.begin(cfg);
  node.start(20, &bus, millis());
}

void loop() {
  uint32_t now = millis();
  bus.service(now);                   // stats, bus-off recovery
  CanardCANFrame f;
  while (bus.receive(&f)) node.onFrame(f, now);
  node.tick(now);
}
```

`bus` is `punder_can::Esp32TwaiBus` (`<punder_can/esp32/esp32_twai_bus.h>`) on the ESP32-S3 and
C3; [examples/esp32_node](examples/esp32_node) is a complete sketch. Other MCUs implement
`CanBus` themselves and can reuse `BusMonitor` for stats and bus-off handling.

Every image should carry a PunderWorks app descriptor, which names the board and version for
firmware updates and feeds GetNodeInfo:

```cpp
PUNDERCAN_APP_DESCRIPTOR(kAppDesc, "com.punderworks.body", 1, 0, 3, 2, 0, 1, 0);  // hw 1.0-1.3, sw 2.0.1
node.setIdentity(punder_can::identityFrom(kAppDesc, hwMinor));
```

Amidala serves firmware with a `FileServer` and drives updates with an `Updater`.
A board that takes firmware updates over CAN adds an `Updatee` (with `Esp32OtaSink`) and an
`ImageConfirmer` (with `Esp32BootState`), and must build with bootloader rollback on;
[examples/esp32_node](examples/esp32_node) shows the whole thing.

The node keeps a table of the other nodes (`find`, `findByName`, `NodeListener` events) and makes
requests with `node.client().call(...)`. The design, including what each part guarantees, is in
[docs/design.md](docs/design.md#node-core-pr-3).

### Rust boards

Rust boards add the crate from the same tag:

```toml
[dependencies]
pundercan = { git = "https://github.com/PunderWorks/PunderCAN", tag = "v0.13.0" }
```

It is `no_std` with no heap. A board keeps its own state, parameter table, flash glue and update
rules, and hands them to the crate through `ParamTable` and `update::transfer::{Board, Slot,
Conditions}`. See [docs/design.md](docs/design.md#rust-crate-v060).

## Changing a definition

Any change to a DSDL field (not to comments or constants) changes the type's data type signature,
which seeds the multi-frame transfer CRC. Every board that sends or receives that type must update
together, or receivers silently drop its multi-frame transfers. IDs that have shipped never change.
The Rust crate's types are written by hand: change the matching Rust type in the same PR (its
signature test fails until you do).

## Development

Requires [PlatformIO](https://platformio.org/) Core, and [gcovr](https://gcovr.com/) for coverage.

```bash
# Unit tests (no hardware), with AddressSanitizer and UndefinedBehaviorSanitizer
pio test -e native

# The same with a coverage report in coverage/ (CI fails below 80 % of lines)
scripts/coverage.sh --fail-under 80

# Flash and RAM of a SmallNode on a Cortex-M0+ (the STM32 bridge)
scripts/size_m0.sh
```

The Rust crate needs only rustup (the toolchain is pinned in `rust/rust-toolchain.toml`):

```bash
cd rust && cargo fmt --check && cargo clippy --all-targets -- -D warnings && cargo test
```

### Adding or changing a type

`src/dronecan/` is generated from [`dsdl/`](dsdl) and never edited by hand. The generator needs
`empy==3.3.4` and `pexpect` (CI uses Python 3.11).

1. Pick an ID from the family's block in [docs/ids.md](docs/ids.md) and add the `.uavcan` file
   under `dsdl/punderworks/<family>/`. Add the type to `TYPES` in `scripts/gen_dronecan.py`.
2. Regenerate: `python3 scripts/gen_dronecan.py`
3. Run `python3 scripts/check_ids.py`. It prints the new type's signature; add its row to the
   register's *Assigned* table.
4. If the Rust crate implements the type, change its Rust type to match (`cargo test` in `rust/`
   checks the signature).
5. Commit the DSDL, the register row, the regenerated `src/dronecan/` and any Rust change together.

CI regenerates and fails on any difference, and fails if a type doesn't match its register row.
A shipped type's fields never change: add a new type instead.

## Repository layout

| Path | Contents |
|---|---|
| [`dsdl/`](dsdl) | PunderWorks DSDL definitions, the source of truth for every `punderworks.*` type |
| [`src/dronecan/`](src/dronecan) | Generated: libcanard and the C code for the types (do not edit) |
| [`src/punder_can/`](src/punder_can) | The library's own code |
| [`test/`](test) | Native unit tests |
| [`docs/`](docs) | Design and the ID register |
| [`scripts/`](scripts) | Test, coverage and (later) code-generation scripts |

## License

MIT. See [LICENSE](LICENSE). Bundled third-party code (libcanard, generated DroneCAN types) keeps
its own license notices.
