// Native tests for serial bridging: ByteRing, SerialBridge/SerialBridgePort
// (DroidCANBridge) and SerialHost/SerialLink (Amidala) on a simulated bus,
// with a fake UART.
#include <string.h>
#include <unity.h>

#include <string>
#include <vector>

#include <punderworks.serial.Configure.h>
#include <punderworks.serial.Credit.h>
#include <punderworks.serial.Data.h>
#include <punderworks.serial.GetPortInfo.h>

#include "punder_can/serial_bridge.h"
#include "punder_can/serial_link.h"
#include "punder_can/node_ids.h"
#include "punder_can/static_node.h"
#include "sim_bus.h"

using namespace punder_can;
using sim::SimBus;

typedef StaticNode<8192, 8, 8, 4, 16, 16, 16> TestNode;
typedef StaticNode<4096, 4, 8, 2, 4, 8, 8> Small;

void setUp() {}
void tearDown() {}

namespace {

constexpr uint32_t kT0 = 1000;
constexpr uint32_t kOnlineAt = kT0 + Node::kListenMs;
constexpr uint8_t kAmidala = 10;
constexpr uint8_t kBridge = 40;
constexpr uint8_t kOther = 50;

struct FakeUart : UartControl {
  uint32_t rate = 9600;
  uint8_t fmt = 0;
  int applies = 0;
  uint8_t apply(uint32_t b, uint8_t f, uint32_t *actual) override {
    applies++;
    if (b > 1000000) {
      *actual = rate;
      return serial::kResultBadBaud;
    }
    if (b) rate = b;
    fmt = f;
    *actual = rate;
    return serial::kResultOk;
  }
  uint32_t baud() const override { return rate; }
  uint8_t format() const override { return fmt; }
};

struct InfoGot {
  int calls = 0;
  CallStatus status = CallStatus::kCancelled;
  bool hasInfo = false;
  SerialPortInfo info;
  static void on(void *ctx, CallStatus st, const SerialPortInfo *i) {
    InfoGot &g = *static_cast<InfoGot *>(ctx);
    g.calls++;
    g.status = st;
    g.hasInfo = i != nullptr;
    if (i) g.info = *i;
  }
};

struct Configured {
  int calls = 0;
  CallStatus status = CallStatus::kCancelled;
  uint8_t result = 0xFF;
  uint32_t baud = 0;
  static void on(void *ctx, CallStatus st, uint8_t result, uint32_t baud) {
    Configured &c = *static_cast<Configured *>(ctx);
    c.calls++;
    c.status = st;
    c.result = result;
    c.baud = baud;
  }
};

struct Received {
  std::string bytes;
  std::vector<int> chunks;
  static void on(void *ctx, const uint8_t *d, uint8_t n) {
    Received &r = *static_cast<Received *>(ctx);
    r.bytes.append((const char *)d, n);
    r.chunks.push_back(n);
  }
};

std::string pattern(size_t n) {
  std::string s;
  for (size_t i = 0; i < n; i++) s.push_back((char)('a' + i % 26));
  return s;
}

bool isType(const CanardCANFrame &f, uint16_t type) {
  return !sim::frameIsService(f) && sim::frameMessageType(f) == type;
}

struct Rig {
  SimBus bus;
  TestNode amidala;
  Small bridgeNode;
  Small other;
  CanBus *pBridge;

  FakeUart uart;
  uint8_t rxBuf[256];
  uint8_t txBuf[128];
  SerialBridgePort port{0, rxBuf, sizeof(rxBuf), txBuf, sizeof(txBuf), uart};
  SerialBridge bridge;

  uint8_t linkBuf[512];
  SerialLink link{kBridge, 0, linkBuf, sizeof(linkBuf)};
  SerialHost host;
  Received got;
  Configured conf;

  uint32_t now = kOnlineAt + 100;
  uint8_t otherTid = 0;
  uint8_t bridgeTid = 0;

  Rig() {
    TEST_ASSERT_TRUE(bridge.attach(bridgeNode));
    TEST_ASSERT_TRUE(bridge.add(port));
    TEST_ASSERT_TRUE(host.attach(amidala));
    TEST_ASSERT_TRUE(host.add(link));
    link.setReceiver(Received::on, &got);
    amidala.start(kAmidala, bus.attach(amidala), kT0);
    pBridge = bus.attach(bridgeNode);
    bridgeNode.start(kBridge, pBridge, kT0);
    other.start(kOther, bus.attach(other), kT0);
    bus.run(kT0, now);
  }

  // One loop of every node, at 1 ms steps.
  void run(uint32_t ms) {
    for (uint32_t i = 0; i < ms; i++) {
      now++;
      bridge.tick(now);
      host.tick(now);
      bus.step(now);
    }
  }
  void configure(uint32_t baud = 115200, uint8_t format = serial::kFormat8N1) {
    TEST_ASSERT_TRUE(link.configure(baud, format, Configured::on, &conf) != 0);
    run(10);
  }
  std::string drainUart(uint16_t max = 0xFFFF) {
    uint8_t buf[256];
    std::string s;
    while (max) {
      uint16_t n = port.nextUartTx(buf, max < sizeof(buf) ? max : sizeof(buf));
      if (!n) break;
      s.append((const char *)buf, n);
      max = (uint16_t)(max - n);
    }
    return s;
  }
  int count(uint16_t type, int from) {
    int n = 0;
    for (const auto &s : bus.sent()) n += s.from == from && isType(s.frame, type);
    return n;
  }
  // A Data message as some node other than the real host or bridge sends it.
  void rawData(Node &from, uint8_t *tid, uint8_t peer, uint8_t portNo, uint8_t seq, const std::string &bytes) {
    punderworks_serial_Data msg;
    msg.peer = peer;
    msg.port = portNo;
    msg.seq = seq;
    msg.data.len = (uint8_t)bytes.size();
    memcpy(msg.data.data, bytes.data(), bytes.size());
    uint8_t buf[PUNDERWORKS_SERIAL_DATA_MAX_SIZE];
    uint32_t len = punderworks_serial_Data_encode(&msg, buf);
    TEST_ASSERT_TRUE(from.broadcast(PUNDERWORKS_SERIAL_DATA_SIGNATURE, PUNDERWORKS_SERIAL_DATA_ID, tid, 16, buf,
                                    (uint16_t)len));
    run(5);
  }
  void rawCredit(uint8_t peer, uint8_t nextSeq, uint16_t window) {
    punderworks_serial_Credit msg;
    msg.peer = peer;
    msg.port = 0;
    msg.next_seq = nextSeq;
    msg.window = window;
    uint8_t buf[PUNDERWORKS_SERIAL_CREDIT_MAX_SIZE];
    uint32_t len = punderworks_serial_Credit_encode(&msg, buf);
    TEST_ASSERT_TRUE(bridgeNode.broadcast(PUNDERWORKS_SERIAL_CREDIT_SIGNATURE, PUNDERWORKS_SERIAL_CREDIT_ID,
                                          &bridgeTid, 16, buf, (uint16_t)len));
    run(2);
  }
};

}  // namespace

