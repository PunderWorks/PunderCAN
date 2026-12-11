// Native tests for SafetyPublisher and SafetyMonitor: Amidala and a board
// on a simulated bus.
#include <unity.h>

#include <vector>

#include <punderworks.protocol.Safety.h>

#include "punder_can/safety.h"
#include "punder_can/static_node.h"
#include "sim_bus.h"

using namespace punder_can;
using sim::SimBus;

void setUp() {}
void tearDown() {}

namespace {

constexpr uint32_t kT0 = 1000;
constexpr uint32_t kOnlineAt = kT0 + Node::kListenMs;

struct Change {
  uint32_t atMs;
  uint8_t stopped;
  uint8_t reason;
};

struct Rig {
  SimBus bus;
  SmallNode amidala, board, other;
  CanBus *pa, *pb, *po;
  SafetyPublisher pub;
  SafetyMonitor mon;
  std::vector<Change> changes;
  uint32_t now = kT0;

  explicit Rig(uint8_t groups = safety::kBody | safety::kDome) {
    pub.attach(amidala);
    TEST_ASSERT_TRUE(mon.attach(board, 10, groups));
    mon.setListener(
        [](void *ctx, uint8_t stopped, uint8_t reason) {
          Rig &r = *static_cast<Rig *>(ctx);
          r.changes.push_back({r.board.nowMs(), stopped, reason});
        },
        this);
    pa = bus.attach(amidala);
    pb = bus.attach(board);
    po = bus.attach(other);
    amidala.start(10, pa, kT0);
    board.start(61, pb, kT0);
    other.start(30, po, kT0);
  }

  void run(uint32_t to) {
    for (uint32_t t = now + 10; t <= to; t += 10) {
      bus.step(t);
      pub.tick(t);
      mon.tick(t);
      bus.deliver(t);
    }
    now = to;
  }

  // Sends a Safety from `node` (not through the publisher).
  void sendFrom(Node &node, uint8_t stopped, uint16_t timeoutMs = 500) {
    punderworks_protocol_Safety msg;
    msg.stopped = stopped;
    msg.reason = 0;
    msg.timeout_ms = timeoutMs;
    uint8_t buf[PUNDERWORKS_PROTOCOL_SAFETY_MAX_SIZE];
    uint32_t len = punderworks_protocol_Safety_encode(&msg, buf);
    static uint8_t tid = 0;
    TEST_ASSERT_TRUE(node.broadcast(PUNDERWORKS_PROTOCOL_SAFETY_SIGNATURE, PUNDERWORKS_PROTOCOL_SAFETY_ID, &tid, 0,
                                    buf, (uint16_t)len));
    bus.deliver(now);
  }
};

}  // namespace

static void test_nothing_moves_before_a_permit() {
  Rig r;
  TEST_ASSERT_EQUAL_UINT8(safety::kBody | safety::kDome, r.mon.stopped());
  TEST_ASSERT_FALSE(r.mon.allowed(safety::kBody, kT0));
  TEST_ASSERT_EQUAL_UINT8(safety::kReasonNoPermit, r.mon.reason());
  // The publisher starts with everything stopped too.
  r.run(kOnlineAt + 500);
  TEST_ASSERT_EQUAL_UINT8(safety::kBody | safety::kDome, r.mon.stopped());
  TEST_ASSERT_TRUE(r.mon.stats().permits > 0);
  TEST_ASSERT_TRUE(r.changes.empty());
}

