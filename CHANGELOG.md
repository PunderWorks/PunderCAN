# Changelog

What's changed in each PunderCAN release, newest first. Each entry is also
that release's notes: the tag's message and the GitHub release page carry it.
One tag covers the C++ library and the Rust crate.

A version bump has to bring its entry: CI fails a PR when `library.json` names
a version with no dated entry here. Every entry is a release: there's no
"Unreleased" section, and the PR that bumps the version writes its entry. See
"Releases" in `AGENTS.md`.

Each entry says first whether boards on the previous version still talk to
boards on this one (a changed data type signature means every board using
that type moves together), and what a board must change in its own code to
bump.

## [0.13.0](https://github.com/PunderWorks/PunderCAN/releases/tag/v0.13.0) - 2026-12-30

### Compatibility
- **Wire-compatible with 0.12.0.** No DSDL or signature changes.
- **Nothing to change to bump.** Existing C++ and Rust APIs are unchanged. No board was assigned a node ID in 100–119 before.

### Added
- **Node IDs 100–119 for MaestroCAN**, a CAN shield for Pololu Maestros: `node_ids::kMaestroMin`, `kMaestroMax` and `isMaestro()` in C++, and `node_ids::MAESTRO_MIN`, `MAESTRO_MAX` and `is_maestro()` in Rust, checked against each other. Each board picks its own free ID in the block and saves it, so the ID can change: address a MaestroCAN by its `GetPortInfo` label, never by ID. `docs/design.md` has the rules its firmware follows. (#44)

### Changed
- **One vocalizer per droid**, now written down in `docs/design.md`: either Vocalizer CAN at node 50 or an HCR behind a DroidCANBridge in 70–99, never both. Documentation only. (#43)

## [0.12.0](https://github.com/PunderWorks/PunderCAN/releases/tag/v0.12.0) - 2026-12-22

### Compatibility
- **Wire-compatible with 0.11.0.** No DSDL or signature changes.
- **Nothing to change to bump.** Existing C++ and Rust APIs are unchanged. No board took node ID 50 before.

### Added
- **Node ID 50 for Vocalizer CAN**, the HCR vocalizer's own CAN node: `node_ids::kVocalizer` in C++ and `node_ids::VOCALIZER` in Rust, checked against each other. It sits outside the WirelessCAN and DroidCANBridge blocks, and Amidala's full-bus test includes it. (#41)
- **`CHANGELOG.md`**, backfilled to v0.1.0. Each entry is its release's notes, and CI's `changelog` job fails a version bump without a dated entry. (#40)

## [0.11.0](https://github.com/PunderWorks/PunderCAN/releases/tag/v0.11.0) - 2026-12-21

The C++ library and the Rust crate now have the same features: every gap in
`docs/design.md`, "C++ and Rust parity", is closed.

### Compatibility
- **Wire-compatible with 0.10.0.** No DSDL or signature changes.
- **Nothing to change to bump.** Existing C++ and Rust APIs are unchanged; everything here is new.

### Added (Rust)
- **Node core**: `dronecan::node_core::Node` publishes NodeStatus, answers GetNodeInfo, keeps a node table with discovery, pins and eviction, detects ID conflicts, and makes calls with retries and timeouts (`dronecan::client`). Sizes are const generics. There are no callbacks: `on_frame` returns the application's transfers, and node events and ended calls queue up for `next_event`. (#35)
- **Service helpers**: `SafetyPublisher`/`SafetyMonitor`, `TextCommandServer`/`TextCommandSender`, `CapiExchangeServer`/`CapiExchangeClient` and `BusMonitor`, sending through `Node::on_bus`. (#36)
- **Serial bridging**: `SerialBridge` (with a `Uarts` trait for the board's UARTs) and `SerialHost`, with credit, sessions, the queue reserve, pins and GetPortInfo. (#37)
- **Bootloader core**: `update::bootloader` (`HandoffRecord`, `check_image`, `image_stamped`, `boot_decision`), `Update::begin_handoff` and `Update::start_from`. (#34)
- **Firmware-update server**: `update::file_server::FileServer` and `update::updater::Updater`, Amidala's side of an update. (#38)

### Added (C++)
- **Parameter server** (`param_server.h`): GetSet and ExecuteOpcode over a board's `ParamTable`. (#32)
- **ESP image check** (`esp_image.h`), a portable SHA-256 (`sha256.h`) and the update marker (`update_marker.h`), byte for byte as in Rust. (#33)

### Fixed
- The updater's handoff to a bootloader (a restart before the first read) now has a test in both languages. (#38)

## [0.10.0](https://github.com/PunderWorks/PunderCAN/releases/tag/v0.10.0) - 2026-12-21

### Compatibility
- **Wire-compatible with 0.9.0.** No DSDL or signature changes, and C++ is unchanged.

### Added
- **Every PunderWorks type in the Rust crate**: `serial` (`Data`, `Credit`, `Configure`, `GetPortInfo`), `protocol::Safety`, `command::Text` and `audio` (`Play`, `Control`, `Status`). A test checks each against the C encoder's bytes. (#31)
- **Feature-parity rule**: anything added to one library goes into the other in the same PR (AGENTS.md, and the gap list in design.md). (#30)

## [0.9.0](https://github.com/PunderWorks/PunderCAN/releases/tag/v0.9.0) - 2026-12-21

### Compatibility
- **Wire-compatible with 0.8.2.** No DSDL or signature changes, and C++ is unchanged.

### Added
- **`punderworks.capi.Exchange` in the Rust crate** (`ExchangeRequest`, `ExchangeResponse`), the type only, for CapabilitiesAPI lines over CAN. (#29)

## [0.8.2](https://github.com/PunderWorks/PunderCAN/releases/tag/v0.8.2) - 2026-12-21

### Compatibility
- **No wire or API change.** Boards only bump the version.

### Fixed
- **A full bus starting together no longer leaves nodes unidentified.** Each node waits `askDelayMs()` (own ID % 64 × 25 ms, up to 1.6 s) before asking GetNodeInfo, and GetNodeInfo requests to a node are answered from the frame without libcanard. Discovery can take up to 1.6 s longer. New public members: `Node::askDelayMs()`, `kAskStepMs`, `kAskSteps`. (#28)

### Changed
- design.md: the STM32 bridge bootloader is done in DroidCANBridge v0.2.0. (#27)

## [0.8.1](https://github.com/PunderWorks/PunderCAN/releases/tag/v0.8.1) - 2026-12-21

### Compatibility
- **No wire or API change.** Boards only bump the version.

### Fixed
- **Nodes no longer stop transmitting on a bus of 31 or more nodes.** libcanard held one pool block per node whose NodeStatus it heard; `Node` now decodes single-frame NodeStatus itself, so it takes no pool. (#26)

## [0.8.0](https://github.com/PunderWorks/PunderCAN/releases/tag/v0.8.0) - 2026-12-21

### Compatibility
- **Wire-compatible with 0.7.0.**
- **Source changes:** `Node::kMaxPins` is gone (use `Node::maxPins()`), and `SerialHost` is now a typedef, so a forward declaration `class SerialHost;` no longer compiles.

### Added
- **Pins sized by the board**: `StaticNode`'s new last template parameter `MaxPins` (default 4). (#25)
- **Host tables sized by the board**: `StaticSerialHost<MaxLinks, InfoSlots>` on `SerialHostBase`; `SerialHost` is `<4, 4>` and `AmidalaSerialHost` is `<32, 8>`, a link for every bridge ID. `remove(link)` takes a link out and cancels its pending Configure. (#25)

### Changed
- **`AmidalaNode` tracks a full bus**: an 8 KB pool, 48 rows, 64 pending calls and 32 pins. (#25)

## [0.7.0](https://github.com/PunderWorks/PunderCAN/releases/tag/v0.7.0) - 2026-12-21

### Compatibility
- **Wire-compatible with 0.6.0.** A new type only.

### Added
- **`punderworks.wireless.LinkStatus`** (message 20700) with the nested `punderworks.wireless.Peer`, in C and Rust: each WirelessCAN gateway's link report. (#24)

### Fixed
- `check_ids.py` no longer crashes on a type without an ID. (#24)

## [0.6.0](https://github.com/PunderWorks/PunderCAN/releases/tag/v0.6.0) - 2026-12-21

### Compatibility
- **Wire-compatible with 0.5.1.**

### Added
- **The `pundercan` Rust crate** in `rust/`, moved from DroidPowerSense's dps-core and relicensed MIT: frames, transfers, the standard and PunderWorks power types, bit timing (including the classic ESP32 TWAI), the app descriptor, the ESP image check, the update marker, the updatee and the parameter server. `no_std`, no heap, `sha2` its only dependency. (#23)
- **WirelessCAN node IDs 40–49** in `punder_can/node_ids.h` and the crate's `node_ids`. (#23)

## [0.5.1](https://github.com/PunderWorks/PunderCAN/releases/tag/v0.5.1) - 2026-12-21

### Compatibility
- **Wire-compatible with 0.5.0.** A constant only: GetPortInfo's signature is unchanged.

### Added
- **`PROFILE_HCR = 4`** (HCR Vocalizer) in `punderworks.serial.GetPortInfo`, and `serial::kProfileHcr`. (#22)

## [0.5.0](https://github.com/PunderWorks/PunderCAN/releases/tag/v0.5.0) - 2026-12-21

### Compatibility
- **Wire-compatible with 0.4.0.** A new type only.
- **Source change:** `UartControl` gains the pure virtuals `baud()` and `format()`; a bridge's UART adapter has to implement them.

### Added
- **`punderworks.serial.GetPortInfo`** (service 229): a bridge port's profile, settings, host and label. `SerialBridgePort::setInfo()` and `SerialHost::requestPortInfo()`. (#21)
- **Static node IDs** in `punder_can/node_ids.h`: Amidala 10, DPS from 60, bridges 70–99. (#21)

### Changed
- README: CAPI-over-CAN boards pin CapabilitiesAPI v0.2.0. (#20)

## [0.4.0](https://github.com/PunderWorks/PunderCAN/releases/tag/v0.4.0) - 2026-12-16

### Compatibility
- **Wire-compatible with 0.3.1.** A new type only. Pairs with CapabilitiesAPI v0.1.0 and later.

### Added
- **`punderworks.capi.Exchange`** (service 243): CapabilitiesAPI lines over CAN, with `CapiExchangeServer` and `CapiExchangeClient`. (#18, #19)

## [0.3.1](https://github.com/PunderWorks/PunderCAN/releases/tag/v0.3.1) - 2026-12-11

### Compatibility
- **Wire-compatible with 0.3.0.** No API removed.

### Added
- **Pinned nodes**: `Node::pin(id)`, `unpin()`, `pinned()`. A pinned node always gets a table row; `SerialBridge` pins each port's host and `SerialHost` each link's bridge. (#17)
- **`BridgeNode`** for DroidCANBridge, and `Node::poolStats()`, `poolFree()`, `framesFor()` and `Stats::rxOutOfMemory`. (#16)

### Changed
- `SmallNode`'s node table holds 8 rows, up from 4. (#16)

### Fixed
- **Serial traffic no longer starves a small board's pool.** The bridge and host send Data only while `serial::kPoolReserve` stays free. (#16)
- **A bridge on a crowded bus keeps tracking its host.** (#17)

## [0.3.0](https://github.com/PunderWorks/PunderCAN/releases/tag/v0.3.0) - 2026-12-11

### Compatibility
- **Wire-compatible with 0.2.0.** New types only: `punderworks.protocol.Safety`, `command.Text`, `serial.Data`, `Credit` and `Configure`. (#10)
- **Behaviour change:** an ESP32 board that crashes before reading anything now ends an update as `kNoReads` instead of `kOldVersion`. (#14)

### Added
- **Safety stop**: `SafetyPublisher` (Amidala) and `SafetyMonitor` (boards), a motion permit sent 10 times a second. (#11)
- **Text commands**: `TextCommandServer` and `TextCommandSender`. (#12)
- **Serial bridging**: `SerialBridge` (DroidCANBridge) and `SerialLink`/`SerialHost`. (#13)
- **STM32 bridge bootloader core**: image stamp and check (`scripts/stamp_image.py`), `HandoffRecord`, `HandoffSink`, `bootDecision()`, `Updatee::startFrom()`, and the updater's handoff to a bootloader. (#14, #15)

## [0.2.0](https://github.com/PunderWorks/PunderCAN/releases/tag/v0.2.0) - 2026-12-10

### Compatibility
- **Wire-compatible with 0.1.0.**

### Added
- **Firmware update over CAN** (design in #6):
  - `AppDescriptor`, `PUNDERCAN_APP_DESCRIPTOR()` and `AppDescriptorScanner`, and `FileServer` over an `ImageSource`. (#7)
  - `Updatee` and `ImageConfirmer` for the board, with `Esp32OtaSink`, `Esp32BootState` and `PUNDERCAN_DEFER_OTA_CONFIRM()` for ESP32 rollback. (#8)
  - `Updater`, Amidala's side: matching, progress, failure timeouts, version check and settling. (#9)

## [0.1.0](https://github.com/PunderWorks/PunderCAN/releases/tag/v0.1.0) - 2026-12-10

The first release: the shared DroneCAN library for PunderWorks boards.

### Added
- **The PunderWorks DSDL** (`punderworks.power`, moved from DroidPowerSense, and `punderworks.audio`) and the code generated from it, with `check_ids.py` checking every type against `docs/ids.md`. (#2, #5)
- **Node core**: `Node` with NodeStatus, GetNodeInfo and a node table, `Client`, subscriptions, `StaticNode` with `AmidalaNode` and `SmallNode`. (#3)
- **ESP32 TWAI adapter** (`Esp32TwaiBus`) at 1 Mbit/s with an 80 % sample point, and `BusMonitor` with bus stats and bus-off recovery. (#4)
- Native tests under ASan and UBSan with an 80 % coverage floor, and CI. (#1)