// ---- ByteRing

static void test_ring_wraps_and_fills() {
  uint8_t mem[8];
  ByteRing r(mem, sizeof(mem));
  const uint8_t a[] = {1, 2, 3, 4, 5, 6};
  TEST_ASSERT_EQUAL_UINT16(6, r.push(a, 6));
  uint8_t out[8];
  TEST_ASSERT_EQUAL_UINT16(4, r.pop(out, 4));
  TEST_ASSERT_EQUAL_UINT8(4, out[3]);
  TEST_ASSERT_EQUAL_UINT16(6, r.push(a, 6));  // wraps
  TEST_ASSERT_EQUAL_UINT16(8, r.size());
  TEST_ASSERT_EQUAL_UINT16(0, r.space());
  TEST_ASSERT_EQUAL_UINT16(0, r.push(a, 1));
  TEST_ASSERT_EQUAL_UINT16(8, r.peek(out, 20));
  const uint8_t want[] = {5, 6, 1, 2, 3, 4, 5, 6};
  TEST_ASSERT_EQUAL_MEMORY(want, out, 8);
  r.drop(100);
  TEST_ASSERT_EQUAL_UINT16(0, r.size());
  r.push(a, 3);
  r.clear();
  TEST_ASSERT_EQUAL_UINT16(0, r.size());

  ByteRing none(nullptr, 10);
  TEST_ASSERT_EQUAL_UINT16(0, none.capacity());
  TEST_ASSERT_EQUAL_UINT16(0, none.push(a, 3));
  none.drop(1);
  TEST_ASSERT_EQUAL_UINT16(0, none.size());
}

// ---- Configure

static void test_nothing_flows_before_a_host_configures() {
  Rig r;
  const uint8_t b[] = {'h', 'i'};
  TEST_ASSERT_EQUAL_UINT16(0, r.port.onUartRx(b, 2, r.now));
  TEST_ASSERT_EQUAL_UINT32(2, r.port.stats().noHost);
  r.bus.clearSent();
  TEST_ASSERT_EQUAL_UINT16(2, r.link.write(b, 2));
  r.run(1500);
  TEST_ASSERT_EQUAL(0, r.count(PUNDERWORKS_SERIAL_DATA_ID, 1));
  TEST_ASSERT_EQUAL(0, r.count(PUNDERWORKS_SERIAL_CREDIT_ID, 1));
  TEST_ASSERT_EQUAL(0, r.count(PUNDERWORKS_SERIAL_DATA_ID, 0));  // no credit: held
  TEST_ASSERT_EQUAL_UINT16(2, r.link.queued());
  TEST_ASSERT_FALSE(r.link.configured());
}

static void test_configure_makes_the_caller_host_and_grants_credit() {
  Rig r;
  r.configure(115200, serial::kFormat8E1);
  TEST_ASSERT_EQUAL(1, r.conf.calls);
  TEST_ASSERT_EQUAL(CallStatus::kOk, r.conf.status);
  TEST_ASSERT_EQUAL_UINT8(serial::kResultOk, r.conf.result);
  TEST_ASSERT_EQUAL_UINT32(115200, r.conf.baud);
  TEST_ASSERT_EQUAL_UINT8(serial::kFormat8E1, r.uart.fmt);
  TEST_ASSERT_TRUE(r.link.configured());
  TEST_ASSERT_EQUAL_UINT8(kAmidala, r.port.host());
  TEST_ASSERT_EQUAL_UINT16(sizeof(r.txBuf), r.link.allowance());
  TEST_ASSERT_TRUE(r.bridgeNode.pinned(kAmidala));  // its host is always tracked
  TEST_ASSERT_TRUE(r.amidala.pinned(kBridge));      // and so is the bridge
  TEST_ASSERT_EQUAL_UINT32(1, r.link.stats().credits);

  // Baud 0 keeps the rate.
  r.configure(0);
  TEST_ASSERT_EQUAL_UINT32(115200, r.conf.baud);
}

static void test_configure_errors() {
  Rig r;
  r.configure(2000000);
  TEST_ASSERT_EQUAL_UINT8(serial::kResultBadBaud, r.conf.result);
  TEST_ASSERT_EQUAL_UINT32(9600, r.conf.baud);
  TEST_ASSERT_FALSE(r.link.configured());
  TEST_ASSERT_EQUAL_UINT8(0, r.port.host());

  r.configure(9600, 7);
  TEST_ASSERT_EQUAL_UINT8(serial::kResultBadFormat, r.conf.result);
  TEST_ASSERT_EQUAL(1, r.uart.applies);  // the format is checked first

  uint8_t buf[8];
  SerialLink nowhere(kBridge, 3, buf, sizeof(buf));
  TEST_ASSERT_TRUE(r.host.add(nowhere));
  Configured c;
  TEST_ASSERT_TRUE(nowhere.configure(9600, 0, Configured::on, &c) != 0);
  TEST_ASSERT_EQUAL_UINT16(0, nowhere.configure(9600, 0, Configured::on, &c));  // one at a time
  r.run(10);
  TEST_ASSERT_EQUAL_UINT8(serial::kResultNoPort, c.result);
  TEST_ASSERT_EQUAL_UINT32(0, c.baud);
}

static void test_configure_needs_a_host_and_times_out() {
  Rig r;
  uint8_t buf[8];
  SerialLink loose(kBridge, 0, buf, sizeof(buf));
  TEST_ASSERT_EQUAL_UINT16(0, loose.configure(9600, 0, nullptr, nullptr));

  SerialLink gone(99, 0, buf, sizeof(buf));
  TEST_ASSERT_TRUE(r.host.add(gone));
  Configured c;
  TEST_ASSERT_TRUE(gone.configure(9600, 0, Configured::on, &c) != 0);
  r.run(1100);
  TEST_ASSERT_EQUAL(CallStatus::kTimeout, c.status);
  TEST_ASSERT_EQUAL_UINT8(0, c.result);
  TEST_ASSERT_FALSE(gone.configured());
  TEST_ASSERT_TRUE(gone.configure(9600, 0, nullptr, nullptr) != 0);  // free again; null callback
  r.run(1100);
}

