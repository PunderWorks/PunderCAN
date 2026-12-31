# PunderCAN design

Status: **reviewed**. The license, bit timing and vendor ID blocks were decided on 2026-12-10. Code
follows this document one PR at a time.

## Goal

One library that every PunderWorks C/C++ board links to join the PunderWorks CAN bus, so that no
board carries its own copy of the protocol. It holds:

- the PunderWorks DSDL definitions (the source of truth for every `punderworks.*` type);
- the generated C code for those types and the standard `uavcan.*` types the boards use, plus
  libcanard;
- a small DroneCAN node core with no Arduino or heap dependency;
- thin bus adapters for the MCUs we use, starting with the ESP32 TWAI.

Rust boards (DroidPowerSense, WirelessCAN) get the same from the `pundercan` crate in `rust/`: the
types, the wire encoding and the firmware-update logic, as `no_std` Rust. See
[Rust crate](#rust-crate-v060).

## The bus

| | |
|---|---|
| Protocol | DroneCAN (UAVCAN v0) over libcanard. Not Cyphal. |
| Physical | Classic CAN 2.0B, 29-bit IDs, 1 Mbit/s. No CAN FD: Amidala's ESP32-S3 has classic CAN only. |
| Bit timing | 1 Mbit/s, sample point 80 %. See [Bit timing](#bit-timing). |
| Node IDs | Static for now: Amidala 10, WirelessCAN 40–49, Vocalizer CAN 50, DPS 60 + circuit (61, 62), DroidCANBridge 70–99, MaestroCAN 100–119 (one each in the three blocks; no other board takes an ID in any of them, or takes 50). A MaestroCAN picks its own free ID in its block and keeps it (see *MaestroCAN node IDs*). A droid has one vocalizer: on a CAN droid it is either Vocalizer CAN at 50 or an HCR behind a DroidCANBridge (an ID in 70–99, found by its port's label and profile), never both, and a bridge never takes 50. The numbers are constants in `punder_can/node_ids.h` and the Rust crate's `node_ids`. Dynamic allocation, with Amidala as allocator, later. |
| Priorities | 8 safety and events, 16 data, 24 status. Responses take their request's priority. (These are libcanard's `HIGH`, `MEDIUM` and `LOW` values.) |
| Vendor IDs | Register in [`docs/ids.md`](ids.md). See [Vendor IDs](#vendor-ids). |

### Boards

| Board | MCU / stack | Uses |
|---|---|---|
| Amidala V2 / V2 Lite | ESP32-S3, Arduino (pioarduino 55.03.39, IDF 5.5) | Everything: DSDL code, node core, TWAI adapter, later the firmware-update server |
| DroidPowerSense | ESP32-C5, Rust (esp-hal) | The Rust crate (`rust/`) |
| R2D2BodyController | ESP32-C3 SuperMini, Arduino | DSDL code, node core, TWAI adapter |
| WirelessCAN | ESP32-C3, Rust | The Rust crate (`rust/`) for its own node. It forwards other nodes' frames raw, without decoding them. |
| DroidCANBridge | STM32C092, small flash and RAM | DSDL code and node core, with its own FDCAN adapter in its repo |

## Layers

```
  ┌───────────────────────────────────────────────────────────────┐
  │ Board features (stay in each board's repo)                    │
  │   Amidala: DPS power link, catalog and param reads            │
  │   Body controller: command handling   Bridge: serial port      │
  ├───────────────────────────────────────────────────────────────┤
  │ PunderCAN services (later, one file each, opt-in)             │
  │   FirmwareUpdateServer, OtaUpdatee, ParamServer, …            │
  ├───────────────────────────────────────────────────────────────┤
  │ Node core  (src/punder_can/)                                   │
  │   Node: one libcanard instance, NodeStatus, GetNodeInfo        │
  │   NodeTable · Client (requests + retries) · subscriptions      │
  ├───────────────────────────────────────────────────────────────┤
  │ Generated types + libcanard  (src/dronecan/, generated)        │
  ├───────────────────────────────────────────────────────────────┤
  │ CanBus interface  ◄── adapters: Esp32TwaiBus (here),           │
  │                       Stm32FdcanBus (bridge repo), SimBus (tests)│
  └───────────────────────────────────────────────────────────────┘
```

Rules:

- Nothing above the adapters includes a framework or MCU header. The node core builds natively
  and is tested there.
- Features never own libcanard. They register the transfers they handle with the node and send
  through it.
- No heap after init. All storage comes from template sizes or from buffers the caller passes in.

## Repository layout

```
library.json              PlatformIO library manifest (platforms: *)
platformio.ini            Test envs only: native, native-coverage, esp32s3/esp32c3 compile checks
dsdl/punderworks/…        DSDL source of truth
src/dronecan/             Generated: libcanard + types. Never edited by hand.
src/punder_can/           Node core (C++)
src/punder_can/esp32/     TWAI adapter, compiled only when ESP_PLATFORM is defined
scripts/gen_dronecan.py   Generator (ported from Amidala, same pins)
scripts/check_ids.py      Checks dsdl/ and the Rust types against docs/ids.md (IDs, blocks, frozen signatures)
scripts/native_sanitizers.py, coverage.sh, coverage_flags.py
test/                     Native unit tests, including a simulated multi-node bus
test/fixtures/            Golden data both languages' tests read (the app descriptor)
rust/                     The pundercan crate for Rust boards (no_std; cargo test on the host)
docs/                     This file, ids.md, protocol notes
```

The generated headers keep their flat names (`uavcan.protocol.NodeStatus.h`), so Amidala's
`#include` lines don't change when it moves from `third_party/dronecan` to this library.

### Which generated types ship

Amidala copies only the types it uses. A shared library should carry the union of every board's
types instead, so adding a board doesn't need a regeneration. Linkers drop unused encoders, since
every PlatformIO toolchain we use builds with `-ffunction-sections` and `--gc-sections`. The list starts as
Amidala's set plus:

- `uavcan.protocol.file.BeginFirmwareUpdate`, `file.Read`, `file.GetInfo` (firmware update);
- the PunderWorks types as they are added.

## DSDL and code generation (PR 2)

- `dsdl/punderworks/power/` moves here byte for byte from DroidPowerSense at the commit Amidala pins
  today (`633faa0`), so the signatures stay as they are. The IDs and signatures are frozen: DPS boards are built.

  | ID | Type | Signature |
  |---|---|---|
  | 20600 | `punderworks.power.Event` | `0x50A52C45A5503BD1` |
  | 20601 | `punderworks.power.BoardStatus` | `0x1B0A60DB071677B7` |
  | 220 | `punderworks.power.Command` | `0x53372AA63BFFA665` |
  | 221 | `punderworks.power.GetBatteryPreset` | `0xEED447E0DF4DCAB3` |

- `scripts/gen_dronecan.py` is Amidala's script with the same pins for dronecan_dsdlc, pydronecan,
  DSDL and libcanard. The DroidPowerSense pin goes away: it reads `dsdl/` from this repo.
- CI regenerates and fails on any diff.
- `scripts/check_ids.py` recomputes every `punderworks.*` signature with pydronecan and compares
  it, with the type's ID, to its row in [`docs/ids.md`](ids.md). The ID must also lie in its
  namespace's block. So the register is the one table of record: a new type gets its row in the
  same PR, and changing a shipped type's fields fails CI. DPS's `dsdl_signatures.rs` keeps checking
  its own constants.
- `test/test_dsdl` sends each PunderWorks type between two real libcanard instances, including the
  multi-frame GetBatteryPreset reply, and checks the frozen IDs and signatures in the generated
  headers.
- After this lands, DroidPowerSense takes its DSDL from this repo. See the next section.

### How DroidPowerSense tracks the DSDL

Until v0.6.0, DPS kept a checked-in copy of `dsdl/punderworks/`, diffed in its CI against a pinned
PunderCAN commit ([DroidPowerSense #40](https://github.com/PunderWorks/DroidPowerSense/pull/40)).
From v0.6.0 it depends on the [Rust crate](#rust-crate-v060) by tag instead and drops the copy, the
pin and its own signature test: the crate's CI checks the Rust types against this repo's `dsdl/`
and the register.

## Node core (PR 3)

### API

Status: implemented in PR 3, after review by the Amidala session. The headers in
`src/punder_can/` are authoritative; this is their outline.

```cpp
namespace punder_can {

// ---- Bus ---------------------------------------------------------------------

// Anything that can put a frame on the bus: Esp32TwaiBus, the bridge's FDCAN
// adapter, SimBus in tests.
class CanBus {
public:
  virtual ~CanBus() {}
  // Non-blocking. False when it can't take the frame now; the node offers it
  // again on the next flush.
  virtual bool send(const CanardCANFrame &frame) = 0;
};

// ---- Identity ----------------------------------------------------------------

struct Identity {
  const char *name = "";        // "com.punderworks.amidala", at most 80 chars
  uint8_t swMajor = 0, swMinor = 0;
  uint32_t vcsCommit = 0;       // 0: unknown
  uint8_t hwMajor = 0, hwMinor = 0;
  uint8_t uniqueId[16] = {0};   // eFuse MAC / STM32 UID, zero-padded
};

// ---- Receiving ---------------------------------------------------------------

// A feature registers one Subscription per broadcast or request type it
// handles. Responses never need one: they go to the Client call that asked.
struct Subscription {
  CanardTransferType type;      // CanardTransferTypeBroadcast or ...Request
  uint16_t dataTypeId;
  uint64_t signature;
  // Decode `t` before returning and never keep it: libcanard frees a
  // multi-frame transfer's buffers when the callback returns.
  void (*handler)(void *ctx, Node &node, const CanardRxTransfer &t);
  void *ctx;
  // Optional. Called from libcanard's accept callback, before any frame is
  // stored: false drops the transfer (e.g. power messages from a node that
  // isn't a DPS board).
  bool (*acceptFrom)(void *ctx, const Node &node, uint8_t sourceId) = nullptr;
};

// ---- Node table --------------------------------------------------------------

struct NodeInfo {
  uint8_t id = 0;               // 0: free slot
  uint8_t health = 0, mode = 0;
  uint16_t vendorStatus = 0;    // NodeStatus vendor_specific_status_code
  uint32_t uptimeS = 0;
  uint32_t lastSeenMs = 0;      // any transfer from it
  bool online = false;          // heard within kOfflineMs
  enum class Info : uint8_t { kUnknown, kAsking, kKnown, kNone } info = Info::kUnknown;
  bool refreshing = false;      // kKnown, but re-asking after a restart or return; the
                                // name and identity below are kept until the answer
  char name[81] = {0};          // from GetNodeInfo, NUL-terminated
  uint8_t uniqueId[16] = {0};
  uint8_t swMajor = 0, swMinor = 0, hwMajor = 0, hwMinor = 0;
  uint32_t vcsCommit = 0;
};

enum class NodeEvent : uint8_t {
  kAppeared,    // first NodeStatus from this ID (or after its slot was reused)
  kStatus,      // every NodeStatus: health, mode, vendorStatus, uptime updated
  kIdentified,  // GetNodeInfo answered (again after every restart)
  kNoInfo,      // GetNodeInfo unanswered after kInfoTries: name and identity cleared
  kRestarted,   // uptime went backwards
  kBackOnline,  // heard again after kOfflineMs of silence
  kOffline,     // nothing for kOfflineMs
};

struct NodeListener {
  void (*onEvent)(void *ctx, Node &node, const NodeInfo &info, NodeEvent ev);
  void *ctx;
};

// ---- Requests ----------------------------------------------------------------

struct CallSpec {
  uint8_t dest;
  uint8_t serviceId;
  uint64_t signature;
  uint8_t priority = CANARD_TRANSFER_PRIORITY_MEDIUM;   // 16
  uint8_t tries = 1;            // >1 only for idempotent reads, never writes
  uint32_t timeoutMs = 1000;    // per try
};

enum class CallStatus : uint8_t { kOk, kTimeout, kCancelled };

// `response` is non-null only with kOk, and valid only during the callback.
using CallCallback = void (*)(void *ctx, Node &node, CallStatus status, const CanardRxTransfer *response);

using CallHandle = uint16_t;    // 0: not sent (no free slot, not online, payload too big to retry)

class Client {
public:
  // Sends a request. The callback runs exactly once, unless the call is
  // cancelled, in which case it runs with kCancelled. A call with tries > 1
  // keeps a copy of the payload to resend, which must fit MaxRetryPayload.
  // Every (dest, service) pair has its own transfer ID, and each try takes a
  // new one, so a late reply to an earlier try, or to a call that timed out,
  // is dropped.
  CallHandle call(const CallSpec &spec, const uint8_t *payload, uint16_t len, CallCallback cb, void *ctx);
  bool pending(CallHandle h) const;
  void cancel(CallHandle h);
};

// ---- Node --------------------------------------------------------------------

class Node {
public:
  enum class State : uint8_t { kOff, kListening, kOnline, kIdConflict };
  static constexpr uint32_t kStatusPeriodMs = 1000;
  static constexpr uint32_t kListenMs = 1500;
  static constexpr uint32_t kOfflineMs = 3000;
  static constexpr uint8_t kInfoTries = 3;

  void setIdentity(const Identity &id);

  // Joins the bus as nodeId (1-125) after kListenMs of silence. Again with
  // another ID to change it: start() calls stop() first. stop() forgets the
  // node table, pending calls (their callbacks run with kCancelled) and
  // transfer IDs; subscriptions and listeners stay registered.
  bool start(uint8_t nodeId, CanBus *bus, uint32_t nowMs);
  void stop();

  // The firmware's loop: every received frame, then tick().
  void onFrame(const CanardCANFrame &frame, uint32_t nowMs);
  void tick(uint32_t nowMs);

  // Registration, normally once at boot. False when the table is full.
  bool subscribe(const Subscription &s);
  bool listen(const NodeListener &l);

  // Sending; false unless online, or when libcanard's pool is full.
  bool broadcast(uint64_t signature, uint16_t dataTypeId, uint8_t *transferId, uint8_t priority,
                 const uint8_t *payload, uint16_t len);
  bool respond(const CanardRxTransfer &request, uint64_t signature, const uint8_t *payload, uint16_t len);
  Client &client();

  // Own status, published in NodeStatus and GetNodeInfo.
  void setHealth(uint8_t h);
  void setMode(uint8_t m);
  void setVendorStatus(uint16_t v);

  State state() const;
  uint8_t nodeId() const;       // 0 when off
  uint32_t nowMs() const;       // the time of the frame or tick being handled
  uint32_t uptimeS() const;     // since start(), as published

  const NodeInfo *find(uint8_t id) const;
  const NodeInfo *findByName(const char *name, uint8_t after = 0) const;  // online nodes, by ID order
  uint8_t nodeCapacity() const;
  const NodeInfo &nodeAt(uint8_t i) const;   // i < nodeCapacity(); id 0 = a free row

  struct Stats {
    uint32_t txQueueFull;       // broadcasts, responses or calls libcanard couldn't queue
    uint32_t busRefused;        // frames CanBus::send refused (retried later)
    uint32_t rxTransfers;
    uint32_t tableFull;         // a new node found no free or offline slot
    uint32_t idConflicts;
    uint32_t ownIdEchoes;       // frames with our source ID that weren't a conflict
  };
  const Stats &stats() const;

protected:
  struct Storage;               // pointers and sizes, filled by StaticNode
  explicit Node(const Storage &s);
};

// All storage inside the object; no allocation. Placement new into
// caller-provided memory (e.g. PSRAM) works.
template <size_t PoolBytes, uint8_t MaxNodes, uint8_t MaxSubs, uint8_t MaxListeners,
          uint8_t MaxPending, uint8_t MaxTransferIds, uint16_t MaxRetryPayload,
          uint8_t MaxPins = Node::kDefaultPins /* 4 */>
class StaticNode : public Node { /* arrays sized by the parameters */ };

using AmidalaNode = StaticNode<8192, 48, 24, 4, 64, 64, 16, 32>;  // a full bus (v0.8.0)
using SmallNode   = StaticNode<1024, 8, 8, 2, 2, 4, 8>;     // body controller, dome
using BridgeNode  = StaticNode<2048, 8, 12, 4, 4, 8, 8>;    // the STM32 bridge
}
```

Design notes on the API:

- **Responses route through the Client, not subscriptions.** For a response, libcanard's accept
  callback asks the Client whether a call to that (source, service) is pending, and takes its
  signature from there. A response nobody waits for is dropped before reassembly.
- **Several calls to one (dest, service) can be pending at once**, for example a GetSet read by
  index and a GetSet write to the same board, or SAVE and ERASE. Each send takes the next transfer
  ID for that pair, and a response is matched to its call by (source, service, transfer ID).
- **Transfer IDs** live in a fixed table keyed by (dest, service). When it's full, the
  least-recently-used entry is reused and that pair starts again from 0. That's harmless:
  receivers forget a transfer ID after about 2 s.
- **Retry payloads:** a single-try call keeps no copy. A call with `tries > 1` keeps up to
  `MaxRetryPayload` bytes, and `call()` refuses a bigger one. All of DpsCanLink's retried reads fit
  in 16 bytes: GetNodeInfo 0, GetBatteryPreset 1, GetSet read by index about 4.
- **Timeouts** are per try. After the last try the callback runs with `kTimeout`. A retry that
  can't be queued (libcanard's pool is full, e.g. after a bus-off) waits up to one more timeout
  for room, then the call ends with `kTimeout`, so a pool that stays full can't hold a slot
  forever. For writes,
  DpsCanLink passes PowerManager's step timeout, so the two time out together.
- **Discovery is built in.** The core sends GetNodeInfo (3 tries) to every node that appears,
  restarts or comes back. Features watch `kIdentified` and match on `name`. DpsCanLink no longer
  sends GetNodeInfo itself.
  - A try that can't be queued (libcanard's pool or the pending table is full) isn't counted. It
    goes out again on a later tick, so only unanswered requests use up `kInfoTries`.
  - On a restart or return, a node already `kKnown` keeps its name and identity, with
    `refreshing` set, until a new answer replaces them or `kNoInfo` clears them. A DPS board's
    BOOT event and first readings arrive before it answers GetNodeInfo again, and an `acceptFrom`
    that checks the name must not drop them. A node that was `kNone` is asked again, since it may
    have been reflashed.
- **Receiving never stops.** In `kListening` and in `kIdConflict` the node still receives frames,
  fills its table and dispatches broadcasts to subscriptions. A DPS LOW_BATT_CRITICAL event must
  reach Amidala's safety policy even when Amidala can't transmit. Only sending stops: `broadcast`,
  `respond` and `call` return false or 0, and GetNodeInfo requests go unanswered.
- **Nodes heard while listening are asked once online.** DPS boards are usually on the bus before
  Amidala starts, so every node that appeared during `kListening` gets its GetNodeInfo as soon as
  the node goes `kOnline`.

### Behaviour

- **Clock:** a 64-bit microsecond clock built from a 32-bit millisecond counter, as Amidala does,
  so `millis()` wrapping is harmless.
- **NodeStatus:** published every 1 s at priority 24. Health, mode and the vendor status code come
  from the setters. Uptime counts from `start()`.
- **GetNodeInfo server:** always on. It answers from `Identity` and the current status.
- **Node table:** filled from every NodeStatus. A new node, a node whose uptime went backwards, or one that comes back
  after `kOfflineMs` (3 s, three missed NodeStatus) gets a GetNodeInfo request (3 tries), after
  this node's `askDelayMs()` (v0.8.2). The
  table keeps the reply. When it's full, a new node takes the slot of the node offline longest.
  A node that is still online is never evicted for an unpinned one. If every slot is online, the
  new node waits, ignored, until a slot frees, and `tableFull` counts it.
- **Pinned nodes** (v0.3.1): `Node::pin(id)` marks up to `maxPins()` nodes this one must always
  track (4 by default; StaticNode's `MaxPins` sets it since v0.8.0, and `AmidalaNode` has 32),
  such as a serial bridge's host. A pinned node joining a full table takes the row of the
  unpinned node heard from least recently, which gets a `kOffline` event, and `evicted` counts
  it. A pinned node's row is never reused for an unpinned one, even while it is offline, so it
  returns to its own row. Pins outlive `stop()`. `SerialBridge` pins each port's host while it
  has one, and `SerialHost` pins each link's bridge, so neither misses the other leaving on a
  crowded bus. Features can register for
  "node appeared / restarted / went offline" events, which is how Amidala's DPS link finds
  `com.punderworks.droidpowersense` boards without its own discovery code.
- **Listen before talk:** after `start()` the node stays silent for 1.5 s, which is longer than the
  NodeStatus period. A NodeStatus from its own node ID in that time means another node has it:
  nothing we sent can be echoed back yet. The node then goes to `kIdConflict`. Otherwise it goes
  `kOnline`.
- **Conflict detection while online:** CAN controllers don't receive their own frames. But a
  bridge or WirelessCAN pair that re-emits frames could hand ours back, so hearing our own source
  ID isn't proof of a conflict by itself. Only a **NodeStatus from our ID whose uptime differs
  from ours by more than 1 s** counts. An echo of our own NodeStatus carries our uptime. Every
  other frame from our ID is ignored and counted in `ownIdEchoes`. On a conflict the node:
  - stops transmitting (it keeps receiving);
  - sets `kIdConflict`;
  - counts the event.

  It leaves `kIdConflict` only through `stop()` and `start()`. The application decides what to do:
  Amidala shows it in the web UI, and DPS's equivalent is a config fix.
- **MaestroCAN node IDs.** MaestroCAN boards run identical firmware and a droid may have several, so
  each picks its own ID in 100–119. This is the board's firmware, not the library's:
  - The first choice comes from the STM32's unique ID. The board skips IDs it has heard, and saves
    the one it joins with. It uses the saved ID from then on.
  - On `kIdConflict` it picks another free ID, calls `stop()` and `start()`, and saves the new one.
  - It waits a random time before each `start()`. Boards powered on together otherwise leave the
    listening phase together, with uptimes too close for the 1 s conflict test, and would share an
    ID unnoticed. With the delay, the later one hears the first and moves.
  - An ID can therefore change. Address a MaestroCAN by its `GetPortInfo` label, never by ID.
- **Bridges must not echo.** A requirement on WirelessCAN and any other forwarder: never re-emit a
  frame onto the bus it was received from, and never forward in a loop when three or more boards
  bridge the same buses. The uptime rule above keeps a stray echo from taking a node off the bus,
  but echoes still waste bandwidth and confuse libcanard's duplicate detection.
- **Request client:** `Client::call(dest, sig, id, payload, len, prio, tries, timeoutMs, cb, ctx)`.
  - Every (destination, service) pair gets its own transfer ID.
  - `tries` defaults to 1: no retry. Pass more only for idempotent reads, never for writes or
    commands (see requirement 6 below).
  - A retry is sent with a new transfer ID and forgets the old one, so a late reply to an earlier
    try is ignored, as in Amidala today.
  - The callback runs once, with the response or a timeout.
  - The number of pending calls is fixed (`MaxPending`).
- **Decode in the handler.** libcanard frees a multi-frame transfer's buffer blocks as soon as the
  receive callback returns, so a handler must decode the `CanardRxTransfer` before it returns and
  must not keep the pointer. (Found writing PR 2's tests: a copy decoded afterwards read a
  reused block.)
- **Routing:** `shouldAccept` accepts a transfer only if a subscription matches its type and ID,
  and returns that subscription's signature. Core types (NodeStatus, GetNodeInfo) are
  subscriptions that the node registers itself. Any request without a subscription is left
  unanswered, as DroneCAN v0 expects.
- **NodeStatus skips libcanard** (v0.8.1). libcanard keeps a receive state (one 32-byte pool
  block) for each (type, source) whose transfer it accepts, single-frame ones included, and frees
  it only after 2 s of silence. NodeStatus comes from every node once a second, so it held one
  block per node on the bus for good: on a bus of 31 or more nodes that was every block a
  `SmallNode` (32) has and most of a `BridgeNode`'s (64), and they could no longer send. A
  NodeStatus is always one frame, so `onFrame()` decodes it from the frame itself. A frame that
  isn't a whole NodeStatus (both tail bits, 8 bytes), or comes from node 0, is dropped. A repeat
  just refreshes the row, so libcanard's transfer-ID checks aren't missed. Other types still go
  through libcanard: their duplicates matter.
- **GetNodeInfo at power-on** (v0.8.2). Every node asks GetNodeInfo of each new node in its
  table. When a full bus starts together, the first nodes everyone hears each got about 45
  requests within a second and owed that many replies (about 7 frames each), more than a
  `SmallNode` or `BridgeNode` pool holds, so some stayed unidentified. Two changes:
  - A node waits `askDelayMs()` before asking a node that appeared, restarted or came back:
    `(own ID % 64) × 25 ms`, 0 to 1575 ms. Every bridge ID gets its own step, and no step is
    shared by more than two IDs. Retries keep the offset, so the asks stay spread out.
  - GetNodeInfo requests to this node skip libcanard, like NodeStatus: each asker would hold a
    receive state here for 2 s or more. The request is empty, so always one frame, and answering a
    repeat twice is harmless. Anything that isn't a single empty frame is dropped.
- **Flush:** after every send and every received frame, drain libcanard's queue into `CanBus`
  until it refuses a frame.
- **Housekeeping:** `canardCleanupStaleTransfers` once a second.

### What Amidala's DPS link needs from the core

From the Amidala session, checked against `DpsCanLink` and `test_dps_can.cpp`:

1. **Late replies are ignored.** Each (board, service) pair has its own transfer ID. A reply is
   matched to its request by transfer ID, so a reply to an earlier try or an abandoned operation is
   dropped. `Client` does this.
2. **Restart and return events.** The node table raises distinct events: *appeared* (new node),
   *identified* (GetNodeInfo answered), *restarted* (uptime went backwards, or a NodeStatus with
   mode or uptime showing a fresh boot), *back online* (heard again after `kOfflineMs`) and
   *offline*. DpsCanLink re-reads a board on *restarted* and *back online*.
3. **Caller-provided memory.** Amidala builds the link in PSRAM with placement new into a
   `heap_caps_malloc` block. `StaticNode<…>` keeps all of its storage inside the object and never
   allocates, so constructing it in place with placement new works. A `Node` constructor that takes
   external buffers covers boards that want the pool somewhere else.
4. **Stop and restart with a new ID at runtime.** `stop()` leaves the bus and forgets every node,
   subscription state and pending call (subscriptions themselves stay registered). `start(newId)`
   rejoins with a fresh listen-before-talk. It needs no reboot.
5. **Source filtering.** DPS accepts power messages only from nodes already identified as DPS
   boards. A `Subscription` carries an optional `bool (*acceptFrom)(void *ctx, uint8_t source)`
   that is called from libcanard's accept callback. It returns false to drop the transfer before
   any frames are reassembled, which saves pool space.
6. **Retries are per call and off by default.** Only idempotent reads are retried: GetNodeInfo,
   GetBatteryPreset by index, and param GetSet reads by index. Writes are sent once: param set,
   ExecuteOpcode SAVE/ERASE, RestartNode and `punderworks.power.Command`. Resending a RESTORE or
   ERASE whose first reply was merely late would run it twice. PowerManager times writes out and
   tells the user. So `tries` on `Client::call` defaults to 1, and a caller passes more only for
   a read that is safe to repeat. PowerManager keeps its own step timer, since it serves the
   serial and WCB links too. The core's `kTimeout` replaces only DpsCanLink's own bookkeeping, and
   DpsCanLink passes `kStepTimeoutMs` as the call's timeout.
7. **Several pending calls per (board, service)** (C1). A parameter refresh and a parameter
   write, or SAVE and ERASE, are in flight to the same service at once. Responses are matched by
   transfer ID.
8. **Identity survives a restart** (C2). The name is kept until GetNodeInfo answers again, so the
   BOOT event and first readings after a DPS reboot aren't filtered out.
9. **Discovery retries what couldn't be queued, and the table never evicts an online node** (C3),
   except for a pinned one (v0.3.1).
10. **No false ID conflicts behind bridges** (C4). See *Conflict detection while online*.
11. **Listening still receives**, and nodes heard while listening are asked for GetNodeInfo once
    online. Amidala's test rig advances the sim clock by `kListenMs` after `start()`.

### What stays in Amidala

`DpsCanLink` becomes a feature on top of `Node`:

- `PowerLink`;
- catalog and parameter reads;
- the commands;
- the conversions to the power model.

It subscribes to BatteryInfo, CircuitStatus and the `punderworks.power` messages, uses `Client`
for its requests, and uses node-table events for discovery. The diff to Amidala's tests should be
mostly mechanical. I'll check this with the Amidala session before PR 3.

### Tests

A `SimBus` connects several `Node`s in one process. Each `send()` delivers the frame to every
other node, with optional drop, delay and reordering. Tests cover:

- discovery;
- restart detection;
- retries and late replies;
- pool exhaustion;
- listen-before-talk;
- ID conflicts;
- subscription routing;
- the 32-bit `millis()` wrap.

Amidala's `test_dps_can.cpp` is the model. Tests run under ASan and UBSan, and CI enforces a
coverage floor.

### Size budget

The STM32C092 is the constraint. Targets: node core plus libcanard at most 12 KB flash and at most
2 KB RAM, plus the pool (1 KB on the bridge). CI checks this by building a minimal STM32 example
and printing its size. The check starts as a report; it becomes a hard limit later, by your call.

Measured for PR 3 (arm-none-eabi-gcc 9.3.1, `-mcpu=cortex-m0plus -Os`, `--gc-sections`, newlib
nano). The image was a minimal `main` with a `SmallNode`, start, onFrame and tick:

| | Flash | RAM |
|---|---|---|
| Whole image | 11,540 B | 2,404 B |
| Empty `main` baseline | 484 B | 132 B |
| **Node core + libcanard + the types it uses** | **≈ 11.0 KB** | **≈ 2.2 KB** |

The `SmallNode` object is 2,216 B of RAM, of which 1,024 B is the pool, so it sits within budget.
v0.3.1 doubled its node table to 8 rows (+528 B; a row holds a node's name and unique ID), since
the bus already has five boards and a full table can't track a newcomer. The bridge uses
`BridgeNode` instead: a 2 KB pool for serial traffic both ways and 8 rows, about 3.9 KB in all.

The pool is shared: each queued frame takes a block, and so does every (source, type) libcanard
is receiving from (its receive state stays allocated until stale transfers are cleaned up, every
second). `Node::poolStats()` reports capacity, use and peak; `Node::Stats::rxOutOfMemory` counts
frames dropped because no block was free, which loses their transfer. Size a board's pool from
the peak under its heaviest traffic.
GetNodeInfo answers and replies use a stack-allocated `uavcan_protocol_GetNodeInfoResponse` of
about 380 B: size the bridge's stack for it. `scripts/size_m0.sh` measures this, and CI's
"Cortex-M0+ Size Report" job prints it on every PR (report only).

### The node core in Rust

`dronecan::node_core::Node` in the `pundercan` crate is the same node: the same states, constants
(`LISTEN_MS`, `OFFLINE_MS`, `INFO_TRIES`, the ask delay), node table, pins and eviction, events,
NodeStatus and GetNodeInfo read straight from their frames, conflict detection, and calls with
retries and per-pair transfer IDs (`client`, `transfer_ids`). `rust/tests/node_core.rs` runs it
on a simulated bus and follows `test/test_node` case for case.

It differs only where Rust and no heap call for it:

- Sizes are const generics with defaults (`Node<NODES, SUBS, PINS, PENDING, RETRY, TIDS, TX,
  RX_SLOTS, RX_CAP, EVENTS>`), as `StaticNode`'s template sizes.
- Nothing is stored about the bus. `on_frame`, `tick`, `broadcast`, `respond` and `call` take
  the `CanBus` to send on.
- No callbacks. `on_frame` returns the transfer the application gets (`Received`): a message or
  request it subscribed to, or a call's response. Node events and calls that ended without one
  queue up as `Event`s, read with `next_event`. A full queue drops the event and counts it in
  `Stats::events_lost`, so read them every loop.
- Subscriptions carry an optional `accept_from` filter that gets the sender's table row, in place
  of `acceptFrom`'s context pointer.
- Frames wait in `tx_queue::TxQueue`, highest priority first, a transfer queued whole or not at
  all. `queue_stats()` is `poolStats()` for it, and `Stats::rx_out_of_memory` counts transfers
  the reassembler had no slot or room for.

### The service helpers in Rust

`safety`, `text_command`, `capi_exchange` and `bus_monitor` in the crate are the C++
`SafetyPublisher`/`SafetyMonitor`, `TextCommandServer`/`TextCommandSender`,
`CapiExchangeServer`/`CapiExchangeClient` and `BusMonitor`/`canardFrameFrom`, with the same
constants, rules and stats. They send through the `Transport` trait, which `Node::on_bus(&mut
bus)` gives, and, like the node, they return results where C++ calls back:

- A server's `take(&transfer)` copies the request out of the received transfer (`None` for any
  other transfer). The board runs its dispatcher, then calls `answer(link, &request, ...)` once
  the transfer is no longer borrowed.
- A client's `send` returns the call's handle. The node's `Received::Response` goes to its
  `on_response(handle, &transfer)` and `Event::CallEnded` to `on_ended(handle, status)`. Each
  returns `None` or `false` for a call that isn't its own.
- `SafetyMonitor::on_transfer` and `tick` return the `SafetyChange` the C++ listener gets.

`rust/tests/helpers_on_nodes.rs` runs them between two nodes.

## ESP32 TWAI adapter (PR 4)

Implemented. Two parts, so the logic is tested natively and the adapter stays thin:

- **`BusMonitor`** (`src/punder_can/bus_monitor.h`), hardware-agnostic. It takes a
  `ControllerStatus` reading (state, TEC, REC and the controller's cumulative counters), keeps
  `BusStats`, and says what to do: start bus-off recovery once per bus-off, then restart the
  controller when recovery leaves it stopped, asking again on every reading until it runs. It also
  counts error-passive entries, bus-offs, recoveries and the last bus-off time. `canardFrameFrom`
  converts a received frame and rejects what DroneCAN never uses: 11-bit IDs, remote frames, more
  than 8 bytes. The STM32 FDCAN adapter can reuse both.
- **`Esp32TwaiBus : CanBus`** (`src/punder_can/esp32/`), built from Amidala's `TwaiCanBus` on the
  legacy `driver/twai.h` (present in IDF 5.5). `begin(Esp32TwaiConfig)` / `end()`, non-blocking
  `send` and `receive`, and `service(nowMs)` every loop, which reads `twai_get_status_info` into
  the monitor and carries out its action. Compiled only when `ESP_PLATFORM` is defined, and left
  out of coverage.

Decisions:

- **Explicit timing.** `punderworksTiming()`, not `TWAI_TIMING_CONFIG_1MBITS()`. That macro differs
  between chips and IDF versions: 75 % on the S3 and C3, 80 % on chips that clock TWAI from the
  crystal.
- **Pins, queue lengths (TX 32, RX 64), timing and acceptance filter** are in the config. The
  filter defaults to accept-all, not extended-only as first planned: the SJA1000-style filter
  can't select on the IDE bit (an 11-bit frame's ID bits overlap a 29-bit frame's), so
  standard-ID and remote frames are dropped in software and counted as `rxIgnored`.
- **Stats:** `txFrames`, `txRefused` (queue full or not running), `rxFrames`, `rxIgnored`, the
  controller's `txFailed`, `rxMissed`, `rxOverrun`, `arbLost` and `busErrors`, TEC and REC,
  `errorPassive`, `busOff`, `recoveries` and `lastBusOffMs`.

CI builds `examples/esp32_node` for `esp32-s3-devkitc-1` and `esp32-c3-devkitm-1` against
pioarduino 55.03.39, pinned by exact release URL, with `-Wall -Wextra`. It fails on any warning
from PunderCAN or the example; the framework's own headers warn under `-Wextra`, so not `-Werror`.

## Bit timing

### What each controller can do at 1 Mbit/s

| MCU | Clock | Limits | 1 Mbit/s options |
|---|---|---|---|
| ESP32-S3, ESP32-C3 (TWAI) | APB 80 MHz | BRP **even**, 2–16384; TSEG1 1–16; TSEG2 1–8; SJW ≤ 4 (IDF `twai_ll.h`) | 20 tq (BRP 4), 10 tq (BRP 8), 8 tq (BRP 10) |
| ESP32-C5 (DPS, esp-hal `canfd`) | 80 MHz | BRP 1–255; prop 1–127; PS1 0–63; PS2 1–63 | 8, 10, 16, 20, 40, 80 tq |
| STM32C092 (FDCAN) | 48 MHz (HSI48) | NBRP 1–512; NTSEG1 2–256; NTSEG2 2–128 | 8, 12, 16, 24, 48 tq |

The sample point is (1 + TSEG1) / total time quanta. What each sample point needs:

| Sample point | ESP32-S3 / C3 | ESP32-C5 | STM32C092 |
|---|---|---|---|
| 75 % | 20 tq: 1+14+5, SJW 4 ✓ | ✓ | ✓ |
| 80 % | 20 tq: 1+15+4, SJW 3 ✓ | ✓ | ✗ (79.2 % at 24 tq) |
| 85 % | 20 tq: 1+16+3, SJW 3 ✓ (TSEG1 at its maximum) | ✓ | ✗ (83.3 % or 87.5 %) |
| 87.5 % | 8 tq: 1+6+1, SJW 1 only | ✓ | ✓ |

The S3 and C3 can only reach 87.5 % with an 8-quantum bit and a 1-quantum phase segment 2, which
leaves no room to resynchronize. That rules out 87.5 % for any bus with an ESP32-S3 or C3 on it.

Today's nodes: Amidala 75 % (IDF default, 8 tq, SJW 1), DPS 81.25 % (16 tq). The 87.5 % in
DroidCANBridge's notes isn't reachable by the ESP32s.

The UAVCAN/CAN physical layer spec and CiA 301 recommend 87.5 % at 1 Mbit/s, and permit 75–90 %.
Linux and Zephyr default to 75 % above 800 kbit/s because many controllers can't reach 87.5 %. On
a droid-sized bus (a few metres), propagation delay doesn't limit us. What matters is that every
node samples at about the same place.

### Decision: 80 %

80 % sits in the middle of the permitted range, and every ESP32 hits it exactly with a 4-quantum
phase segment 2 and SJW 3. The STM32 is 0.8 % off.

| MCU | Settings |
|---|---|
| ESP32-S3 / C3 | `{.clk_src = TWAI_CLK_SRC_DEFAULT, .quanta_resolution_hz = 20000000, .brp = 0, .tseg_1 = 15, .tseg_2 = 4, .sjw = 3, .triple_sampling = false}`: BRP 4, 1+15+4 = 20 tq. This is IDF's own 1 Mbit/s preset on crystal-clocked chips. |
| ESP32-C5 (DPS) | `Timing { baud_rate_prescaler: 4, propagation_segment: 10, phase_segment_1: 5, phase_segment_2: 4, sync_jump_width: 3 }`: 1+10+5+4 = 20 tq. |
| STM32C092 | Prescaler 2, TSEG1 18 tq, TSEG2 5 tq, SJW 4 tq (each written to `FDCAN_NBTP` minus 1): 1+18+5 = 24 tq, 79.2 %. |

Changes this needs elsewhere, reported to those sessions and not made from here:

- Amidala moves from the IDF macro to the PunderCAN struct when it adopts the library.
- DPS changes `CAN_TIMING` from 81.25 % to 80 %: [DroidPowerSense #39](https://github.com/PunderWorks/DroidPowerSense/pull/39).

Alternatives considered:

- **75 %:** exact on every controller, and Amidala needs no change. It sits at the edge of the
  permitted range.
- **85 %:** the closest the ESP32s get to the recommended 87.5 %, but it uses the S3's maximum TSEG1
  and leaves a shorter phase segment 2. It's worth choosing only if a third-party node fixed at
  87.5 % will share the bus. DroidCANBridge's notes mention motor controllers setting the bit rate.

## Vendor IDs

### Free ranges

Upstream DSDL (pinned `a63c1cb`) already uses these vendor IDs:

- **Messages:** between 20000 and 20052 (with gaps), 20100, 20200, 20300–20306, 20402–20407, 20500,
  20554, 20790 and 21910. The exact list is in [`docs/ids.md`](ids.md).
- **Services:** 210–217 (Hobbywing) and 240–242 (MPPT, Hobbywing).

Only one node per bus should serve a given vendor service ID. A message ID can collide with
third-party gear on the same bus, such as a Hobbywing ESC, so we stay clear of every ID upstream
uses.

### Decision

The register itself is [`docs/ids.md`](ids.md).

Every PunderWorks block sits in 20600–20789 (messages) and 218–239 or 243–255 (services), which
upstream doesn't use. DPS's IDs are already inside them.

| Family | Namespace | Messages | Services | Notes |
|---|---|---|---|---|
| Power (DPS) | `punderworks.power` | 20600–20619 | 218–223 | 20600, 20601, 220 and 221 used and frozen |
| Common / protocol | `punderworks.protocol` | 20620–20639 | 224–227 | Safety stop, controller heartbeat, app descriptor query |
| Serial (bridge) | `punderworks.serial` | 20640–20659 | 228–231 | Data, credits, port config |
| Command | `punderworks.command` | 20660–20679 | 232–233 | Addressed text commands (`XX:` strings) |
| Body | `punderworks.body` | 20680–20699 | 234–235 | |
| Wireless (WirelessCAN) | `punderworks.wireless` | 20700–20719 | 236–237 | Link stats |
| Audio (Amidala) | `punderworks.audio` | 20720–20739 | 238–239 | Play, Control, Status |
| Capabilities API | `punderworks.capi` | 20740–20759 | 243–244 | CAPI lines (Exchange) |
| Reserved | | 20760–20789, 20800–20999 | 200–209, 245–255 | Assigned through `docs/ids.md` by PR |

Arbitration only compares type IDs between frames of the same priority, so these blocks don't
order anything. Urgency comes from the priority field. Safety stop goes at priority 8, or lower
(more urgent) if you want it to beat DPS events.

## Firmware update (done: PRs 6–9, v0.2.0)

The standard DroneCAN v0 flow, with Amidala as the only file server. The design is split so
every decision is in hardware-agnostic code, tested natively; the ESP32 OTA calls sit in a thin
adapter.

### Roles

| Role | Who | What it does |
|---|---|---|
| **Server** | Amidala | Answers `file.GetInfo` and `file.Read` for one staged image, through `ImageSource` |
| **Updater** | Amidala | Checks the image against the target, sends `file.BeginFirmwareUpdate`, tracks progress, verifies the result |
| **Updatee** | ESP32 boards (body controller, WirelessCAN); DPS in Rust | Pulls the image with `file.Read`, writes its inactive OTA slot, checks it, restarts, confirms or rolls back |

The STM32 bridge needs its own CAN bootloader (later, separate design). Devices behind a bridge
are never flashed over CAN. Amidala itself is updated over Wi-Fi, never over CAN.

### The flow

1. **Upload.** The user uploads an image in Amidala's browser UI. Amidala stages it (PSRAM, most
   likely) and reads its [app descriptor](#app-descriptor). An image without exactly one valid
   descriptor is refused. Daughter-board images reach Amidala only this way; Amidala releases
   bundle none.
2. **Match.** Amidala lists the online nodes whose GetNodeInfo `name` equals the descriptor's
   board name and whose hardware version is within its range, with their current and the new
   version. The user picks the target and confirms.
3. **Begin.** Amidala sends `file.BeginFirmwareUpdate` (`source_node_id` 0, i.e. itself, and the
   image path) as a single try: retries stay off for writes. The target answers at once:
   - `ERROR_OK`: it accepted, and sets NodeStatus mode `SOFTWARE_UPDATE`;
   - `ERROR_INVALID_MODE`: the board says it isn't safe now (it is moving something, say). The
     board decides through a callback; Amidala shows the message;
   - `ERROR_IN_PROGRESS`: an update is already running.

   The target also refuses with `ERROR_INVALID_MODE` and the message "rollback disabled in this
   build" if it was built without bootloader rollback (see [Rollback](#rollback)).
4. **Transfer.** The target calls `file.GetInfo`, checks the size fits its slot, then calls
   `file.Read` from offset 0 up, one request in flight, until a response carries fewer than 256
   bytes. Reads are idempotent, so each has 3 tries with a 500 ms timeout. Any error, a size
   mismatch, or a read that fails all its tries aborts the update. Amidala shows progress from the
   offsets it serves.
5. **Check and switch.** As the data streams in, the target scans it for the app descriptor (see
   below). After the last byte it requires: exactly one descriptor, its own board name, its own
   hardware version in range, and the platform's own image check (ESP-IDF's checksum and SHA-256
   in `esp_ota_end`). Only then does it write the [update marker](#rollback), select the new slot,
   wait about 100 ms so its last NodeStatus goes out, and restart.
6. **Confirm or roll back.** The new image boots unconfirmed (see [Rollback](#rollback)).
7. **Verify.** Amidala watches for the target to restart (NodeStatus uptime goes back to 0 and
   the node table re-asks GetNodeInfo) and compares `software_version` major, minor and
   `vcs_commit` with the descriptor. Equal: success. The old version: the update failed or rolled
   back.

Amidala runs one update at a time. On failure the target goes back to `OPERATIONAL` with its old
image still running, sets health `WARNING` for 10 s, and keeps the reason for the board to
report. Amidala decides an update failed when:

- the target leaves `SOFTWARE_UPDATE` without restarting;
- no `file.Read` arrives for 10 s;
- the target isn't back online 30 s after its last read; or
- it comes back with the old version.

If Amidala restarts mid-update, the target's reads time out and it aborts. Nothing on the target
changes until step 5 succeeds.

### Wire details

- **Path.** `ImageSource::path()` is two bytes, `"f"` plus a counter digit. The digit only has to
  differ from the last staged image's (it wraps after 10); nothing may rely on it being unique. With the path last in `file.Read`'s request (the tail-array encoding), offset (5
  bytes) plus path (2) fill exactly one frame, so a read request is a single frame. The server
  answers `NOT_FOUND` for any other path, so a target still reading a replaced image fails
  instead of mixing two images.
- **Priority.** Update traffic is priority 24, the lowest of ours: control traffic wins every
  arbitration.
- **Speed.** A full `file.Read` response is 256 data bytes plus a 2-byte error and the transfer
  CRC: 38 frames, about 6 ms at 1 Mbit/s. With Amidala's turnaround, expect 20–30 KB/s, so about a
  minute for a 1.3 MB ESP32 image. The bus is busy but not blocked, because of the priority. More
  than one read in flight can come later if a minute is too long.
- **Queues.** A 38-frame response is more than `Esp32TwaiConfig`'s default TX queue of 32. That's
  fine: the node moves frames from libcanard's queue to the bus until the bus refuses one, keeps
  the rest, and tries again on every `tick()` and received frame. libcanard's queue is in priority
  order, so control traffic queued behind a response still goes first. A full response uses 38 of
  `AmidalaNode`'s 256 pool blocks (8192 B in 32-byte blocks; 128 before v0.8.0).

### App descriptor

A fixed-layout struct in every PunderWorks image, so Amidala and the target can tell what an
image is for before running it. It's the same for every MCU and language: DPS emits the same
bytes from Rust, and the STM32 bridge from C.

Little-endian, 8-byte aligned, 80 bytes:

| Offset | Field | Type | Notes |
|---|---|---|---|
| 0 | magic | `char[8]` | `"PWAppDsc"` |
| 8 | layout | `uint8` | 1 |
| 9 | hw_major | `uint8` | The hardware this image runs on |
| 10 | hw_minor_min | `uint8` | |
| 11 | hw_minor_max | `uint8` | Inclusive |
| 12 | sw_major | `uint8` | Reported in GetNodeInfo |
| 13 | sw_minor | `uint8` | Reported in GetNodeInfo |
| 14 | sw_patch | `uint8` | Shown in Amidala's UI; GetNodeInfo has no field for it |
| 15 | reserved | `uint8` | 0 |
| 16 | vcs_commit | `uint32` | Short git hash; reported in GetNodeInfo |
| 20 | reserved | `uint32[3]` | 0. Room for a size and CRC stamped after the build, if the STM32 bootloader needs them |
| 32 | board | `char[48]` | The node name, e.g. `com.punderworks.body`, NUL-padded |

- PunderCAN provides the struct and a macro that defines it, in a header that needs only
  `<stdint.h>`: no libcanard and no node. A sketch that isn't a PunderCAN node can carry a
  descriptor and use the scanner, e.g. Amidala V1, and Amidala's own Wi-Fi OTA can refuse an
  image for another board (`com.punderworks.amidala`, hardware 1 for V1 and 2 for V2, with V2 Lite a
  minor in V2's range).
- When the board is a node, its `Identity` is built from the descriptor (name, software version,
  VCS commit), so GetNodeInfo and the image can't disagree, and the reference keeps the linker
  from dropping the descriptor. A sketch that isn't a node must read it some other way, e.g. to
  print its version: `--gc-sections` drops an unread descriptor, and the `retain` attribute
  isn't honoured by every toolchain (the ESP32-S3's ignores it).
- Readers scan the whole image at 4-byte steps for the magic (the struct is 8-byte aligned in
  memory, but an ESP32 image file only keeps segments 4-byte aligned), then check `layout` and that
  `board` is NUL-terminated. The scanner holds the magic bit-inverted, so code that scans for
  descriptors doesn't plant a second match in its own image. The scanner is a small state
  machine fed chunk by chunk, so the target checks while streaming and Amidala checks in place.
- ESP-IDF has its own `esp_app_desc_t`, which carries a version string but no hardware range and
  doesn't exist on the STM32; ours is one format for every board. ESP-IDF's own image integrity
  check (checksum and SHA-256) stays in force on top.

Implemented (`src/punder_can/app_descriptor.h`): `AppDescriptor`, `PUNDERCAN_APP_DESCRIPTOR`,
`appDescriptorValid`, `AppDescriptorScanner` (an 80-byte ring, constant stack, every aligned
start checked) and `identityFrom()`. `scripts/count_descriptors.py` does the same scan on an image
file; CI runs it on the ESP32 example's `firmware.bin` and requires exactly one.

### Rollback

ESP32 targets use their two OTA slots and ESP-IDF's rollback. A new image boots
`PENDING_VERIFY`; if it resets before it is confirmed, the bootloader starts the old image again.

**Every updatee build must have rollback on** (`CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE=y`). The
pinned Arduino-ESP32 (3.3.9) prebuilt libraries have it, but a board with its own
`sdkconfig.defaults` may not: Amidala's sets it to `n`, and board repos copy each other's setup.
The ESP32 sink checks the build's `CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE` and reports itself
unusable when it's off, and the updatee then refuses `BeginFirmwareUpdate` (see the flow). A
runtime look at the running slot's state can't tell: an image flashed over USB has no OTA state
either way.

**The update marker.** Before restarting into a new image, the CAN updatee writes a marker to NVS
(it survives every kind of reset, unlike RTC memory): the slot it wrote and the node ID that sent
`BeginFirmwareUpdate` (its `source_node_id`, or the caller when that is 0). Amidala's node ID is a
setting, not a constant, so this is how the new image knows which node to listen for.

Arduino confirms a pending image itself in `initArduino()` unless the sketch overrides the weak
`verifyRollbackLater()` to return true. PunderCAN supplies a one-line macro that does that; then
at startup:

- **A pending image with the marker** (it came over CAN) is confirmed only when it has shown it
  works on the bus:
  - the node is online (out of its listening phase, with no ID conflict);
  - it has received NodeStatus from the node in the marker (receive works); and
  - the controller has accepted its own NodeStatus frames (transmit works), for 10 s.

  If that hasn't happened 60 s after boot, it calls
  `esp_ota_mark_app_invalid_rollback_and_reboot()` and the old image comes back. Boards may add
  their own checks before confirming.
- **A pending image without the marker** came some other way, such as the board's own Wi-Fi OTA
  on a bench or in a droid with CAN off. It is confirmed at once, as Arduino would, or by the
  board's own check if it supplies one. It never waits for Amidala.

The marker never outlives the boot it was written for:

- The updatee writes it *before* selecting the new slot. A power cut between the two leaves the
  old image booting with a marker for the other slot, which the next rule clears. The other order
  would boot the new image without a marker, and it would confirm untested.
- At startup the marker counts only if the running slot is the one it names and that image is
  `PENDING_VERIFY`. Otherwise (after a rollback, a USB flash, or a failed restart) it is cleared
  and ignored.
- It is cleared as soon as the image is confirmed, and just before
  `esp_ota_mark_app_invalid_rollback_and_reboot()`.

So an image installed later into that slot over Wi-Fi or USB never finds a marker and never waits
for Amidala.

Amidala's side of this: it must stay on the bus, sending NodeStatus, for at least a minute after
an update, so its CAN needs an enable of its own, not only the DPS setting. Its UI blocks its own
OTA and restart until the target confirms or 60 s pass.

**Erase before reading.** A flash sector erase stalls the CPU for tens of ms, longer than a whole
`file.Read` response takes to arrive (about 6 ms), so an erase with a read in flight can overrun
the controller's receive buffer. An updatee erases the space a read will fill before it sends the
read, never during one. Erasing the whole slot up front isn't the answer either: a 1.3 MB erase
takes seconds, the node sends nothing meanwhile, and Amidala would see it go offline. So
`Esp32OtaSink` opens the slot with `OTA_WITH_SEQUENTIAL_WRITES`, which erases each sector inside
`esp_ota_write` as the writes reach it, and `Updatee` writes from `tick()`: after the response
that carried the data and before it sends the next read.

**DPS** (Rust, esp-hal, ESP32-C5; its `docs/firmware-update-over-can.md`) implements the same
updatee:

- Its own ESP-IDF bootloader with rollback on, and a new 4 MB partition table with two OTA slots
  of 1984 KiB (one USB reflash per board).
- `esp-bootloader-esp-idf`'s `OtaUpdater` writes and selects the slot and sets the OTA state. It
  doesn't validate an image, so DPS checks the ESP image format (segment checksum and SHA-256)
  itself before selecting.
- Rollback-on is a build-time fact (a committed bootloader), checked at build time.
- No ESP-IDF NVS: the marker lives in its own reserved flash sector (0xB000) with a magic and a
  CRC.
- The descriptor is a `#[used]`, `#[repr(C, align(8))]` static in `.flash.appdesc.punderworks`,
  which lands at image offset 0x120; its identity is built from it.
- DPS refuses with `ERROR_INVALID_MODE` unless idle (under 2 A for 5 s) and with the load on.
- Its image is about 206 KB.

### Interfaces

```cpp
// Amidala: what the file server reads (implemented over the PSRAM upload).
class ImageSource {
public:
  virtual ~ImageSource() {}
  virtual const char *path() const = 0;   // what BeginFirmwareUpdate names
  virtual uint32_t size() const = 0;
  // Up to len bytes at offset; returns the count (0 at the end), or -1 on error.
  virtual int32_t read(uint32_t offset, uint8_t *buf, uint16_t len) = 0;
};

// Updatee: where the image goes (Esp32OtaSink over esp_ota_*; a memory sink in tests).
class FirmwareSink {
public:
  virtual ~FirmwareSink() {}
  virtual uint32_t capacity() const = 0;               // the inactive slot's size
  virtual bool begin(uint32_t size) = 0;
  virtual bool write(uint32_t offset, const uint8_t *data, uint16_t len) = 0;
  virtual bool finish() = 0;   // the platform's own check; select the new image
  virtual void abort() = 0;
};
```

Only Amidala serves images; the STM32 bridge never does.

### Code PRs

6. App descriptor (struct, macro, scanner) and the file server over `ImageSource`. *Done:*
   `FileServer` (`src/punder_can/file_server.h`) answers GetInfo and Read for the staged image's
   path, `NOT_FOUND` for any other, and `IO_ERROR` (never a short read, which would mean EOF)
   when the source fails. Its stats carry the latest read's client, offset and time for the
   updater.
7. Updatee: the state machine over `FirmwareSink`, NodeStatus mode, abort paths, the update
   marker and confirm rules, and `Esp32OtaSink` with its rollback check. *Done:*
   - `Updatee` (`src/punder_can/updatee.h`) answers BeginFirmwareUpdate (refusing with the sink's
     reason, the board's busy check, or IN_PROGRESS), sets mode `SOFTWARE_UPDATE`, sends GetInfo
     and the reads from `tick()` at priority 24 (3 tries of 500 ms each; a request that can't be
     queued is retried for 5 s), writes and scans each chunk between reads, then checks the size,
     the descriptor (exactly one, this board's name and hardware) and `FirmwareSink::finish`, and
     restarts 100 ms later. On failure: the sink is aborted, the old mode comes back, and health is
     `WARNING` for 10 s; `lastResult()` says why.
   - `ImageConfirmer` (`src/punder_can/image_confirmer.h`) applies the rollback rules above over a
     `BootState`. "Transmit works" is measured as no frame refused by the controller
     (`Node::Stats::busRefused` unchanged): a controller whose frames get no acknowledgement
     retries them until its queue fills and it refuses more.
   - `Esp32OtaSink`, `Esp32BootState` and `PUNDERCAN_DEFER_OTA_CONFIRM()`
     (`src/punder_can/esp32/esp32_ota.h`): the ESP-IDF calls, the NVS marker (namespace
     `pundercan`, key `updmark`: magic, slot address, source node), and the build-time rollback
     check. The ESP32 example uses all of them, and CI builds it for the S3 and C3. Tested natively with a memory sink and SimBus, including every
   abort path; CI compiles the ESP32 sink.
8. Updater, for Amidala: matching, BeginFirmwareUpdate, progress, the failure timeouts and
   verification. *Done:* `Updater` (`src/punder_can/updater.h`).
   - `start(target, image)` refuses, changing nothing, when an update is running, the image
     hasn't exactly one valid descriptor, the target isn't online and identified, or the image
     doesn't fit it (`Updater::fits()`, also for listing candidates). It serves the image, then
     sends BeginFirmwareUpdate once (a command: never resent).
   - It follows the target through node-table events and the file server's stats: progress
     from the reads, `kNoReads` after 10 s without one, `kAborted` on a status without
     `SOFTWARE_UPDATE` (once one with it was seen, or 1.5 s after the target accepted: a status
     queued before the answer can still arrive after it), `kNotBack` 30 s after the last read or
     the restart, or if GetNodeInfo goes unanswered.
   - After the restart, GetNodeInfo decides: the new major, minor and VCS commit start a 60 s
     settling period, the old ones are `kOldVersion`, others `kWrongVersion`. A restart while
     settling is checked again: the old version back is `kRolledBack`; the new one keeps the
     original deadline.
   - `busy()` stays true until the update is done, settling included: Amidala blocks its own OTA
     and restart while it is. It uses one of the node's listener slots.

### Rust

`update::file_server::FileServer` and `update::updater::Updater` in the crate follow the same
rules: the answers and stats above, `start()`'s refusals, the timeouts, the handoff to a
bootloader, verification and settling. `rust/tests/updater.rs` runs them against a scripted board
and follows `test/test_updater`, and `file_server.rs`'s unit tests follow `test/test_file_server`.
The differences come from Rust and no heap:

- `FileServer` holds no image. `set_serving(true)` is `setImage(&image)`; the image is handed to
  each `answer(link, &request, Some(&mut image))` after `take(&transfer)` copies the request out.
  `ImageSource::read` returns `Option<usize>`, `None` on error.
- `Updater` takes the server in each call (`start`, `on_response`, `on_ended`, `on_event`,
  `tick`), in place of holding it, and gets node events and ended calls from the node's event
  queue like the other helpers. `read_descriptor` and `fits` are free functions.
- `Transport::node_info(id)` reads the node table for it, so a test or a board can drive it
  through `Node::on_bus`.

## Safety stop (done: #11, v0.3.0)

Boards that move things (the body controller's doors and arms, a dome or periscope board, any
future drive board) must stop when Amidala says so, and also when Amidala stops saying anything.
Today Amidala decides every stop itself: the e-stop, the motor-off switches, a power stop from
DroidPowerSense, the remote's failsafe. Over CAN it shares that decision with the boards.

### One message, sent all the time

`punderworks.protocol.Safety` (message 20620) is Amidala's **motion permit**. Amidala broadcasts it
at 10 Hz and at once on any change, at priority 0 (the highest: it beats every other frame on the
bus, DPS events included). It is 4 bytes, one frame; 10 frames a second is about 0.1 % of the bus.

```
uint8 stopped      # groups that must not move: DRIVE 1, DOME 2, BODY 4, OTHER 8 (255: all)
uint8 reason       # NONE, ESTOP, REMOTE_LOST, POWER, MOTORS_OFF, UPDATE (shown, not acted on)
uint16 timeout_ms  # stop everything if no Safety arrives for this long (100–2000)
```

A board moves a group only while **both** hold:

- the controller's latest Safety is fresh: younger than its `timeout_ms` (500 ms until the first
  one arrives, and clamped to 100–2000 ms), and
- that group's bit in `stopped` is clear.

So a stop is a state, not an event: a lost frame can't lose a stop, a board that boots or rejoins
mid-stop is stopped at once, and Amidala crashing, restarting, losing power or losing its CAN
link stops everything within `timeout_ms`. A board with CAN safety turned on doesn't move after
boot until it has heard a permit.

- **Groups** let Amidala keep the dome turning while the feet are off (the motor-off switches and
  power stops are already per drive and dome in Amidala's `MotorLock`). `BODY` covers doors, arms
  and lifters; `OTHER` is anything else that moves. A board says which groups it owns.
- **Stopping** means aborting the motion now and refusing motion commands while stopped. It
  doesn't mean resuming what was interrupted when the permit returns: a board that comes back
  from a stop does nothing until it's told to move again (like the body controller's `BD:STOP`
  today). That's why a returning permit can safely clear a stop with no extra "resume" step.
  Amidala's own re-enable rules (`MotorLock`, `SafetyStopLatch`) decide when `stopped` clears.
- **Who counts.** Only the controller's messages count: the board is configured with its node ID
  (a setting, default 10, as Amidala's own ID is a setting). Safety from any other node is
  ignored, so a stray or misconfigured node can neither stop nor release the droid. A future
  stand-alone e-stop button board asks Amidala, which then sets the bits.
- **The timeout comes from Amidala**, so it's set in one place. WirelessCAN adds a little latency;
  the default 500 ms leaves room for it.
- **During a firmware update** Amidala stops nothing by itself; the board being updated stops its
  own motion (`Updatee` refuses while it's busy, through its busy check). `REASON_UPDATE` exists for
  an Amidala that chooses to stop the droid while it updates a board.

### Code

- `SafetyPublisher` (Amidala): holds `stopped`, `reason` and `timeout_ms`; `set()` publishes at
  once when they change, `tick()` every 100 ms.
- `SafetyMonitor` (boards): `attach(node, controllerId, groups)`; `allowed(group)`; `tick()` applies
  the timeout; a callback fires the moment a group the board owns becomes stopped (so it can abort
  motion from inside the receive path or the tick, without polling), and again when it's allowed.
  It also counts permits, stops and timeouts for the board's status page.

## Text commands (done: #12, v0.3.0)

Amidala already drives the body controller, the dome and other boards with short text commands
(`BD:STOP`, `BD:TOPARMPCT50`, `:OP01`), sent today over serial, through the WCB. Over CAN the same
strings go straight to the board.

`punderworks.command.Text` (service 232):

```
uint8[<=120] text        # the board's own command, as on its serial port
---
uint8 result             # OK, UNKNOWN, BUSY, REFUSED (e.g. stopped by Safety), INVALID
uint8[<=100] reply       # optional text answer, for queries
```

- **Addressed, with an answer.** A service, not a broadcast: the command goes to one node, and the
  caller learns whether it was understood. Commands are never resent (`tries` 1): a resent
  "open the door" that was only late would run twice.
- **The board's own language.** PunderCAN doesn't parse commands. The board passes the text to the
  same dispatcher its serial port uses, so a command works the same either way.
- **Streams.** An analog trigger sends about 20 commands a second. Each is a single-frame request
  and response (`BD:TOPARMPCT50` is 14 bytes: 3 frames), well within the bus. The caller uses
  `CallSpec::timeoutMs` short enough that a lost answer frees its pending slot quickly.
- **Priority 16**, below Safety (0) and DPS events (8), above firmware update traffic (24).
- **Safety first.** Text is never the way to stop: a board refuses motion while Safety says stop,
  whatever the command says.

### Code

- `TextCommandServer` (boards): `attach(node, handler)`; the handler gets the text (NUL-terminated,
  in a buffer that lives only during the call), the caller's node ID and a reply buffer, and
  returns the result.
- `TextCommandSender::send(node, dest, text, timeoutMs, callback, ctx)` (Amidala): encodes, calls
  once, and decodes the answer for the callback. A fixed table of 8 slots holds each call's
  callback, so up to 8 commands can wait for answers at once, with no heap.

## Serial bridging (done: #13, v0.3.0)

DroidCANBridge (STM32C092) puts a serial device on the bus: a board that only speaks serial,
or a serial line that used to run through the WCB. Bytes from the device's TX reach a host node
(normally Amidala), and the host's bytes reach the device's RX.

### Types

- `punderworks.serial.Data` (message 20640): `peer` (the node at the other end), `port` (0 on a
  one-port bridge), `seq` (+1 per message in this direction), `data` (up to 64 bytes). Messages,
  not services: a byte stream has no answer to wait for, and a stream of service calls would
  spend a pending slot and a response per chunk.
- `punderworks.serial.Credit` (message 20641): `peer`, `port`, `next_seq` (the `seq` it expects
  next), `window` (bytes it can take now).
- `punderworks.serial.Configure` (service 228): `port`, `baud` (0: unchanged), `format` (8N1,
  8E1, 8O1, 8N2); answers `result` and the actual `baud`. The caller becomes the port's host.
- `punderworks.serial.GetPortInfo` (service 229): a port's label, profile and line settings. See
  [Serial port info](#serial-port-info-v050).

### Rules

- **A port has one host**, the node that last configured it. The bridge sends its RX bytes to the
  host only (`peer` = host) and accepts Data only from the host (`peer` = bridge). Until a host
  configures it, it sends nothing. If the host goes offline (no NodeStatus for 3 s), the bridge
  forgets it.
- **Credit flow control, host to device.** The device's UART is far slower than CAN (9600 baud is
  under 1 KB/s), so the bridge's TX buffer would overflow. The bridge sends Credit when it is
  configured, whenever its free space grows by a quarter of the buffer, and at 1 Hz. The host may
  have at most `window` bytes in flight beyond `next_seq`; it holds the rest. Device to host needs
  none: Amidala reads far faster than any UART fills.
- **Batching, device to host.** The bridge sends a Data message when it has 64 bytes, or when the
  line has been quiet for 2 ms (a few characters at 115200 baud), whichever comes first. So a
  command line arrives whole, and a 115200-baud stream costs one message per 64 bytes.
- **Loss.** Frames aren't resent. A gap in `seq` is counted as lost data, so a host can resync its
  own protocol (most device protocols are line-based and recover by themselves). Credit prevents
  the overflow that would otherwise be the common loss.
- **Pool reserve.** On a busy bus, queued frames wait in libcanard's pool, and a full Data message
  is 10 of them. The bridge and host send Data only while `serial::kPoolReserve` (8 blocks, 256 B)
  stays free beyond it, so a serial stream never starves NodeStatus, Credit, answers or
  reception. Held Data goes once frames drain (`poolWaits` counts the waits).
- **Priority 16** for Data and Credit, 24 for Configure.

### Code

- `SerialBridgePort` (bridge): one UART over caller-provided RX and TX ring buffers;
  `onUartRx()`, `nextUartTx()`; applies Configure through a small `UartControl` interface (the
  STM32 adapter in DroidCANBridge's repo). `SerialBridge` owns the node's Data and Configure
  subscriptions, routes them to up to 4 ports, and sends batches and Credit in `tick()`.
- `SerialLink` (host): one bridged port; `configure(baud, format)`, `write()` (queued within
  credit), a callback for received bytes, and counters for lost and refused bytes. `SerialHost`
  owns the Data and Credit subscriptions and routes them to up to 4 links. Since v0.8.0 the board
  picks the size: `StaticSerialHost<MaxLinks, InfoSlots>` (on `SerialHostBase`), with
  `SerialHost` = `<4, 4>` and `AmidalaSerialHost` = `<32, 8>`, one link for every bridge ID.
  `remove(link)` takes a link out: it cancels a Configure still waiting (its callback gets
  `kCancelled`), unpins the bridge unless another link uses it, and the link can be added again. A link starts a new
  session (seq 0 both ways) when it sends Configure, keeps at most 128 messages unacknowledged,
  and ignores a Credit for messages it hasn't sent in this session.
- A node holds one subscription per type, so a node is a bridge or a host, not both.

### Rust

`serial_bridge::SerialBridge` and `serial_link::SerialHost` in the crate follow the same rules:
sessions, seq numbers, credit (a window, sent on change, at a quarter drained and every second),
batching by size and `QUIET_MS`, the queue reserve, pins, and forgetting a host or bridge that
goes offline or restarts. `rust/tests/serial.rs` runs them between real nodes and follows
`test/test_serial`. The differences come from Rust and no heap:

- The bridge holds its ports, `SerialBridge<PORTS, RX, TX>`, and addresses them by port number
  (`on_uart_rx(port, ...)`, `next_uart_tx(port, ...)`, `set_info(port, ...)`). The board's UARTs
  are one `Uarts` implementation, keyed by port, in place of a `UartControl` per port.
- The host holds its links, `SerialHost<LINKS, TX, INFO>`, and a `LinkId` names each one.
  Received bytes come back as `HostEvent::Data`, and the Configure and GetPortInfo answers as
  `HostEvent::Configured` and `HostEvent::PortInfo`, through `on_transfer`, `on_response` and
  `on_ended`, as for the other helpers. Node events go to each side's `on_event`.
- `QUEUE_RESERVE` (8 frames of the transmit queue) is `serial::kPoolReserve`.
- `remove` cancels a waiting Configure. The node's `CallEnded` event for it, handed to
  `on_ended`, comes back as `Configured` with `Cancelled`.

## Serial port info (v0.5.0)

Every bridge has a label its builder chooses (`dome-front-psi`) and a device profile (what it's
connected to). Amidala needs both: sequences target a bridge by label, and logs name the device
instead of a node ID. The label can't go in GetNodeInfo's name, because firmware update matches
images on that name (`com.punderworks.droidcanbridge`), so it gets its own service.

`punderworks.serial.GetPortInfo` (service 229, in the serial block):

```
uint8 port
---
uint8 result             # RESULT_OK 0, RESULT_NO_PORT 1
uint8 profile            # PROFILE_CUSTOM 0, ASTROPIXELS 1, PSI_PRO 2, MAESTRO 3, HCR 4
uint32 baud              # in use now
uint8 format             # in use now: Configure's FORMAT_*
uint8 host               # the port's host; 0: none
uint8[<=32] label        # printable ASCII; empty: none
```

- **Any node may ask, and asking changes nothing**: it doesn't make the caller the host. Amidala
  asks when it identifies a node named `com.punderworks.droidcanbridge`, port by port until
  `RESULT_NO_PORT`.
- **Profiles are one shared table.** The constants live in the DSDL, so the bridge and Amidala
  use the same numbers. Bridges store them in their settings, so a value never changes meaning; a
  new profile takes the next number. Adding a constant doesn't change the signature. A bridge may
  report a number this library doesn't name, and the host passes it through.
- **Baud and format are what the UART uses now**, whether a host configured it or the bridge
  applied its profile's defaults at boot. `UartControl` reports them (`baud()`, `format()`).
- **Sizes.** The label is the tail array, so it has no length byte: the response is at most 41 B
  (6 frames), the request 1 B.
- **Priority 24**, as Configure. A read, so the host tries twice (500 ms each).

### Code

- Bridge: `SerialBridgePort::setInfo(profile, label)` sets what it reports; it refuses a label
  over 32 characters or outside printable ASCII (0x20–0x7E), changing nothing. `SerialBridge`
  subscribes to GetPortInfo in `attach()` and answers by itself; on a `BridgeNode` that's its third
  of 12 subscriptions. `UartControl` gains `baud()` and `format()`, which every adapter must
  implement (a source change for DroidCANBridge's STM32 adapter, not a wire change).
- Host: `SerialHost::requestPortInfo(bridge, port, callback, ctx)` works for any bridge, linked or
  not, with up to `kInfoSlots` in flight (4 on a `SerialHost`, 8 on an `AmidalaSerialHost`). The callback gets a `SerialPortInfo`
  (label NUL-terminated), or null on timeout or an answer that doesn't decode
  (`stats().malformed`).

## STM32 bridge CAN bootloader (core done: #14, v0.3.0; STM32 adapter done: DroidCANBridge v0.2.0)

The ESP32 boards update into a spare slot and roll back. The STM32C092FC (256 KB flash in 2 KB
pages) has room for two slots, but not a second copy of its own vector table without help,
and its ROM bootloader only speaks UART. So it gets a small CAN bootloader of its own, and the
rest of the firmware-update flow stays the same from Amidala's side.

### Layout

| Flash | Size | What |
|---|---|---|
| `0x0800_0000` | 32 KB | Bootloader: a `SmallNode`, an `Updatee` and a flash sink. Never updated over CAN. |
| `0x0800_8000` | 222 KB | The application, with its app descriptor. Linked to start here; it sets `VTOR` first thing. |
| `0x0803_F800` | 2 KB | Settings page shared by both: node ID, controller ID, serial settings. |

### Flow

1. The **application** handles `BeginFirmwareUpdate` like any updatee would, except that its sink
   doesn't write flash: it answers `OK`, writes a **handoff record** (magic, source node, path) to
   RAM that survives a reset (a `.noinit` section at a fixed address), and resets.
2. The **bootloader** starts on every reset. If there's a valid handoff record, it clears it and
   runs the update itself: same node ID, NodeStatus mode `SOFTWARE_UPDATE`, then `GetInfo` and
   `Read` from the source, erasing each 2 KB page before the read that fills it.
3. It checks the image as every updatee does (one descriptor, this board, this hardware) plus a
   CRC-32 over the whole image (below), then restarts into it.
4. With no handoff record, the bootloader checks the application (descriptor, CRC). A good one
   runs at once. A bad or missing one (power cut mid-update) keeps the bootloader on the bus, in
   mode `MAINTENANCE`, answering GetNodeInfo with the bootloader's own identity and accepting
   `BeginFirmwareUpdate` directly. So the bridge can't be bricked over CAN; the UART ROM bootloader
   stays the last resort.

There's no rollback (one slot), but there's no need for one: a bad image never runs, because the
CRC is checked on every boot.

### The image CRC

The STM32 image is a plain binary, with no integrity check of its own (the ESP32 image has
ESP-IDF's). `scripts/stamp_image.py` writes the image size and a CRC-32 into the descriptor's
reserved words after the build, as the descriptor layout anticipated:

- `reserved[0]`: image size in bytes;
- `reserved[1]`: CRC-32 (IEEE, as zlib's) of the whole image with these two words read as 0;
- `reserved[2]`: `0x53544D50` ("STMP"), so a reader knows the first two are set.

ESP32 images are never stamped (espflash and esptool append a SHA-256 over the image, which a
later change would break).

### Amidala's side

The application's reset into the bootloader is a restart before the first read. `Updater` must
treat a restart while it waits for the first read as that handoff, not as the end of the update:
it keeps serving and waits for reads (the `kNoReads` 10 s window covers the reset and the
bootloader's 1.5 s listening phase).

### Code (here; the STM32 adapter is in DroidCANBridge's repo)

- `HandoffRecord`: the record's layout, `write()`, `take()` (read and clear) over a caller-given
  RAM area.
- `imageStamped()` and `imageCrcOk()`: the stamp and CRC check over an image in memory (flash, on
  the STM32), with a small table-free CRC-32.
- `bootDecision()`: given the handoff record and the application's check, what the bootloader
  does: run the app, update, or stay in maintenance.
- `HandoffSink`: the application's `FirmwareSink` that writes the handoff record and resets,
  through a `FirmwareSink::handoff()` hook the Updatee calls once it has answered OK (other sinks
  keep the default, which reads the image as before).
- `Updatee::startFrom()`: the bootloader starts the update from the record, with no request.
- `Updater`: the restart-before-first-read handoff, once per update; a second restart before any
  read is a crash. As with every restart, Amidala sees it only if the uptime in the new NodeStatus
  is below the last one, so a bootloader that finished in under a second or two would look like a
  board that never restarted. A real image takes several seconds.
- `scripts/stamp_image.py`, tested, and `scripts/count_descriptors.py` taught to report the stamp.

### The bootloader core in Rust

The `pundercan` crate has the same core, byte for byte, so a Rust board could use the same
bootloader scheme:

- `update::bootloader::HandoffRecord` writes and takes the same 212-byte record (`HDOF`, source,
  path length, the path, CRC-32). Both tests check the same golden bytes.
- `check_image`, `image_crc`, `image_stamped` and `boot_decision` match `checkImage`, `imageCrc`,
  `imageStamped` and `bootDecision`. The Rust test stamps the same image as the C++ test and as
  `stamp_image.py` and gets the same CRC (`0x394F0D63`).
- `Update::begin_handoff` is `HandoffSink`: it answers `BeginFirmwareUpdate` and returns the record
  to write, and the update then only restarts. `Update::start_from` is `Updatee::startFrom`.
- `crc32_update` chains a CRC-32 as C++'s `crc32(data, len, crc)` does, and
  `AppDescriptor::to_bytes` gives the descriptor's 80 bytes.

### The STM32 adapter (DroidCANBridge PR #16, v0.2.0, 2026-12-21, on PunderCAN v0.5.1)

DroidCANBridge built the bootloader on this core: the flash sink, the handoff RAM, the linker
scripts, the reset and `stamp_image.py` in its build. Not yet tested on hardware.

- The bootloader reports the board's name with software version 0.0, so `Updater` never takes it
  for an app. When the app fails its check, it reports `MODE_MAINTENANCE` and `HEALTH_WARNING`.
- If an update fails before anything is erased, it resets back into the old app after
  `Updatee::kWarningMs`.
- The handoff record is the top 256 B of RAM (`0x20007700`), kept out of both images with
  `maximum_ram_size`.
- Size on the STM32C092: 26,224 B of the 32 KB slot, with STM32duino (UART and TIM HAL disabled).

## CAPI exchange (done: #18, v0.4.0)

The Capabilities API (CAPI, in PunderWorks/CapabilitiesAPI) is a line protocol boards speak on
serial: discovery (`CAPI,*,WHO?,<nonce>`), descriptions, settings. Over CAN the same lines go to one
node, so a board runs one CAPI handler for both links. The line format, checksums and commands are
CAPI's (its `docs/serial.md`, "CAN"); PunderCAN only carries the lines.

`punderworks.capi.Exchange` (service 243, in the `punderworks.capi` block):

```
uint8 index              # which reply line to return; 0 runs the request
uint8[<=63] line         # request line, checksum included
---
bool more                # another reply line follows
void7
uint8[<=179] line        # one reply line, checksum included; empty = no reply
```

- **One line per call.** A CAPI reply can be several lines. Index 0 runs the request and returns
  line 0; index N > 0 returns line N, rebuilt on demand, so the board keeps no state between
  calls. The client keeps asking with the next index while `more` is set.
- **Writes run once.** A write (SET, SAVE, RESET, MOVE, HOME, RELAX) runs only at index 0; at any
  other index the board returns an empty line. Calls are never resent (`tries` 1), as with text
  commands.
- **Silence is an empty line.** Where serial would say nothing (wrong board id, bad checksum, an
  index past the end), the board answers with an empty line and `more` false. A node without the
  service doesn't answer at all: the call times out (CAPI's client waits 500 ms) and the node shows
  as "not reporting". Discovery walks the node table and calls each node, with no random delay.
- **Sizes.** Each array is the last field of its half, so it has no length prefix (tail-array
  optimisation). `void7` keeps the reply line byte-aligned for anyone reading a capture. The
  longest request is 64 B (10 frames), the longest reply 180 B (26 frames). 179 is CAPI's serial
  limit: any line that fits on serial fits on CAN.
- **Priority 16**, as text commands.

### TX budget

Every frame waiting to go out takes one 32 B block of libcanard's pool until it's sent, so a reply
of n bytes holds 1 + ⌈(n + 2 − 7) / 7⌉ blocks (n + 2 for the transfer CRC; one frame for n ≤ 7):

| Reply line | Encoded | Frames = TX blocks |
|---|---|---|
| 20 chars | 21 B | 4 |
| 60 chars | 61 B | 9 |
| 120 chars | 121 B | 18 |
| 179 chars | 180 B | 26 |

`SmallNode` has 32 blocks, so a full-length line only goes out when little else is queued; when it
can't be queued, `CapiExchangeServer::stats().replyFailed` counts it and the client times out. CAPI
asks a board to have room for its own longest reply line: on a `SmallNode`-class board, keep lines
short. `BridgeNode` (64) and `AmidalaNode` (256) have room. The client receiving a reply holds
about 7 blocks for it until the last frame arrives.

### Code

- `CapiExchangeServer` (boards): `attach(node, handler)`; the handler gets the line
  (NUL-terminated, valid only during the call), the index and the caller's node ID, and fills a
  reply line and `more`. An empty line is always sent with `more` false.
- `CapiExchangeClient::send(node, dest, line, index, timeoutMs, callback, ctx)`: encodes, calls
  once, and gives the callback the reply line and `more`. Eight slots, no heap. An answer that
  doesn't decode reads as no reply.

### CapabilitiesAPI

CapabilitiesAPI (v0.1.0 and later) builds on these helpers in its header-only `capabilities/pundercan/exchange.h`:
`PunderCanBoard` wraps `CapiExchangeServer` around a `capabilities::Board`, and
`PunderCanClientPort` wraps `CapiExchangeClient` and the node table as a `CapiClient` port. Boards
add both libraries; PunderCAN doesn't depend on CapabilitiesAPI, so the dependency runs one way.

The adapter `static_assert`s `capi::kMaxRequest` (63), `capi::kMaxReply` (179) and
`CapiExchangeClient::kSlots` (8). The two sizes are fixed by the type anyway; changing the slot
count breaks CapabilitiesAPI's build, so coordinate it there first.

### Rust (v0.9.0)

The `pundercan` crate has the type in `dronecan::types::punderworks::capi`: `Exchange`, with
`ExchangeRequest` (`index`, `line: Bytes<63>`) and `ExchangeResponse` (`more`, `line:
Bytes<179>`), encode and decode only. Its signature is checked against the DSDL like the other
types. DroidPowerSense asked for it; WirelessCAN may use it too. Since v0.11.0 the crate also has
the helpers, `capi_exchange::CapiExchangeServer` and `CapiExchangeClient` (see "The service
helpers in Rust"): a Rust board takes the request, calls CapabilitiesAPI's Rust
`Board::answer_exchange`, and answers with the line, which can be 26 frames.

## Wireless link status (v0.7.0)

WirelessCAN gateways join wired CAN segments over ESP-NOW (one gateway per segment, all in radio
range, split horizon, no filtering; WirelessCAN's `docs/firmware.md`). Each gateway, and any
ESP-NOW air node, reports how its link is doing so Amidala's monitor can show it.

`punderworks.wireless.LinkStatus` (message 20700, in the wireless block):

```
uint32 frames_to_air      # CAN frames sent over ESP-NOW
uint32 frames_from_air    # CAN frames received over ESP-NOW
uint32 wire_tx_dropped    # frames from the air dropped: wire transmit queue full
uint32 air_tx_failed      # ESP-NOW unicasts not acknowledged after the radio's retries
uint16 loop_suspect       # wire frames matching one this node put on the wire from the air in
                          # the last 50 ms: another gateway is on the same wire
uint8 channel             # Wi-Fi channel
Peer[<=6] peers           # tail array
```

`punderworks.wireless.Peer` (nested only, no ID): `node_id`, `role` (`ROLE_GATEWAY` 0,
`ROLE_AIR_NODE` 1, `ROLE_MONITOR` 2: WirelessCAN's HELLO role byte, permanent), `rssi_dbm`,
`last_heard_ms` (saturates at 65535: "long ago"), `packets_rx`, `packets_lost` (sequence gaps),
`packets_duplicate`.

- **Once a second, priority 24** (status). Counters are since boot and wrap.
- **Sizes.** The fixed part is 19 B and each peer 17 B; the peers are the tail array, so at the
  6-peer cap a message is 121 B, 18 frames (the generated `MAX_SIZE`, 122, counts the length prefix
  a nested copy would carry). The gateway sizes its pool and TX queue for a full message and counts
  failed queues. Amidala (128 blocks) reassembles it easily.
- **Both languages.** The C code is generated; the Rust crate has `types::punderworks::wireless`
  by hand, its signature (and Peer's, which folds into it) checked against the DSDL.
- `check_ids.py` skips types without an ID, like Peer: they have no register row and reach the
  wire only through their parent's signature.

## Rust crate (v0.6.0)

DroidPowerSense started in Rust with its own DroneCAN code, and WirelessCAN is Rust too. So that
the Rust boards share one implementation, as the C++ boards share `src/`, the generic parts of
DPS's `dps-core` moved here as the `pundercan` crate in `rust/`.

- **What it holds.** `dronecan`: the wire encoding (bits, float16, the transfer CRC), frames,
  splitting transfers into frames and reassembling them, the bit timing (plain numbers for the
  ESP32-C5 and for the classic TWAI on the C3 and S3: 1 Mbit/s, and 500 kbit/s for other buses),
  the standard types the boards use and the `punderworks.*` types; `param` (GetSet and ExecuteOpcode over a board's
  `ParamTable`) and `node` (NodeStatus during an update, the GetNodeInfo response).
  `update`: the app descriptor and its scanner, the ESP image check, the update marker, the
  transfer from `BeginFirmwareUpdate` to the restart, and confirm-or-roll-back. `crc32`.
- **What stays in each board.** Its own state in messages, its parameter table, its flash and OTA
  glue, and its rules for when an update may start, must stop and may restart
  (`update::transfer::Conditions`; DPS: start only with the load idle and the battery not
  critical, abort on a load cutoff). The chip ID, the slot's sector size and the marker's flash
  sector are parameters.
- **Same rules as the C++ core.** `no_std`, no heap, `sha2` the only dependency. The firmware
  update follows [Firmware update](#firmware-update-done-prs-69-v020): the same timeouts, the same
  10 s healthy / 60 s deadline confirm rules. The update marker keeps its `DPUM` magic, so an image
  updated across the move keeps its marker.
- **Types by hand, checked twice.** The types are written by hand for now (generation from the
  DSDL is a follow-up). Each declares `NAME`, `ID` and `SIGNATURE`. `tests/dsdl_signatures.rs`
  recomputes every signature from this repo's `dsdl/` and from the standard definitions in
  `rust/tests/fixtures/dsdl` (copied at the generator's DSDL pin, which the test checks), and
  `scripts/check_ids.py` checks each Rust PunderWorks type against [`docs/ids.md`](ids.md). The
  crate may implement fewer types than the register lists.
- **The app descriptor matches byte for byte.** `test/fixtures/app_descriptor.hex` is one golden
  descriptor that the C++ test and the Rust test both decode.
- **CI.** The `rust` job runs `cargo fmt --check`, clippy with `-D warnings`, `cargo test`, and
  builds for `riscv32imac` (ESP32-C5) and `riscv32imc` (ESP32-C3), with the toolchain pinned in
  `rust/rust-toolchain.toml` (1.100.1). It is in `CI Result`'s `needs`.
- **One version for both languages.** The crate's version is the library's and ships in the same
  tag: `pundercan = { git = "https://github.com/PunderWorks/PunderCAN", tag = "v0.6.0" }`. A
  release note lists any changed signature, since DPS, Amidala and every board using a type move
  together.
- **License.** The crate is MIT, like the rest of PunderCAN. The code came from DroidPowerSense,
  which is GPL-2.0-only; Jessica, the sole author of DPS's `src/core`, relicensed the moved
  modules as MIT for this crate on 2026-12-21. DPS itself keeps its license.

## Parameters

A board serves `uavcan.protocol.param.GetSet` and `ExecuteOpcode` from its own parameter table,
in both libraries: Rust's `dronecan::param` and C++'s `param_server.h`. They are plain functions
over the decoded request, not node features: the board decodes in its handler, calls them and
sends the response.

- The board implements `ParamTable`: find a parameter by name or by index (for walking the
  table), its definition (name, default, min, max), get, and set. Set converts between integer and
  real as the parameter needs and returns whether the value changed. Values are integers (booleans
  are 0 or 1) or reals; string parameters aren't supported.
- `get_set` / `answerGetSet` finds the parameter by name, or by index when the name is empty. An
  unknown name, or one that isn't valid UTF-8, gets an empty response, as the standard requires.
  A value in the request is set first; a refused value is ignored and the current one returned. It
  reports which parameter changed, so the board decides when to save.
- `opcode` / `paramOpcode` says whether ExecuteOpcode asks to save or erase. Both are flash work
  the board does, and `execute_opcode_response` / `executeOpcodeResponse` builds the answer.

## ESP image check

A board whose firmware stack has no `esp_ota_end` (esp-bootloader-esp-idf, the Rust boards) checks
a received ESP image itself before selecting its slot, as ESP-IDF's `esp_image_verify` would: the
header (magic `0xE9`, 1–16 segments, the chip ID, `hash_appended`), the segment layout, the XOR
checksum (`0xEF` XORed with every byte of segment data) and the appended SHA-256. The image
streams in, so the check is fed piece by piece and holds no copy. It fails on another chip's
image, an image larger than the slot, a short image, or bytes after the end.

Both libraries have it: Rust's `update::image::ImageCheck` and C++'s `EspImageCheck`
(`esp_image.h`, with a portable `Sha256` in `sha256.h`, since the core can't use a platform
library). `test/fixtures/esp_image.hex` is a golden 1,120-byte ESP32-C5 image that both tests
accept and reject with a bit flipped.

The update marker that goes with it (see "Rollback") is in both too: Rust's `update::marker` and
C++'s `UpdateMarker` (`update_marker.h`). Both write 16 bytes: `DPUM`, the slot address, the
source node, three zero bytes and a CRC-32. Each test checks the same golden bytes. The ESP-IDF
boards keep using `esp32/esp32_ota.h`'s own marker.

## C++ and Rust parity

From 2026-12-21 (Jessica), everything added to one library is added to the other in the same PR,
with tests on both sides (AGENTS.md, "Feature parity"). Chip adapters are the only exception. These
gaps were already there when the rule was set. Close each one in its own PR and strike it here;
never add to this list.

PunderWorks types missing from Rust:

- ~~`punderworks.serial.Data`, `Credit`, `Configure`, `GetPortInfo`~~ (v0.10.0)
- ~~`punderworks.protocol.Safety`~~ (v0.10.0)
- ~~`punderworks.command.Text`~~ (v0.10.0)
- ~~`punderworks.audio.Play`, `Control`, `Status`~~ (v0.10.0)

Every type in [ids.md](ids.md) is now in both libraries. `rust/tests/punderworks_wire.rs` checks
these against the C encoder's bytes for the same values.

C++ features missing from Rust:

- ~~Node core: the node table with discovery and pins, the `Client` (pending calls with timeouts),
  subscriptions and listeners~~. Rust has it now in `dronecan::node_core` (see "The node core in
  Rust").
- ~~Serial bridging: `SerialBridge`/`SerialBridgePort` and `SerialHost`/`SerialLink`~~. Rust has
  them now (see "Serial bridging", "Rust").
- ~~`SafetyStop`, `TextCommandServer`/`Client`, `CapiExchangeServer`/`Client`, `BusMonitor`~~.
  Rust has them now (see "The service helpers in Rust").
- ~~The firmware-update server side: `Updater` and `FileServer` (Amidala serves images)~~. Rust
  has them now (see "Firmware update", "Rust").
- ~~The STM32 bootloader core: `HandoffRecord`, `imageStamped()`/`imageCrcOk()`, `bootDecision()`,
  `HandoffSink`, `Updatee::startFrom()`~~. Rust has it now in `update::bootloader` and `Update`
  (see "The bootloader core in Rust").

Rust features missing from C++:

- ~~`param`: GetSet and ExecuteOpcode served from a board's `ParamTable`~~. C++ has it now as
  `param_server.h` (see "Parameters" below).
- ~~`update::image`: the ESP image check~~. C++ has it now as `esp_image.h` (see "ESP image check").
- ~~`update::marker`: the update marker (`DPUM`)~~. C++ has it now as `update_marker.h`.

## Decisions log

| Decision | Status |
|---|---|
| One library for all C/C++ boards; DPS takes only DSDL | Decided |
| Standard DroneCAN firmware update; no flashing behind a bridge | Decided |
| Firmware update details: PunderWorks app descriptor, 2-byte image path, rollback required, CAN-updated images confirm after 10 s healthy on the bus (roll back at 60 s), others confirm as usual | Proposed (PR 6 design) |
| Static node IDs (Amidala 10, DPS 60 + circuit) | Decided |
| DroidCANBridge node IDs 70–99, constants in `punder_can/node_ids.h` | Decided |
| WirelessCAN node IDs 40–49 (Jessica, 2026-12-21), in `node_ids.h` and the Rust `node_ids` | Decided |
| MaestroCAN node IDs 100–119 (Jessica, 2026-12-30), picked by each board itself and saved, in `node_ids.h` and the Rust `node_ids` | Decided |
| Vocalizer CAN node ID 50, its own (Jessica, 2026-12-22), in `node_ids.h` and the Rust `node_ids` | Decided |
| One vocalizer per droid (Jessica, 2026-12-22): Vocalizer CAN at 50 or an HCR behind a DroidCANBridge in 70–99, never both; a bridge carrying an HCR keeps its bridge ID | Decided |
| Priorities 8 / 16 / 24 | Decided |
| License: MIT, like libcanard and the DroneCAN DSDL | Decided |
| Standard bit timing: 1 Mbit/s, 80 % sample point | Decided |
| Vendor ID blocks ([`docs/ids.md`](ids.md)) | Decided |
| ESP32 adapter accepts all frames in hardware and drops 11-bit and remote frames in software | Decided (the filter can't select on IDE) |
| Safety stop: a 10 Hz motion permit from the controller (priority 0, per-group stop bits, timeout from Amidala, default 500 ms); only the configured controller counts | Proposed |
| Text commands: service 232, the board's own command strings, never resent, result and optional reply | Proposed |
| Serial bridging: Data and Credit messages, Configure service, one host per port, credit only host to device | Proposed |
| STM32 bridge: 32 KB CAN bootloader, single app slot with a stamped CRC-32, handoff record in RAM (core v0.3.0; STM32 adapter in DroidCANBridge v0.2.0) | Decided |
| CAPI exchange: service 243 in a new `punderworks.capi` block, one CAPI line per call by index, never resent | Proposed |
| Wireless link status: message 20700 with up to 6 nested peers, 1 Hz, priority 24 | Decided |
| NodeStatus decoded from its frame, never through libcanard, so it holds no pool (v0.8.1) | Decided |
| Feature parity: anything added to the C++ or the Rust library goes into the other in the same PR; chip adapters excepted (Jessica, 2026-12-21) | Decided |
| `punderworks.capi.Exchange` in the Rust crate, type only, no server helper (v0.9.0) | Decided |
| GetNodeInfo asks wait an ID-based delay (25 ms steps, up to 1575 ms); requests to us answered from the frame, without libcanard (v0.8.2) | Decided |
| Sizes the board picks (v0.8.0): StaticNode's `MaxPins`, `StaticSerialHost<MaxLinks, InfoSlots>`; `AmidalaNode` tracks a full bus (48 rows, 32 pins, 64 pending calls, 8 KB pool) in PSRAM | Decided |
| Serial port info: service 229, the builder's label and a shared profile table, answered by `SerialBridge` | Decided |
| Shared Rust crate `pundercan` in `rust/`, moved from DPS's `dps-core`; types by hand first, generation later; one tag for both languages (Jessica, 2026-12-21). Replaces "DPS takes only DSDL" for Rust boards | Decided |
| The moved `dps-core` modules relicensed from GPL-2.0-only to MIT for PunderCAN (Jessica, sole author of DPS `src/core`, 2026-12-21) | Decided |
