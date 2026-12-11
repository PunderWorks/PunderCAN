// Native tests for punder_can::TextCommandServer and TextCommandSender:
// Amidala sending the board's own command strings to a board on a
// simulated bus.
#include <string.h>
#include <unity.h>

#include <string>
#include <vector>

#include <punderworks.command.Text.h>

#include "punder_can/static_node.h"
#include "punder_can/text_command.h"
#include "sim_bus.h"

using namespace punder_can;
using sim::SimBus;

typedef StaticNode<8192, 8, 8, 4, 16, 16, 16> TestNode;
typedef StaticNode<4096, 4, 8, 2, 2, 4, 8> Small;

void setUp() {}
void tearDown() {}

namespace {

constexpr uint32_t kT0 = 1000;
constexpr uint32_t kOnlineAt = kT0 + Node::kListenMs;
constexpr uint8_t kAmidala = 10;
constexpr uint8_t kBody = 61;

// The board's dispatcher: records what it got and answers as told.
struct Board {
  std::vector<std::string> got;
  uint8_t caller = 0;
  uint8_t result = text::kOk;
  std::string reply;
  int replyLenOverride = -1;  // claim a longer reply than the buffer holds

  static uint8_t handle(void *ctx, uint8_t callerId, const char *t, char *out, uint8_t cap, uint8_t *outLen) {
    Board &b = *static_cast<Board *>(ctx);
    b.got.push_back(t);
    b.caller = callerId;
    size_t n = b.reply.size() < cap ? b.reply.size() : cap;
    memcpy(out, b.reply.data(), n);
    *outLen = b.replyLenOverride >= 0 ? (uint8_t)b.replyLenOverride : (uint8_t)n;
    return b.result;
  }
};

// What Amidala's callback saw.
struct Answers {
  struct One {
    CallStatus status;
    uint8_t result;
    std::string reply;
  };
  std::vector<One> got;
  // Set to send another command from inside the callback.
  TextCommandSender *again = nullptr;
  Node *node = nullptr;

  static void on(void *ctx, CallStatus st, uint8_t result, const char *reply) {
    Answers &a = *static_cast<Answers *>(ctx);
    a.got.push_back({st, result, reply});
    if (a.again) {
      TextCommandSender *s = a.again;
      a.again = nullptr;
      TEST_ASSERT_TRUE(s->send(*a.node, kBody, "BD:AGAIN", 100, on, ctx) != 0);
    }
  }
};

struct Rig {
  SimBus bus;
  TestNode amidala;
  Small body;
  TextCommandServer server;
  TextCommandSender sender;
  Board board;
  Answers answers;
  uint32_t now = kOnlineAt + 100;

  explicit Rig(bool attach = true) {
    if (attach) TEST_ASSERT_TRUE(server.attach(body, Board::handle, &board));
    amidala.start(kAmidala, bus.attach(amidala), kT0);
    body.start(kBody, bus.attach(body), kT0);
    bus.run(kT0, now);
    answers.node = &amidala;
  }

  CallHandle send(const char *t, uint32_t timeoutMs = 100) {
    return sender.send(amidala, kBody, t, timeoutMs, Answers::on, &answers);
  }
  void settle(uint32_t ms = 50) {
    bus.run(now, now + ms);
    now += ms;
  }
};

bool isTextRequest(const CanardCANFrame &f) {
  uint32_t id = f.id & CANARD_CAN_EXT_ID_MASK;
  return sim::frameIsService(f) && ((id >> 16) & 0xFF) == PUNDERWORKS_COMMAND_TEXT_REQUEST_ID && (id & 0x8000);
}

}  // namespace