// An answer that doesn't decode leaves the link unconfigured.
static void test_malformed_configure_answer() {
  Rig r;
  struct Bad {
    static void on(void *, Node &node, const CanardRxTransfer &t) {
      const uint8_t junk[1] = {0};
      node.respond(t, PUNDERWORKS_SERIAL_CONFIGURE_RESPONSE_SIGNATURE, junk, 1);
    }
  };
  Subscription sub;
  sub.type = CanardTransferTypeRequest;
  sub.dataTypeId = PUNDERWORKS_SERIAL_CONFIGURE_ID;
  sub.signature = PUNDERWORKS_SERIAL_CONFIGURE_SIGNATURE;
  sub.handler = Bad::on;
  TEST_ASSERT_TRUE(r.other.subscribe(sub));
  uint8_t buf[8];
  SerialLink odd(kOther, 0, buf, sizeof(buf));
  TEST_ASSERT_TRUE(r.host.add(odd));
  Configured c;
  TEST_ASSERT_TRUE(odd.configure(9600, 0, Configured::on, &c) != 0);
  r.run(10);
  TEST_ASSERT_EQUAL(CallStatus::kOk, c.status);
  TEST_ASSERT_EQUAL_UINT8(serial::kResultBadFormat, c.result);
  TEST_ASSERT_FALSE(odd.configured());
}

// ---- Port info

static void test_set_info_checks_the_label() {
  Rig r;
  TEST_ASSERT_EQUAL_UINT8(serial::kProfileCustom, r.port.profile());
  TEST_ASSERT_EQUAL_STRING("", r.port.label());
  TEST_ASSERT_TRUE(r.port.setInfo(serial::kProfilePsiPro, "dome-front-psi"));
  TEST_ASSERT_EQUAL_UINT8(serial::kProfilePsiPro, r.port.profile());
  TEST_ASSERT_EQUAL_STRING("dome-front-psi", r.port.label());

  std::string max(serial::kMaxLabel, 'x');
  TEST_ASSERT_TRUE(r.port.setInfo(9, max.c_str()));  // unknown profiles are kept
  TEST_ASSERT_EQUAL_STRING(max.c_str(), r.port.label());
  TEST_ASSERT_EQUAL_UINT8(9, r.port.profile());

  // Refused, changing nothing: too long, a control character, non-ASCII.
  std::string tooLong(serial::kMaxLabel + 1, 'x');
  TEST_ASSERT_FALSE(r.port.setInfo(1, tooLong.c_str()));
  TEST_ASSERT_FALSE(r.port.setInfo(1, "tab\there"));
  TEST_ASSERT_FALSE(r.port.setInfo(1, "caf\xC3\xA9"));
  TEST_ASSERT_FALSE(r.port.setInfo(1, "del\x7F"));
  TEST_ASSERT_EQUAL_UINT8(9, r.port.profile());
  TEST_ASSERT_EQUAL_STRING(max.c_str(), r.port.label());

  TEST_ASSERT_TRUE(r.port.setInfo(serial::kProfileMaestro, nullptr));  // clears
  TEST_ASSERT_EQUAL_STRING("", r.port.label());
  TEST_ASSERT_TRUE(r.port.setInfo(0, " ~"));  // the printable range's ends
}

static void test_port_info_reports_label_profile_line_and_host() {
  Rig r;
  TEST_ASSERT_TRUE(r.port.setInfo(serial::kProfileAstroPixels, "dome-logics"));
  InfoGot g;
  TEST_ASSERT_TRUE(r.host.requestPortInfo(kBridge, 0, InfoGot::on, &g) != 0);
  r.run(10);
  TEST_ASSERT_EQUAL(1, g.calls);
  TEST_ASSERT_EQUAL(CallStatus::kOk, g.status);
  TEST_ASSERT_TRUE(g.hasInfo);
  TEST_ASSERT_EQUAL_UINT8(serial::kResultOk, g.info.result);
  TEST_ASSERT_EQUAL_UINT8(serial::kProfileAstroPixels, g.info.profile);
  TEST_ASSERT_EQUAL_UINT32(9600, g.info.baud);  // the UART's boot setting
  TEST_ASSERT_EQUAL_UINT8(serial::kFormat8N1, g.info.format);
  TEST_ASSERT_EQUAL_UINT8(0, g.info.host);
  TEST_ASSERT_EQUAL_STRING("dome-logics", g.info.label);
  TEST_ASSERT_EQUAL_UINT8(0, r.port.host());  // asking doesn't make a host

  r.configure(57600, serial::kFormat8E1);
  std::string max(serial::kMaxLabel, 'z');
  TEST_ASSERT_TRUE(r.port.setInfo(serial::kProfileCustom, max.c_str()));
  TEST_ASSERT_TRUE(r.host.requestPortInfo(kBridge, 0, InfoGot::on, &g) != 0);
  r.run(10);
  TEST_ASSERT_EQUAL(2, g.calls);
  TEST_ASSERT_EQUAL_UINT32(57600, g.info.baud);
  TEST_ASSERT_EQUAL_UINT8(serial::kFormat8E1, g.info.format);
  TEST_ASSERT_EQUAL_UINT8(kAmidala, g.info.host);
  TEST_ASSERT_EQUAL_STRING(max.c_str(), g.info.label);

  // A port the bridge doesn't have.
  TEST_ASSERT_TRUE(r.host.requestPortInfo(kBridge, 3, InfoGot::on, &g) != 0);
  r.run(10);
  TEST_ASSERT_EQUAL(3, g.calls);
  TEST_ASSERT_EQUAL_UINT8(serial::kResultNoPort, g.info.result);
  TEST_ASSERT_EQUAL_UINT32(0, g.info.baud);
  TEST_ASSERT_EQUAL_STRING("", g.info.label);
}

