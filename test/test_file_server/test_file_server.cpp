// Native tests for punder_can::FileServer: a server node and a client node
// on a simulated bus, the client calling GetInfo and Read as an updating
// node would.
#include <string.h>
#include <unity.h>

#include <vector>

#include <uavcan.protocol.file.GetInfo.h>
#include <uavcan.protocol.file.Read.h>

#include "punder_can/file_server.h"
#include "punder_can/static_node.h"
#include "sim_bus.h"

using namespace punder_can;
using sim::SimBus;

typedef StaticNode<4096, 8, 8, 4, 8, 16, 16> TestNode;
typedef StaticNode<1024, 4, 8, 2, 2, 4, 8> Small;

void setUp() {}
void tearDown() {}

namespace {

constexpr uint32_t kT0 = 1000;
constexpr uint32_t kOnlineAt = kT0 + Node::kListenMs;

struct MemImage : ImageSource {
  std::vector<uint8_t> bytes;
  const char *name = "f1";
  bool fail = false;
  bool shortRead = false;
  const char *path() const override { return name; }
  uint32_t size() const override { return (uint32_t)bytes.size(); }
  int32_t read(uint32_t offset, uint8_t *buf, uint16_t len) override {
    if (fail) return -1;
    if (offset >= bytes.size()) return 0;
    uint32_t n = (uint32_t)bytes.size() - offset;
    if (n > len) n = len;
    if (shortRead && n > 1) n--;
    memcpy(buf, bytes.data() + offset, n);
    return (int32_t)n;
  }
};

MemImage makeImage(size_t size) {
  MemImage m;
  for (size_t i = 0; i < size; i++) m.bytes.push_back((uint8_t)(i * 31 + 7));
  return m;
}

// The last response the client got, decoded in the callback.
struct Got {
  int calls = 0;
  CallStatus status = CallStatus::kCancelled;
  uint8_t priority = 0;
  uavcan_protocol_file_GetInfoResponse info;
  uavcan_protocol_file_ReadResponse read;
  bool decodeFailed = false;

  static void onInfo(void *ctx, Node &, CallStatus st, const CanardRxTransfer *t) {
    Got &g = *static_cast<Got *>(ctx);
    g.calls++;
    g.status = st;
    if (t) {
      g.priority = t->priority;
      g.decodeFailed = uavcan_protocol_file_GetInfoResponse_decode(t, &g.info);
    }
  }
  static void onRead(void *ctx, Node &, CallStatus st, const CanardRxTransfer *t) {
    Got &g = *static_cast<Got *>(ctx);
    g.calls++;
    g.status = st;
    if (t) {
      g.priority = t->priority;
      g.decodeFailed = uavcan_protocol_file_ReadResponse_decode(t, &g.read);
    }
  }
};

struct Rig {
  SimBus bus;
  TestNode amidala;  // server
  Small body;        // client
  FileServer server;
  CanBus *pa;
  uint32_t now = kOnlineAt + 100;

  Rig() {
    TEST_ASSERT_TRUE(server.attach(amidala));
    pa = bus.attach(amidala);
    amidala.start(10, pa, kT0);
    body.start(61, bus.attach(body), kT0);
    bus.run(kT0, now);
  }

  void pathInto(uavcan_protocol_file_Path &p, const char *path) {
    p.path.len = (uint8_t)strlen(path);
    memcpy(p.path.data, path, p.path.len);
  }

  Got getInfo(const char *path) {
    uavcan_protocol_file_GetInfoRequest req;
    pathInto(req.path, path);
    uint8_t buf[UAVCAN_PROTOCOL_FILE_GETINFO_REQUEST_MAX_SIZE];
    uint32_t len = uavcan_protocol_file_GetInfoRequest_encode(&req, buf);
    CallSpec spec;
    spec.dest = 10;
    spec.serviceId = UAVCAN_PROTOCOL_FILE_GETINFO_ID;
    spec.signature = UAVCAN_PROTOCOL_FILE_GETINFO_SIGNATURE;
    spec.priority = 24;
    Got g;
    TEST_ASSERT_TRUE(body.client().call(spec, buf, (uint16_t)len, Got::onInfo, &g) != 0);
    bus.deliver(now += 10);
    return g;
  }

  // Returns the response; `frames` gets how many frames the request took.
  Got read(const char *path, uint64_t offset, size_t *frames = nullptr) {
    uavcan_protocol_file_ReadRequest req;
    req.offset = offset;
    pathInto(req.path, path);
    uint8_t buf[UAVCAN_PROTOCOL_FILE_READ_REQUEST_MAX_SIZE];
    uint32_t len = uavcan_protocol_file_ReadRequest_encode(&req, buf);
    CallSpec spec;
    spec.dest = 10;
    spec.serviceId = UAVCAN_PROTOCOL_FILE_READ_ID;
    spec.signature = UAVCAN_PROTOCOL_FILE_READ_SIGNATURE;
    spec.priority = 24;
    Got g;
    bus.clearSent();
    TEST_ASSERT_TRUE(body.client().call(spec, buf, (uint16_t)len, Got::onRead, &g) != 0);
    if (frames) *frames = (size_t)bus.sentBy(1);
    bus.deliver(now += 10);
    return g;
  }
};

}  // namespace

