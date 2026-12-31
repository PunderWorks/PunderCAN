// Native tests for punder_can::Node and its Client, on a simulated bus.
#include <string.h>
#include <unity.h>

#include <new>
#include <vector>

#include <punderworks.power.Command.h>
#include <punderworks.power.Event.h>
#include <punderworks.serial.Data.h>
#include <uavcan.protocol.GetNodeInfo.h>
#include <uavcan.protocol.NodeStatus.h>

#include "punder_can/node_ids.h"
#include "punder_can/static_node.h"
#include "sim_bus.h"

using namespace punder_can;
using sim::SimBus;

typedef StaticNode<4096, 8, 8, 4, 8, 16, 16> TestNode;
typedef StaticNode<1024, 2, 2, 2, 2, 4, 4> TinyNode;

void setUp() {}
void tearDown() {}

namespace {

constexpr uint32_t kT0 = 1000;
constexpr uint32_t kOnlineAt = kT0 + Node::kListenMs;

// ---- Helpers -------------------------------------------------------------------

struct Events {
  struct E {
    uint8_t id;
    NodeEvent ev;
    NodeInfo::Info info;
    bool refreshing;
  };
  std::vector<E> list;
  static void on(void *ctx, Node &, const NodeInfo &n, NodeEvent ev) {
    static_cast<Events *>(ctx)->list.push_back({n.id, ev, n.info, n.refreshing});
  }
  int count(uint8_t id, NodeEvent ev) const {
    int c = 0;
    for (const E &e : list) c += e.id == id && e.ev == ev;
    return c;
  }
  NodeListener listener() {
    NodeListener l;
    l.onEvent = on;
    l.ctx = this;
    return l;
  }
};

struct CallLog {
  int calls = 0;
  CallStatus status = CallStatus::kCancelled;
  uint8_t command = 0;
  uint8_t result = 0;
  uint8_t tid = 0;
  static void on(void *ctx, Node &, CallStatus s, const CanardRxTransfer *t) {
    CallLog &l = *static_cast<CallLog *>(ctx);
    l.calls++;
    l.status = s;
    if (t) {
      l.tid = t->transfer_id;
      punderworks_power_CommandResponse res;
      if (!punderworks_power_CommandResponse_decode(t, &res)) l.result = res.result;
    }
  }
};

// A Command server that answers each request with result = command + 10,
// unless `hold` is set, in which case it keeps the request to answer later.
struct CommandServer {
  bool hold = false;
  int requests = 0;
  std::vector<CanardRxTransfer> held;  // header fields only
  std::vector<uint8_t> heldCommands;
  static void on(void *ctx, Node &node, const CanardRxTransfer &t) {
    CommandServer &s = *static_cast<CommandServer *>(ctx);
    s.requests++;
    punderworks_power_CommandRequest req;
    if (punderworks_power_CommandRequest_decode(&t, &req)) return;
    if (s.hold) {
      s.held.push_back(t);
      s.heldCommands.push_back(req.command);
      return;
    }
    s.answer(node, t, req.command);
  }
  void answer(Node &node, const CanardRxTransfer &t, uint8_t command) {
    punderworks_power_CommandResponse res;
    memset(&res, 0, sizeof(res));
    res.result = (uint8_t)(command + 10);
    uint8_t buf[PUNDERWORKS_POWER_COMMAND_RESPONSE_MAX_SIZE];
    uint32_t len = punderworks_power_CommandResponse_encode(&res, buf);
    node.respond(t, PUNDERWORKS_POWER_COMMAND_SIGNATURE, buf, (uint16_t)len);
  }
  Subscription subscription() {
    Subscription s;
    s.type = CanardTransferTypeRequest;
    s.dataTypeId = PUNDERWORKS_POWER_COMMAND_ID;
    s.signature = PUNDERWORKS_POWER_COMMAND_SIGNATURE;
    s.handler = on;
    s.ctx = this;
    return s;
  }
};

CallSpec commandSpec(uint8_t dest, uint8_t tries = 1, uint32_t timeoutMs = 1000) {
  CallSpec spec;
  spec.dest = dest;
  spec.serviceId = PUNDERWORKS_POWER_COMMAND_ID;
  spec.signature = PUNDERWORKS_POWER_COMMAND_SIGNATURE;
  spec.tries = tries;
  spec.timeoutMs = timeoutMs;
  return spec;
}

CallHandle sendCommand(Node &n, uint8_t dest, uint8_t command, CallLog *log, uint8_t tries = 1,
                       uint32_t timeoutMs = 1000) {
  punderworks_power_CommandRequest req;
  req.command = command;
  uint8_t buf[PUNDERWORKS_POWER_COMMAND_REQUEST_MAX_SIZE];
  uint32_t len = punderworks_power_CommandRequest_encode(&req, buf);
  return n.client().call(commandSpec(dest, tries, timeoutMs), buf, (uint16_t)len, CallLog::on, log);
}

Identity identity(const char *name) {
  Identity id;
  id.name = name;
  id.swMajor = 1;
  id.swMinor = 2;
  id.vcsCommit = 0xABCDEF01;
  id.hwMajor = 3;
  id.hwMinor = 4;
  for (int i = 0; i < 16; i++) id.uniqueId[i] = (uint8_t)(i + 1);
  return id;
}

int nodeStatusesFrom(const SimBus &bus, int port) {
  int n = 0;
  for (const sim::Sent &s : bus.sent()) n += s.from == port && sim::isNodeStatus(s.frame);
  return n;
}

// Two nodes, both online and identified to each other.
struct Pair {
  SimBus bus;
  TestNode a, b;
  CanBus *pa, *pb;
  Events ea, eb;
  Pair() {
    a.setIdentity(identity("com.punderworks.amidala"));
    b.setIdentity(identity("com.punderworks.droidpowersense"));
    a.listen(ea.listener());
    b.listen(eb.listener());
    pa = bus.attach(a);
    pb = bus.attach(b);
  }
  void startBoth() {
    a.start(10, pa, kT0);
    b.start(61, pb, kT0);
  }
};

bool dropAll(void *, const CanardCANFrame &, int, int) { return true; }

}  // namespace

// ---- Start and stop ----------------------------------------------------------

static void test_start_rejects_bad_ids_and_null_bus() {
  SimBus bus;
  TestNode n;
  CanBus *p = bus.attach(n);
  TEST_ASSERT_FALSE(n.start(0, p, 0));
  TEST_ASSERT_FALSE(n.start(126, p, 0));
  TEST_ASSERT_FALSE(n.start(10, nullptr, 0));
  TEST_ASSERT_EQUAL(Node::State::kOff, n.state());
  TEST_ASSERT_EQUAL_UINT8(0, n.nodeId());
  TEST_ASSERT_TRUE(n.start(125, p, 0));
  TEST_ASSERT_EQUAL_UINT8(125, n.nodeId());
}

static void test_off_node_ignores_everything() {
  SimBus bus;
  TestNode n;
  bus.attach(n);
  n.tick(5000);
  n.onFrame(sim::nodeStatusFrame(20, 1), 5000);
  TEST_ASSERT_EQUAL_UINT32(0, n.stats().rxTransfers);
  TEST_ASSERT_EQUAL_UINT32(0, n.uptimeS());
  uint8_t tid = 0;
  TEST_ASSERT_FALSE(n.broadcast(1, 1, &tid, 0, nullptr, 0));
}

static void test_placement_new_into_caller_memory() {
  alignas(TestNode) static uint8_t mem[sizeof(TestNode)];
  memset(mem, 0xA5, sizeof(mem));  // garbage, like a fresh PSRAM block
  TestNode *n = new (mem) TestNode();
  SimBus bus;
  TestNode other;
  CanBus *pn = bus.attach(*n);
  bus.attach(other);
  n->start(10, pn, kT0);
  bus.run(kT0, kOnlineAt + 100);
  TEST_ASSERT_EQUAL(Node::State::kOnline, n->state());
  TEST_ASSERT_EQUAL_INT(1, nodeStatusesFrom(bus, 0));
  n->~TestNode();
}

// ---- Listen before talk and NodeStatus -----------------------------------------

static void test_silent_while_listening_then_status_every_second() {
  Pair p;
  p.a.start(10, p.pa, kT0);
  p.bus.run(kT0, kOnlineAt - 10);
  TEST_ASSERT_EQUAL(Node::State::kListening, p.a.state());
  TEST_ASSERT_EQUAL_INT(0, p.bus.sentBy(0));
  p.bus.step(kOnlineAt);
  TEST_ASSERT_EQUAL(Node::State::kOnline, p.a.state());
  TEST_ASSERT_EQUAL_INT(1, nodeStatusesFrom(p.bus, 0));
  p.bus.run(kOnlineAt + 10, kOnlineAt + 3000);
  TEST_ASSERT_EQUAL_INT(4, nodeStatusesFrom(p.bus, 0));  // at 0, 1, 2 and 3 s
}

