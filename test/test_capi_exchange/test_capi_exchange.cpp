// Native tests for punder_can::CapiExchangeServer and CapiExchangeClient:
// a client reading a board's CAPI reply one line per call, on a simulated
// bus.
#include <string.h>
#include <unity.h>

#include <string>
#include <vector>

#include <punderworks.capi.Exchange.h>

#include "punder_can/capi_exchange.h"
#include "punder_can/static_node.h"
#include "sim_bus.h"

using namespace punder_can;
using sim::SimBus;

typedef StaticNode<8192, 8, 8, 4, 16, 16, 16> TestNode;

void setUp() {}
void tearDown() {}

namespace {

constexpr uint32_t kT0 = 1000;
constexpr uint32_t kOnlineAt = kT0 + Node::kListenMs;
constexpr uint8_t kAmidala = 10;
constexpr uint8_t kBoard = 61;

// A board's CAPI handler: a reply of `lines`, rebuilt on every call, with no
// state between calls. A write runs only at index 0.
struct Board {
  std::vector<std::string> lines;
  std::vector<std::pair<std::string, uint8_t>> got;
  uint8_t caller = 0;
  int writes = 0;
  int replyLenOverride = -1;  // claim a longer reply than the buffer holds
  bool forceMore = false;     // claim more even when the line is empty

  static void handle(void *ctx, uint8_t callerId, const char *line, uint8_t index, char *out, uint8_t cap,
                     uint8_t *outLen, bool *more) {
    Board &b = *static_cast<Board *>(ctx);
    b.got.push_back({line, index});
    b.caller = callerId;
    bool write = strncmp(line, "CAPI,1,SET", 10) == 0;
    if (write && index != 0) return;  // empty line: not run
    if (write) b.writes++;
    if (index >= b.lines.size()) {
      *more = b.forceMore;
      return;
    }
    const std::string &l = b.lines[index];
    size_t n = l.size() < cap ? l.size() : cap;
    memcpy(out, l.data(), n);
    *outLen = b.replyLenOverride >= 0 ? (uint8_t)b.replyLenOverride : (uint8_t)n;
    *more = b.forceMore || index + 1u < b.lines.size();
  }
};

// What the client's callback saw.
struct Answers {
  struct One {
    CallStatus status;
    std::string line;
    bool more;
  };
  std::vector<One> got;
  // When set, each answer with more asks for the next line, from inside the
  // callback, as a CAPI client walks a reply.
  CapiExchangeClient *walker = nullptr;
  Node *node = nullptr;
  std::string request;
  uint8_t next = 0;

  static void on(void *ctx, CallStatus st, const char *line, bool more) {
    Answers &a = *static_cast<Answers *>(ctx);
    a.got.push_back({st, line, more});
    if (a.walker && st == CallStatus::kOk && more) {
      a.next++;
      TEST_ASSERT_TRUE(a.walker->send(*a.node, kBoard, a.request.c_str(), a.next, 100, on, ctx) != 0);
    }
  }
};

template <typename BoardNode>
struct RigT {
  SimBus bus;
  TestNode amidala;
  BoardNode board;
  CapiExchangeServer server;
  CapiExchangeClient client;
  Board handler;
  Answers answers;
  uint32_t now = kOnlineAt + 100;

  explicit RigT(bool attach = true) {
    if (attach) TEST_ASSERT_TRUE(server.attach(board, Board::handle, &handler));
    amidala.start(kAmidala, bus.attach(amidala), kT0);
    board.start(kBoard, bus.attach(board), kT0);
    bus.run(kT0, now);
    answers.node = &amidala;
  }

