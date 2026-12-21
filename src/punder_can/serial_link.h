// serial_link.h
// The host's side of serial bridging (docs/design.md, "Serial bridging"):
// one SerialLink per bridged UART, all routed by one SerialHost. A link
// configures its port (becoming its host), queues writes and sends them
// within the bridge's credit, and hands received bytes to a callback.
#pragma once

#include <stdint.h>

#include <canard.h>

#include "punder_can/byte_ring.h"
#include "punder_can/serial_bridge.h"
#include "punder_can/types.h"

namespace punder_can {

// A bridge port's punderworks.serial.GetPortInfo answer.
struct SerialPortInfo {
  uint8_t result = 0;           // serial::kResultOk or kResultNoPort
  uint8_t profile = 0;          // serial::kProfile*
  uint32_t baud = 0;            // in use now
  uint8_t format = 0;           // serial::kFormat* in use now
  uint8_t host = 0;             // the port's host; 0: none
  char label[serial::kMaxLabel + 1] = {};   // NUL-terminated; "": none
};

class SerialLink {
public:
  // Bytes from the device, valid only during the call.
  typedef void (*Receiver)(void *ctx, const uint8_t *data, uint8_t len);
  // Configure's answer. With kOk, result is a serial::kResult* and baud is
  // the rate the bridge now uses; otherwise both are 0.
  typedef void (*ConfigureCallback)(void *ctx, CallStatus status, uint8_t result, uint32_t baud);

  struct Stats {
    uint32_t received = 0;      // bytes from the device
    uint32_t lost = 0;          // messages missed (gaps in seq)
    uint32_t sent = 0;          // bytes sent to the bridge
    uint32_t refused = 0;       // bytes write() couldn't queue
    uint32_t credits = 0;       // Credit messages accepted
    uint32_t staleCredits = 0;  // Credit for messages not sent in this session
  };

  // `tx` holds written bytes until the bridge has room for them.
  SerialLink(uint8_t bridge, uint8_t port, uint8_t *tx, uint16_t txCap)
      : fBridge(bridge), fPort(port), fTx(tx, txCap) {}

  void setReceiver(Receiver r, void *ctx) {
    fReceiver = r;
    fReceiverCtx = ctx;
  }
  // Asks the bridge to set the port's baud rate (0: unchanged) and
  // serial::kFormat*, making this node its host. Starts a new session:
  // nothing is sent until the bridge's first Credit. Bytes still queued are
  // kept. Returns 0 (and no callback) if not sent: not added to a
  // SerialHost, one already pending, or the Client refused.
  CallHandle configure(uint32_t baud, uint8_t format, ConfigureCallback cb, void *ctx);

  // Queues bytes for the device; returns how many fit.
  uint16_t write(const uint8_t *data, uint16_t len);

  // True after the bridge accepted configure(), until it goes offline or
  // restarts.
  bool configured() const { return fConfigured; }
  uint8_t bridge() const { return fBridge; }
  uint8_t port() const { return fPort; }
  uint16_t queued() const { return fTx.size(); }   // held for credit
  uint16_t allowance() const;                      // bytes the bridge can take now
  const Stats &stats() const { return fStats; }

private:
  friend class SerialHostBase;

  void newSession();
  void lostBridge();
  void onData(const uint8_t *data, uint8_t len, uint8_t seq);
  void onCredit(uint8_t nextSeq, uint16_t window);
  static void onConfigured(void *ctx, Node &node, CallStatus status, const CanardRxTransfer *t);

  uint8_t fBridge;
  uint8_t fPort;
  ByteRing fTx;
  Node *fNode = nullptr;
  Receiver fReceiver = nullptr;
  void *fReceiverCtx = nullptr;
  ConfigureCallback fConfigureCb = nullptr;
  void *fConfigureCtx = nullptr;
  CallHandle fConfiguring = 0;
  bool fConfigured = false;

  uint8_t fSendSeq = 0;         // next Data seq to the bridge
  uint8_t fExpectSeq = 0;       // next Data seq from the bridge
  uint8_t fAckSeq = 0;          // the bridge's next_seq
  uint16_t fWindow = 0;         // bytes it could take beyond fAckSeq
  uint8_t fSentLen[256] = {};   // bytes in each Data message, by seq
  Stats fStats;
};

// Routes Data and Credit to its links and answers for them. All the logic is
// here; the tables are the caller's. Use StaticSerialHost<Links, InfoSlots>
// (or SerialHost, with 4 of each), which holds them.
class SerialHostBase {
public:
  // Runs exactly once per sent request. `info` is the answer, valid only
  // during the call; null unless status is kOk and the answer decoded (one
  // that didn't is counted in stats().malformed).
  typedef void (*PortInfoCallback)(void *ctx, CallStatus status, const SerialPortInfo *info);