static void test_node_status_carries_own_status() {
  Pair p;
  p.startBoth();
  p.a.setHealth(UAVCAN_PROTOCOL_NODESTATUS_HEALTH_WARNING);
  p.a.setMode(UAVCAN_PROTOCOL_NODESTATUS_MODE_MAINTENANCE);
  p.a.setVendorStatus(0x1234);
  p.bus.run(kT0, kOnlineAt + 2500);
  const NodeInfo *a = p.b.find(10);
  TEST_ASSERT_NOT_NULL(a);
  TEST_ASSERT_EQUAL_UINT8(UAVCAN_PROTOCOL_NODESTATUS_HEALTH_WARNING, a->health);
  TEST_ASSERT_EQUAL_UINT8(UAVCAN_PROTOCOL_NODESTATUS_MODE_MAINTENANCE, a->mode);
  TEST_ASSERT_EQUAL_HEX16(0x1234, a->vendorStatus);
  TEST_ASSERT_EQUAL_UINT32(3, a->uptimeS);  // last status at 4.0 s after start
  TEST_ASSERT_TRUE(p.eb.count(10, NodeEvent::kStatus) >= 3);
}

static void test_status_survives_millis_wrap() {
  SimBus bus;
  TestNode a, b;
  CanBus *pa = bus.attach(a);
  bus.attach(b);
  uint32_t t0 = 0xFFFFF000u;  // wraps about 4 s in
  a.start(10, pa, t0);
  bus.run(t0, t0 + 10000, 50);
  TEST_ASSERT_EQUAL_UINT32(10, a.uptimeS());
  TEST_ASSERT_EQUAL_INT(9, nodeStatusesFrom(bus, 0));  // online at 1.5 s, then every second to 9.5 s
}

// ---- Discovery -----------------------------------------------------------------

static void test_discovers_and_identifies_another_node() {
  Pair p;
  p.startBoth();
  p.bus.run(kT0, kOnlineAt + 500);
  const NodeInfo *b = p.a.find(61);
  TEST_ASSERT_NOT_NULL(b);
  TEST_ASSERT_TRUE(b->online);
  TEST_ASSERT_EQUAL(NodeInfo::Info::kKnown, b->info);
  TEST_ASSERT_EQUAL_STRING("com.punderworks.droidpowersense", b->name);
  TEST_ASSERT_EQUAL_UINT8(1, b->swMajor);
  TEST_ASSERT_EQUAL_UINT8(2, b->swMinor);
  TEST_ASSERT_EQUAL_HEX32(0xABCDEF01, b->vcsCommit);
  TEST_ASSERT_EQUAL_UINT8(3, b->hwMajor);
  TEST_ASSERT_EQUAL_UINT8(4, b->hwMinor);
  TEST_ASSERT_EQUAL_UINT8(16, b->uniqueId[15]);
  // In order: appeared, its status, then identified.
  TEST_ASSERT_EQUAL(NodeEvent::kAppeared, p.ea.list[0].ev);
  TEST_ASSERT_EQUAL(NodeEvent::kStatus, p.ea.list[1].ev);
  TEST_ASSERT_EQUAL_INT(1, p.ea.count(61, NodeEvent::kIdentified));
  TEST_ASSERT_EQUAL_PTR(b, p.a.findByName("com.punderworks.droidpowersense"));
  TEST_ASSERT_NULL(p.a.findByName("com.punderworks.droidpowersense", 61));
  TEST_ASSERT_NULL(p.a.findByName("nobody"));
}

static void test_nodes_heard_while_listening_are_asked_once_online() {
  Pair p;
  p.b.start(61, p.pb, 0);  // already on the bus
  p.bus.run(0, kT0);
  p.a.start(10, p.pa, kT0);
  p.bus.run(kT0 + 10, kOnlineAt - 10);
  const NodeInfo *b = p.a.find(61);
  TEST_ASSERT_NOT_NULL(b);  // heard while listening
  TEST_ASSERT_EQUAL(NodeInfo::Info::kUnknown, b->info);
  TEST_ASSERT_EQUAL_INT(0, p.bus.sentBy(0));
  p.bus.run(kOnlineAt, kOnlineAt + 100);
  TEST_ASSERT_EQUAL(NodeInfo::Info::kKnown, p.a.find(61)->info);
}

static void test_get_node_info_unanswered_while_listening() {
  Pair p;
  p.b.start(61, p.pb, 0);
  p.bus.run(0, kT0);
  p.a.start(10, p.pa, kT0);
  // b asks a once it hears a and its ask delay is over.
  p.bus.run(kT0, kOnlineAt + p.b.askDelayMs() + 1500);
  TEST_ASSERT_EQUAL(NodeInfo::Info::kKnown, p.b.find(10)->info);
  TEST_ASSERT_EQUAL_INT(1, p.eb.count(10, NodeEvent::kIdentified));
}

static void test_a_node_that_never_answers_gets_no_info() {
  SimBus bus;
  TestNode a;
  Events ev;
  a.listen(ev.listener());
  CanBus *pa = bus.attach(a);
  a.start(10, pa, kT0);
  uint32_t t = kT0;
  // Node 50 sends NodeStatus but never answers GetNodeInfo.
  for (; t <= kOnlineAt + 5000; t += 10) {
    if (t % 1000 == 0) bus.inject(sim::nodeStatusFrame(50, (t - kT0) / 1000 + 100, (uint8_t)(t / 1000)), t);
    bus.step(t);
  }
  const NodeInfo *n = a.find(50);
  TEST_ASSERT_NOT_NULL(n);
  TEST_ASSERT_EQUAL(NodeInfo::Info::kNone, n->info);
  TEST_ASSERT_EQUAL_INT(1, ev.count(50, NodeEvent::kNoInfo));
  int asked = 0;
  for (const sim::Sent &s : bus.sent()) asked += sim::frameIsService(s.frame);
  TEST_ASSERT_EQUAL_INT(Node::kInfoTries, asked);
}

static void test_restart_keeps_identity_until_answered_again() {
  Pair p;
  p.startBoth();
  p.bus.run(kT0, kOnlineAt + 5000);
  TEST_ASSERT_EQUAL(NodeInfo::Info::kKnown, p.a.find(61)->info);
  // b reboots: its uptime goes back to 0. Drop the first GetNodeInfo answer so
  // the refresh is visible for a while.
  p.b.start(61, p.pb, kOnlineAt + 5010);
  int dropped = 0;
  p.bus.setDrop(
      [](void *ctx, const CanardCANFrame &f, int from, int) {
        // Service frame layout: service type ID in bits 16-23, request (1) or
        // response (0) in bit 15. Drop b's first GetNodeInfo response.
        int &d = *static_cast<int *>(ctx);
        bool infoResponse = sim::frameIsService(f) && ((f.id >> 16) & 0xFF) == UAVCAN_PROTOCOL_GETNODEINFO_ID &&
                            !(f.id & (1u << 15));
        if (from == 1 && infoResponse && d == 0) {
          d++;
          return true;
        }
        return false;
      },
      &dropped);
  p.bus.run(kOnlineAt + 5010, kOnlineAt + 5010 + Node::kListenMs + 50);
  TEST_ASSERT_EQUAL_INT(1, p.ea.count(61, NodeEvent::kRestarted));
  const NodeInfo *b = p.a.find(61);
  TEST_ASSERT_EQUAL(NodeInfo::Info::kKnown, b->info);
  TEST_ASSERT_TRUE(b->refreshing);
  TEST_ASSERT_EQUAL_STRING("com.punderworks.droidpowersense", b->name);  // kept
  TEST_ASSERT_NOT_NULL(p.a.findByName("com.punderworks.droidpowersense"));
  p.bus.run(kOnlineAt + 6600, kOnlineAt + 9000);
  TEST_ASSERT_FALSE(p.a.find(61)->refreshing);
  TEST_ASSERT_EQUAL_INT(2, p.ea.count(61, NodeEvent::kIdentified));
}