// Several bridges can be asked at once, up to kInfoSlots; then the host
// refuses until an answer frees a slot. A node without the service times
// out after both tries.
static void test_port_info_slots_and_timeouts() {
  Rig r;
  InfoGot g[SerialHost::kInfoSlots + 1];
  for (uint8_t i = 0; i < SerialHost::kInfoSlots; i++) {
    TEST_ASSERT_TRUE(r.host.requestPortInfo(kOther, 0, InfoGot::on, &g[i]) != 0);
  }
  TEST_ASSERT_EQUAL_UINT16(0, r.host.requestPortInfo(kBridge, 0, InfoGot::on, &g[SerialHost::kInfoSlots]));
  r.run(600);
  TEST_ASSERT_EQUAL(0, g[0].calls);  // the first try timed out; the second is waiting
  r.run(500);
  for (uint8_t i = 0; i < SerialHost::kInfoSlots; i++) {
    TEST_ASSERT_EQUAL(1, g[i].calls);
    TEST_ASSERT_EQUAL(CallStatus::kTimeout, g[i].status);
    TEST_ASSERT_FALSE(g[i].hasInfo);
  }
  TEST_ASSERT_TRUE(r.host.requestPortInfo(kBridge, 0, nullptr, nullptr) != 0);  // free again; null callback
  r.run(10);

  SerialHost loose;  // not attached
  TEST_ASSERT_EQUAL_UINT16(0, loose.requestPortInfo(kBridge, 0, InfoGot::on, &g[0]));
}

static void test_malformed_port_info_answer() {
  Rig r;
  struct Bad {
    static void on(void *, Node &node, const CanardRxTransfer &t) {
      // Empty: too short for the fixed fields.
      const uint8_t none[1] = {0};
      node.respond(t, PUNDERWORKS_SERIAL_GETPORTINFO_RESPONSE_SIGNATURE, none, 0);
    }
  };
  Subscription sub;
  sub.type = CanardTransferTypeRequest;
  sub.dataTypeId = PUNDERWORKS_SERIAL_GETPORTINFO_ID;
  sub.signature = PUNDERWORKS_SERIAL_GETPORTINFO_SIGNATURE;
  sub.handler = Bad::on;
  TEST_ASSERT_TRUE(r.other.subscribe(sub));
  InfoGot g;
  TEST_ASSERT_TRUE(r.host.requestPortInfo(kOther, 0, InfoGot::on, &g) != 0);
  r.run(10);
  TEST_ASSERT_EQUAL(1, g.calls);
  TEST_ASSERT_EQUAL(CallStatus::kOk, g.status);
  TEST_ASSERT_FALSE(g.hasInfo);
  TEST_ASSERT_EQUAL_UINT32(1, r.host.stats().malformed);
}

// The bridge doesn't answer a request that doesn't decode.
static void test_bridge_ignores_a_malformed_port_info_request() {
  Rig r;
  CallSpec spec;
  spec.dest = kBridge;
  spec.serviceId = PUNDERWORKS_SERIAL_GETPORTINFO_ID;
  spec.signature = PUNDERWORKS_SERIAL_GETPORTINFO_SIGNATURE;
  spec.timeoutMs = 100;
  struct Got {
    static void on(void *ctx, Node &, CallStatus st, const CanardRxTransfer *) {
      *static_cast<CallStatus *>(ctx) = st;
    }
  };
  CallStatus st = CallStatus::kCancelled;
  const uint8_t none[1] = {0};
  TEST_ASSERT_TRUE(r.other.client().call(spec, none, 0, Got::on, &st) != 0);  // no port byte
  r.run(150);
  TEST_ASSERT_EQUAL(CallStatus::kTimeout, st);
}

// ---- Host to device

static void test_host_to_device_stays_within_credit() {
  Rig r;
  r.configure();
  std::string msg = pattern(400);
  TEST_ASSERT_EQUAL_UINT16(400, r.link.write((const uint8_t *)msg.data(), 400));
  r.run(20);
  // Only the bridge's 128-byte window went; the rest is held.
  TEST_ASSERT_EQUAL_UINT16(sizeof(r.txBuf), r.port.pendingToDevice());
  TEST_ASSERT_EQUAL_UINT16(400 - sizeof(r.txBuf), r.link.queued());
  TEST_ASSERT_EQUAL_UINT16(0, r.link.allowance());

  std::string out;
  while (out.size() < msg.size()) {
    out += r.drainUart(16);  // a slow UART
    r.run(5);
  }
  TEST_ASSERT_EQUAL_STRING(msg.c_str(), out.c_str());
  TEST_ASSERT_EQUAL_UINT32(0, r.port.stats().overrun);
  TEST_ASSERT_EQUAL_UINT32(0, r.port.stats().lost);
  TEST_ASSERT_EQUAL_UINT32(400, r.port.stats().toDevice);
  TEST_ASSERT_EQUAL_UINT32(400, r.link.stats().sent);
}

static void test_write_refuses_what_does_not_fit() {
  Rig r;
  std::string big = pattern(600);
  TEST_ASSERT_EQUAL_UINT16(512, r.link.write((const uint8_t *)big.data(), 600));
  TEST_ASSERT_EQUAL_UINT32(88, r.link.stats().refused);
}

static void test_credit_repeats_every_second() {
  Rig r;
  r.configure();
  r.bus.clearSent();
  r.run(3005);
  TEST_ASSERT_EQUAL(3, r.count(PUNDERWORKS_SERIAL_CREDIT_ID, 1));
}

static void test_stale_and_foreign_credit_is_ignored() {
  Rig r;
  r.configure();
  r.rawCredit(kAmidala, 37, 500);  // an earlier session's next_seq
  TEST_ASSERT_EQUAL_UINT32(1, r.link.stats().staleCredits);
  TEST_ASSERT_EQUAL_UINT16(sizeof(r.txBuf), r.link.allowance());
  r.rawCredit(kOther, 0, 500);  // for another host
  TEST_ASSERT_EQUAL_UINT16(sizeof(r.txBuf), r.link.allowance());
}

static void test_unacknowledged_messages_are_capped() {
  Rig r;
  r.configure();
  r.rawCredit(kAmidala, 0, 60000);  // a huge window
  for (int i = 0; i < 200; i++) {
    const uint8_t b = 'x';
    r.link.write(&b, 1);
    r.host.tick(r.now);
  }
  TEST_ASSERT_EQUAL_UINT32(128, r.link.stats().sent);
  TEST_ASSERT_EQUAL_UINT16(0, r.link.allowance());
}

static void test_bridge_counts_gaps_overruns_and_ignores_strangers() {
  Rig r;
  r.configure();
  uint8_t tid = 0;
  // Not the host: ignored.
  r.rawData(r.other, &tid, kBridge, 0, 0, "zz");
  // Another bridge, or a port this bridge doesn't have.
  r.rawData(r.amidala, &tid, kOther, 0, 0, "zz");
  r.rawData(r.amidala, &tid, kBridge, 4, 0, "zz");
  TEST_ASSERT_EQUAL_UINT32(0, r.port.stats().toDevice);
  // The host skipping five messages, then ignoring the window.
  r.rawData(r.amidala, &tid, kBridge, 0, 5, pattern(64));
  r.rawData(r.amidala, &tid, kBridge, 0, 6, pattern(64));
  r.rawData(r.amidala, &tid, kBridge, 0, 7, pattern(64));
  TEST_ASSERT_EQUAL_UINT32(5, r.port.stats().lost);
  TEST_ASSERT_EQUAL_UINT32(128, r.port.stats().toDevice);
  TEST_ASSERT_EQUAL_UINT32(64, r.port.stats().overrun);
}

