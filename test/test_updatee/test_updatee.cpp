// Native tests for punder_can::Updatee: a server node (FileServer, as
// Amidala) and an updating SmallNode on a simulated bus, the image going
// into a memory sink.
#include <string.h>
#include <unity.h>

#include <string>
#include <vector>

#include <uavcan.protocol.NodeStatus.h>
#include <uavcan.protocol.file.BeginFirmwareUpdate.h>

#include "punder_can/file_server.h"
#include "punder_can/static_node.h"
#include "punder_can/updatee.h"
#include "sim_bus.h"

using namespace punder_can;
using sim::SimBus;

typedef StaticNode<4096, 8, 8, 4, 8, 16, 16> ServerNode;

void setUp() {}
void tearDown() {}

namespace {

constexpr uint32_t kT0 = 1000;
constexpr uint32_t kOnlineAt = kT0 + Node::kListenMs;

PUNDERCAN_APP_DESCRIPTOR(kBody, "com.punderworks.body", 1, 0, 3, 2, 1, 0, 0xabcd);
PUNDERCAN_APP_DESCRIPTOR(kWireless, "com.punderworks.wireless", 1, 0, 3, 1, 0, 0, 0);
PUNDERCAN_APP_DESCRIPTOR(kBodyOldHw, "com.punderworks.body", 1, 0, 1, 1, 0, 0, 0);  // the body is hw 1.2

// An image: filler, the descriptor `d` (if any) at a 4-aligned offset, filler.
std::vector<uint8_t> imageWith(const AppDescriptor *d, size_t size, size_t at = 0x120, int copies = 1) {
  std::vector<uint8_t> img(size);
  for (size_t i = 0; i < size; i++) img[i] = (uint8_t)(i * 29 + 5);
  for (int c = 0; d && c < copies; c++) memcpy(&img[at + c * 96], d, sizeof(*d));
  return img;
}

struct MemImage : ImageSource {
  std::vector<uint8_t> bytes;
  uint32_t reportedSize = 0;  // 0: the real size
  const char *path() const override { return "f1"; }
  uint32_t size() const override { return reportedSize ? reportedSize : (uint32_t)bytes.size(); }
  int32_t read(uint32_t offset, uint8_t *buf, uint16_t len) override {
    if (offset >= bytes.size()) return 0;
    uint32_t n = (uint32_t)bytes.size() - offset;
    if (n > len) n = len;
    memcpy(buf, bytes.data() + offset, n);
    return (int32_t)n;
  }
};

struct MemSink : FirmwareSink {
  const char *unusable = nullptr;
  uint32_t cap = 64 * 1024;
  bool failBegin = false, failWrite = false, failFinish = false;
  std::vector<uint8_t> data;
  uint32_t begun = 0, aborts = 0, restarts = 0;
  int finishedFor = -1;
  const char *unusableReason() const override { return unusable; }
  uint32_t capacity() const override { return cap; }
  bool begin(uint32_t size) override {
    begun = size;
    data.clear();
    return !failBegin;
  }
  bool write(uint32_t offset, const uint8_t *d, uint16_t len) override {
    if (failWrite || offset != data.size()) return false;
    data.insert(data.end(), d, d + len);
    return true;
  }
  bool finish(uint8_t source) override {
    if (failFinish) return false;
    finishedFor = source;
    return true;
  }
  void abort() override { aborts++; }
  void restart() override { restarts++; }
};

struct BeginReply {
  int calls = 0;
  uint8_t error = 0xEE;
  std::string message;
  static void on(void *ctx, Node &, CallStatus st, const CanardRxTransfer *t) {
    BeginReply &r = *static_cast<BeginReply *>(ctx);
    r.calls++;
    if (st != CallStatus::kOk) return;
    uavcan_protocol_file_BeginFirmwareUpdateResponse res;
    TEST_ASSERT_FALSE(uavcan_protocol_file_BeginFirmwareUpdateResponse_decode(t, &res));
    r.error = res.error;
    r.message.assign((const char *)res.optional_error_message.data, res.optional_error_message.len);
  }
};

struct Rig {
  SimBus bus;
  ServerNode amidala;
  SmallNode body;
  FileServer server;
  MemImage image;
  MemSink sink;
  Updatee up;
  CanBus *pa, *pb;
  uint32_t now = kOnlineAt + 100;