static void test_command_reaches_the_board_and_the_reply_comes_back() {
  Rig r;
  r.board.reply = "TOPARM 50";
  TEST_ASSERT_TRUE(r.send("BD:TOPARMPCT50") != 0);
  TEST_ASSERT_EQUAL_UINT8(1, r.sender.inFlight());
  r.settle();
  TEST_ASSERT_EQUAL(1, (int)r.board.got.size());
  TEST_ASSERT_EQUAL_STRING("BD:TOPARMPCT50", r.board.got[0].c_str());
  TEST_ASSERT_EQUAL_UINT8(kAmidala, r.board.caller);
  TEST_ASSERT_EQUAL(1, (int)r.answers.got.size());
  TEST_ASSERT_EQUAL(CallStatus::kOk, r.answers.got[0].status);
  TEST_ASSERT_EQUAL_UINT8(text::kOk, r.answers.got[0].result);
  TEST_ASSERT_EQUAL_STRING("TOPARM 50", r.answers.got[0].reply.c_str());
  TEST_ASSERT_EQUAL_UINT8(0, r.sender.inFlight());
  TEST_ASSERT_EQUAL_UINT32(1, r.sender.stats().sent);
  TEST_ASSERT_EQUAL_UINT32(1, r.sender.stats().answered);
  TEST_ASSERT_EQUAL_UINT32(1, r.server.stats().commands);
}

static void test_results_pass_through_with_an_empty_reply() {
  Rig r;
  r.board.result = text::kUnknown;
  r.send(":XYZ");
  r.settle();
  TEST_ASSERT_EQUAL_UINT8(text::kUnknown, r.answers.got[0].result);
  TEST_ASSERT_EQUAL_STRING("", r.answers.got[0].reply.c_str());
  r.board.result = text::kRefused;
  r.send("BD:DRIVE");
  r.settle();
  TEST_ASSERT_EQUAL_UINT8(text::kRefused, r.answers.got[1].result);
}

static void test_sent_at_priority_16_and_never_resent() {
  Rig r(false);  // nobody answers
  r.bus.clearSent();
  TEST_ASSERT_TRUE(r.send("BD:STOP", 100) != 0);
  r.settle(500);
  int frames = 0;
  for (const auto &s : r.bus.sent()) {
    if (!isTextRequest(s.frame)) continue;
    frames++;
    TEST_ASSERT_EQUAL_UINT32(text::kPriority, (s.frame.id & CANARD_CAN_EXT_ID_MASK) >> 24);
  }
  TEST_ASSERT_EQUAL(1, frames);  // "BD:STOP" is 7 bytes: one frame, sent once
  TEST_ASSERT_EQUAL(1, (int)r.answers.got.size());
  TEST_ASSERT_EQUAL(CallStatus::kTimeout, r.answers.got[0].status);
  TEST_ASSERT_EQUAL_UINT8(0, r.answers.got[0].result);
  TEST_ASSERT_EQUAL_STRING("", r.answers.got[0].reply.c_str());
  TEST_ASSERT_EQUAL_UINT32(1, r.sender.stats().timeouts);
  TEST_ASSERT_EQUAL_UINT8(0, r.sender.inFlight());
}

static void test_longest_text_goes_and_longer_does_not() {
  Rig r;
  std::string longest(text::kMaxText, 'a');
  TEST_ASSERT_TRUE(r.send(longest.c_str()) != 0);
  r.settle();
  TEST_ASSERT_EQUAL_STRING(longest.c_str(), r.board.got[0].c_str());
  std::string tooLong(text::kMaxText + 1, 'a');
  TEST_ASSERT_EQUAL_UINT16(0, r.send(tooLong.c_str()));
  TEST_ASSERT_EQUAL_UINT16(0, r.sender.send(r.amidala, kBody, nullptr, 100, Answers::on, &r.answers));
  TEST_ASSERT_EQUAL_UINT32(2, r.sender.stats().notSent);
  TEST_ASSERT_EQUAL(1, (int)r.answers.got.size());  // no callback for unsent ones
}

static void test_reply_is_clamped_to_its_buffer() {
  Rig r;
  r.board.reply = std::string(150, 'r');
  r.board.replyLenOverride = 200;
  r.send("BD:DUMP");
  r.settle();
  TEST_ASSERT_EQUAL(text::kMaxReply, (int)r.answers.got[0].reply.size());
}

static void test_slots_limit_commands_in_flight() {
  Rig r(false);
  for (uint8_t i = 0; i < TextCommandSender::kSlots; i++) TEST_ASSERT_TRUE(r.send("BD:X", 100) != 0);
  TEST_ASSERT_EQUAL_UINT16(0, r.send("BD:X", 100));
  TEST_ASSERT_EQUAL_UINT32(1, r.sender.stats().notSent);
  r.settle(300);
  TEST_ASSERT_EQUAL(TextCommandSender::kSlots, (int)r.answers.got.size());
  TEST_ASSERT_EQUAL_UINT8(0, r.sender.inFlight());
  TEST_ASSERT_TRUE(r.send("BD:X", 100) != 0);
}