  CallHandle send(const char *l, uint8_t index = 0, uint32_t timeoutMs = 100) {
    return client.send(amidala, kBoard, l, index, timeoutMs, Answers::on, &answers);
  }
  void settle(uint32_t ms = 50) {
    bus.run(now, now + ms);
    now += ms;
  }
};
typedef RigT<TestNode> Rig;

bool isExchange(const CanardCANFrame &f, bool request) {
  uint32_t id = f.id & CANARD_CAN_EXT_ID_MASK;
  return sim::frameIsService(f) && ((id >> 16) & 0xFF) == PUNDERWORKS_CAPI_EXCHANGE_REQUEST_ID &&
         (((id & 0x8000) != 0) == request);
}

int framesSent(SimBus &bus, bool request) {
  int n = 0;
  for (const auto &s : bus.sent()) n += isExchange(s.frame, request) ? 1 : 0;
  return n;
}

}  // namespace

static void test_request_reaches_the_board_and_line_0_comes_back() {
  Rig r;
  r.handler.lines = {"CAPI,61,ME,R2 body*3A"};
  TEST_ASSERT_TRUE(r.send("CAPI,*,WHO?,1234*5F") != 0);
  TEST_ASSERT_EQUAL_UINT8(1, r.client.inFlight());
  r.settle();
  TEST_ASSERT_EQUAL(1, (int)r.handler.got.size());
  TEST_ASSERT_EQUAL_STRING("CAPI,*,WHO?,1234*5F", r.handler.got[0].first.c_str());
  TEST_ASSERT_EQUAL_UINT8(0, r.handler.got[0].second);
  TEST_ASSERT_EQUAL_UINT8(kAmidala, r.handler.caller);
  TEST_ASSERT_EQUAL(1, (int)r.answers.got.size());
  TEST_ASSERT_EQUAL(CallStatus::kOk, r.answers.got[0].status);
  TEST_ASSERT_EQUAL_STRING("CAPI,61,ME,R2 body*3A", r.answers.got[0].line.c_str());
  TEST_ASSERT_FALSE(r.answers.got[0].more);
  TEST_ASSERT_EQUAL_UINT8(0, r.client.inFlight());
  TEST_ASSERT_EQUAL_UINT32(1, r.client.stats().sent);
  TEST_ASSERT_EQUAL_UINT32(1, r.client.stats().answered);
  TEST_ASSERT_EQUAL_UINT32(1, r.server.stats().requests);
}

static void test_client_walks_a_multi_line_reply_by_index() {
  Rig r;
  r.handler.lines = {"L0", "L1", "L2"};
  r.answers.walker = &r.client;
  r.answers.request = "CAPI,61,LIST*00";
  r.send(r.answers.request.c_str(), 0);
  r.settle(200);
  TEST_ASSERT_EQUAL(3, (int)r.answers.got.size());
  TEST_ASSERT_EQUAL_STRING("L0", r.answers.got[0].line.c_str());
  TEST_ASSERT_TRUE(r.answers.got[0].more);
  TEST_ASSERT_EQUAL_STRING("L1", r.answers.got[1].line.c_str());
  TEST_ASSERT_TRUE(r.answers.got[1].more);
  TEST_ASSERT_EQUAL_STRING("L2", r.answers.got[2].line.c_str());
  TEST_ASSERT_FALSE(r.answers.got[2].more);
  for (uint8_t i = 0; i < 3; i++) TEST_ASSERT_EQUAL_UINT8(i, r.handler.got[i].second);
}

static void test_index_past_the_end_is_an_empty_line() {
  Rig r;
  r.handler.lines = {"L0"};
  r.send("CAPI,61,LIST*00", 5);
  r.settle();
  TEST_ASSERT_EQUAL(CallStatus::kOk, r.answers.got[0].status);
  TEST_ASSERT_EQUAL_STRING("", r.answers.got[0].line.c_str());
  TEST_ASSERT_FALSE(r.answers.got[0].more);
}

