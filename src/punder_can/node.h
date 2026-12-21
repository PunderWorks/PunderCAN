// node.h
// A DroneCAN node: one libcanard instance, NodeStatus, the GetNodeInfo
// server, a table of the other nodes on the bus with discovery, request
// calls (Client) and subscription routing. No Arduino, no MCU headers, no
// heap: storage comes from StaticNode (static_node.h). The firmware hands
// every received frame to onFrame() and calls tick() every loop; CanBus is
// all it needs to send.
//
// docs/design.md ("Node core") has the behaviour in full.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include <canard.h>

#include "punder_can/client.h"
#include "punder_can/types.h"
#include "punder_can/usec_clock.h"

struct uavcan_protocol_NodeStatus;

namespace punder_can {

namespace detail {
// A node-table row plus the discovery state behind it.
struct NodeSlot {
  NodeInfo info;
  uint8_t infoTries = 0;      // unanswered GetNodeInfo requests so far
  CallHandle infoCall = 0;    // the GetNodeInfo in flight, or 0
  bool ask = false;           // GetNodeInfo wanted
  uint32_t askAtMs = 0;       // not before this time (see Node::askDelayMs())
};
}  // namespace detail

class Node {
public:
  enum class State : uint8_t { kOff, kListening, kOnline, kIdConflict };

  static constexpr uint32_t kStatusPeriodMs = 1000;
  static constexpr uint32_t kListenMs = 1500;
  static constexpr uint32_t kOfflineMs = 3000;
  static constexpr uint8_t kInfoTries = 3;
  static constexpr uint32_t kInfoTimeoutMs = 1000;
  // A node waits askDelayMs() before asking GetNodeInfo of a node that
  // appeared, restarted or came back: (own ID % kAskSteps) * kAskStepMs.
  static constexpr uint32_t kAskStepMs = 25;
  static constexpr uint8_t kAskSteps = 64;
  // Pins a node holds unless its StaticNode asks for more (MaxPins).
  static constexpr uint8_t kDefaultPins = 4;

  struct Stats {
    uint32_t txQueueFull = 0;   // transfers libcanard couldn't queue (pool full)
    uint32_t busRefused = 0;    // times CanBus::send refused a frame (offered again later)
    uint32_t rxTransfers = 0;
    uint32_t rxOutOfMemory = 0; // frames dropped because the pool was full (their transfer is lost)
    uint32_t tableFull = 0;     // a new node found no free or offline slot
    uint32_t evicted = 0;       // nodes dropped from a full table to make room for a pinned one
    uint32_t idConflicts = 0;
    uint32_t ownIdEchoes = 0;   // frames with our source ID that weren't a conflict
  };

  Node(const Node &) = delete;
  Node &operator=(const Node &) = delete;
  virtual ~Node() {}

  void setIdentity(const Identity &id) { fIdentity = id; }
  const Identity &identity() const { return fIdentity; }

  // Joins the bus as nodeId (1-125): it listens for kListenMs, then goes
  // online unless another node uses the ID. Calling it again (e.g. with a new
  // ID) stops first. False, and off, for a bad ID or a null bus.
  bool start(uint8_t nodeId, CanBus *bus, uint32_t nowMs);
  // Leaves the bus. Forgets the node table, transfer IDs and pending calls
  // (their callbacks run with kCancelled); subscriptions and listeners stay.
  void stop();

  void onFrame(const CanardCANFrame &frame, uint32_t nowMs);
  void tick(uint32_t nowMs);

  // Registration, normally once at boot. False when its table is full or the
  // entry has no callback.
  bool subscribe(const Subscription &s);
  bool listen(const NodeListener &l);

  // Sending. False unless online, or when libcanard's pool is full.
  bool broadcast(uint64_t signature, uint16_t dataTypeId, uint8_t *transferId, uint8_t priority,
                 const uint8_t *payload, uint16_t len);
  bool respond(const CanardRxTransfer &request, uint64_t signature, const uint8_t *payload, uint16_t len);
  Client &client() { return fClient; }

  // This node's own status, published in NodeStatus and GetNodeInfo.
  void setHealth(uint8_t h) { fHealth = h; }
  void setMode(uint8_t m) { fMode = m; }
  void setVendorStatus(uint16_t v) { fVendorStatus = v; }
  uint8_t health() const { return fHealth; }
  uint8_t mode() const { return fMode; }

  State state() const { return fState; }
  uint8_t nodeId() const { return fState == State::kOff ? 0 : fNodeId; }
  uint32_t nowMs() const { return fNowMs; }
  uint32_t uptimeS() const;

