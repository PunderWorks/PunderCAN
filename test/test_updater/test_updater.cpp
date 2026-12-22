// Native tests for punder_can::Updater: Amidala (FileServer + Updater) and
// a board (Updatee + memory sink) on a simulated bus. The board's restart is
// simulated: its node stops, then starts again with the identity the test
// says it boots into.
#include <string.h>
#include <unity.h>

#include <vector>

#include <uavcan.protocol.NodeStatus.h>

#include "punder_can/file_server.h"
#include "punder_can/static_node.h"
#include "punder_can/updatee.h"
#include "punder_can/updater.h"
#include "sim_bus.h"

using namespace punder_can;
using sim::SimBus;
using UState = Updater::State;
using UResult = Updater::Result;

void setUp() {}
void tearDown() {}

namespace {

constexpr uint32_t kT0 = 1000;

PUNDERCAN_APP_DESCRIPTOR(kOld, "com.punderworks.body", 1, 0, 3, 2, 0, 0, 0x1111);
PUNDERCAN_APP_DESCRIPTOR(kNew, "com.punderworks.body", 1, 0, 3, 2, 1, 0, 0x2222);
PUNDERCAN_APP_DESCRIPTOR(kOther, "com.punderworks.body", 1, 0, 3, 9, 9, 0, 0x9999);
PUNDERCAN_APP_DESCRIPTOR(kWireless, "com.punderworks.wireless", 1, 0, 3, 1, 0, 0, 0);

std::vector<uint8_t> imageWith(const AppDescriptor *d, size_t size, int copies = 1) {
  std::vector<uint8_t> img(size);
  for (size_t i = 0; i < size; i++) img[i] = (uint8_t)(i * 29 + 5);
  for (int c = 0; d && c < copies; c++) memcpy(&img[0x100 + c * 96], d, sizeof(*d));
  return img;
}

struct MemImage : ImageSource {
  std::vector<uint8_t> bytes;
  bool failRead = false;
  const char *path() const override { return "f3"; }
  uint32_t size() const override { return (uint32_t)bytes.size(); }
  int32_t read(uint32_t offset, uint8_t *buf, uint16_t len) override {
    if (failRead) return -1;
    if (offset >= bytes.size()) return 0;
    uint32_t n = (uint32_t)bytes.size() - offset;
    if (n > len) n = len;
    memcpy(buf, bytes.data() + offset, n);
    return (int32_t)n;
  }
};

struct MemSink : FirmwareSink {
  const char *unusable = nullptr;
  std::vector<uint8_t> data;
  int restarts = 0;
  const char *unusableReason() const override { return unusable; }
  uint32_t capacity() const override { return 1 << 20; }
  bool begin(uint32_t) override {
    data.clear();
    return true;
  }
  bool write(uint32_t, const uint8_t *d, uint16_t len) override {
    data.insert(data.end(), d, d + len);
    return true;
  }
  bool finish(uint8_t) override { return true; }
  void abort() override {}
  void restart() override { restarts++; }
};

struct Rig {
  SimBus bus;
  AmidalaNode amidala;
  SmallNode body;
  FileServer server;
  Updater updater;
  MemImage image;
  MemSink sink;
  Updatee updatee;
  CanBus *pa, *pb;
  uint32_t now = kT0;
  // The board's simulated restart: what it boots into, and when.
  const AppDescriptor *bootsInto = &kNew;
  bool restartsAtAll = true;
  int handledRestarts = 0;
  uint32_t bootAtMs = 0;
  uint32_t bootDelayMs = 500;
  // A second Updatee ticked with the rest: a bootloader, for the handoff test.
  Updatee *bootloader = nullptr;

  explicit Rig(std::vector<uint8_t> img = imageWith(&kNew, 3000)) {
    image.bytes = img;
    TEST_ASSERT_TRUE(server.attach(amidala));
    TEST_ASSERT_TRUE(updater.attach(amidala, server));
    TEST_ASSERT_TRUE(updatee.attach(body, sink));
    body.setIdentity(identityFrom(kOld, 2));
    pa = bus.attach(amidala);
    pb = bus.attach(body);
    amidala.start(10, pa, kT0);
    body.start(61, pb, kT0);
    run(kT0 + 5000);  // both online, the body identified, uptime > 0
    TEST_ASSERT_EQUAL(NodeInfo::Info::kKnown, amidala.find(61)->info);
  }

  void run(uint32_t to) {
    for (uint32_t t = now + 10; t <= to; t += 10) {
      bus.step(t);
      updatee.tick(t);
      if (bootloader) bootloader->tick(t);
      updater.tick(t);
      if (sink.restarts > handledRestarts && restartsAtAll) {
        handledRestarts = sink.restarts;
        body.stop();
        bootAtMs = t + bootDelayMs;
      }
      if (bootAtMs && t >= bootAtMs) {
        bootAtMs = 0;
        body.setIdentity(identityFrom(*bootsInto, 2));
        body.start(61, pb, t);
      }
      bus.deliver(t);
    }
    now = to;
  }
  void runFor(uint32_t ms) { run(now + ms); }