// The handler decides; the server passes the index through, so a write sent
// at index 1 reaches the handler, which returns nothing and doesn't run it.
static void test_write_at_a_later_index_is_not_run() {
  Rig r;
  r.handler.lines = {"CAPI,61,OK*00"};
  r.send("CAPI,1,SET,X,1*00", 1);
  r.settle();
  TEST_ASSERT_EQUAL(0, r.handler.writes);
  TEST_ASSERT_EQUAL_STRING("", r.answers.got[0].line.c_str());
  r.send("CAPI,1,SET,X,1*00", 0);
  r.settle();
  TEST_ASSERT_EQUAL(1, r.handler.writes);
  TEST_ASSERT_EQUAL_STRING("CAPI,61,OK*00", r.answers.got[1].line.c_str());
}

static void test_empty_line_never_claims_more() {
  Rig r;
  r.handler.forceMore = true;  // a handler bug: more with nothing to send
  r.send("CAPI,61,LIST*00", 3);
  r.settle();
  TEST_ASSERT_EQUAL_STRING("", r.answers.got[0].line.c_str());
  TEST_ASSERT_FALSE(r.answers.got[0].more);
}

static void test_sent_at_priority_16_and_never_resent() {
  Rig r(false);  // nobody answers: a node without the service
  r.bus.clearSent();
  TEST_ASSERT_TRUE(r.send("CAPI,*,WHO?", 0, 100) != 0);
  r.settle(500);
  for (const auto &s : r.bus.sent()) {
    if (isExchange(s.frame, true))
      TEST_ASSERT_EQUAL_UINT32(capi::kPriority, (s.frame.id & CANARD_CAN_EXT_ID_MASK) >> 24);
  }
  // index + 11 bytes + CRC: 2 frames, sent once.
  TEST_ASSERT_EQUAL(2, framesSent(r.bus, true));
  TEST_ASSERT_EQUAL(1, (int)r.answers.got.size());
  TEST_ASSERT_EQUAL(CallStatus::kTimeout, r.answers.got[0].status);
  TEST_ASSERT_EQUAL_STRING("", r.answers.got[0].line.c_str());
  TEST_ASSERT_FALSE(r.answers.got[0].more);
  TEST_ASSERT_EQUAL_UINT32(1, r.client.stats().timeouts);
  TEST_ASSERT_EQUAL_UINT8(0, r.client.inFlight());
}

// The longest request is 64 bytes (index + 63, tail array: no length byte),
// 10 frames; the longest reply 180 bytes (more + 179), 26 frames.
static void test_longest_lines_and_their_frame_counts() {
  Rig r;
  r.handler.lines = {std::string(capi::kMaxReply, 'r')};
  std::string longest(capi::kMaxRequest, 'a');
  r.bus.clearSent();
  TEST_ASSERT_TRUE(r.send(longest.c_str()) != 0);
  r.settle();
  TEST_ASSERT_EQUAL_STRING(longest.c_str(), r.handler.got[0].first.c_str());
  TEST_ASSERT_EQUAL(capi::kMaxReply, (int)r.answers.got[0].line.size());
  TEST_ASSERT_EQUAL(10, framesSent(r.bus, true));
  TEST_ASSERT_EQUAL(26, framesSent(r.bus, false));

  std::string tooLong(capi::kMaxRequest + 1, 'a');
  TEST_ASSERT_EQUAL_UINT16(0, r.send(tooLong.c_str()));
  TEST_ASSERT_EQUAL_UINT16(0, r.client.send(r.amidala, kBoard, nullptr, 0, 100, Answers::on, &r.answers));
  TEST_ASSERT_EQUAL_UINT32(2, r.client.stats().notSent);
  TEST_ASSERT_EQUAL(1, (int)r.answers.got.size());  // no callback for unsent ones
}