  // Nodes this one must always track (its controller, a serial host):
  // when the table is full, a pinned node takes the row of the unpinned
  // node heard from least recently, whose listeners get kOffline; and an
  // unpinned newcomer never takes a pinned node's row. Pins outlive stop().
  // False for a bad ID or when maxPins() are pinned.
  bool pin(uint8_t id);
  void unpin(uint8_t id);
  bool pinned(uint8_t id) const;
  uint8_t maxPins() const { return fMaxPins; }
  // How long this node waits before asking GetNodeInfo of a node that
  // appeared, restarted or came back (0 to 1575 ms). Every node hears that
  // NodeStatus at the same moment, so without a wait a bus of nodes that
  // started together would all ask the same node at once, and it couldn't
  // queue that many replies. The wait comes from the node ID, so the asks
  // spread out, and stays the same for each retry.
  uint32_t askDelayMs() const { return (uint32_t)(fNodeId % kAskSteps) * kAskStepMs; }

  // The node table. nodeAt(i) for i < nodeCapacity(); a row with id 0 is free.
  const NodeInfo *find(uint8_t id) const;
  // The online, identified node with this name and the lowest ID above `after`.
  const NodeInfo *findByName(const char *name, uint8_t after = 0) const;
  uint8_t nodeCapacity() const { return fMaxNodes; }
  const NodeInfo &nodeAt(uint8_t i) const { return fSlots[i].info; }

  const Stats &stats() const { return fStats; }

  // libcanard's pool, in blocks of CANARD_MEM_BLOCK_SIZE (32) bytes: every
  // queued frame takes one, and so does each part of a multi-frame
  // transfer being received. Size PoolBytes from `peak` after a stress run.
  struct PoolStats {
    uint16_t capacity = 0;
    uint16_t used = 0;
    uint16_t peak = 0;
  };
  PoolStats poolStats() const;
  uint16_t poolFree() const;
  // Frames (and so tx pool blocks) a transfer of `payloadLen` bytes takes.
  static uint16_t framesFor(uint16_t payloadLen);

protected:
  struct Storage {
    uint8_t *pool;
    size_t poolSize;
    detail::NodeSlot *slots;
    uint8_t maxNodes;
    Subscription *subs;
    uint8_t maxSubs;
    NodeListener *listeners;
    uint8_t maxListeners;
    uint8_t *pins;              // maxPins node IDs, zeroed
    uint8_t maxPins;
    Client::Storage client;
  };
  explicit Node(const Storage &s);

private:
  friend class Client;

  bool canSend() const { return fState == State::kOnline; }
  bool queueRequest(const CallSpec &spec, uint8_t *tid, const uint8_t *payload, uint16_t len);
  void flush();
  bool ownFrame(const CanardCANFrame &frame);
  void conflict();

  // Receiving
  static bool shouldAccept(const CanardInstance *ins, uint64_t *signature, uint16_t dataTypeId,
                           CanardTransferType type, uint8_t source);
  static void onTransfer(CanardInstance *ins, CanardRxTransfer *t);
  bool accept(uint64_t *signature, uint16_t dataTypeId, CanardTransferType type, uint8_t source) const;
  void handle(const CanardRxTransfer &t);
  const Subscription *subscription(CanardTransferType type, uint16_t dataTypeId) const;

  // Own status
  void publishStatus();
  void answerNodeInfo(const CanardRxTransfer &t);

  // Node table
  detail::NodeSlot *slot(uint8_t id);
  detail::NodeSlot *addSlot(uint8_t id);
  void onNodeStatusFrame(const CanardCANFrame &frame);
  void onNodeInfoRequestFrame(const CanardCANFrame &frame);
  void onNodeStatus(uint8_t source, const uavcan_protocol_NodeStatus &msg);
  void seen(detail::NodeSlot &s);
  void askAgain(detail::NodeSlot &s);
  void wantInfo(detail::NodeSlot &s);
  void tickNodes();
  void ask(detail::NodeSlot &s);
  static void onNodeInfo(void *ctx, Node &node, CallStatus status, const CanardRxTransfer *t);
  void emit(const NodeInfo &info, NodeEvent ev);

  // Storage
  uint8_t *fPool;
  size_t fPoolSize;
  detail::NodeSlot *fSlots;
  uint8_t fMaxNodes;
  Subscription *fSubs;
  uint8_t fMaxSubs;
  uint8_t fSubCount = 0;
  NodeListener *fListeners;
  uint8_t fMaxListeners;
  uint8_t *fPins;
  uint8_t fMaxPins;
  uint8_t fListenerCount = 0;

  CanardInstance fCanard;
  Client fClient;
  CanBus *fBus = nullptr;
  Identity fIdentity;
  State fState = State::kOff;
  uint8_t fNodeId = 0;
  uint8_t fHealth = 0;
  uint8_t fMode = 0;
  uint16_t fVendorStatus = 0;
  uint8_t fStatusTid = 0;
  UsecClock fClock;
  uint32_t fStartMs = 0;
  uint32_t fNowMs = 0;
  uint32_t fLastStatusMs = 0;
  bool fStatusSent = false;     // since going online
  uint32_t fLastCleanupMs = 0;
  Stats fStats;
};

}  // namespace punder_can