static void test_a_permit_allows_and_a_stop_stops_at_once() {
  Rig r;
  r.run(kOnlineAt + 200);
  r.pub.set(0, PUNDERWORKS_PROTOCOL_SAFETY_REASON_NONE);
  r.bus.deliver(r.now);
  TEST_ASSERT_EQUAL_UINT8(0, r.mon.stopped());
  TEST_ASSERT_TRUE(r.mon.allowed(safety::kBody, r.now));
  TEST_ASSERT_EQUAL_UINT(1, r.changes.size());
  TEST_ASSERT_EQUAL_UINT8(0, r.changes[0].stopped);

  // A stop goes out at once, not at the next 100 ms tick, and the
  // listener runs from the receive path.
  r.now += 5;
  r.pub.set(safety::kBody, PUNDERWORKS_PROTOCOL_SAFETY_REASON_ESTOP);
  r.bus.deliver(r.now);
  TEST_ASSERT_EQUAL_UINT(2, r.changes.size());
  TEST_ASSERT_EQUAL_UINT8(safety::kBody, r.changes[1].stopped);
  TEST_ASSERT_EQUAL_UINT8(PUNDERWORKS_PROTOCOL_SAFETY_REASON_ESTOP, r.changes[1].reason);
  TEST_ASSERT_FALSE(r.mon.allowed(safety::kBody, r.now));
  TEST_ASSERT_TRUE(r.mon.allowed(safety::kDome, r.now));
  TEST_ASSERT_EQUAL_UINT8(PUNDERWORKS_PROTOCOL_SAFETY_REASON_ESTOP, r.mon.reason());
  TEST_ASSERT_EQUAL_UINT32(1, r.mon.stats().stops);
  TEST_ASSERT_EQUAL_UINT32(0, r.mon.stats().timeouts);
}

static void test_groups_the_board_does_not_own_do_not_notify() {
  Rig r(safety::kBody);
  r.run(kOnlineAt + 200);
  r.pub.set(0, 0);
  r.run(r.now + 100);
  size_t n = r.changes.size();
  r.pub.set(safety::kDrive, PUNDERWORKS_PROTOCOL_SAFETY_REASON_MOTORS_OFF);
  r.run(r.now + 100);
  TEST_ASSERT_EQUAL_UINT(n, r.changes.size());
  TEST_ASSERT_EQUAL_UINT8(0, r.mon.stopped());
  // allowed() still answers for any group.
  TEST_ASSERT_FALSE(r.mon.allowed(safety::kDrive, r.now));
  TEST_ASSERT_TRUE(r.mon.allowed(safety::kBody, r.now));
}

static void test_a_quiet_controller_stops_everything_after_the_timeout() {
  Rig r;
  r.run(kOnlineAt + 200);
  r.pub.set(0, 0);
  r.run(r.now + 1000);
  TEST_ASSERT_EQUAL_UINT8(0, r.mon.stopped());
  uint32_t lastPermit = r.now;
  r.amidala.stop();  // Amidala crashes
  r.run(lastPermit + 300);
  TEST_ASSERT_EQUAL_UINT8(0, r.mon.stopped());  // within the 500 ms
  r.run(lastPermit + 600);
  TEST_ASSERT_EQUAL_UINT8(safety::kBody | safety::kDome, r.mon.stopped());
  TEST_ASSERT_EQUAL_UINT8(safety::kReasonNoPermit, r.mon.reason());
  TEST_ASSERT_EQUAL_UINT32(1, r.mon.stats().timeouts);
  // allowed() sees the stale permit even without a tick.
  TEST_ASSERT_FALSE(r.mon.allowed(safety::kBody, r.now));

  // Amidala comes back: allowed again once it sends a clear permit.
  r.amidala.start(10, r.pa, r.now);
  r.run(r.now + Node::kListenMs + 300);
  r.pub.set(0, 0);
  r.run(r.now + 100);
  TEST_ASSERT_EQUAL_UINT8(0, r.mon.stopped());
}

static void test_the_timeout_comes_from_the_controller_and_is_clamped() {
  Rig r;
  r.run(kOnlineAt + 200);
  r.pub.set(0, 0);
  r.pub.setTimeout(1500);
  r.run(r.now + 200);
  TEST_ASSERT_EQUAL_UINT16(1500, r.mon.timeout());
  r.pub.setTimeout(50000);
  r.run(r.now + 200);
  TEST_ASSERT_EQUAL_UINT16(SafetyMonitor::kMaxTimeoutMs, r.mon.timeout());
  r.pub.setTimeout(10);
  r.run(r.now + 200);
  TEST_ASSERT_EQUAL_UINT16(SafetyMonitor::kMinTimeoutMs, r.mon.timeout());
  r.pub.setTimeout(10);  // unchanged: nothing extra sent
  TEST_ASSERT_EQUAL_UINT16(10, r.pub.timeout());
}