static void test_offline_and_back_online() {
  Pair p;
  p.startBoth();
  p.bus.run(kT0, kOnlineAt + 2000);
  p.bus.setDrop(dropAll, nullptr);
  p.bus.run(kOnlineAt + 2010, kOnlineAt + 6000);
  TEST_ASSERT_EQUAL_INT(1, p.ea.count(61, NodeEvent::kOffline));
  TEST_ASSERT_FALSE(p.a.find(61)->online);
  TEST_ASSERT_NULL(p.a.findByName("com.punderworks.droidpowersense"));
  p.bus.setDrop(nullptr, nullptr);
  p.bus.run(kOnlineAt + 6010, kOnlineAt + 8000);
  TEST_ASSERT_EQUAL_INT(1, p.ea.count(61, NodeEvent::kBackOnline));
  TEST_ASSERT_TRUE(p.a.find(61)->online);
  TEST_ASSERT_EQUAL_INT(2, p.ea.count(61, NodeEvent::kIdentified));  // asked again
}

static void test_a_full_table_never_evicts_an_online_node_for_an_unpinned_one() {
  SimBus bus;
  TinyNode a;  // two rows
  CanBus *pa = bus.attach(a);
  a.start(10, pa, kT0);
  bus.inject(sim::nodeStatusFrame(20, 1), kT0);
  bus.inject(sim::nodeStatusFrame(21, 1), kT0);
  bus.inject(sim::nodeStatusFrame(22, 1), kT0 + 100);
  TEST_ASSERT_NULL(a.find(22));
  TEST_ASSERT_EQUAL_UINT32(1, a.stats().tableFull);
  // 21 goes quiet; 20 keeps talking; 22 then takes 21's row.
  uint32_t t = kT0 + 100;
  for (; t <= kT0 + 4000; t += 100) {
    if (t % 1000 == 0) bus.inject(sim::nodeStatusFrame(20, (t - kT0) / 1000 + 1, (uint8_t)(t / 1000)), t);
    a.tick(t);
  }
  TEST_ASSERT_FALSE(a.find(21)->online);
  bus.inject(sim::nodeStatusFrame(22, 5), t);
  TEST_ASSERT_NOT_NULL(a.find(22));
  TEST_ASSERT_NULL(a.find(21));
  TEST_ASSERT_NOT_NULL(a.find(20));
}

static void test_pins() {
  TinyNode a;
  TEST_ASSERT_FALSE(a.pin(0));
  TEST_ASSERT_FALSE(a.pin(128));
  TEST_ASSERT_FALSE(a.pinned(0));
  TEST_ASSERT_EQUAL_UINT8(Node::kDefaultPins, a.maxPins());
  for (uint8_t id = 30; id < 30 + a.maxPins(); id++) TEST_ASSERT_TRUE(a.pin(id));
  TEST_ASSERT_TRUE(a.pin(30));  // already pinned
  TEST_ASSERT_FALSE(a.pin(99));
  TEST_ASSERT_TRUE(a.pinned(31));
  a.unpin(31);
  TEST_ASSERT_FALSE(a.pinned(31));
  TEST_ASSERT_TRUE(a.pin(99));
  // Pins outlive stop() and start().
  SimBus bus;
  a.start(10, bus.attach(a), kT0);
  a.stop();
  TEST_ASSERT_TRUE(a.pinned(99));
}

// A board chooses how many pins it holds (StaticNode's MaxPins).
static void test_pins_are_sized_by_the_board() {
  StaticNode<1024, 4, 2, 2, 2, 4, 4, 12> many;
  TEST_ASSERT_EQUAL_UINT8(12, many.maxPins());
  for (uint8_t id = 70; id < 82; id++) TEST_ASSERT_TRUE(many.pin(id));
  TEST_ASSERT_FALSE(many.pin(82));
  for (uint8_t id = 70; id < 82; id++) TEST_ASSERT_TRUE(many.pinned(id));
  many.unpin(75);
  TEST_ASSERT_TRUE(many.pin(82));
  TEST_ASSERT_FALSE(many.pinned(75));

  AmidalaNode *amidala = new AmidalaNode;  // large: not on the stack
  TEST_ASSERT_EQUAL_UINT8(32, amidala->maxPins());
  for (uint8_t id = 68; id < 100; id++) TEST_ASSERT_TRUE(amidala->pin(id));
  TEST_ASSERT_FALSE(amidala->pin(100));
  delete amidala;
}

// Amidala on a full bus: DPS and its circuits, the vocalizer, the body, the dome, ten
// WirelessCAN gateways and all thirty bridges (every bridge pinned) are in
// its table at once, and every one is identified. The bridges are
// BridgeNodes and the rest SmallNodes (as the bridge bootloader is), all
// started together, and none runs out of pool or queue: NodeStatus takes no
// pool (v0.8.1), and the GetNodeInfo requests each owes replies to arrive
// spread out by the askers' delays (v0.8.2).
static void test_amidala_tracks_a_full_bus() {
  SimBus bus;
  AmidalaNode *amidala = new AmidalaNode;
  std::vector<uint8_t> ids = {node_ids::kDpsBase, node_ids::kDpsBase + 1, node_ids::kDpsBase + 2, node_ids::kVocalizer, 20, 21};
  for (uint8_t id = node_ids::kWirelessMin; id <= node_ids::kWirelessMax; id++) ids.push_back(id);
  for (uint8_t id = node_ids::kBridgeMin; id <= node_ids::kBridgeMax; id++) {
    ids.push_back(id);
    TEST_ASSERT_TRUE(amidala->pin(id));
  }
  TEST_ASSERT_EQUAL(46, ids.size());
  std::vector<Node *> others;
  for (uint8_t id : ids) {
    Node *n = node_ids::isBridge(id) ? static_cast<Node *>(new BridgeNode) : new SmallNode;
    Identity ident;
    ident.name = "com.punderworks.test";
    n->setIdentity(ident);
    n->start(id, bus.attach(*n), kT0);
    others.push_back(n);
  }
  amidala->start(node_ids::kAmidala, bus.attach(*amidala), kT0);
  bus.run(kT0, kT0 + 10000);
  for (uint8_t id : ids) {
    const NodeInfo *info = amidala->find(id);
    TEST_ASSERT_NOT_NULL_MESSAGE(info, "a node is missing from the table");
    TEST_ASSERT_TRUE(info->online);
    TEST_ASSERT_EQUAL(NodeInfo::Info::kKnown, info->info);
  }
  TEST_ASSERT_EQUAL_UINT32(0, amidala->stats().evicted);
  TEST_ASSERT_EQUAL_UINT32(0, amidala->stats().rxOutOfMemory);
  TEST_ASSERT_EQUAL_UINT32(0, amidala->stats().txQueueFull);
  for (Node *n : others) {
    TEST_ASSERT_EQUAL_UINT32(0, n->stats().rxOutOfMemory);
    TEST_ASSERT_EQUAL_UINT32(0, n->stats().txQueueFull);
  }
  for (Node *n : others) delete n;
  delete amidala;
}

// A NodeStatus is read straight from its frame and never reaches libcanard
// (v0.8.1), which kept a receive state (a pool block) for each node it heard,
// until that node had been silent 2 s. A SmallNode on a bus of 120 nodes once
// had all 32 blocks taken that way and couldn't send its own NodeStatus.
static void test_node_status_takes_no_pool() {
  SimBus bus;
  SmallNode a;
  a.start(10, bus.attach(a), kT0);
  uint32_t now = kOnlineAt;
  bus.run(kT0, now);
  auto statusSent = [&bus]() {
    uint32_t n = 0;
    for (const sim::Sent &f : bus.sent()) n += sim::isNodeStatus(f.frame);
    return n;
  };
  uint32_t sent = statusSent();
  for (uint32_t s = 1; s <= 5; s++) {
    for (uint8_t id = 11; id < 126; id++) {
      if (id != 10) bus.inject(sim::nodeStatusFrame(id, s, (uint8_t)s), now);
    }
    bus.run(now, now + 1000);
    now += 1000;
  }
  TEST_ASSERT_EQUAL_UINT32(0, a.stats().rxOutOfMemory);
  TEST_ASSERT_EQUAL_UINT32(0, a.stats().txQueueFull);
  TEST_ASSERT_TRUE(statusSent() >= sent + 5);
}

