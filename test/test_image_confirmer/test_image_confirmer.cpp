// Native tests for punder_can::ImageConfirmer: a board's node and the
// update's sender on a simulated bus, the boot state faked.
#include <unity.h>

#include "punder_can/image_confirmer.h"
#include "punder_can/static_node.h"
#include "sim_bus.h"

using namespace punder_can;
using sim::SimBus;
using CState = ImageConfirmer::State;

void setUp() {}
void tearDown() {}

namespace {

constexpr uint32_t kT0 = 1000;
constexpr uint32_t kOnlineAt = kT0 + Node::kListenMs;

struct FakeBoot : BootState {
  bool pending = true;
  bool marker = true;   // names the running slot
  uint8_t source = 10;
  int confirms = 0, rollbacks = 0, clears = 0;
  bool pendingVerify() override { return pending; }
  bool markerForRunning(uint8_t *s) override {
    if (!marker) return false;
    *s = source;
    return true;
  }
  void clearMarker() override {
    clears++;
    marker = false;
  }
  void confirm() override {
    confirms++;
    pending = false;
  }
  void rollback() override { rollbacks++; }
};

// The board (node 61) and the node that sent its image (Amidala, `sender`).
struct Rig {
  SimBus bus;
  SmallNode board, amidala;
  CanBus *pb, *pa;
  FakeBoot boot;
  ImageConfirmer c;
  uint32_t now = kT0;

  explicit Rig(uint8_t sender = 10, bool senderOn = true) {
    pb = bus.attach(board);
    pa = bus.attach(amidala);
    board.start(61, pb, kT0);
    if (senderOn) amidala.start(sender, pa, kT0);
  }
  // Steps the bus and the confirmer to `to`.
  void run(uint32_t to) {
    for (uint32_t t = now + 10; t <= to; t += 10) {
      bus.step(t);
      c.tick(board, t);
    }
    now = to;
  }
};

}  // namespace

static void test_an_image_already_confirmed_needs_nothing() {
  Rig r;
  r.boot.pending = false;
  r.c.begin(r.boot, kT0);
  TEST_ASSERT_EQUAL(CState::kNothing, r.c.state());
  TEST_ASSERT_EQUAL_INT(1, r.boot.clears);  // a stale marker goes
  r.run(kT0 + 70000);
  TEST_ASSERT_EQUAL_INT(0, r.boot.confirms);
  TEST_ASSERT_EQUAL_INT(0, r.boot.rollbacks);
}

static void test_a_pending_image_not_from_can_is_confirmed_at_once() {
  Rig r(10, false);  // no Amidala on the bus at all
  r.boot.marker = false;
  r.c.begin(r.boot, kT0);
  TEST_ASSERT_FALSE(r.c.cameOverCan());
  r.c.tick(r.board, kT0);
  TEST_ASSERT_EQUAL(CState::kConfirmed, r.c.state());
  TEST_ASSERT_EQUAL_INT(1, r.boot.confirms);
}

static bool gCheck = false;
static bool check(void *) { return gCheck; }

static void test_not_from_can_waits_for_the_boards_check_then_rolls_back() {
  Rig r(10, false);
  r.boot.marker = false;
  gCheck = false;
  r.c.setCheck(check, nullptr);
  r.c.begin(r.boot, kT0);
  r.run(kT0 + 30000);
  TEST_ASSERT_EQUAL(CState::kWaiting, r.c.state());
  gCheck = true;
  r.run(kT0 + 30010);
  TEST_ASSERT_EQUAL(CState::kConfirmed, r.c.state());

  Rig r2(10, false);
  r2.boot.marker = false;
  gCheck = false;
  r2.c.setCheck(check, nullptr);
  r2.c.begin(r2.boot, kT0);
  r2.run(kT0 + ImageConfirmer::kDeadlineMs + 10);
  TEST_ASSERT_EQUAL(CState::kRolledBack, r2.c.state());
  TEST_ASSERT_EQUAL_INT(1, r2.boot.rollbacks);
}

static void test_from_can_confirms_after_ten_healthy_seconds() {
  Rig r;
  r.c.begin(r.boot, kT0);
  TEST_ASSERT_TRUE(r.c.cameOverCan());
  TEST_ASSERT_EQUAL_UINT8(10, r.c.sourceNode());
  TEST_ASSERT_EQUAL(CState::kWaiting, r.c.state());
  // Online at kOnlineAt, Amidala heard soon after: confirmed ~10 s later.
  r.run(kOnlineAt + ImageConfirmer::kHealthyMs - 100);
  TEST_ASSERT_EQUAL(CState::kWaiting, r.c.state());
  r.run(kOnlineAt + ImageConfirmer::kHealthyMs + 1500);
  TEST_ASSERT_EQUAL(CState::kConfirmed, r.c.state());
  TEST_ASSERT_EQUAL_INT(1, r.boot.confirms);
  TEST_ASSERT_FALSE(r.boot.marker);  // cleared
  TEST_ASSERT_EQUAL_INT(0, r.boot.rollbacks);
}