static void test_callback_may_send_again() {
  Rig r;
  r.answers.again = &r.sender;
  r.send("BD:ONE");
  r.settle();
  r.settle();
  TEST_ASSERT_EQUAL(2, (int)r.answers.got.size());
  TEST_ASSERT_EQUAL_STRING("BD:AGAIN", r.board.got[1].c_str());
}

static void test_not_sent_when_offline() {
  Rig r;
  Small idle;  // never started
  TEST_ASSERT_EQUAL_UINT16(0, r.sender.send(idle, kBody, "BD:X", 100, Answers::on, &r.answers));
  TEST_ASSERT_EQUAL_UINT32(1, r.sender.stats().notSent);
  TEST_ASSERT_EQUAL_UINT8(0, r.sender.inFlight());
}

static void test_null_callback_is_allowed() {
  Rig r;
  TEST_ASSERT_TRUE(r.sender.send(r.amidala, kBody, "BD:X", 100, nullptr, nullptr) != 0);
  r.settle();
  TEST_ASSERT_EQUAL_UINT32(1, r.sender.stats().answered);
}

static void test_attach_needs_a_handler() {
  Small n;
  TextCommandServer s;
  TEST_ASSERT_FALSE(s.attach(n, nullptr, nullptr));
}

// A request whose text claims more than 120 bytes doesn't decode: no answer.
static void test_malformed_request_gets_no_answer() {
  Rig r;
  uint8_t junk[text::kMaxText + 1];
  memset(junk, 'x', sizeof(junk));
  CallSpec spec;
  spec.dest = kBody;
  spec.serviceId = PUNDERWORKS_COMMAND_TEXT_REQUEST_ID;
  spec.signature = PUNDERWORKS_COMMAND_TEXT_REQUEST_SIGNATURE;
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
  TEST_ASSERT_EQUAL(0, (int)r.board.got.size());
}

// A board whose answer doesn't decode reads as INVALID.
static void test_malformed_answer_reads_as_invalid() {
  Rig r(false);
  struct Bad {
    static void on(void *, Node &node, const CanardRxTransfer &t) {
      uint8_t junk[1 + text::kMaxReply + 1];
      memset(junk, 'y', sizeof(junk));
      node.respond(t, PUNDERWORKS_COMMAND_TEXT_RESPONSE_SIGNATURE, junk, sizeof(junk));
    }
  };
  Subscription s;
  s.type = CanardTransferTypeRequest;
  s.dataTypeId = PUNDERWORKS_COMMAND_TEXT_REQUEST_ID;
  s.signature = PUNDERWORKS_COMMAND_TEXT_REQUEST_SIGNATURE;
  s.handler = Bad::on;
  TEST_ASSERT_TRUE(r.body.subscribe(s));
  r.send("BD:X");
  r.settle();
  TEST_ASSERT_EQUAL(1, (int)r.answers.got.size());
  TEST_ASSERT_EQUAL(CallStatus::kOk, r.answers.got[0].status);
  TEST_ASSERT_EQUAL_UINT8(text::kInvalid, r.answers.got[0].result);
  TEST_ASSERT_EQUAL_STRING("", r.answers.got[0].reply.c_str());
}

int main(int, char **) {
  UNITY_BEGIN();
  RUN_TEST(test_command_reaches_the_board_and_the_reply_comes_back);
  RUN_TEST(test_results_pass_through_with_an_empty_reply);
  RUN_TEST(test_sent_at_priority_16_and_never_resent);
  RUN_TEST(test_longest_text_goes_and_longer_does_not);
  RUN_TEST(test_reply_is_clamped_to_its_buffer);
  RUN_TEST(test_slots_limit_commands_in_flight);
  RUN_TEST(test_callback_may_send_again);
  RUN_TEST(test_not_sent_when_offline);
  RUN_TEST(test_null_callback_is_allowed);
  RUN_TEST(test_attach_needs_a_handler);
  RUN_TEST(test_malformed_request_gets_no_answer);
  RUN_TEST(test_malformed_answer_reads_as_invalid);
  return UNITY_END();
}