// One that isn't a whole single frame, or comes from an anonymous node, is
// dropped; a repeat (even of the same transfer ID) refreshes the row.
static void test_only_whole_node_status_frames_count() {
  SimBus bus;
  SmallNode a;
  a.start(10, bus.attach(a), kT0);
  uint32_t now = kOnlineAt;
  bus.run(kT0, now);
  uint32_t before = a.stats().rxTransfers;

  CanardCANFrame start = sim::nodeStatusFrame(20, 5);
  start.data[start.data_len - 1] &= (uint8_t)~0x40;  // start, no end
  bus.inject(start, now);
  CanardCANFrame end = sim::nodeStatusFrame(21, 5);
  end.data[end.data_len - 1] &= (uint8_t)~0x80;  // end, no start
  bus.inject(end, now);
  CanardCANFrame shortFrame = sim::nodeStatusFrame(22, 5);
  shortFrame.data_len = 5;
  shortFrame.data[4] = 0xC0;
  bus.inject(shortFrame, now);
  bus.inject(sim::nodeStatusFrame(0, 5), now);  // anonymous
  TEST_ASSERT_NULL(a.find(20));
  TEST_ASSERT_NULL(a.find(21));
  TEST_ASSERT_NULL(a.find(22));
  TEST_ASSERT_NULL(a.find(0));
  TEST_ASSERT_EQUAL_UINT32(before, a.stats().rxTransfers);

  bus.inject(sim::nodeStatusFrame(23, 5, 3, 1, 2, 0x1234), now);
  bus.inject(sim::nodeStatusFrame(23, 6, 3, 1, 2, 0x1234), now + 10);  // same transfer ID
  const NodeInfo *n = a.find(23);
  TEST_ASSERT_NOT_NULL(n);
  TEST_ASSERT_EQUAL_UINT32(6, n->uptimeS);
  TEST_ASSERT_EQUAL_UINT8(1, n->health);
  TEST_ASSERT_EQUAL_UINT8(2, n->mode);
  TEST_ASSERT_EQUAL_UINT16(0x1234, n->vendorStatus);
  TEST_ASSERT_EQUAL_UINT32(before + 2, a.stats().rxTransfers);
}

// The ask delay comes from the node ID: every bridge ID gets its own step,
// and no step is shared by more than two IDs.
static void test_ask_delay_spreads_by_node_id() {
  SimBus bus;
  SmallNode a;
  TEST_ASSERT_EQUAL_UINT32(0, a.askDelayMs());  // off
  a.start(10, bus.attach(a), kT0);
  TEST_ASSERT_EQUAL_UINT32(250, a.askDelayMs());
  a.start(125, bus.attach(a), kT0);
  TEST_ASSERT_EQUAL_UINT32(61 * Node::kAskStepMs, a.askDelayMs());
  uint8_t perStep[Node::kAskSteps] = {};
  for (uint8_t id = 1; id <= 125; id++) perStep[id % Node::kAskSteps]++;
  for (uint8_t n : perStep) TEST_ASSERT_TRUE(n <= 2);
  bool used[Node::kAskSteps] = {};
  for (uint8_t id = node_ids::kBridgeMin; id <= node_ids::kBridgeMax; id++) {
    TEST_ASSERT_FALSE(used[id % Node::kAskSteps]);
    used[id % Node::kAskSteps] = true;
  }
}

// GetNodeInfo requests are answered straight from their frame (v0.8.2): a
// whole one gets a reply with its transfer ID and priority; one that isn't a
// single empty frame, or is meant for another node, gets none.
static void test_node_info_requests_are_answered_from_the_frame() {
  SimBus bus;
  SmallNode a;
  Identity id = identity("com.punderworks.small");
  a.setIdentity(id);
  a.start(10, bus.attach(a), kT0);
  uint32_t now = kOnlineAt + 100;
  bus.run(kT0, now);
  auto request = [](uint8_t dest, uint8_t tail, uint8_t len) {
    CanardCANFrame f;
    memset(&f, 0, sizeof(f));
    f.id = ((uint32_t)CANARD_TRANSFER_PRIORITY_HIGH << 24) | ((uint32_t)UAVCAN_PROTOCOL_GETNODEINFO_ID << 16) |
           0x8000u | ((uint32_t)dest << 8) | 0x80u | 33u | CANARD_CAN_FRAME_EFF;
    f.data[len - 1] = tail;
    f.data_len = len;
    return f;
  };
  auto replies = [&bus]() {
    int n = 0;
    for (const sim::Sent &f : bus.sent()) {
      uint32_t i = f.frame.id & CANARD_CAN_EXT_ID_MASK;
      bool service = (i & 0x80u) != 0, req = (i & 0x8000u) != 0;
      if (service && !req && ((i >> 16) & 0xFFu) == UAVCAN_PROTOCOL_GETNODEINFO_ID &&
          (f.frame.data[f.frame.data_len - 1] & 0x80u))
        n++;
    }
    return n;
  };
  uint32_t before = a.stats().rxTransfers;
  bus.clearSent();
  bus.inject(request(11, 0xC5, 1), now);  // for node 11
  bus.inject(request(10, 0x85, 1), now);  // start, no end
  bus.inject(request(10, 0xC5, 2), now);  // not empty
  TEST_ASSERT_EQUAL_INT(0, replies());
  TEST_ASSERT_EQUAL_UINT32(before, a.stats().rxTransfers);

  bus.inject(request(10, 0xC5, 1), now);
  TEST_ASSERT_EQUAL_INT(1, replies());
  TEST_ASSERT_EQUAL_UINT32(before + 1, a.stats().rxTransfers);
  const sim::Sent *first = nullptr;
  for (const sim::Sent &f : bus.sent()) {
    if (!first && (f.frame.id & 0x80u)) first = &f;
  }
  TEST_ASSERT_NOT_NULL(first);
  uint32_t i = first->frame.id & CANARD_CAN_EXT_ID_MASK;
  TEST_ASSERT_EQUAL_UINT8(33, (i >> 8) & 0x7F);                         // to the asker
  TEST_ASSERT_EQUAL_UINT8(CANARD_TRANSFER_PRIORITY_HIGH, (i >> 24) & 0x1F);
  TEST_ASSERT_EQUAL_UINT8(5, first->frame.data[first->frame.data_len - 1] & 0x1F);  // its transfer ID

  bus.inject(request(10, 0xC5, 1), now + 10);  // a repeat is answered again
  TEST_ASSERT_EQUAL_INT(2, replies());
}

// A pinned node joining a table full of online nodes takes the row of the
// one heard from least recently, whose listeners hear it go offline.
static void test_a_pinned_node_takes_the_quietest_row() {
  SimBus bus;
  TinyNode a;  // two rows
  Events ev;
  TEST_ASSERT_TRUE(a.listen(ev.listener()));
  a.start(10, bus.attach(a), kT0);
  bus.inject(sim::nodeStatusFrame(20, 1), kT0);
  bus.inject(sim::nodeStatusFrame(21, 1), kT0 + 50);
  a.tick(kT0 + 100);
  bus.inject(sim::nodeStatusFrame(22, 1), kT0 + 100);  // unpinned: no room
  TEST_ASSERT_NULL(a.find(22));
  TEST_ASSERT_TRUE(a.pin(22));
  bus.inject(sim::nodeStatusFrame(22, 1, 1), kT0 + 200);
  TEST_ASSERT_NOT_NULL(a.find(22));
  TEST_ASSERT_NULL(a.find(20));  // heard from before 21
  TEST_ASSERT_NOT_NULL(a.find(21));
  TEST_ASSERT_EQUAL_INT(1, ev.count(20, NodeEvent::kOffline));
  TEST_ASSERT_EQUAL_INT(1, ev.count(22, NodeEvent::kAppeared));
  TEST_ASSERT_EQUAL_UINT32(1, a.stats().evicted);
  TEST_ASSERT_EQUAL_UINT32(1, a.stats().tableFull);

  // A table of pinned nodes has no row for another.
  TEST_ASSERT_TRUE(a.pin(21));
  TEST_ASSERT_TRUE(a.pin(23));
  bus.inject(sim::nodeStatusFrame(23, 1), kT0 + 300);
  TEST_ASSERT_NULL(a.find(23));
  TEST_ASSERT_EQUAL_UINT32(2, a.stats().tableFull);
}

// A pinned node that goes offline keeps its row: a newcomer takes another
// offline row or none, and the pinned node comes back to its own.
static void test_a_pinned_offline_node_keeps_its_row() {
  SimBus bus;
  TinyNode a;
  Events ev;
  TEST_ASSERT_TRUE(a.listen(ev.listener()));
  a.start(10, bus.attach(a), kT0);
  TEST_ASSERT_TRUE(a.pin(20));
  bus.inject(sim::nodeStatusFrame(20, 1), kT0);  // pinned, then quiet
  bus.inject(sim::nodeStatusFrame(21, 1), kT0 + 500);  // quiet later
  for (uint32_t t = kT0; t <= kT0 + 4000; t += 100) a.tick(t);
  TEST_ASSERT_FALSE(a.find(20)->online);
  TEST_ASSERT_FALSE(a.find(21)->online);
  bus.inject(sim::nodeStatusFrame(22, 1), kT0 + 4100);  // takes 21's row, not 20's older one
  TEST_ASSERT_NOT_NULL(a.find(22));
  TEST_ASSERT_NULL(a.find(21));
  TEST_ASSERT_NOT_NULL(a.find(20));
  bus.inject(sim::nodeStatusFrame(23, 1), kT0 + 4200);  // no row left
  TEST_ASSERT_NULL(a.find(23));
  bus.inject(sim::nodeStatusFrame(20, 6, 1), kT0 + 4300);
  TEST_ASSERT_TRUE(a.find(20)->online);
  TEST_ASSERT_EQUAL_INT(1, ev.count(20, NodeEvent::kBackOnline));
  TEST_ASSERT_EQUAL_UINT32(0, a.stats().evicted);
}