// ---- Device to host

static void test_device_bytes_batch_by_size_and_quiet() {
  Rig r;
  r.configure();
  std::string line = "OK\r\n";
  r.port.onUartRx((const uint8_t *)line.data(), 4, r.now);
  r.bridge.tick(r.now);
  TEST_ASSERT_EQUAL(0, (int)r.got.chunks.size());  // not quiet yet
  r.run(5);
  TEST_ASSERT_EQUAL(1, (int)r.got.chunks.size());
  TEST_ASSERT_EQUAL_STRING("OK\r\n", r.got.bytes.c_str());

  std::string burst = pattern(150);
  r.port.onUartRx((const uint8_t *)burst.data(), 150, r.now);
  r.bridge.tick(r.now);
  r.bus.step(r.now);
  TEST_ASSERT_EQUAL(3, (int)r.got.chunks.size());  // two full batches at once
  TEST_ASSERT_EQUAL(64, r.got.chunks[1]);
  r.run(5);
  TEST_ASSERT_EQUAL(4, (int)r.got.chunks.size());
  TEST_ASSERT_EQUAL(22, r.got.chunks[3]);
  TEST_ASSERT_EQUAL_STRING(("OK\r\n" + burst).c_str(), r.got.bytes.c_str());
  TEST_ASSERT_EQUAL_UINT32(154, r.port.stats().fromDevice);
  TEST_ASSERT_EQUAL_UINT32(154, r.link.stats().received);
  TEST_ASSERT_EQUAL_UINT32(0, r.link.stats().lost);
}

static void test_device_bytes_overflow_is_counted() {
  Rig r;
  r.configure();
  std::string big = pattern(300);
  TEST_ASSERT_EQUAL_UINT16(256, r.port.onUartRx((const uint8_t *)big.data(), 300, r.now));
  TEST_ASSERT_EQUAL_UINT32(44, r.port.stats().rxFull);
}

namespace {
struct DropOnce {
  bool done = false;
  static bool drop(void *ctx, const CanardCANFrame &f, int from, int) {
    DropOnce &d = *static_cast<DropOnce *>(ctx);
    if (d.done || from != 1 || !isType(f, PUNDERWORKS_SERIAL_DATA_ID)) return false;
    d.done = true;
    return true;
  }
};
}  // namespace

static void test_lost_device_messages_are_counted() {
  Rig r;
  r.configure();
  DropOnce d;
  r.bus.setDrop(DropOnce::drop, &d);
  for (const char *s : {"a", "b", "c"}) {
    r.port.onUartRx((const uint8_t *)s, 1, r.now);
    r.run(5);
  }
  TEST_ASSERT_EQUAL_STRING("bc", r.got.bytes.c_str());
  TEST_ASSERT_EQUAL_UINT32(1, r.link.stats().lost);
}

static void test_data_for_other_nodes_is_ignored_by_the_host() {
  Rig r;
  r.configure();
  uint8_t tid = 0;
  r.rawData(r.bridgeNode, &tid, kOther, 0, 0, "no");  // to another host
  r.rawData(r.bridgeNode, &tid, kAmidala, 2, 1, "no");  // a port with no link
  r.rawData(r.other, &tid, kAmidala, 0, 0, "no");  // from a node with no link
  TEST_ASSERT_EQUAL_UINT32(0, r.link.stats().received);
}

// ---- Loss of either end

static void test_bridge_forgets_a_host_that_goes_offline() {
  Rig r;
  r.configure();
  r.amidala.stop();
  r.run(Node::kOfflineMs + 1100);
  TEST_ASSERT_EQUAL_UINT8(0, r.port.host());
  TEST_ASSERT_EQUAL_UINT32(1, r.bridge.stats().hostsLost);
  TEST_ASSERT_FALSE(r.bridgeNode.pinned(kAmidala));
  const uint8_t b = 'x';
  TEST_ASSERT_EQUAL_UINT16(0, r.port.onUartRx(&b, 1, r.now));
}

static void test_host_notices_a_lost_bridge() {
  Rig r;
  r.configure();
  r.bridgeNode.stop();
  r.run(Node::kOfflineMs + 1100);
  TEST_ASSERT_FALSE(r.link.configured());
  TEST_ASSERT_EQUAL_UINT16(0, r.link.allowance());
}

static void test_refused_sends_are_retried() {
  Rig r;
  r.configure();
  // A full libcanard pool or an offline node refuses broadcasts; the bytes
  // stay queued.
  r.bridgeNode.stop();
  std::string s = "keep";
  r.port.onUartRx((const uint8_t *)s.data(), 4, r.now);
  r.run(10);
  TEST_ASSERT_TRUE(r.bridge.stats().sendFailed > 0);
  TEST_ASSERT_EQUAL_UINT16(4, r.port.pendingToHost());

  r.amidala.stop();
  r.link.write((const uint8_t *)s.data(), 4);
  r.host.tick(r.now);
  TEST_ASSERT_EQUAL_UINT32(1, r.host.stats().sendFailed);
  TEST_ASSERT_EQUAL_UINT16(4, r.link.queued());
}

static void test_tables_have_limits() {
  Small n;
  SerialBridge b;
  FakeUart u;
  uint8_t rx[4], tx[4];
  SerialBridgePort p0(0, rx, 4, tx, 4, u), p0b(0, rx, 4, tx, 4, u), p1(1, rx, 4, tx, 4, u),
      p2(2, rx, 4, tx, 4, u), p3(3, rx, 4, tx, 4, u), p4(4, rx, 4, tx, 4, u);
  TEST_ASSERT_TRUE(b.add(p0));
  TEST_ASSERT_FALSE(b.add(p0b));
  TEST_ASSERT_TRUE(b.add(p1) && b.add(p2) && b.add(p3));
  TEST_ASSERT_FALSE(b.add(p4));
  b.tick(0);  // not attached: harmless

  SerialHost h;
  SerialLink l0(5, 0, rx, 4), l0b(5, 0, rx, 4), l1(5, 1, rx, 4), l2(6, 0, rx, 4), l3(7, 0, rx, 4),
      l4(8, 0, rx, 4);
  TEST_ASSERT_FALSE(h.add(l0));  // not attached
  TEST_ASSERT_TRUE(h.attach(n));
  TEST_ASSERT_TRUE(h.add(l0));
  TEST_ASSERT_FALSE(h.add(l0b));
  TEST_ASSERT_TRUE(h.add(l1) && h.add(l2) && h.add(l3));
  TEST_ASSERT_FALSE(h.add(l4));
}