  UResult start() { return updater.start(61, image, now); }
  // Simulates the board rolling back: it restarts into the old image.
  void rollBack() {
    body.stop();
    bootsInto = &kOld;
    bootAtMs = now + bootDelayMs;
  }
};

}  // namespace

static void test_a_full_update() {
  Rig r;
  TEST_ASSERT_EQUAL(UResult::kNone, r.start());
  TEST_ASSERT_EQUAL(UState::kBeginning, r.updater.state());
  TEST_ASSERT_TRUE(r.updater.busy());
  TEST_ASSERT_EQUAL_UINT32(3000, r.updater.size());
  TEST_ASSERT_EQUAL_UINT8(2, r.updater.descriptor().swMajor);
  r.runFor(100);
  TEST_ASSERT_EQUAL(UState::kTransferring, r.updater.state());
  r.runFor(5000);  // read, restart, identified again
  TEST_ASSERT_EQUAL(UState::kSettling, r.updater.state());
  TEST_ASSERT_EQUAL_UINT32(3000, r.updater.sent());
  TEST_ASSERT_EQUAL_MEMORY(r.image.bytes.data(), r.sink.data.data(), 3000);
  TEST_ASSERT_NULL(r.server.image());  // no longer served
  TEST_ASSERT_TRUE(r.updater.busy());  // still watching for a rollback
  r.runFor(Updater::kSettleMs);
  TEST_ASSERT_EQUAL(UState::kDone, r.updater.state());
  TEST_ASSERT_EQUAL(UResult::kOk, r.updater.result());
  TEST_ASSERT_FALSE(r.updater.busy());
}

static void test_progress_moves_with_the_reads() {
  Rig r(imageWith(&kNew, 20000));
  r.start();
  r.runFor(300);
  uint32_t a = r.updater.sent();
  TEST_ASSERT_TRUE(a > 0 && a < 20000);
  r.runFor(300);
  TEST_ASSERT_TRUE(r.updater.sent() > a);
}

static void test_start_refusals_change_nothing() {
  Rig r;
  MemImage none;
  none.bytes = imageWith(nullptr, 1000);
  TEST_ASSERT_EQUAL(UResult::kNoDescriptor, r.updater.start(61, none, r.now));
  MemImage two;
  two.bytes = imageWith(&kNew, 1000, 2);
  TEST_ASSERT_EQUAL(UResult::kNoDescriptor, r.updater.start(61, two, r.now));
  MemImage broken;
  broken.bytes = imageWith(&kNew, 1000);
  broken.failRead = true;
  TEST_ASSERT_EQUAL(UResult::kNoDescriptor, r.updater.start(61, broken, r.now));
  TEST_ASSERT_EQUAL(UResult::kNoTarget, r.updater.start(99, r.image, r.now));
  MemImage wireless;
  wireless.bytes = imageWith(&kWireless, 1000);
  TEST_ASSERT_EQUAL(UResult::kWrongBoard, r.updater.start(61, wireless, r.now));
  TEST_ASSERT_EQUAL(UState::kIdle, r.updater.state());
  TEST_ASSERT_NULL(r.server.image());

  TEST_ASSERT_EQUAL(UResult::kNone, r.start());
  TEST_ASSERT_EQUAL(UResult::kBusy, r.start());
}

static void test_a_target_offline_is_no_target() {
  Rig r;
  r.body.stop();
  r.runFor(Node::kOfflineMs + 500);
  TEST_ASSERT_EQUAL(UResult::kNoTarget, r.start());
}

static void noop(void *, Node &, CallStatus, const CanardRxTransfer *) {}

static void test_a_begin_that_cannot_be_queued() {
  Rig r;
  // Fill Amidala's pending-call table with calls nobody answers.
  CallSpec spec;
  spec.dest = 99;
  spec.serviceId = 1;
  spec.signature = 1;
  spec.timeoutMs = 600000;
  while (r.amidala.client().call(spec, nullptr, 0, noop, nullptr)) {
  }
  TEST_ASSERT_EQUAL(UResult::kSendFailed, r.start());
  TEST_ASSERT_NULL(r.server.image());
  TEST_ASSERT_FALSE(r.updater.busy());
}

static void test_the_board_refuses() {
  Rig r;
  r.sink.unusable = "rollback disabled in this build";
  r.start();
  r.runFor(100);
  TEST_ASSERT_EQUAL(UState::kDone, r.updater.state());
  TEST_ASSERT_EQUAL(UResult::kRefused, r.updater.result());
  TEST_ASSERT_EQUAL_STRING("rollback disabled in this build", r.updater.refusal());
  TEST_ASSERT_NULL(r.server.image());
}