  struct Stats {
    uint32_t sendFailed = 0;    // broadcasts the node refused (retried)
    uint32_t poolWaits = 0;     // Data held back to keep serial::kPoolReserve free
    uint32_t pinFailed = 0;     // a bridge couldn't be pinned (Node::maxPins() taken)
    uint32_t malformed = 0;     // GetPortInfo answers that didn't decode
  };

  // One requestPortInfo() call waiting for its answer. Storage only.
  struct InfoSlot {
    SerialHostBase *owner = nullptr;
    PortInfoCallback cb = nullptr;
    void *ctx = nullptr;
    bool used = false;
  };

  // Registers Data, Credit and a node listener. Call once at boot, before
  // start(). False if a table is full.
  bool attach(Node &node);
  // Adds a link (after attach) and pins its bridge in the node table
  // (Node::pin), so the host always notices the bridge going offline. False
  // when full or its bridge and port are taken. A bridge that can't be
  // pinned (the node's pins are all taken) is still added, and counted in
  // stats().pinFailed.
  bool add(SerialLink &link);
  // Drops a link (it can be added again later). A Configure still waiting is
  // cancelled: its callback runs with kCancelled. The bridge is unpinned
  // unless another link here goes to it. Pins aren't counted, so a pin on
  // that node taken by other code goes too. False if the link isn't here.
  bool remove(SerialLink &link);
  // Sends queued bytes within each link's credit. Call every loop.
  void tick(uint32_t nowMs);

  // Asks `bridge` for port `port`'s label, profile and line settings (after
  // attach). The bridge needn't have a link here: ask any node that
  // identifies as a bridge. A read, so it is tried twice. Returns 0 (and no
  // callback) if not sent: not attached, every slot busy, or the Client
  // refused.
  CallHandle requestPortInfo(uint8_t bridge, uint8_t port, PortInfoCallback cb, void *ctx);

  uint8_t links() const { return fCount; }
  uint8_t maxLinks() const { return fMaxLinks; }
  uint8_t infoSlots() const { return fMaxInfo; }
  const Stats &stats() const { return fStats; }

protected:
  struct Storage {
    SerialLink **links;         // maxLinks pointers, null
    uint8_t maxLinks;
    InfoSlot *info;             // maxInfo slots
    uint8_t maxInfo;
  };
  explicit SerialHostBase(const Storage &s)
      : fLinks(s.links), fMaxLinks(s.maxLinks), fInfoSlots(s.info), fMaxInfo(s.maxInfo) {}

private:
  static void onData(void *ctx, Node &node, const CanardRxTransfer &t);
  static void onCredit(void *ctx, Node &node, const CanardRxTransfer &t);
  static void onNode(void *ctx, Node &node, const NodeInfo &info, NodeEvent ev);
  static void onPortInfo(void *ctx, Node &node, CallStatus status, const CanardRxTransfer *t);
  SerialLink *find(uint8_t bridge, uint8_t port) const;
  bool linksTo(uint8_t bridge) const;
  void send(SerialLink &link);

  Node *fNode = nullptr;
  SerialLink **fLinks;
  uint8_t fMaxLinks;
  InfoSlot *fInfoSlots;
  uint8_t fMaxInfo;
  uint8_t fCount = 0;
  uint8_t fDataTid = 0;
  Stats fStats;
};

namespace detail {
// The tables, in a base listed before SerialHostBase so they are built
// before its constructor takes their addresses.
template <uint8_t MaxLinks, uint8_t InfoSlots>
struct StaticSerialHostArrays {
  SerialLink *linkTable[MaxLinks] = {};
  SerialHostBase::InfoSlot infoTable[InfoSlots];
};
}  // namespace detail

// A SerialHost with room for MaxLinks links (one per bridged port it hosts)
// and InfoSlots requestPortInfo() calls in flight, all inside the object.
// Each link pins its bridge, so give the node at least as many pins
// (StaticNode's MaxPins) as bridges.
template <uint8_t MaxLinks, uint8_t InfoSlots = 4>
class StaticSerialHost : private detail::StaticSerialHostArrays<MaxLinks, InfoSlots>, public SerialHostBase {
  static_assert(MaxLinks > 0 && InfoSlots > 0, "need at least one of each");
  typedef detail::StaticSerialHostArrays<MaxLinks, InfoSlots> Arrays;

public:
  static constexpr uint8_t kMaxLinks = MaxLinks;
  // The node's Client must also have a free slot for each.
  static constexpr uint8_t kInfoSlots = InfoSlots;

  StaticSerialHost() : Arrays(), SerialHostBase(storage(*this)) {}

private:
  static Storage storage(Arrays &a) {
    Storage s;
    s.links = a.linkTable;
    s.maxLinks = MaxLinks;
    s.info = a.infoTable;
    s.maxInfo = InfoSlots;
    return s;
  }
};

// Four links and four info slots: a small board, or one bridge's worth.
typedef StaticSerialHost<4, 4> SerialHost;
// Amidala: one link per port of every bridge in the 70-99 block.
typedef StaticSerialHost<32, 8> AmidalaSerialHost;

}  // namespace punder_can