// ---- The bridge's pool under load

namespace {
// The bridge as it will ship, a BridgeNode, not the test rigs' nodes.
template <typename HostNode>
struct LoadRigT {
  SimBus bus;
  HostNode amidala;
  CanBus *pHost;
  BridgeNode bridgeNode;
  CanBus *pBridge;
  FakeUart uart;
  uint8_t rxBuf[256];
  uint8_t txBuf[256];
  SerialBridgePort port{0, rxBuf, sizeof(rxBuf), txBuf, sizeof(txBuf), uart};
  SerialBridge bridge;
  uint8_t linkBuf[1024];
  SerialLink link{kBridge, 0, linkBuf, sizeof(linkBuf)};
  SerialHost host;
  Received got;
  uint32_t now = kOnlineAt + 100;

  LoadRigT() {
    TEST_ASSERT_TRUE(bridge.attach(bridgeNode));
    TEST_ASSERT_TRUE(bridge.add(port));
    TEST_ASSERT_TRUE(host.attach(amidala));
    TEST_ASSERT_TRUE(host.add(link));
    link.setReceiver(Received::on, &got);
    pHost = bus.attach(amidala);
    amidala.start(kAmidala, pHost, kT0);
    pBridge = bus.attach(bridgeNode);
    bridgeNode.start(kBridge, pBridge, kT0);
    bus.run(kT0, now);
    TEST_ASSERT_TRUE(link.configure(115200, 0, nullptr, nullptr) != 0);
    run(10);
  }
  void run(uint32_t ms) {
    for (uint32_t i = 0; i < ms; i++) {
      now++;
      bridge.tick(now);
      host.tick(now);
      bus.step(now);
    }
  }
};
typedef LoadRigT<TestNode> LoadRig;
}  // namespace

// The bus is busy (the bridge's CAN controller is full) for 200 ms while
// the device streams at 115200 baud and the host keeps writing. The bridge
// must keep room to receive and to send its own frames; device bytes it
// can't buffer meanwhile are counted, not silently lost.
static void test_bridge_keeps_room_to_receive_when_the_bus_is_busy() {
  LoadRig r;
  std::string fromHost = pattern(200);
  r.link.write((const uint8_t *)fromHost.data(), (uint16_t)fromHost.size());
  r.bus.refuse(r.pBridge, true);
  std::string stream = pattern(12);
  for (int ms = 0; ms < 200; ms++) {
    r.port.onUartRx((const uint8_t *)stream.data(), 12, r.now);  // ~11.5 KB/s
    r.run(1);
  }
  r.bus.refuse(r.pBridge, false);
  std::string out;
  for (int i = 0; i < 200 && out.size() < fromHost.size(); i++) {
    r.run(5);
    uint8_t b[64];
    out.append((const char *)b, r.port.nextUartTx(b, sizeof(b)));
  }
  r.run(50);
  // Nothing else the bridge had to send (NodeStatus, Credit) was turned
  // away, and nothing it received was dropped.
  TEST_ASSERT_EQUAL_UINT32(0, r.bridgeNode.stats().txQueueFull);
  TEST_ASSERT_TRUE(r.bridgeNode.poolStats().peak < r.bridgeNode.poolStats().capacity);
  TEST_ASSERT_EQUAL_UINT32(0, r.bridgeNode.stats().rxOutOfMemory);
  TEST_ASSERT_EQUAL_UINT32(0, r.port.stats().lost);
  TEST_ASSERT_EQUAL_STRING(fromHost.c_str(), out.c_str());
  // Every device byte is either delivered or counted as dropped.
  TEST_ASSERT_EQUAL_UINT32(200 * 12, r.got.bytes.size() + r.port.stats().rxFull);
  TEST_ASSERT_EQUAL_UINT32(0, r.link.stats().lost);
  TEST_ASSERT_TRUE(r.bridge.stats().poolWaits > 0);  // the reserve did the work
}

// The same on the host's side: a host with a small pool keeps its reserve.
static void test_host_keeps_room_when_the_bus_is_busy() {
  LoadRigT<SmallNode> r;
  r.bus.refuse(r.pHost, true);
  std::string out = pattern(256);
  r.link.write((const uint8_t *)out.data(), 256);
  r.run(20);
  TEST_ASSERT_EQUAL_UINT32(0, r.amidala.stats().txQueueFull);
  TEST_ASSERT_TRUE(r.host.stats().poolWaits > 0);
  r.bus.refuse(r.pHost, false);
  std::string got;
  for (int i = 0; i < 100 && got.size() < out.size(); i++) {
    r.run(5);
    uint8_t b[64];
    got.append((const char *)b, r.port.nextUartTx(b, sizeof(b)));
  }
  TEST_ASSERT_EQUAL_STRING(out.c_str(), got.c_str());
}

// A new host takes the pin; when the pins run out, the bridge counts it.
static void test_host_pins_follow_the_host() {
  Rig r;
  r.configure();
  // Another node configures the port: it becomes host and is pinned.
  uint8_t buf[8];
  SerialHost h2;
  TEST_ASSERT_TRUE(h2.attach(r.other));
  SerialLink l2(kBridge, 0, buf, sizeof(buf));
  TEST_ASSERT_TRUE(h2.add(l2));
  TEST_ASSERT_TRUE(l2.configure(9600, 0, nullptr, nullptr) != 0);
  r.run(10);
  TEST_ASSERT_EQUAL_UINT8(kOther, r.port.host());
  TEST_ASSERT_TRUE(r.bridgeNode.pinned(kOther));
  TEST_ASSERT_FALSE(r.bridgeNode.pinned(kAmidala));

  for (uint8_t id = 100; r.bridgeNode.pin(id); id++) {
  }
  r.configure();  // Amidala again: kOther's pin is released first, so it fits
  TEST_ASSERT_EQUAL_UINT8(kAmidala, r.port.host());
  TEST_ASSERT_TRUE(r.bridgeNode.pinned(kAmidala));
  TEST_ASSERT_EQUAL_UINT32(0, r.bridge.stats().pinFailed);
  // With every pin taken by others, the host still works, unpinned, counted.
  r.bridgeNode.unpin(kAmidala);
  TEST_ASSERT_TRUE(r.bridgeNode.pin(99));
  r.configure();
  TEST_ASSERT_EQUAL_UINT8(kAmidala, r.port.host());
  TEST_ASSERT_EQUAL_UINT32(1, r.bridge.stats().pinFailed);

  Small n;
  SerialHost h3;
  TEST_ASSERT_TRUE(h3.attach(n));
  for (uint8_t id = 100; n.pin(id); id++) {
  }
  SerialLink l3(kBridge, 0, buf, sizeof(buf));
  TEST_ASSERT_TRUE(h3.add(l3));
  TEST_ASSERT_EQUAL_UINT32(1, h3.stats().pinFailed);
}