static void test_no_answer_to_begin() {
  Rig r;
  r.bus.refuse(r.pb, true);  // the body can't answer
  r.start();
  r.runFor(Updater::kBeginTimeoutMs + 200);
  TEST_ASSERT_EQUAL(UResult::kNoAnswer, r.updater.result());
}

static void test_the_board_stops_reading() {
  Rig r(imageWith(&kNew, 40000));
  r.restartsAtAll = false;
  r.start();
  r.runFor(500);
  TEST_ASSERT_EQUAL(UState::kTransferring, r.updater.state());
  r.body.stop();  // dies mid-transfer, never comes back
  r.runFor(Updater::kNoReadMs + 100);
  TEST_ASSERT_EQUAL(UResult::kNoReads, r.updater.result());
  TEST_ASSERT_NULL(r.server.image());
}

static void test_the_board_gives_up_after_the_last_read() {
  // An image for other hardware is caught by the board only at the end
  // (the updater checks the board's name and hardware too, so fake a board
  // that accepts the image but then fails its own check: wrong hw on the
  // board's side).
  Rig r;
  r.body.setIdentity(identityFrom(kOld, 7));  // the body now says hw 1.7...
  r.runFor(100);
  // ...but Amidala still knows it as 1.2, so start() passes.
  TEST_ASSERT_EQUAL(UResult::kNone, r.start());
  r.runFor(4000);
  TEST_ASSERT_EQUAL(Updatee::Result::kWrongBoard, r.updatee.lastResult());
  TEST_ASSERT_EQUAL(UState::kDone, r.updater.state());
  TEST_ASSERT_EQUAL(UResult::kAborted, r.updater.result());
}

static void test_the_board_does_not_come_back() {
  Rig r;
  r.bootDelayMs = Updater::kBackMs + 5000;
  r.start();
  r.runFor(Updater::kBackMs + 3000);
  TEST_ASSERT_EQUAL(UResult::kNotBack, r.updater.result());
}

static void test_the_board_comes_back_with_the_old_version() {
  Rig r;
  r.bootsInto = &kOld;
  r.start();
  r.runFor(6000);
  TEST_ASSERT_EQUAL(UResult::kOldVersion, r.updater.result());
}

static void test_the_board_comes_back_with_another_version() {
  Rig r;
  r.bootsInto = &kOther;
  r.start();
  r.runFor(6000);
  TEST_ASSERT_EQUAL(UResult::kWrongVersion, r.updater.result());
}

static void test_a_rollback_while_settling() {
  Rig r;
  r.start();
  r.runFor(5000);
  TEST_ASSERT_EQUAL(UState::kSettling, r.updater.state());
  r.rollBack();  // the confirmer's 60 s ran out
  r.runFor(5000);
  TEST_ASSERT_EQUAL(UResult::kRolledBack, r.updater.result());
}

static void test_a_plain_restart_while_settling_keeps_the_deadline() {
  Rig r;
  r.start();
  while (r.updater.state() != UState::kSettling && r.now < kT0 + 20000) r.runFor(10);
  TEST_ASSERT_EQUAL(UState::kSettling, r.updater.state());
  uint32_t settledAt = r.now;
  r.runFor(20000);
  // It restarts into the new version again (a brown-out, say).
  r.body.stop();
  r.bootsInto = &kNew;
  r.bootAtMs = r.now + 500;
  r.runFor(5000);
  TEST_ASSERT_EQUAL(UState::kSettling, r.updater.state());
  r.run(settledAt + Updater::kSettleMs + 20);  // the first deadline, not one from the restart
  TEST_ASSERT_EQUAL(UResult::kOk, r.updater.result());
}

static void test_no_answer_to_get_node_info_after_the_restart() {
  Rig r;
  r.start();
  // The body comes back, but its GetNodeInfo answers are lost.
  r.bus.setDrop(
      [](void *, const CanardCANFrame &f, int from, int) {
        bool service = f.id & (1u << 7);
        uint8_t typeId = (uint8_t)(f.id >> 16);
        return from == 1 && service && typeId == 1;  // GetNodeInfo (ID 1) from the body
      },
      nullptr);
  r.runFor(Updater::kBackMs);
  TEST_ASSERT_EQUAL(UState::kDone, r.updater.state());
  TEST_ASSERT_EQUAL(UResult::kNotBack, r.updater.result());
}