static void test_get_info_reports_the_image() {
  Rig r;
  MemImage img = makeImage(1000);
  r.server.setImage(&img);
  Got g = r.getInfo("f1");
  TEST_ASSERT_EQUAL(CallStatus::kOk, g.status);
  TEST_ASSERT_FALSE(g.decodeFailed);
  TEST_ASSERT_EQUAL_INT16(UAVCAN_PROTOCOL_FILE_ERROR_OK, g.info.error.value);
  TEST_ASSERT_EQUAL_UINT64(1000, g.info.size);
  TEST_ASSERT_EQUAL_UINT8(UAVCAN_PROTOCOL_FILE_ENTRYTYPE_FLAG_FILE | UAVCAN_PROTOCOL_FILE_ENTRYTYPE_FLAG_READABLE,
                          g.info.entry_type.flags);
  TEST_ASSERT_EQUAL_UINT32(1, r.server.stats().infoRequests);
}

static void test_other_paths_and_no_image_are_not_found() {
  Rig r;
  Got g = r.getInfo("f1");  // no image yet
  TEST_ASSERT_EQUAL_INT16(UAVCAN_PROTOCOL_FILE_ERROR_NOT_FOUND, g.info.error.value);
  TEST_ASSERT_EQUAL_UINT64(0, g.info.size);
  g = r.read("f1", 0);
  TEST_ASSERT_EQUAL_INT16(UAVCAN_PROTOCOL_FILE_ERROR_NOT_FOUND, g.read.error.value);
  TEST_ASSERT_EQUAL_UINT16(0, g.read.data.len);

  MemImage img = makeImage(10);
  r.server.setImage(&img);
  // A replaced image's path, a prefix, a longer path.
  TEST_ASSERT_EQUAL_INT16(UAVCAN_PROTOCOL_FILE_ERROR_NOT_FOUND, r.getInfo("f0").info.error.value);
  TEST_ASSERT_EQUAL_INT16(UAVCAN_PROTOCOL_FILE_ERROR_NOT_FOUND, r.read("f", 0).read.error.value);
  TEST_ASSERT_EQUAL_INT16(UAVCAN_PROTOCOL_FILE_ERROR_NOT_FOUND, r.read("f12", 0).read.error.value);
  TEST_ASSERT_EQUAL_UINT32(3, r.server.stats().notFound);
  TEST_ASSERT_EQUAL_UINT32(0, r.server.stats().reads);
}

static void test_reads_the_whole_image_in_chunks() {
  Rig r;
  MemImage img = makeImage(256 * 3 + 100);
  r.server.setImage(&img);
  std::vector<uint8_t> got;
  for (;;) {
    Got g = r.read("f1", got.size());
    TEST_ASSERT_EQUAL(CallStatus::kOk, g.status);
    TEST_ASSERT_FALSE(g.decodeFailed);
    TEST_ASSERT_EQUAL_INT16(UAVCAN_PROTOCOL_FILE_ERROR_OK, g.read.error.value);
    got.insert(got.end(), g.read.data.data, g.read.data.data + g.read.data.len);
    if (g.read.data.len < FileServer::kChunk) break;
  }
  TEST_ASSERT_EQUAL_UINT32(img.bytes.size(), got.size());
  TEST_ASSERT_EQUAL_MEMORY(img.bytes.data(), got.data(), got.size());
  const FileServer::Stats &s = r.server.stats();
  TEST_ASSERT_EQUAL_UINT32(4, s.reads);
  TEST_ASSERT_EQUAL_UINT8(61, s.lastClient);
  TEST_ASSERT_EQUAL_UINT32(768, s.lastOffset);
  TEST_ASSERT_EQUAL_UINT32(868, s.lastEnd);
  TEST_ASSERT_TRUE(s.lastReadMs > kOnlineAt);
}

// An image that is a whole number of chunks ends with an empty read.
static void test_exact_multiple_ends_with_an_empty_read() {
  Rig r;
  MemImage img = makeImage(512);
  r.server.setImage(&img);
  TEST_ASSERT_EQUAL_UINT16(256, r.read("f1", 256).read.data.len);
  Got g = r.read("f1", 512);
  TEST_ASSERT_EQUAL_INT16(UAVCAN_PROTOCOL_FILE_ERROR_OK, g.read.error.value);
  TEST_ASSERT_EQUAL_UINT16(0, g.read.data.len);
  g = r.read("f1", 0x10000000000ull - 1);  // far past the end (uint40 max)
  TEST_ASSERT_EQUAL_INT16(UAVCAN_PROTOCOL_FILE_ERROR_OK, g.read.error.value);
  TEST_ASSERT_EQUAL_UINT16(0, g.read.data.len);
}