// The bridge's table is full of other boards when the host configures it:
// pinning makes room for the host, so the bridge still notices it leave.
static void test_bridge_tracks_its_host_on_a_crowded_bus() {
  Rig r;
  uint8_t tid = 0;
  // Three more boards keep talking; the bridge's 4 rows fill up.
  auto chatter = [&](uint32_t ms) {
    for (uint32_t i = 0; i < ms; i += 100) {
      if (r.now % 500 < 100) {
        for (uint8_t id = 60; id < 63; id++) r.bus.inject(sim::nodeStatusFrame(id, (r.now - kT0) / 1000, tid), r.now);
        tid++;
      }
      r.run(100);
    }
  };
  r.amidala.stop();
  chatter(4000);  // Amidala goes offline; a chattering board takes its row
  r.amidala.start(kAmidala, r.bus.attach(r.amidala), r.now);
  chatter(2000);
  TEST_ASSERT_NULL(r.bridgeNode.find(kAmidala));  // back, but no row for it
  TEST_ASSERT_TRUE(r.link.configure(9600, 0, nullptr, nullptr) != 0);
  chatter(1500);
  TEST_ASSERT_EQUAL_UINT8(kAmidala, r.port.host());
  TEST_ASSERT_NOT_NULL(r.bridgeNode.find(kAmidala));  // pinned: it took a row
  r.amidala.stop();
  chatter(Node::kOfflineMs + 1500);
  TEST_ASSERT_EQUAL_UINT8(0, r.port.host());
  TEST_ASSERT_EQUAL_UINT32(1, r.bridge.stats().hostsLost);
}

// ---- Sized hosts and remove()

static void test_host_tables_are_sized_by_the_board() {
  Small n;
  StaticSerialHost<6, 2> h;
  TEST_ASSERT_EQUAL_UINT8(6, h.maxLinks());
  TEST_ASSERT_EQUAL_UINT8(2, h.infoSlots());
  TEST_ASSERT_EQUAL_UINT8(6, (StaticSerialHost<6, 2>::kMaxLinks));
  TEST_ASSERT_TRUE(h.attach(n));
  uint8_t buf[4];
  SerialLink l0(70, 0, buf, 4), l1(71, 0, buf, 4), l2(72, 0, buf, 4), l3(73, 0, buf, 4), l4(74, 0, buf, 4),
      l5(75, 0, buf, 4), l6(76, 0, buf, 4);
  SerialLink *all[] = {&l0, &l1, &l2, &l3, &l4, &l5};
  for (SerialLink *l : all) TEST_ASSERT_TRUE(h.add(*l));
  TEST_ASSERT_EQUAL_UINT8(6, h.links());
  TEST_ASSERT_FALSE(h.add(l6));
  // The Small node holds the default 4 pins: two bridges went unpinned.
  TEST_ASSERT_EQUAL_UINT32(2, h.stats().pinFailed);

  TEST_ASSERT_EQUAL_UINT8(4, SerialHost::kMaxLinks);
  TEST_ASSERT_EQUAL_UINT8(32, AmidalaSerialHost::kMaxLinks);
  TEST_ASSERT_EQUAL_UINT8(8, AmidalaSerialHost::kInfoSlots);
}

static void test_info_slots_follow_the_size() {
  Rig r;
  StaticSerialHost<1, 2> h;
  TEST_ASSERT_TRUE(h.attach(r.other));
  TEST_ASSERT_TRUE(h.requestPortInfo(kBridge, 0, nullptr, nullptr) != 0);
  TEST_ASSERT_TRUE(h.requestPortInfo(kBridge, 0, nullptr, nullptr) != 0);
  TEST_ASSERT_EQUAL_UINT16(0, h.requestPortInfo(kBridge, 0, nullptr, nullptr));
}

static void test_remove_drops_a_link_and_its_pin() {
  Rig r;
  r.configure();
  TEST_ASSERT_TRUE(r.amidala.pinned(kBridge));
  TEST_ASSERT_EQUAL_UINT8(1, r.host.links());

  // A second link to the same bridge keeps the pin while it stays.
  uint8_t buf[8];
  SerialLink port1(kBridge, 1, buf, sizeof(buf));
  TEST_ASSERT_TRUE(r.host.add(port1));
  TEST_ASSERT_TRUE(r.host.remove(port1));
  TEST_ASSERT_TRUE(r.amidala.pinned(kBridge));
  TEST_ASSERT_FALSE(r.host.remove(port1));  // not there any more

  // A Configure still waiting is cancelled.
  Configured c;
  TEST_ASSERT_TRUE(r.link.configure(9600, 0, Configured::on, &c) != 0);
  TEST_ASSERT_TRUE(r.host.remove(r.link));
  TEST_ASSERT_EQUAL(1, c.calls);
  TEST_ASSERT_EQUAL(CallStatus::kCancelled, c.status);
  TEST_ASSERT_FALSE(r.link.configured());
  TEST_ASSERT_FALSE(r.amidala.pinned(kBridge));
  TEST_ASSERT_EQUAL_UINT8(0, r.host.links());
  TEST_ASSERT_EQUAL_UINT16(0, r.link.configure(9600, 0, nullptr, nullptr));  // no host now

  // Its bridge's bytes now go nowhere; adding it back works.
  r.run(1500);
  TEST_ASSERT_TRUE(r.host.add(r.link));
  TEST_ASSERT_TRUE(r.amidala.pinned(kBridge));
  r.configure();
  TEST_ASSERT_TRUE(r.link.configured());
  TEST_ASSERT_FALSE(r.host.remove(port1));
}