static void test_encoded_sizes_use_the_tail_array() {
  punderworks_capi_ExchangeRequest req;
  req.index = 0;
  req.line.len = capi::kMaxRequest;
  memset(req.line.data, 'a', capi::kMaxRequest);
  uint8_t qbuf[PUNDERWORKS_CAPI_EXCHANGE_REQUEST_MAX_SIZE];
  TEST_ASSERT_EQUAL_UINT32(64, punderworks_capi_ExchangeRequest_encode(&req, qbuf));
  punderworks_capi_ExchangeResponse res;
  res.more = true;
  res.line.len = capi::kMaxReply;
  memset(res.line.data, 'r', capi::kMaxReply);
  uint8_t sbuf[PUNDERWORKS_CAPI_EXCHANGE_RESPONSE_MAX_SIZE];
  TEST_ASSERT_EQUAL_UINT32(180, punderworks_capi_ExchangeResponse_encode(&res, sbuf));
  TEST_ASSERT_EQUAL_HEX8(0x80, sbuf[0]);  // more, then 7 bits of padding
  TEST_ASSERT_EQUAL_HEX8('r', sbuf[1]);   // the line starts byte-aligned
  TEST_ASSERT_EQUAL_UINT16(243, PUNDERWORKS_CAPI_EXCHANGE_REQUEST_ID);
  TEST_ASSERT_EQUAL_HEX64(0x09E325B64DB7F950ULL, PUNDERWORKS_CAPI_EXCHANGE_REQUEST_SIGNATURE);
}

// A SmallNode board (32 pool blocks) can send a full 179-byte line when its
// pool is otherwise quiet: 26 blocks for the frames.
static void test_small_node_answers_a_full_line() {
  RigT<SmallNode> r;
  r.handler.lines = {std::string(capi::kMaxReply, 's')};
  r.send("CAPI,61,DESC*00");
  r.settle();
  TEST_ASSERT_EQUAL_UINT32(0, r.server.stats().replyFailed);
  TEST_ASSERT_EQUAL(capi::kMaxReply, (int)r.answers.got[0].line.size());
}

static void test_reply_is_clamped_to_its_buffer() {
  Rig r;
  r.handler.lines = {std::string(200, 'r')};
  r.handler.replyLenOverride = 250;
  r.send("CAPI,61,DESC*00");
  r.settle();
  TEST_ASSERT_EQUAL(capi::kMaxReply, (int)r.answers.got[0].line.size());
}

static void test_slots_limit_calls_in_flight() {
  Rig r(false);
  for (uint8_t i = 0; i < CapiExchangeClient::kSlots; i++) TEST_ASSERT_TRUE(r.send("CAPI,*,WHO?", 0, 100) != 0);
  TEST_ASSERT_EQUAL_UINT16(0, r.send("CAPI,*,WHO?", 0, 100));
  TEST_ASSERT_EQUAL_UINT32(1, r.client.stats().notSent);
  r.settle(300);
  TEST_ASSERT_EQUAL(CapiExchangeClient::kSlots, (int)r.answers.got.size());
  TEST_ASSERT_EQUAL_UINT8(0, r.client.inFlight());
  TEST_ASSERT_TRUE(r.send("CAPI,*,WHO?", 0, 100) != 0);
}

static void test_not_sent_when_offline() {
  Rig r;
  SmallNode idle;  // never started
  TEST_ASSERT_EQUAL_UINT16(0, r.client.send(idle, kBoard, "CAPI,*,WHO?", 0, 100, Answers::on, &r.answers));
  TEST_ASSERT_EQUAL_UINT32(1, r.client.stats().notSent);
  TEST_ASSERT_EQUAL_UINT8(0, r.client.inFlight());
}

static void test_null_callback_is_allowed() {
  Rig r;
  TEST_ASSERT_TRUE(r.client.send(r.amidala, kBoard, "CAPI,*,WHO?", 0, 100, nullptr, nullptr) != 0);
  r.settle();
  TEST_ASSERT_EQUAL_UINT32(1, r.client.stats().answered);
}

static void test_attach_needs_a_handler() {
  SmallNode n;
  CapiExchangeServer s;
  TEST_ASSERT_FALSE(s.attach(n, nullptr, nullptr));
}