  explicit Rig(std::vector<uint8_t> img = imageWith(&kBody, 3000)) {
    image.bytes = img;
    TEST_ASSERT_TRUE(server.attach(amidala));
    server.setImage(&image);
    body.setIdentity(identityFrom(kBody, 2));
    TEST_ASSERT_TRUE(up.attach(body, sink));
    pa = bus.attach(amidala);
    pb = bus.attach(body);
    amidala.start(10, pa, kT0);
    body.start(61, pb, kT0);
    run(kT0, now);
  }

  void run(uint32_t from, uint32_t to) {
    for (uint32_t t = from; t <= to; t += 10) {
      bus.step(t);
      up.tick(t);
      bus.deliver(t);
    }
    now = to;
  }
  void runFor(uint32_t ms) { run(now + 10, now + ms); }

  BeginReply begin(const char *path = "f1", uint8_t source = 0) {
    uavcan_protocol_file_BeginFirmwareUpdateRequest req;
    req.source_node_id = source;
    req.image_file_remote_path.path.len = (uint8_t)strlen(path);
    memcpy(req.image_file_remote_path.path.data, path, strlen(path));
    uint8_t buf[UAVCAN_PROTOCOL_FILE_BEGINFIRMWAREUPDATE_REQUEST_MAX_SIZE];
    uint32_t len = uavcan_protocol_file_BeginFirmwareUpdateRequest_encode(&req, buf);
    CallSpec spec;
    spec.dest = 61;
    spec.serviceId = UAVCAN_PROTOCOL_FILE_BEGINFIRMWAREUPDATE_ID;
    spec.signature = UAVCAN_PROTOCOL_FILE_BEGINFIRMWAREUPDATE_SIGNATURE;
    BeginReply r;
    TEST_ASSERT_TRUE(amidala.client().call(spec, buf, (uint16_t)len, BeginReply::on, &r) != 0);
    bus.deliver(now += 10);
    return r;
  }

  uint8_t bodyModeOnBus() const { return amidala.find(61) ? amidala.find(61)->mode : 0xFF; }
};

}  // namespace

static void test_a_good_image_is_written_switched_and_restarted() {
  Rig r;
  BeginReply b = r.begin();
  TEST_ASSERT_EQUAL_INT(1, b.calls);
  TEST_ASSERT_EQUAL_UINT8(UAVCAN_PROTOCOL_FILE_BEGINFIRMWAREUPDATE_RESPONSE_ERROR_OK, b.error);
  TEST_ASSERT_EQUAL(Updatee::State::kGetInfo, r.up.state());
  TEST_ASSERT_EQUAL_UINT8(UAVCAN_PROTOCOL_NODESTATUS_MODE_SOFTWARE_UPDATE, r.body.mode());
  r.runFor(2000);
  TEST_ASSERT_EQUAL(Updatee::Result::kOk, r.up.lastResult());
  TEST_ASSERT_EQUAL(Updatee::State::kRestarting, r.up.state());
  TEST_ASSERT_EQUAL_UINT32(3000, r.sink.begun);
  TEST_ASSERT_EQUAL_UINT32(3000, r.sink.data.size());
  TEST_ASSERT_EQUAL_MEMORY(r.image.bytes.data(), r.sink.data.data(), 3000);
  TEST_ASSERT_EQUAL_INT(10, r.sink.finishedFor);  // the caller, since source_node_id was 0
  TEST_ASSERT_EQUAL_UINT32(1, r.sink.restarts);
  TEST_ASSERT_EQUAL_UINT32(0, r.sink.aborts);
  TEST_ASSERT_EQUAL_UINT32(3000, r.up.received());
  TEST_ASSERT_EQUAL_UINT32(3000, r.up.size());
  TEST_ASSERT_EQUAL_UINT8(10, r.up.sourceNode());
  TEST_ASSERT_EQUAL_UINT8(61, r.server.stats().lastClient);
  TEST_ASSERT_EQUAL_UINT32(3000, r.server.stats().lastEnd);
}

static void test_the_restart_waits_for_the_last_frames() {
  Rig r(imageWith(&kBody, 600));
  r.begin();
  // Step until the image is switched, then check restart() comes ~100 ms later.
  uint32_t t = r.now;
  while (r.up.state() != Updatee::State::kRestarting && t < r.now + 3000) {
    t += 10;
    r.bus.step(t);
    r.up.tick(t);
    r.bus.deliver(t);
  }
  TEST_ASSERT_EQUAL(Updatee::State::kRestarting, r.up.state());
  TEST_ASSERT_EQUAL_UINT32(0, r.sink.restarts);
  r.up.tick(t + 50);
  TEST_ASSERT_EQUAL_UINT32(0, r.sink.restarts);
  r.up.tick(t + Updatee::kRestartDelayMs + 10);
  TEST_ASSERT_EQUAL_UINT32(1, r.sink.restarts);
}