static void test_discovery_tries_that_cannot_be_queued_are_not_counted() {
  SimBus bus;
  TinyNode a;  // two pending calls
  TestNode b;
  b.setIdentity(identity("com.punderworks.body"));
  CanBus *pa = bus.attach(a);
  CanBus *pb = bus.attach(b);
  a.start(10, pa, kT0);
  bus.run(kT0, kOnlineAt);
  // Fill a's pending table with calls nobody answers.
  CallLog l1, l2;
  CallHandle h1 = sendCommand(a, 99, 1, &l1, 1, 60000);
  CallHandle h2 = sendCommand(a, 98, 1, &l2, 1, 60000);
  TEST_ASSERT_TRUE(h1 && h2);
  b.start(61, pb, kOnlineAt);
  bus.run(kOnlineAt, kOnlineAt + 8000);  // long enough to use up kInfoTries if counted
  TEST_ASSERT_EQUAL(NodeInfo::Info::kUnknown, a.find(61)->info);
  a.client().cancel(h1);
  bus.run(kOnlineAt + 8010, kOnlineAt + 8500);
  TEST_ASSERT_EQUAL(NodeInfo::Info::kKnown, a.find(61)->info);
  a.client().cancel(h2);
}

// ---- Client --------------------------------------------------------------------

static void test_call_gets_its_response() {
  Pair p;
  CommandServer server;
  p.b.subscribe(server.subscription());
  p.startBoth();
  p.bus.run(kT0, kOnlineAt + 100);
  CallLog log;
  CallHandle h = sendCommand(p.a, 61, 2, &log);
  TEST_ASSERT_TRUE(h != 0);
  TEST_ASSERT_TRUE(p.a.client().pending(h));
  p.bus.deliver(kOnlineAt + 110);
  TEST_ASSERT_EQUAL_INT(1, log.calls);
  TEST_ASSERT_EQUAL(CallStatus::kOk, log.status);
  TEST_ASSERT_EQUAL_UINT8(12, log.result);
  TEST_ASSERT_FALSE(p.a.client().pending(h));
}

static void test_calls_refused_when_not_online_or_too_big_to_retry() {
  Pair p;
  CallLog log;
  TEST_ASSERT_EQUAL_UINT16(0, sendCommand(p.a, 61, 1, &log));  // off
  p.startBoth();
  TEST_ASSERT_EQUAL_UINT16(0, sendCommand(p.a, 61, 1, &log));  // listening
  p.bus.run(kT0, kOnlineAt + 100);
  uint8_t big[17] = {0};
  CallSpec spec = commandSpec(61, 2);
  TEST_ASSERT_EQUAL_UINT16(0, p.a.client().call(spec, big, sizeof(big), CallLog::on, &log));
  spec.tries = 1;  // no copy kept
  TEST_ASSERT_TRUE(p.a.client().call(spec, big, sizeof(big), CallLog::on, &log) != 0);
  TEST_ASSERT_EQUAL_INT(0, log.calls);
}

static void test_single_try_times_out_without_resending() {
  Pair p;
  CommandServer server;
  server.hold = true;
  p.b.subscribe(server.subscription());
  p.startBoth();
  p.bus.run(kT0, kOnlineAt + 100);
  CallLog log;
  sendCommand(p.a, 61, 2, &log, 1, 500);
  p.bus.run(kOnlineAt + 110, kOnlineAt + 2000);
  TEST_ASSERT_EQUAL_INT(1, server.requests);  // never resent
  TEST_ASSERT_EQUAL_INT(1, log.calls);
  TEST_ASSERT_EQUAL(CallStatus::kTimeout, log.status);
  // A late answer to it is dropped.
  server.answer(p.b, server.held[0], server.heldCommands[0]);
  p.bus.deliver(kOnlineAt + 2010);
  TEST_ASSERT_EQUAL_INT(1, log.calls);
}

static void test_retry_uses_a_new_transfer_id_and_drops_the_late_reply() {
  Pair p;
  CommandServer server;
  server.hold = true;
  p.b.subscribe(server.subscription());
  p.startBoth();
  p.bus.run(kT0, kOnlineAt + 100);
  CallLog log;
  sendCommand(p.a, 61, 2, &log, 3, 500);
  p.bus.run(kOnlineAt + 110, kOnlineAt + 700);  // first try timed out, second sent
  TEST_ASSERT_EQUAL_INT(2, server.requests);
  TEST_ASSERT_TRUE(server.held[0].transfer_id != server.held[1].transfer_id);
  // The late reply to try 1 is ignored; the reply to try 2 completes the call.
  server.answer(p.b, server.held[0], 2);
  p.bus.deliver(kOnlineAt + 710);
  TEST_ASSERT_EQUAL_INT(0, log.calls);
  server.answer(p.b, server.held[1], 2);
  p.bus.deliver(kOnlineAt + 720);
  TEST_ASSERT_EQUAL_INT(1, log.calls);
  TEST_ASSERT_EQUAL(CallStatus::kOk, log.status);
  TEST_ASSERT_EQUAL_UINT8(server.held[1].transfer_id, log.tid);
}

static void test_retries_give_up_after_the_last_try() {
  Pair p;
  CommandServer server;
  server.hold = true;
  p.b.subscribe(server.subscription());
  p.startBoth();
  p.bus.run(kT0, kOnlineAt + 100);
  CallLog log;
  sendCommand(p.a, 61, 2, &log, 3, 300);
  p.bus.run(kOnlineAt + 110, kOnlineAt + 2000);
  TEST_ASSERT_EQUAL_INT(3, server.requests);
  TEST_ASSERT_EQUAL_INT(1, log.calls);
  TEST_ASSERT_EQUAL(CallStatus::kTimeout, log.status);
}

// C1: a read and a write to one service in flight together, answered out of
// order, each reaching its own call.
static void test_several_calls_to_one_service_match_by_transfer_id() {
  Pair p;
  CommandServer server;
  server.hold = true;
  p.b.subscribe(server.subscription());
  p.startBoth();
  p.bus.run(kT0, kOnlineAt + 100);
  CallLog first, second;
  sendCommand(p.a, 61, 1, &first);
  sendCommand(p.a, 61, 2, &second);
  p.bus.deliver(kOnlineAt + 110);
  TEST_ASSERT_EQUAL_INT(2, server.requests);
  server.answer(p.b, server.held[1], server.heldCommands[1]);
  server.answer(p.b, server.held[0], server.heldCommands[0]);
  p.bus.deliver(kOnlineAt + 120);
  TEST_ASSERT_EQUAL_INT(1, first.calls);
  TEST_ASSERT_EQUAL_INT(1, second.calls);
  TEST_ASSERT_EQUAL_UINT8(11, first.result);
  TEST_ASSERT_EQUAL_UINT8(12, second.result);
}

static void test_cancel_and_stop_call_back_with_cancelled() {
  Pair p;
  CommandServer server;
  server.hold = true;
  p.b.subscribe(server.subscription());
  p.startBoth();
  p.bus.run(kT0, kOnlineAt + 100);
  CallLog one, two;
  CallHandle h = sendCommand(p.a, 61, 1, &one);
  sendCommand(p.a, 61, 2, &two);
  p.a.client().cancel(h);
  TEST_ASSERT_EQUAL(CallStatus::kCancelled, one.status);
  TEST_ASSERT_EQUAL_INT(1, one.calls);
  p.a.client().cancel(h);  // again: nothing
  TEST_ASSERT_EQUAL_INT(1, one.calls);
  p.a.stop();
  TEST_ASSERT_EQUAL(CallStatus::kCancelled, two.status);
  TEST_ASSERT_EQUAL_INT(1, two.calls);
}

// ---- Subscriptions -------------------------------------------------------------