// A request whose line claims more than 63 bytes doesn't decode: no answer.
static void test_malformed_request_gets_no_answer() {
  Rig r;
  uint8_t junk[1 + capi::kMaxRequest + 1];
  memset(junk, 'x', sizeof(junk));
  CallSpec spec;
  spec.dest = kBoard;
  spec.serviceId = PUNDERWORKS_CAPI_EXCHANGE_REQUEST_ID;
  spec.signature = PUNDERWORKS_CAPI_EXCHANGE_REQUEST_SIGNATURE;
  spec.timeoutMs = 100;
  int calls = 0;
  struct C {
    static void on(void *ctx, Node &, CallStatus st, const CanardRxTransfer *) {
      (*static_cast<int *>(ctx))++;
      TEST_ASSERT_EQUAL(CallStatus::kTimeout, st);
    }
  };
  TEST_ASSERT_TRUE(r.amidala.client().call(spec, junk, sizeof(junk), C::on, &calls) != 0);
  r.settle(300);
  TEST_ASSERT_EQUAL(1, calls);
  TEST_ASSERT_EQUAL_UINT32(1, r.server.stats().malformed);
  TEST_ASSERT_EQUAL(0, (int)r.handler.got.size());
}

// A board whose answer doesn't decode reads as no reply.
static void test_malformed_answer_reads_as_no_reply() {
  Rig r(false);
  struct Bad {
    static void on(void *, Node &node, const CanardRxTransfer &t) {
      uint8_t junk[1 + capi::kMaxReply + 1];
      memset(junk, 'y', sizeof(junk));
      node.respond(t, PUNDERWORKS_CAPI_EXCHANGE_RESPONSE_SIGNATURE, junk, sizeof(junk));
    }
  };
  Subscription s;
  s.type = CanardTransferTypeRequest;
  s.dataTypeId = PUNDERWORKS_CAPI_EXCHANGE_REQUEST_ID;
  s.signature = PUNDERWORKS_CAPI_EXCHANGE_REQUEST_SIGNATURE;
  s.handler = Bad::on;
  TEST_ASSERT_TRUE(r.board.subscribe(s));
  r.send("CAPI,*,WHO?");
  r.settle();
  TEST_ASSERT_EQUAL(1, (int)r.answers.got.size());
  TEST_ASSERT_EQUAL(CallStatus::kOk, r.answers.got[0].status);
  TEST_ASSERT_EQUAL_STRING("", r.answers.got[0].line.c_str());
  TEST_ASSERT_FALSE(r.answers.got[0].more);
  TEST_ASSERT_EQUAL_UINT32(1, r.client.stats().malformed);
}

int main(int, char **) {
  UNITY_BEGIN();
  RUN_TEST(test_request_reaches_the_board_and_line_0_comes_back);
  RUN_TEST(test_client_walks_a_multi_line_reply_by_index);
  RUN_TEST(test_index_past_the_end_is_an_empty_line);
  RUN_TEST(test_write_at_a_later_index_is_not_run);
  RUN_TEST(test_empty_line_never_claims_more);
  RUN_TEST(test_sent_at_priority_16_and_never_resent);
  RUN_TEST(test_longest_lines_and_their_frame_counts);
  RUN_TEST(test_encoded_sizes_use_the_tail_array);
  RUN_TEST(test_small_node_answers_a_full_line);
  RUN_TEST(test_reply_is_clamped_to_its_buffer);
  RUN_TEST(test_slots_limit_calls_in_flight);
  RUN_TEST(test_not_sent_when_offline);
  RUN_TEST(test_null_callback_is_allowed);
  RUN_TEST(test_attach_needs_a_handler);
  RUN_TEST(test_malformed_request_gets_no_answer);
  RUN_TEST(test_malformed_answer_reads_as_no_reply);
  return UNITY_END();
}