// The STM32 flow (docs/design.md, "STM32 bridge CAN bootloader"): the
// application accepts, restarts into its bootloader before reading anything,
// and the bootloader reads the image.
static void test_a_restart_before_the_first_read_is_a_handoff() {
  Rig r;
  SmallNode boot;
  MemSink bootSink;
  Updatee bootUpdatee;
  TEST_ASSERT_TRUE(bootUpdatee.attach(boot, bootSink));
  CanBus *pc = r.bus.attach(boot);
  // The application never reads: its file.Read requests are lost.
  r.bus.setDrop(
      [](void *, const CanardCANFrame &f, int from, int) {
        bool service = f.id & (1u << 7);
        uint8_t typeId = (uint8_t)(f.id >> 16);
        return from == 1 && service && typeId == 48;
      },
      nullptr);
  r.start();
  r.runFor(50);
  TEST_ASSERT_EQUAL(UState::kTransferring, r.updater.state());
  TEST_ASSERT_FALSE(r.updater.handedOff());
  r.body.stop();
  r.runFor(300);
  // The bootloader comes up in SOFTWARE_UPDATE and reads from Amidala.
  boot.setIdentity(identityFrom(kOld, 2));
  boot.setMode(UAVCAN_PROTOCOL_NODESTATUS_MODE_SOFTWARE_UPDATE);
  boot.start(61, pc, r.now);
  r.bootloader = &bootUpdatee;
  // Up long enough that the application's first uptime after it is lower.
  r.runFor(3000);
  TEST_ASSERT_TRUE(r.updater.handedOff());
  TEST_ASSERT_TRUE(bootUpdatee.startFrom(10, (const uint8_t *)"f3", 2));
  while (bootSink.restarts == 0 && r.now < kT0 + 30000) r.runFor(10);
  TEST_ASSERT_EQUAL(1, bootSink.restarts);
  TEST_ASSERT_TRUE(r.updater.handedOff());
  TEST_ASSERT_EQUAL(UState::kRestarting, r.updater.state());  // the last read seen
  TEST_ASSERT_EQUAL_MEMORY(r.image.bytes.data(), bootSink.data.data(), 3000);
  // It starts the new application.
  boot.stop();
  r.bootsInto = &kNew;
  r.bootAtMs = r.now + 500;
  r.runFor(5000);
  TEST_ASSERT_EQUAL(UState::kSettling, r.updater.state());
  TEST_ASSERT_EQUAL_UINT32(3000, r.updater.sent());
}

static void test_fits() {
  NodeInfo n;
  n.info = NodeInfo::Info::kKnown;
  strcpy(n.name, "com.punderworks.body");
  n.hwMajor = 1;
  n.hwMinor = 2;
  TEST_ASSERT_TRUE(Updater::fits(kNew, n));
  n.hwMinor = 4;
  TEST_ASSERT_FALSE(Updater::fits(kNew, n));
  n.hwMinor = 2;
  n.info = NodeInfo::Info::kNone;
  TEST_ASSERT_FALSE(Updater::fits(kNew, n));
  n.info = NodeInfo::Info::kKnown;
  TEST_ASSERT_FALSE(Updater::fits(kWireless, n));
}

static void test_names() {
  TEST_ASSERT_EQUAL_STRING("idle", Updater::stateName(UState::kIdle));
  TEST_ASSERT_EQUAL_STRING("updated", Updater::resultName(UResult::kOk));
  TEST_ASSERT_EQUAL_STRING("none", Updater::resultName(UResult::kNone));
  for (int s = 1; s <= (int)UState::kDone; s++) {
    TEST_ASSERT_TRUE(strcmp(Updater::stateName((UState)s), "idle") != 0);
  }
  for (int x = 1; x <= (int)UResult::kRolledBack; x++) {
    TEST_ASSERT_TRUE(strcmp(Updater::resultName((UResult)x), "none") != 0);
  }
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_a_full_update);
  RUN_TEST(test_progress_moves_with_the_reads);
  RUN_TEST(test_start_refusals_change_nothing);
  RUN_TEST(test_a_target_offline_is_no_target);
  RUN_TEST(test_a_begin_that_cannot_be_queued);
  RUN_TEST(test_the_board_refuses);
  RUN_TEST(test_no_answer_to_begin);
  RUN_TEST(test_the_board_stops_reading);
  RUN_TEST(test_the_board_gives_up_after_the_last_read);
  RUN_TEST(test_the_board_does_not_come_back);
  RUN_TEST(test_the_board_comes_back_with_the_old_version);
  RUN_TEST(test_the_board_comes_back_with_another_version);
  RUN_TEST(test_a_rollback_while_settling);
  RUN_TEST(test_a_plain_restart_while_settling_keeps_the_deadline);
  RUN_TEST(test_no_answer_to_get_node_info_after_the_restart);
  RUN_TEST(test_a_restart_before_the_first_read_is_a_handoff);
  RUN_TEST(test_fits);
  RUN_TEST(test_names);
  return UNITY_END();
}