// The design relies on these: a read request with a 2-byte path is one
// frame, and the response comes back at the request's priority.
static void test_read_request_is_one_frame_and_keeps_its_priority() {
  Rig r;
  MemImage img = makeImage(300);
  r.server.setImage(&img);
  size_t frames = 0;
  Got g = r.read("f1", 0, &frames);
  TEST_ASSERT_EQUAL(1, frames);
  TEST_ASSERT_EQUAL_UINT8(24, g.priority);
  TEST_ASSERT_EQUAL_UINT16(256, g.read.data.len);
}

static void test_source_errors_are_io_errors_not_eof() {
  Rig r;
  MemImage img = makeImage(600);
  r.server.setImage(&img);
  img.fail = true;
  Got g = r.read("f1", 0);
  TEST_ASSERT_EQUAL_INT16(UAVCAN_PROTOCOL_FILE_ERROR_IO_ERROR, g.read.error.value);
  TEST_ASSERT_EQUAL_UINT16(0, g.read.data.len);
  img.fail = false;
  img.shortRead = true;  // fewer bytes than asked, before the end
  g = r.read("f1", 256);
  TEST_ASSERT_EQUAL_INT16(UAVCAN_PROTOCOL_FILE_ERROR_IO_ERROR, g.read.error.value);
  TEST_ASSERT_EQUAL_UINT16(0, g.read.data.len);
  TEST_ASSERT_EQUAL_UINT32(2, r.server.stats().readErrors);
  TEST_ASSERT_EQUAL_UINT32(0, r.server.stats().reads);
}

static void test_set_image_clears_the_stats() {
  Rig r;
  MemImage a = makeImage(10), b = makeImage(20);
  b.name = "f2";
  r.server.setImage(&a);
  r.read("f1", 0);
  TEST_ASSERT_EQUAL_UINT32(1, r.server.stats().reads);
  r.server.setImage(&b);
  TEST_ASSERT_EQUAL_PTR(&b, r.server.image());
  TEST_ASSERT_EQUAL_UINT32(0, r.server.stats().reads);
  TEST_ASSERT_EQUAL_UINT8(0, r.server.stats().lastClient);
  TEST_ASSERT_EQUAL_UINT64(20, r.getInfo("f2").info.size);
}

static void test_a_full_subscription_table_refuses_attach() {
  StaticNode<1024, 2, 1, 1, 1, 1, 1> tiny;  // room for one subscription
  FileServer s;
  TEST_ASSERT_FALSE(s.attach(tiny));
}

static void test_a_reply_that_cannot_be_queued_is_counted() {
  Rig r;
  MemImage img = makeImage(10);
  r.server.setImage(&img);
  // A request arriving while the server is listening (not online) is
  // handled but can't be answered.
  uavcan_protocol_file_ReadRequest req;
  req.offset = 0;
  r.pathInto(req.path, "f1");
  uint8_t buf[UAVCAN_PROTOCOL_FILE_READ_REQUEST_MAX_SIZE];
  uint32_t len = uavcan_protocol_file_ReadRequest_encode(&req, buf);
  CallSpec spec;
  spec.dest = 10;
  spec.serviceId = UAVCAN_PROTOCOL_FILE_READ_ID;
  spec.signature = UAVCAN_PROTOCOL_FILE_READ_SIGNATURE;
  Got g;
  r.amidala.start(10, r.pa, r.now);  // restart: listening again
  TEST_ASSERT_TRUE(r.body.client().call(spec, buf, (uint16_t)len, Got::onRead, &g) != 0);
  r.bus.deliver(r.now += 10);
  TEST_ASSERT_EQUAL_UINT32(1, r.server.stats().replyFailed);
  TEST_ASSERT_EQUAL_INT(0, g.calls);
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_get_info_reports_the_image);
  RUN_TEST(test_other_paths_and_no_image_are_not_found);
  RUN_TEST(test_reads_the_whole_image_in_chunks);
  RUN_TEST(test_exact_multiple_ends_with_an_empty_read);
  RUN_TEST(test_read_request_is_one_frame_and_keeps_its_priority);
  RUN_TEST(test_source_errors_are_io_errors_not_eof);
  RUN_TEST(test_set_image_clears_the_stats);
  RUN_TEST(test_a_full_subscription_table_refuses_attach);
  RUN_TEST(test_a_reply_that_cannot_be_queued_is_counted);
  return UNITY_END();
}