static void test_other_nodes_can_neither_stop_nor_release() {
  Rig r;
  r.run(kOnlineAt + 200);
  // Everything still stopped (the publisher's default); another node
  // can't release it...
  r.sendFrom(r.other, 0);
  TEST_ASSERT_EQUAL_UINT8(safety::kBody | safety::kDome, r.mon.stopped());
  TEST_ASSERT_EQUAL_UINT32(1, r.mon.stats().ignored);
  // ...nor stop it once released.
  r.pub.set(0, 0);
  r.run(r.now + 50);
  r.sendFrom(r.other, safety::kAll);
  TEST_ASSERT_EQUAL_UINT8(0, r.mon.stopped());
  TEST_ASSERT_EQUAL_UINT32(2, r.mon.stats().ignored);
}

static void test_a_new_controller_id() {
  Rig r;
  r.mon.setController(30);
  TEST_ASSERT_EQUAL_UINT8(30, r.mon.controller());
  r.run(kOnlineAt + 200);
  r.sendFrom(r.other, 0);
  TEST_ASSERT_EQUAL_UINT8(0, r.mon.stopped());
}

static void test_the_publisher_repeats_every_period() {
  Rig r;
  r.run(kOnlineAt + 100);
  uint32_t before = r.pub.stats().sent;
  r.run(r.now + 1000);
  uint32_t n = r.pub.stats().sent - before;
  TEST_ASSERT_TRUE(n >= 9 && n <= 11);
  int safetyFrames = 0;
  for (const sim::Sent &f : r.bus.sent()) {
    uint32_t id = f.frame.id & CANARD_CAN_EXT_ID_MASK;
    if (((id >> 8) & 0xFFFF) != PUNDERWORKS_PROTOCOL_SAFETY_ID || (id & 0x80)) continue;
    safetyFrames++;
    TEST_ASSERT_EQUAL_UINT32(0, id >> 24);  // priority 0, the highest
  }
  TEST_ASSERT_TRUE(safetyFrames > 0);
}

static void test_the_publisher_resends_what_it_could_not_send() {
  Rig r;
  // Before the node is online, set() can't send: counted, and sent once it can.
  r.pub.set(0, 0);
  TEST_ASSERT_TRUE(r.pub.stats().failed > 0);
  TEST_ASSERT_EQUAL_UINT8(0, r.pub.stopped());
  r.run(kOnlineAt + 100);
  TEST_ASSERT_EQUAL_UINT8(0, r.mon.stopped());
  r.pub.set(0, 0);  // unchanged: nothing sent
  TEST_ASSERT_EQUAL_UINT8(0, r.pub.reason());
}

static void test_unattached_publisher_is_harmless() {
  SafetyPublisher p;
  p.set(0, 0);
  p.tick(100);
  TEST_ASSERT_EQUAL_UINT32(0, p.stats().sent);
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_nothing_moves_before_a_permit);
  RUN_TEST(test_a_permit_allows_and_a_stop_stops_at_once);
  RUN_TEST(test_groups_the_board_does_not_own_do_not_notify);
  RUN_TEST(test_a_quiet_controller_stops_everything_after_the_timeout);
  RUN_TEST(test_the_timeout_comes_from_the_controller_and_is_clamped);
  RUN_TEST(test_other_nodes_can_neither_stop_nor_release);
  RUN_TEST(test_a_new_controller_id);
  RUN_TEST(test_the_publisher_repeats_every_period);
  RUN_TEST(test_the_publisher_resends_what_it_could_not_send);
  RUN_TEST(test_unattached_publisher_is_harmless);
  return UNITY_END();
}