struct EventSink {
  int got = 0;
  uint8_t circuit = 0;
  uint8_t allowFrom = 0;  // 0: everyone
  static void on(void *ctx, Node &, const CanardRxTransfer &t) {
    EventSink &s = *static_cast<EventSink *>(ctx);
    punderworks_power_Event m;
    if (punderworks_power_Event_decode(&t, &m)) return;
    s.got++;
    s.circuit = m.circuit_id;
  }
  static bool from(void *ctx, const Node &, uint8_t source) {
    EventSink &s = *static_cast<EventSink *>(ctx);
    return s.allowFrom == 0 || s.allowFrom == source;
  }
  Subscription subscription() {
    Subscription s;
    s.type = CanardTransferTypeBroadcast;
    s.dataTypeId = PUNDERWORKS_POWER_EVENT_ID;
    s.signature = PUNDERWORKS_POWER_EVENT_SIGNATURE;
    s.handler = on;
    s.ctx = this;
    s.acceptFrom = from;
    return s;
  }
};

static bool broadcastEvent(Node &n, uint8_t circuit, uint8_t *tid) {
  punderworks_power_Event m;
  m.circuit_id = circuit;
  m.event = 1;
  m.argument = 0;
  uint8_t buf[PUNDERWORKS_POWER_EVENT_MAX_SIZE];
  uint32_t len = punderworks_power_Event_encode(&m, buf);
  return n.broadcast(PUNDERWORKS_POWER_EVENT_SIGNATURE, PUNDERWORKS_POWER_EVENT_ID, tid,
                     CANARD_TRANSFER_PRIORITY_HIGH, buf, (uint16_t)len);
}

static void test_subscription_receives_and_source_filter_drops() {
  Pair p;
  EventSink sink;
  TEST_ASSERT_TRUE(p.a.subscribe(sink.subscription()));
  p.startBoth();
  p.bus.run(kT0, kOnlineAt + 100);
  uint8_t tid = 0;
  TEST_ASSERT_TRUE(broadcastEvent(p.b, 2, &tid));
  p.bus.deliver(kOnlineAt + 110);
  TEST_ASSERT_EQUAL_INT(1, sink.got);
  TEST_ASSERT_EQUAL_UINT8(2, sink.circuit);
  sink.allowFrom = 62;  // not b
  broadcastEvent(p.b, 1, &tid);
  p.bus.deliver(kOnlineAt + 120);
  TEST_ASSERT_EQUAL_INT(1, sink.got);
}

static void test_registration_limits() {
  TinyNode n;  // two subscriptions, two listeners
  EventSink s;
  Events e;
  TEST_ASSERT_TRUE(n.subscribe(s.subscription()));
  TEST_ASSERT_TRUE(n.subscribe(s.subscription()));
  TEST_ASSERT_FALSE(n.subscribe(s.subscription()));
  Subscription noHandler;
  TestNode m;
  TEST_ASSERT_FALSE(m.subscribe(noHandler));
  TEST_ASSERT_TRUE(n.listen(e.listener()));
  TEST_ASSERT_TRUE(n.listen(e.listener()));
  TEST_ASSERT_FALSE(n.listen(e.listener()));
  TEST_ASSERT_FALSE(m.listen(NodeListener()));
}

static void test_stop_and_start_with_a_new_id_keeps_subscriptions() {
  Pair p;
  EventSink sink;
  p.a.subscribe(sink.subscription());
  p.startBoth();
  p.bus.run(kT0, kOnlineAt + 500);
  TEST_ASSERT_NOT_NULL(p.a.find(61));
  uint32_t t = kOnlineAt + 600;
  p.a.start(11, p.pa, t);  // a new ID at runtime
  TEST_ASSERT_EQUAL_UINT8(11, p.a.nodeId());
  TEST_ASSERT_NULL(p.a.find(61));  // forgotten
  p.bus.run(t, t + Node::kListenMs + 500);
  TEST_ASSERT_EQUAL(Node::State::kOnline, p.a.state());
  TEST_ASSERT_NOT_NULL(p.b.find(11));
  uint8_t tid = 0;
  broadcastEvent(p.b, 1, &tid);
  p.bus.deliver(t + Node::kListenMs + 510);
  TEST_ASSERT_EQUAL_INT(1, sink.got);
}

// ---- ID conflicts --------------------------------------------------------------

static void test_own_id_heard_while_listening_is_a_conflict() {
  SimBus bus;
  TestNode a;
  CanBus *pa = bus.attach(a);
  a.start(10, pa, kT0);
  bus.inject(sim::nodeStatusFrame(10, 500), kT0 + 300);
  TEST_ASSERT_EQUAL(Node::State::kIdConflict, a.state());
  TEST_ASSERT_EQUAL_UINT32(1, a.stats().idConflicts);
  bus.run(kT0 + 300, kT0 + 5000);
  TEST_ASSERT_EQUAL_INT(0, bus.sentBy(0));  // never transmits
}

static void test_echo_of_own_status_is_not_a_conflict() {
  SimBus bus;
  TestNode a;
  CanBus *pa = bus.attach(a);
  a.start(10, pa, kT0);
  bus.run(kT0, kT0 + 4000);
  // A bridge hands back a's own NodeStatus: same uptime.
  bus.inject(sim::nodeStatusFrame(10, a.uptimeS()), kT0 + 4010);
  TEST_ASSERT_EQUAL(Node::State::kOnline, a.state());
  TEST_ASSERT_EQUAL_UINT32(1, a.stats().ownIdEchoes);
  // Any other frame of ours handed back is ignored too.
  CanardCANFrame other = sim::nodeStatusFrame(10, 0);
  other.id = (other.id & ~(0xFFFFu << 8)) | ((uint32_t)PUNDERWORKS_POWER_EVENT_ID << 8);
  bus.inject(other, kT0 + 4020);
  TEST_ASSERT_EQUAL(Node::State::kOnline, a.state());
  TEST_ASSERT_EQUAL_UINT32(2, a.stats().ownIdEchoes);
}

static void test_another_node_with_our_id_online_is_a_conflict_but_we_keep_receiving() {
  Pair p;
  EventSink sink;
  p.a.subscribe(sink.subscription());
  p.startBoth();
  p.bus.run(kT0, kOnlineAt + 3000);
  p.bus.inject(sim::nodeStatusFrame(10, 900), kOnlineAt + 3010);  // uptime far from ours
  TEST_ASSERT_EQUAL(Node::State::kIdConflict, p.a.state());
  int sentBefore = p.bus.sentBy(0);
  uint8_t tid = 0;
  broadcastEvent(p.b, 2, &tid);
  p.bus.run(kOnlineAt + 3020, kOnlineAt + 6000);
  TEST_ASSERT_EQUAL_INT(1, sink.got);  // still receiving
  TEST_ASSERT_EQUAL_INT(sentBefore, p.bus.sentBy(0));
  TEST_ASSERT_EQUAL_UINT16(0, p.a.client().call(commandSpec(61), nullptr, 0, nullptr, nullptr));
}

// ---- Sending limits ------------------------------------------------------------

static void test_refused_frames_are_offered_again() {
  Pair p;
  p.startBoth();
  p.bus.refuse(p.pa, true);
  p.bus.run(kT0, kOnlineAt + 100);
  TEST_ASSERT_EQUAL_INT(0, p.bus.sentBy(0));
  TEST_ASSERT_TRUE(p.a.stats().busRefused > 0);
  p.bus.refuse(p.pa, false);
  p.bus.step(kOnlineAt + 110);
  TEST_ASSERT_TRUE(nodeStatusesFrom(p.bus, 0) >= 1);
}

static void test_full_pool_counts_and_refuses() {
  SimBus bus;
  StaticNode<256, 2, 1, 1, 2, 2, 4> a;  // 8 blocks
  CanBus *pa = bus.attach(a);
  bus.refuse(pa, true);  // nothing leaves the queue
  a.start(10, pa, kT0);
  bus.run(kT0, kOnlineAt);
  uint8_t payload[60] = {0};
  uint8_t tid = 0;
  bool ok = true;
  for (int i = 0; i < 10 && ok; i++) {
    ok = a.broadcast(PUNDERWORKS_POWER_EVENT_SIGNATURE, PUNDERWORKS_POWER_EVENT_ID, &tid, 16, payload,
                     sizeof(payload));
  }
  TEST_ASSERT_FALSE(ok);
  TEST_ASSERT_TRUE(a.stats().txQueueFull > 0);
}

// A node seen again through any transfer, not only NodeStatus, is back.
static void test_any_transfer_brings_a_node_back_online() {
  Pair p;
  EventSink sink;
  p.a.subscribe(sink.subscription());
  p.startBoth();
  p.bus.run(kT0, kOnlineAt + 2000);
  p.bus.setDrop(dropAll, nullptr);
  p.bus.run(kOnlineAt + 2010, kOnlineAt + 6000);
  TEST_ASSERT_FALSE(p.a.find(61)->online);
  p.bus.setDrop(nullptr, nullptr);
  p.bus.deliver(kOnlineAt + 6005);  // clear anything queued while dropping
  uint8_t tid = 0;
  broadcastEvent(p.b, 1, &tid);  // before b's next NodeStatus
  p.bus.deliver(kOnlineAt + 6010);
  TEST_ASSERT_TRUE(p.a.find(61)->online);
  TEST_ASSERT_EQUAL_INT(1, p.ea.count(61, NodeEvent::kBackOnline));
  TEST_ASSERT_TRUE(p.a.find(61)->refreshing);
  TEST_ASSERT_EQUAL_INT(1, sink.got);
}