static void test_explicit_source_node_is_used() {
  Rig r;
  // Ask the body to fetch from node 10 explicitly.
  TEST_ASSERT_EQUAL_UINT8(0, r.begin("f1", 10).error);
  r.runFor(2000);
  TEST_ASSERT_EQUAL_INT(10, r.sink.finishedFor);
}

static void test_exact_multiple_of_the_chunk_ends_on_an_empty_read() {
  Rig r(imageWith(&kBody, 1024));
  r.begin();
  r.runFor(2000);
  TEST_ASSERT_EQUAL(Updatee::Result::kOk, r.up.lastResult());
  TEST_ASSERT_EQUAL_UINT32(1024, r.sink.data.size());
}

// The design's erase rule: the sink writes only between reads.
static void test_writes_happen_only_between_reads() {
  // The updatee writes in tick(), after the response that carried the data
  // and before it sends the next read: one read at a time.
  Rig r(imageWith(&kBody, 2000));
  r.begin();
  uint32_t calls = 0;
  for (uint32_t t = r.now + 10; t < r.now + 2000; t += 10) {
    r.bus.step(t);
    r.up.tick(t);
    // While the next read is queued or pending, nothing is written: the
    // sink's data only grows inside up.tick(), which precedes the send.
    size_t before = r.sink.data.size();
    r.bus.deliver(t);
    TEST_ASSERT_EQUAL(before, r.sink.data.size());
    calls++;
  }
  TEST_ASSERT_EQUAL(Updatee::Result::kOk, r.up.lastResult());
  TEST_ASSERT_TRUE(calls > 0);
}

static void test_refusals() {
  {
    Rig r;
    r.sink.unusable = "rollback disabled in this build";
    BeginReply b = r.begin();
    TEST_ASSERT_EQUAL_UINT8(UAVCAN_PROTOCOL_FILE_BEGINFIRMWAREUPDATE_RESPONSE_ERROR_INVALID_MODE, b.error);
    TEST_ASSERT_EQUAL_STRING("rollback disabled in this build", b.message.c_str());
    TEST_ASSERT_EQUAL(Updatee::State::kIdle, r.up.state());
    TEST_ASSERT_EQUAL_UINT8(UAVCAN_PROTOCOL_NODESTATUS_MODE_OPERATIONAL, r.body.mode());
  }
  {
    Rig r;
    r.up.setBusyCheck([](void *) -> const char * { return "load is on"; }, nullptr);
    BeginReply b = r.begin();
    TEST_ASSERT_EQUAL_UINT8(UAVCAN_PROTOCOL_FILE_BEGINFIRMWAREUPDATE_RESPONSE_ERROR_INVALID_MODE, b.error);
    TEST_ASSERT_EQUAL_STRING("load is on", b.message.c_str());
    TEST_ASSERT_EQUAL(Updatee::State::kIdle, r.up.state());
  }
  {
    Rig r;
    r.up.setBusyCheck([](void *) -> const char * { return nullptr; }, nullptr);
    TEST_ASSERT_EQUAL_UINT8(0, r.begin().error);
    BeginReply again = r.begin();
    TEST_ASSERT_EQUAL_UINT8(UAVCAN_PROTOCOL_FILE_BEGINFIRMWAREUPDATE_RESPONSE_ERROR_IN_PROGRESS, again.error);
  }
  {
    Rig r;
    BeginReply b = r.begin("");
    TEST_ASSERT_EQUAL_UINT8(UAVCAN_PROTOCOL_FILE_BEGINFIRMWAREUPDATE_RESPONSE_ERROR_UNKNOWN, b.error);
    TEST_ASSERT_EQUAL(Updatee::State::kIdle, r.up.state());
  }
}

// A failure: back to the old mode, health WARNING for kWarningMs, then the
// board's own health again.
static void expectFailed(Rig &r, Updatee::Result why) {
  TEST_ASSERT_EQUAL(why, r.up.lastResult());
  TEST_ASSERT_EQUAL(Updatee::State::kIdle, r.up.state());
  TEST_ASSERT_EQUAL_UINT8(UAVCAN_PROTOCOL_NODESTATUS_MODE_OPERATIONAL, r.body.mode());
  TEST_ASSERT_EQUAL_INT(-1, r.sink.finishedFor);
  TEST_ASSERT_EQUAL_UINT32(0, r.sink.restarts);
}

static void runFailing(Rig &r, Updatee::Result why, const char *path = "f1") {
  TEST_ASSERT_EQUAL_UINT8(0, r.begin(path).error);
  r.runFor(3000);
  expectFailed(r, why);
}