// Amidala hosts a port on every bridge in the 70-99 block at once and
// reaches all of them: each bridge's device gets the bytes meant for it, and
// Amidala gets each device's reply.
//
// The bridges are BridgeNodes with a 4 KB pool. libcanard keeps a receive
// state for each node whose NodeStatus it hears and frees it only after 2 s of
// silence, so on a bus of 31 nodes each bridge holds 30 pool blocks for good,
// and a 2 KB BridgeNode (64 blocks) has too few left to send.
static void test_amidala_hosts_every_bridge() {
  typedef StaticNode<4096, 8, 12, 4, 4, 8, 8> RoomyBridge;
  struct Bridge {
    RoomyBridge node;
    FakeUart uart;
    uint8_t rx[128];
    uint8_t tx[128];
    SerialBridgePort port{0, rx, sizeof(rx), tx, sizeof(tx), uart};
    SerialBridge bridge;
  };
  struct Link {
    uint8_t buf[64];
    SerialLink link;
    Received got;
    explicit Link(uint8_t bridge) : link(bridge, 0, buf, sizeof(buf)) {}
  };
  constexpr int kBridges = node_ids::kBridgeMax - node_ids::kBridgeMin + 1;
  TEST_ASSERT_EQUAL(30, kBridges);

  SimBus bus;
  AmidalaNode *amidala = new AmidalaNode;
  AmidalaSerialHost *host = new AmidalaSerialHost;
  TEST_ASSERT_TRUE(host->attach(*amidala));
  std::vector<Bridge *> bridges;
  std::vector<Link *> links;
  for (int i = 0; i < kBridges; i++) {
    uint8_t id = (uint8_t)(node_ids::kBridgeMin + i);
    Bridge *b = new Bridge;
    TEST_ASSERT_TRUE(b->bridge.attach(b->node));
    TEST_ASSERT_TRUE(b->bridge.add(b->port));
    b->node.start(id, bus.attach(b->node), kT0);
    bridges.push_back(b);
    Link *l = new Link(id);
    TEST_ASSERT_TRUE(host->add(l->link));
    l->link.setReceiver(Received::on, &l->got);
    links.push_back(l);
  }
  TEST_ASSERT_EQUAL_UINT32(0, host->stats().pinFailed);
  amidala->start(node_ids::kAmidala, bus.attach(*amidala), kT0);
  uint32_t now = kOnlineAt + 100;
  auto run = [&](uint32_t ms) {
    for (uint32_t i = 0; i < ms; i++) {
      now++;
      host->tick(now);
      for (Bridge *b : bridges) b->bridge.tick(now);
      bus.step(now);
    }
  };
  bus.run(kT0, now);
  for (Link *l : links) TEST_ASSERT_TRUE(l->link.configure(115200, 0, nullptr, nullptr) != 0);
  run(500);
  for (int i = 0; i < kBridges; i++) {
    TEST_ASSERT_TRUE_MESSAGE(links[i]->link.configured(), "a bridge didn't take Configure");
    TEST_ASSERT_EQUAL_UINT8(node_ids::kAmidala, bridges[i]->port.host());
    TEST_ASSERT_TRUE(amidala->pinned((uint8_t)(node_ids::kBridgeMin + i)));
    std::string text = "@sequence " + std::to_string(i) + "\r";
    TEST_ASSERT_EQUAL_UINT16(text.size(), links[i]->link.write((const uint8_t *)text.data(), (uint16_t)text.size()));
  }
  run(500);
  for (int i = 0; i < kBridges; i++) {
    uint8_t out[64];
    uint16_t n = bridges[i]->port.nextUartTx(out, sizeof(out));
    std::string want = "@sequence " + std::to_string(i) + "\r";
    TEST_ASSERT_EQUAL_STRING(want.c_str(), std::string((const char *)out, n).c_str());
    std::string reply = "ok " + std::to_string(i);
    bridges[i]->port.onUartRx((const uint8_t *)reply.data(), (uint16_t)reply.size(), now);
  }
  run(100);
  for (int i = 0; i < kBridges; i++) {
    TEST_ASSERT_EQUAL_STRING(("ok " + std::to_string(i)).c_str(), links[i]->got.bytes.c_str());
  }
  TEST_ASSERT_EQUAL_UINT32(0, amidala->stats().rxOutOfMemory);
  for (Link *l : links) delete l;
  for (Bridge *b : bridges) delete b;
  delete host;
  delete amidala;
}

int main(int, char **) {
  UNITY_BEGIN();
  RUN_TEST(test_ring_wraps_and_fills);
  RUN_TEST(test_nothing_flows_before_a_host_configures);
  RUN_TEST(test_configure_makes_the_caller_host_and_grants_credit);
  RUN_TEST(test_configure_errors);
  RUN_TEST(test_configure_needs_a_host_and_times_out);
  RUN_TEST(test_malformed_configure_answer);
  RUN_TEST(test_set_info_checks_the_label);
  RUN_TEST(test_port_info_reports_label_profile_line_and_host);
  RUN_TEST(test_port_info_slots_and_timeouts);
  RUN_TEST(test_malformed_port_info_answer);
  RUN_TEST(test_bridge_ignores_a_malformed_port_info_request);
  RUN_TEST(test_host_to_device_stays_within_credit);
  RUN_TEST(test_write_refuses_what_does_not_fit);
  RUN_TEST(test_credit_repeats_every_second);
  RUN_TEST(test_stale_and_foreign_credit_is_ignored);
  RUN_TEST(test_unacknowledged_messages_are_capped);
  RUN_TEST(test_bridge_counts_gaps_overruns_and_ignores_strangers);
  RUN_TEST(test_device_bytes_batch_by_size_and_quiet);
  RUN_TEST(test_device_bytes_overflow_is_counted);
  RUN_TEST(test_lost_device_messages_are_counted);
  RUN_TEST(test_data_for_other_nodes_is_ignored_by_the_host);
  RUN_TEST(test_bridge_forgets_a_host_that_goes_offline);
  RUN_TEST(test_host_notices_a_lost_bridge);
  RUN_TEST(test_refused_sends_are_retried);
  RUN_TEST(test_tables_have_limits);
  RUN_TEST(test_host_tables_are_sized_by_the_board);
  RUN_TEST(test_info_slots_follow_the_size);
  RUN_TEST(test_remove_drops_a_link_and_its_pin);
  RUN_TEST(test_amidala_hosts_every_bridge);
  RUN_TEST(test_host_pins_follow_the_host);
  RUN_TEST(test_bridge_tracks_its_host_on_a_crowded_bus);
  RUN_TEST(test_bridge_keeps_room_to_receive_when_the_bus_is_busy);
  RUN_TEST(test_host_keeps_room_when_the_bus_is_busy);
  return UNITY_END();
}