// A node that never answered may have been reflashed: after a restart it is
// asked again.
static void test_a_silent_node_is_asked_again_after_it_restarts() {
  SimBus bus;
  TestNode a;
  Events ev;
  a.listen(ev.listener());
  CanBus *pa = bus.attach(a);
  a.start(10, pa, kT0);
  uint32_t t = kT0;
  for (; t <= kOnlineAt + 5000; t += 10) {
    if (t % 1000 == 0) bus.inject(sim::nodeStatusFrame(50, (t - kT0) / 1000 + 100, (uint8_t)(t / 1000)), t);
    bus.step(t);
  }
  TEST_ASSERT_EQUAL(NodeInfo::Info::kNone, a.find(50)->info);
  bus.clearSent();
  bus.inject(sim::nodeStatusFrame(50, 0, 3), t);  // restarted
  TEST_ASSERT_EQUAL_INT(1, ev.count(50, NodeEvent::kRestarted));
  TEST_ASSERT_EQUAL(NodeInfo::Info::kUnknown, a.find(50)->info);
  TEST_ASSERT_FALSE(a.find(50)->refreshing);
  bus.step(t + a.askDelayMs() - 10);  // waits its ask delay first
  TEST_ASSERT_EQUAL(NodeInfo::Info::kUnknown, a.find(50)->info);
  TEST_ASSERT_EQUAL_INT(0, bus.sentBy(0) - nodeStatusesFrom(bus, 0));
  bus.step(t + a.askDelayMs());
  TEST_ASSERT_EQUAL(NodeInfo::Info::kAsking, a.find(50)->info);
  TEST_ASSERT_EQUAL_INT(1, bus.sentBy(0) - nodeStatusesFrom(bus, 0));
}

// A retry that can't be queued (libcanard's pool is full) goes out later,
// with a new transfer ID; a call that can't be queued at all returns 0.
static void test_retry_waits_for_room_in_the_pool() {
  SimBus bus;
  StaticNode<256, 2, 1, 1, 4, 4, 4> a;  // 8 blocks
  TestNode b;
  CommandServer server;
  server.hold = true;
  b.subscribe(server.subscription());
  CanBus *pa = bus.attach(a);
  CanBus *pb = bus.attach(b);
  a.start(10, pa, kT0);
  b.start(61, pb, kT0);
  bus.run(kT0, kOnlineAt + 100);
  CallLog log;
  TEST_ASSERT_TRUE(sendCommand(a, 61, 2, &log, 2, 300) != 0);
  bus.deliver(kOnlineAt + 110);
  TEST_ASSERT_EQUAL_INT(1, server.requests);
  // Block a's bus and fill its pool.
  bus.refuse(pa, true);
  uint8_t tid = 0;
  while (broadcastEvent(a, 1, &tid)) {
  }
  CallLog none;
  TEST_ASSERT_EQUAL_UINT16(0, sendCommand(a, 61, 1, &none));  // no room for a new call
  bus.run(kOnlineAt + 120, kOnlineAt + 600);                   // first try times out; retry can't queue
  TEST_ASSERT_EQUAL_INT(1, server.requests);
  TEST_ASSERT_EQUAL_INT(0, log.calls);
  bus.refuse(pa, false);
  bus.run(kOnlineAt + 610, kOnlineAt + 700);
  TEST_ASSERT_EQUAL_INT(2, server.requests);
  TEST_ASSERT_TRUE(server.held[1].transfer_id != server.held[0].transfer_id);
  server.answer(b, server.held[1], 2);
  bus.deliver(kOnlineAt + 710);
  TEST_ASSERT_EQUAL_INT(1, log.calls);
  TEST_ASSERT_EQUAL(CallStatus::kOk, log.status);
}

// A retry that can't be queued for a whole timeout gives up: the callback
// runs with kTimeout and the slot is free again (it once waited forever).
static void test_a_retry_that_never_gets_room_times_out() {
  SimBus bus;
  StaticNode<256, 2, 1, 1, 2, 4, 4> a;  // 8 blocks, 2 pending calls
  TestNode b;
  CommandServer server;
  server.hold = true;
  b.subscribe(server.subscription());
  CanBus *pa = bus.attach(a);
  CanBus *pb = bus.attach(b);
  a.start(10, pa, kT0);
  b.start(61, pb, kT0);
  bus.run(kT0, kOnlineAt + 100);
  CallLog log;
  CallHandle h = sendCommand(a, 61, 2, &log, 2, 300);
  TEST_ASSERT_TRUE(h != 0);
  bus.deliver(kOnlineAt + 110);
  bus.refuse(pa, true);  // the bus stays down: the pool never drains
  uint8_t tid = 0;
  while (broadcastEvent(a, 1, &tid)) {
  }
  bus.run(kOnlineAt + 120, kOnlineAt + 600);  // try 1 timed out; the retry is waiting for room
  TEST_ASSERT_EQUAL_INT(0, log.calls);
  TEST_ASSERT_TRUE(a.client().pending(h));
  bus.run(kOnlineAt + 610, kOnlineAt + 1000);  // and waited a whole timeout
  TEST_ASSERT_EQUAL_INT(1, log.calls);
  TEST_ASSERT_EQUAL(CallStatus::kTimeout, log.status);
  TEST_ASSERT_FALSE(a.client().pending(h));
  TEST_ASSERT_EQUAL_INT(1, server.requests);  // the retry never went out
  // Once the bus is back, the freed slot takes a new call.
  bus.refuse(pa, false);
  bus.step(kOnlineAt + 1010);
  CallLog next;
  TEST_ASSERT_TRUE(sendCommand(a, 61, 3, &next) != 0);
  bus.deliver(kOnlineAt + 1020);
  TEST_ASSERT_EQUAL_INT(2, server.requests);
}

// ---- GetNodeInfo server --------------------------------------------------------

struct InfoLog {
  int calls = 0;
  char name[81] = {0};
  uint8_t flags = 0;
  static void on(void *ctx, Node &, CallStatus s, const CanardRxTransfer *t) {
    InfoLog &l = *static_cast<InfoLog *>(ctx);
    l.calls++;
    if (s != CallStatus::kOk) return;
    uavcan_protocol_GetNodeInfoResponse r;
    if (uavcan_protocol_GetNodeInfoResponse_decode(t, &r)) return;
    memcpy(l.name, r.name.data, r.name.len);
    l.name[r.name.len] = 0;
    l.flags = r.software_version.optional_field_flags;
  }
};

static void test_long_names_are_cut_and_unknown_commit_is_left_out() {
  Pair p;
  static char longName[120];
  memset(longName, 'x', sizeof(longName) - 1);
  longName[sizeof(longName) - 1] = 0;
  Identity id = identity(longName);
  id.vcsCommit = 0;
  p.b.setIdentity(id);
  p.startBoth();
  p.bus.run(kT0, kOnlineAt + p.a.askDelayMs() + 100);
  InfoLog log;
  CallSpec spec;
  spec.dest = 61;
  spec.serviceId = UAVCAN_PROTOCOL_GETNODEINFO_ID;
  spec.signature = UAVCAN_PROTOCOL_GETNODEINFO_SIGNATURE;
  TEST_ASSERT_TRUE(p.a.client().call(spec, nullptr, 0, InfoLog::on, &log) != 0);
  p.bus.deliver(kOnlineAt + p.a.askDelayMs() + 110);
  TEST_ASSERT_EQUAL_INT(1, log.calls);
  TEST_ASSERT_EQUAL_size_t(80, strlen(log.name));
  TEST_ASSERT_EQUAL_UINT8(0, log.flags);
  TEST_ASSERT_EQUAL_size_t(80, strlen(p.a.find(61)->name));
}

static void test_frames_for_a_payload() {
  TEST_ASSERT_EQUAL_UINT16(1, Node::framesFor(0));
  TEST_ASSERT_EQUAL_UINT16(1, Node::framesFor(7));
  TEST_ASSERT_EQUAL_UINT16(2, Node::framesFor(8));   // + CRC: 10 bytes
  TEST_ASSERT_EQUAL_UINT16(2, Node::framesFor(12));  // 14 bytes, exactly two
  TEST_ASSERT_EQUAL_UINT16(3, Node::framesFor(13));
  TEST_ASSERT_EQUAL_UINT16(10, Node::framesFor(68));  // a full serial.Data
}