static void test_from_can_rolls_back_if_the_sender_is_never_heard() {
  Rig r(10, false);  // Amidala never comes
  r.c.begin(r.boot, kT0);
  r.run(kT0 + ImageConfirmer::kDeadlineMs - 10);
  TEST_ASSERT_EQUAL(CState::kWaiting, r.c.state());
  r.run(kT0 + ImageConfirmer::kDeadlineMs + 10);
  TEST_ASSERT_EQUAL(CState::kRolledBack, r.c.state());
  TEST_ASSERT_EQUAL_INT(1, r.boot.rollbacks);
  TEST_ASSERT_FALSE(r.boot.marker);  // cleared before the rollback
  TEST_ASSERT_EQUAL_INT(0, r.boot.confirms);
}

static void test_another_node_is_not_the_sender() {
  Rig r(12);  // a node is on the bus, but not the one in the marker (10)
  r.c.begin(r.boot, kT0);
  r.run(kT0 + ImageConfirmer::kDeadlineMs + 10);
  TEST_ASSERT_EQUAL(CState::kRolledBack, r.c.state());
}

static void test_a_refused_frame_restarts_the_healthy_period() {
  Rig r;
  r.c.begin(r.boot, kT0);
  r.run(kOnlineAt + 8000);  // healthy for most of the 10 s
  r.bus.refuse(r.pb, true);  // transmit stops working
  r.run(kOnlineAt + 9500);   // a NodeStatus is refused in this window
  r.bus.refuse(r.pb, false);
  r.run(kOnlineAt + 12000);  // not 10 s since the refusal yet
  TEST_ASSERT_EQUAL(CState::kWaiting, r.c.state());
  r.run(kOnlineAt + 22000);
  TEST_ASSERT_EQUAL(CState::kConfirmed, r.c.state());
}

static void test_the_sender_going_quiet_restarts_the_healthy_period() {
  Rig r;
  r.c.begin(r.boot, kT0);
  r.run(kOnlineAt + 6000);
  r.amidala.stop();  // goes quiet: offline after kOfflineMs
  r.run(kOnlineAt + 6000 + Node::kOfflineMs + 500);
  r.amidala.start(10, r.pa, r.now);
  r.run(kOnlineAt + 15000);
  TEST_ASSERT_EQUAL(CState::kWaiting, r.c.state());  // not 10 healthy seconds in a row
  r.run(kOnlineAt + 30000);
  TEST_ASSERT_EQUAL(CState::kConfirmed, r.c.state());
}

static void test_from_can_also_needs_the_boards_check() {
  Rig r;
  gCheck = false;
  r.c.setCheck(check, nullptr);
  r.c.begin(r.boot, kT0);
  r.run(kOnlineAt + 20000);
  TEST_ASSERT_EQUAL(CState::kWaiting, r.c.state());
  gCheck = true;
  r.run(kOnlineAt + 20010);
  TEST_ASSERT_EQUAL(CState::kConfirmed, r.c.state());
}

static void test_tick_before_begin_and_after_the_end_does_nothing() {
  Rig r;
  r.c.tick(r.board, kT0);
  TEST_ASSERT_EQUAL(CState::kIdle, r.c.state());
  r.boot.marker = false;
  r.c.begin(r.boot, kT0);
  r.c.tick(r.board, kT0);
  TEST_ASSERT_EQUAL(CState::kConfirmed, r.c.state());
  r.c.tick(r.board, kT0 + 100000);
  TEST_ASSERT_EQUAL_INT(1, r.boot.confirms);
  TEST_ASSERT_EQUAL_INT(0, r.boot.rollbacks);
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_an_image_already_confirmed_needs_nothing);
  RUN_TEST(test_a_pending_image_not_from_can_is_confirmed_at_once);
  RUN_TEST(test_not_from_can_waits_for_the_boards_check_then_rolls_back);
  RUN_TEST(test_from_can_confirms_after_ten_healthy_seconds);
  RUN_TEST(test_from_can_rolls_back_if_the_sender_is_never_heard);
  RUN_TEST(test_another_node_is_not_the_sender);
  RUN_TEST(test_a_refused_frame_restarts_the_healthy_period);
  RUN_TEST(test_the_sender_going_quiet_restarts_the_healthy_period);
  RUN_TEST(test_from_can_also_needs_the_boards_check);
  RUN_TEST(test_tick_before_begin_and_after_the_end_does_nothing);
  return UNITY_END();
}