static void test_no_descriptor_two_descriptors_or_another_board() {
  {
    Rig r(imageWith(nullptr, 2000));
    runFailing(r, Updatee::Result::kNoDescriptor);
    TEST_ASSERT_EQUAL_UINT32(1, r.sink.aborts);
  }
  {
    Rig r(imageWith(&kBody, 2000, 0x120, 2));
    runFailing(r, Updatee::Result::kNoDescriptor);
  }
  {
    Rig r(imageWith(&kWireless, 2000));
    runFailing(r, Updatee::Result::kWrongBoard);
  }
  {
    Rig r(imageWith(&kBodyOldHw, 2000));
    runFailing(r, Updatee::Result::kWrongBoard);
  }
}

static void test_server_errors() {
  {
    Rig r;
    runFailing(r, Updatee::Result::kServerError, "f9");  // NOT_FOUND from GetInfo
  }
  {
    Rig r(imageWith(&kBody, 40000));
    r.begin();
    r.runFor(200);  // part way through
    TEST_ASSERT_EQUAL(Updatee::State::kReading, r.up.state());
    r.server.setImage(nullptr);  // the image is withdrawn: NOT_FOUND from Read
    r.runFor(3000);
    expectFailed(r, Updatee::Result::kServerError);
    TEST_ASSERT_EQUAL_UINT32(1, r.sink.aborts);
  }
}

static void test_sizes() {
  {
    Rig r;
    r.sink.cap = 2999;
    runFailing(r, Updatee::Result::kTooBig);
    TEST_ASSERT_EQUAL_UINT32(0, r.sink.begun);
  }
  {
    Rig r(std::vector<uint8_t>{});  // empty
    runFailing(r, Updatee::Result::kTooBig);
  }
  {
    // GetInfo says more than the reads deliver.
    Rig r;
    r.image.reportedSize = 3500;
    r.image.bytes.resize(3000);
    // FileServer reads up to size(): the source returns short at the end,
    // which the server reports as IO_ERROR.
    runFailing(r, Updatee::Result::kServerError);
  }
  {
    // The image grows after GetInfo: more data than announced.
    Rig r;
    r.begin();
    r.runFor(30);  // GetInfo answered with 3000
    TEST_ASSERT_EQUAL_UINT32(3000, r.up.size());
    r.image.bytes.resize(4000, 0x11);
    r.runFor(3000);
    expectFailed(r, Updatee::Result::kSizeMismatch);
  }
  {
    // The image shrinks after GetInfo: the reads end early.
    Rig r;
    r.begin();
    r.runFor(30);
    r.image.bytes.resize(2000);
    r.runFor(3000);
    expectFailed(r, Updatee::Result::kSizeMismatch);
  }
}

static void test_sink_failures() {
  {
    Rig r;
    r.sink.failBegin = true;
    runFailing(r, Updatee::Result::kSinkFailed);
  }
  {
    Rig r;
    r.sink.failWrite = true;
    runFailing(r, Updatee::Result::kSinkFailed);
    TEST_ASSERT_EQUAL_UINT32(1, r.sink.aborts);
  }
  {
    Rig r;
    r.sink.failFinish = true;
    runFailing(r, Updatee::Result::kImageInvalid);
  }
}

static void test_a_silent_server_times_out() {
  Rig r(imageWith(&kBody, 40000));
  r.begin();
  r.runFor(200);
  TEST_ASSERT_EQUAL(Updatee::State::kReading, r.up.state());
  r.amidala.stop();  // Amidala restarts mid-update
  r.runFor(Updatee::kReadTries * Updatee::kReadTimeoutMs + 500);
  expectFailed(r, Updatee::Result::kNoResponse);
  TEST_ASSERT_EQUAL_UINT32(1, r.sink.aborts);
}

static void test_a_request_that_cannot_be_queued_gives_up() {
  Rig r;
  r.begin();
  // The body's own bus refuses everything and its pool fills: no request
  // can be queued.
  r.bus.refuse(r.pb, true);
  r.body.stop();
  r.body.start(61, r.pb, r.now);  // listening: calls refused for kListenMs
  r.runFor(Updatee::kSendRetryMs + 500);
  // The stop cancelled the GetInfo call, or the retry window ran out.
  TEST_ASSERT_TRUE(r.up.lastResult() == Updatee::Result::kNoResponse ||
                   r.up.lastResult() == Updatee::Result::kSendFailed);
  TEST_ASSERT_EQUAL(Updatee::State::kIdle, r.up.state());
}