namespace {
void onAny(void *ctx, Node &, const CanardRxTransfer &) { (*static_cast<int *>(ctx))++; }
}  // namespace

// A pool filled by frames the bus won't take leaves no room to receive: the
// lost transfer is counted, and the pool's peak shows it.
static void test_a_full_pool_drops_and_counts_received_transfers() {
  SimBus bus;
  TestNode sender;
  StaticNode<256, 2, 2, 2, 2, 4, 4> small;  // 8 blocks
  int got = 0;
  Subscription sub;
  sub.dataTypeId = PUNDERWORKS_SERIAL_DATA_ID;
  sub.signature = PUNDERWORKS_SERIAL_DATA_SIGNATURE;
  sub.handler = onAny;
  sub.ctx = &got;
  TEST_ASSERT_TRUE(small.subscribe(sub));
  sender.start(20, bus.attach(sender), kT0);
  CanBus *ps = bus.attach(small);
  small.start(21, ps, kT0);
  bus.run(kT0, kOnlineAt + 1000);
  TEST_ASSERT_EQUAL_UINT16(8, small.poolStats().capacity);
  // libcanard keeps a receive-state block per (source, type) it has heard
  // from, until it cleans up stale transfers: some blocks are always in use.
  TEST_ASSERT_TRUE(small.poolFree() < 8);
  TEST_ASSERT_EQUAL_UINT16(8 - small.poolStats().used, small.poolFree());

  uint8_t payload[40] = {};
  uint8_t tid = 0;
  TEST_ASSERT_TRUE(sender.broadcast(PUNDERWORKS_SERIAL_DATA_SIGNATURE, PUNDERWORKS_SERIAL_DATA_ID, &tid, 16,
                                    payload, sizeof(payload)));
  bus.deliver(kOnlineAt + 1010);
  TEST_ASSERT_EQUAL(1, got);
  TEST_ASSERT_EQUAL_UINT32(0, small.stats().rxOutOfMemory);

  // The small node's own frames fill its pool while its bus refuses them.
  bus.refuse(ps, true);
  uint8_t own = 0;
  while (small.broadcast(PUNDERWORKS_SERIAL_DATA_SIGNATURE, PUNDERWORKS_SERIAL_DATA_ID, &own, 16, payload, 10)) {
  }
  TEST_ASSERT_TRUE(small.poolFree() < 2);
  TEST_ASSERT_TRUE(sender.broadcast(PUNDERWORKS_SERIAL_DATA_SIGNATURE, PUNDERWORKS_SERIAL_DATA_ID, &tid, 16,
                                    payload, sizeof(payload)));
  bus.deliver(kOnlineAt + 1020);
  TEST_ASSERT_EQUAL(1, got);
  TEST_ASSERT_TRUE(small.stats().rxOutOfMemory > 0);
  TEST_ASSERT_EQUAL_UINT16(8, small.poolStats().peak);
}

// The bus's static IDs (docs/design.md, "The bus"): boards on both sides
// check against these, so they never move.
static void test_static_node_ids() {
  TEST_ASSERT_EQUAL_UINT8(10, node_ids::kAmidala);
  TEST_ASSERT_EQUAL_UINT8(60, node_ids::kDpsBase);
  TEST_ASSERT_EQUAL_UINT8(70, node_ids::kBridgeMin);
  TEST_ASSERT_EQUAL_UINT8(99, node_ids::kBridgeMax);
  TEST_ASSERT_FALSE(node_ids::isBridge(69));
  TEST_ASSERT_TRUE(node_ids::isBridge(70));
  TEST_ASSERT_TRUE(node_ids::isBridge(99));
  TEST_ASSERT_FALSE(node_ids::isBridge(100));
  TEST_ASSERT_FALSE(node_ids::isBridge(node_ids::kAmidala));
  TEST_ASSERT_FALSE(node_ids::isBridge(node_ids::kDpsBase + 2));
  // MaestroCAN's block starts where the bridges' ends.
  TEST_ASSERT_EQUAL_UINT8(100, node_ids::kMaestroMin);
  TEST_ASSERT_EQUAL_UINT8(119, node_ids::kMaestroMax);
  TEST_ASSERT_FALSE(node_ids::isMaestro(node_ids::kBridgeMax));
  TEST_ASSERT_TRUE(node_ids::isMaestro(100));
  TEST_ASSERT_TRUE(node_ids::isMaestro(119));
  TEST_ASSERT_FALSE(node_ids::isMaestro(120));
  TEST_ASSERT_EQUAL_UINT8(40, node_ids::kWirelessMin);
  TEST_ASSERT_EQUAL_UINT8(49, node_ids::kWirelessMax);
  TEST_ASSERT_FALSE(node_ids::isWireless(39));
  TEST_ASSERT_TRUE(node_ids::isWireless(40));
  TEST_ASSERT_TRUE(node_ids::isWireless(49));
  TEST_ASSERT_FALSE(node_ids::isWireless(50));
  TEST_ASSERT_FALSE(node_ids::isWireless(node_ids::kAmidala));
  TEST_ASSERT_FALSE(node_ids::isBridge(node_ids::kWirelessMax));
}

int main(int, char **) {
  UNITY_BEGIN();
  RUN_TEST(test_static_node_ids);
  RUN_TEST(test_pins_are_sized_by_the_board);
  RUN_TEST(test_amidala_tracks_a_full_bus);
  RUN_TEST(test_node_status_takes_no_pool);
  RUN_TEST(test_ask_delay_spreads_by_node_id);
  RUN_TEST(test_node_info_requests_are_answered_from_the_frame);
  RUN_TEST(test_only_whole_node_status_frames_count);
  RUN_TEST(test_start_rejects_bad_ids_and_null_bus);
  RUN_TEST(test_off_node_ignores_everything);
  RUN_TEST(test_placement_new_into_caller_memory);
  RUN_TEST(test_silent_while_listening_then_status_every_second);
  RUN_TEST(test_node_status_carries_own_status);
  RUN_TEST(test_status_survives_millis_wrap);
  RUN_TEST(test_discovers_and_identifies_another_node);
  RUN_TEST(test_nodes_heard_while_listening_are_asked_once_online);
  RUN_TEST(test_get_node_info_unanswered_while_listening);
  RUN_TEST(test_a_node_that_never_answers_gets_no_info);
  RUN_TEST(test_restart_keeps_identity_until_answered_again);
  RUN_TEST(test_offline_and_back_online);
  RUN_TEST(test_a_full_table_never_evicts_an_online_node_for_an_unpinned_one);
  RUN_TEST(test_discovery_tries_that_cannot_be_queued_are_not_counted);
  RUN_TEST(test_call_gets_its_response);
  RUN_TEST(test_calls_refused_when_not_online_or_too_big_to_retry);
  RUN_TEST(test_single_try_times_out_without_resending);
  RUN_TEST(test_retry_uses_a_new_transfer_id_and_drops_the_late_reply);
  RUN_TEST(test_retries_give_up_after_the_last_try);
  RUN_TEST(test_several_calls_to_one_service_match_by_transfer_id);
  RUN_TEST(test_cancel_and_stop_call_back_with_cancelled);
  RUN_TEST(test_subscription_receives_and_source_filter_drops);
  RUN_TEST(test_registration_limits);
  RUN_TEST(test_stop_and_start_with_a_new_id_keeps_subscriptions);
  RUN_TEST(test_own_id_heard_while_listening_is_a_conflict);
  RUN_TEST(test_echo_of_own_status_is_not_a_conflict);
  RUN_TEST(test_another_node_with_our_id_online_is_a_conflict_but_we_keep_receiving);
  RUN_TEST(test_refused_frames_are_offered_again);
  RUN_TEST(test_full_pool_counts_and_refuses);
  RUN_TEST(test_long_names_are_cut_and_unknown_commit_is_left_out);
  RUN_TEST(test_any_transfer_brings_a_node_back_online);
  RUN_TEST(test_a_silent_node_is_asked_again_after_it_restarts);
  RUN_TEST(test_retry_waits_for_room_in_the_pool);
  RUN_TEST(test_a_retry_that_never_gets_room_times_out);
  RUN_TEST(test_frames_for_a_payload);
  RUN_TEST(test_pins);
  RUN_TEST(test_a_pinned_node_takes_the_quietest_row);
  RUN_TEST(test_a_pinned_offline_node_keeps_its_row);
  RUN_TEST(test_a_full_pool_drops_and_counts_received_transfers);
  return UNITY_END();
}