static void test_send_retry_window() {
  Rig r;
  r.begin();
  // Stop the body before tick() sends GetInfo: it can't call while off.
  r.body.stop();
  for (uint32_t t = r.now + 10; t <= r.now + Updatee::kSendRetryMs + 20; t += 10) r.up.tick(t);
  TEST_ASSERT_EQUAL(Updatee::Result::kSendFailed, r.up.lastResult());
}

static void test_warning_health_after_a_failure_then_restored() {
  Rig r(imageWith(nullptr, 600));
  r.body.setHealth(UAVCAN_PROTOCOL_NODESTATUS_HEALTH_OK);
  runFailing(r, Updatee::Result::kNoDescriptor);
  TEST_ASSERT_EQUAL_UINT8(UAVCAN_PROTOCOL_NODESTATUS_HEALTH_WARNING, r.body.health());
  r.runFor(Updatee::kWarningMs);
  TEST_ASSERT_EQUAL_UINT8(UAVCAN_PROTOCOL_NODESTATUS_HEALTH_OK, r.body.health());
}

static void test_a_new_attempt_ends_the_warning_and_can_succeed() {
  Rig r(imageWith(nullptr, 600));
  runFailing(r, Updatee::Result::kNoDescriptor);
  TEST_ASSERT_EQUAL_UINT8(UAVCAN_PROTOCOL_NODESTATUS_HEALTH_WARNING, r.body.health());
  r.image.bytes = imageWith(&kBody, 600);
  TEST_ASSERT_EQUAL_UINT8(0, r.begin().error);
  TEST_ASSERT_EQUAL_UINT8(UAVCAN_PROTOCOL_NODESTATUS_HEALTH_OK, r.body.health());
  r.runFor(2000);
  TEST_ASSERT_EQUAL(Updatee::Result::kOk, r.up.lastResult());
}

static void test_amidala_sees_the_mode() {
  Rig r;
  r.begin();
  r.runFor(1200);  // a NodeStatus goes out during the update
  // The update may finish within this time; the mode stays SOFTWARE_UPDATE
  // until the restart.
  TEST_ASSERT_EQUAL_UINT8(UAVCAN_PROTOCOL_NODESTATUS_MODE_SOFTWARE_UPDATE, r.bodyModeOnBus());
}

static void test_result_names() {
  TEST_ASSERT_EQUAL_STRING("none", Updatee::resultName(Updatee::Result::kNone));
  TEST_ASSERT_EQUAL_STRING("ok", Updatee::resultName(Updatee::Result::kOk));
  const Updatee::Result all[] = {
      Updatee::Result::kServerError,  Updatee::Result::kNoResponse,   Updatee::Result::kSendFailed,
      Updatee::Result::kTooBig,       Updatee::Result::kSizeMismatch, Updatee::Result::kNoDescriptor,
      Updatee::Result::kWrongBoard,   Updatee::Result::kSinkFailed,   Updatee::Result::kImageInvalid, Updatee::Result::kHandedOff,
  };
  for (Updatee::Result x : all) {
    TEST_ASSERT_TRUE(strlen(Updatee::resultName(x)) > 0);
    TEST_ASSERT_TRUE(strcmp(Updatee::resultName(x), "none") != 0);
  }
}

static void test_tick_before_attach_is_harmless() {
  Updatee u;
  u.tick(5);
  TEST_ASSERT_EQUAL(Updatee::State::kIdle, u.state());
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_a_good_image_is_written_switched_and_restarted);
  RUN_TEST(test_the_restart_waits_for_the_last_frames);
  RUN_TEST(test_explicit_source_node_is_used);
  RUN_TEST(test_exact_multiple_of_the_chunk_ends_on_an_empty_read);
  RUN_TEST(test_writes_happen_only_between_reads);
  RUN_TEST(test_refusals);
  RUN_TEST(test_no_descriptor_two_descriptors_or_another_board);
  RUN_TEST(test_server_errors);
  RUN_TEST(test_sizes);
  RUN_TEST(test_sink_failures);
  RUN_TEST(test_a_silent_server_times_out);
  RUN_TEST(test_a_request_that_cannot_be_queued_gives_up);
  RUN_TEST(test_send_retry_window);
  RUN_TEST(test_warning_health_after_a_failure_then_restored);
  RUN_TEST(test_a_new_attempt_ends_the_warning_and_can_succeed);
  RUN_TEST(test_amidala_sees_the_mode);
  RUN_TEST(test_result_names);
  RUN_TEST(test_tick_before_attach_is_harmless);
  return UNITY_END();
}
