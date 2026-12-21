// node.cpp -- see node.h.
#include "punder_can/node.h"

#include <string.h>

#include <uavcan.protocol.GetNodeInfo.h>
#include <uavcan.protocol.NodeStatus.h>

namespace punder_can {

constexpr uint32_t Node::kStatusPeriodMs;
constexpr uint32_t Node::kListenMs;
constexpr uint32_t Node::kOfflineMs;
constexpr uint8_t Node::kInfoTries;
constexpr uint32_t Node::kInfoTimeoutMs;
constexpr uint32_t Node::kAskStepMs;
constexpr uint8_t Node::kAskSteps;

namespace {

// DroneCAN v0 CAN ID layout: priority (5 bits), then for a message its type
// ID (16 bits) and a 0 service bit, then the source node ID (7 bits).
uint8_t frameSource(uint32_t id) { return (uint8_t)(id & 0x7Fu); }
bool frameIsService(uint32_t id) { return (id & 0x80u) != 0; }
uint16_t frameMessageType(uint32_t id) { return (uint16_t)((id >> 8) & 0xFFFFu); }

constexpr uint8_t kTailStart = 0x80;
constexpr uint8_t kTailEnd = 0x40;

bool isNodeStatus(uint32_t id) {
  return !frameIsService(id) && frameMessageType(id) == UAVCAN_PROTOCOL_NODESTATUS_ID;
}

bool isSingleFrame(const CanardCANFrame &frame) {
  return frame.data_len >= 1 &&
         (frame.data[frame.data_len - 1] & (kTailStart | kTailEnd)) == (kTailStart | kTailEnd);
}

// A NodeStatus is always one frame: 7 bytes and a tail byte that starts and
// ends the transfer.
bool isWholeNodeStatus(const CanardCANFrame &frame) {
  return frame.data_len == UAVCAN_PROTOCOL_NODESTATUS_MAX_SIZE + 1 && isSingleFrame(frame);
}

// A service frame: priority (5 bits), service type ID (8), request bit,
// destination node ID (7), service bit, source node ID (7).
uint8_t frameServiceType(uint32_t id) { return (uint8_t)((id >> 16) & 0xFFu); }
bool frameIsRequest(uint32_t id) { return (id & 0x8000u) != 0; }
uint8_t frameDest(uint32_t id) { return (uint8_t)((id >> 8) & 0x7Fu); }
uint8_t framePriority(uint32_t id) { return (uint8_t)((id >> 24) & 0x1Fu); }

bool isNodeInfoRequest(uint32_t id) {
  return frameIsService(id) && frameIsRequest(id) && frameServiceType(id) == UAVCAN_PROTOCOL_GETNODEINFO_ID;
}

// libcanard memcpy()s the payload even when it is empty, and memcpy from a
// null pointer is undefined even for 0 bytes (GCC's UBSan stops on it). An
// empty payload is passed as this instead.
const uint8_t kNoPayload[1] = {0};
const uint8_t *orEmpty(const uint8_t *payload) { return payload ? payload : kNoPayload; }

}  // namespace

Node::Node(const Storage &s)
    : fPool(s.pool),
      fPoolSize(s.poolSize),
      fSlots(s.slots),
      fMaxNodes(s.maxNodes),
      fSubs(s.subs),
      fMaxSubs(s.maxSubs),
      fListeners(s.listeners),
      fMaxListeners(s.maxListeners),
      fPins(s.pins),
      fMaxPins(s.maxPins),
      fCanard(),
      fClient(*this, s.client) {}

// ---- Lifecycle -----------------------------------------------------------------

bool Node::start(uint8_t nodeId, CanBus *bus, uint32_t nowMs) {
  stop();
  if (!bus || nodeId < CANARD_MIN_NODE_ID || nodeId > 125) return false;
  canardInit(&fCanard, fPool, fPoolSize, onTransfer, shouldAccept, this);
  canardSetLocalNodeID(&fCanard, nodeId);
  fBus = bus;
  fNodeId = nodeId;
  fState = State::kListening;
  fStartMs = nowMs;
  fNowMs = nowMs;
  fClock.reset(nowMs);
  fStatusTid = 0;
  fLastStatusMs = 0;
  fLastCleanupMs = nowMs;
  fStatusSent = false;
  return true;
}

void Node::stop() {
  // Off first, so callbacks run by the cancels below can't send.
  fState = State::kOff;
  fClient.reset();
  for (uint8_t i = 0; i < fMaxNodes; i++) fSlots[i] = detail::NodeSlot();
  fBus = nullptr;
}

Node::PoolStats Node::poolStats() const {
  CanardPoolAllocatorStatistics s = canardGetPoolAllocatorStatistics(const_cast<CanardInstance *>(&fCanard));
  PoolStats p;
  p.capacity = s.capacity_blocks;
  p.used = s.current_usage_blocks;
  p.peak = s.peak_usage_blocks;
  return p;
}

uint16_t Node::poolFree() const {
  PoolStats p = poolStats();
  return (uint16_t)(p.capacity - p.used);
}

// One frame holds 7 payload bytes plus the tail byte; a multi-frame
// transfer adds a 2-byte CRC.
uint16_t Node::framesFor(uint16_t payloadLen) {
  if (payloadLen <= 7) return 1;
  return (uint16_t)((payloadLen + 2 + 6) / 7);
}

uint32_t Node::uptimeS() const {
  if (fState == State::kOff) return 0;
  return (uint32_t)((fClock.now() - 1) / 1000000u);
}

// ---- The loop --------------------------------------------------------------------

void Node::onFrame(const CanardCANFrame &frame, uint32_t nowMs) {
  if (fState == State::kOff) return;
  fNowMs = nowMs;
  uint64_t usec = fClock.advance(nowMs);
  if (!(frame.id & CANARD_CAN_FRAME_EFF)) return;  // DroneCAN uses 29-bit IDs only
  if (ownFrame(frame)) return;
  uint32_t id = frame.id & CANARD_CAN_EXT_ID_MASK;
  if (isNodeStatus(id)) {
    onNodeStatusFrame(frame);
    flush();
    return;
  }
  if (isNodeInfoRequest(id) && frameDest(id) == fNodeId) {
    onNodeInfoRequestFrame(frame);
    flush();
    return;
  }
  if (canardHandleRxFrame(&fCanard, &frame, usec) == -CANARD_ERROR_OUT_OF_MEMORY) fStats.rxOutOfMemory++;
  flush();
}

void Node::tick(uint32_t nowMs) {
  if (fState == State::kOff) return;
  fNowMs = nowMs;
  fClock.advance(nowMs);
  if (fState == State::kListening && (uint32_t)(nowMs - fStartMs) >= kListenMs) fState = State::kOnline;
  if (fState == State::kOnline && (!fStatusSent || (uint32_t)(nowMs - fLastStatusMs) >= kStatusPeriodMs)) {
    fStatusSent = true;
    fLastStatusMs = nowMs;
    publishStatus();
  }
  if ((uint32_t)(nowMs - fLastCleanupMs) >= 1000) {
    fLastCleanupMs = nowMs;
    canardCleanupStaleTransfers(&fCanard, fClock.now());
  }
  fClient.tick(nowMs);
  tickNodes();
  flush();
}

// A frame carrying our own source ID: either another node with our ID, or
// one of ours handed back by a bridge. Only a NodeStatus with a different
// uptime proves a conflict (an echo carries ours); before we have sent
// anything, any NodeStatus does. Never passed on to libcanard.
bool Node::ownFrame(const CanardCANFrame &frame) {
  uint32_t id = frame.id & CANARD_CAN_EXT_ID_MASK;
  if (frameSource(id) != fNodeId) return false;
  bool status = isNodeStatus(id) && isWholeNodeStatus(frame);
  if (status && fState != State::kIdConflict) {
    uint32_t uptime = (uint32_t)frame.data[0] | (uint32_t)frame.data[1] << 8 | (uint32_t)frame.data[2] << 16 |
                      (uint32_t)frame.data[3] << 24;
    uint32_t ours = uptimeS();
    uint32_t diff = uptime > ours ? uptime - ours : ours - uptime;
    if (fState == State::kListening || diff > 1) {
      conflict();
      return true;
    }
  }
  fStats.ownIdEchoes++;
  return true;
}

void Node::conflict() {
  fState = State::kIdConflict;
  fStats.idConflicts++;
  fClient.cancelAll();
}

// ---- Sending ---------------------------------------------------------------------

bool Node::broadcast(uint64_t signature, uint16_t dataTypeId, uint8_t *transferId, uint8_t priority,
                     const uint8_t *payload, uint16_t len) {
  if (!canSend()) return false;
  if (canardBroadcast(&fCanard, signature, dataTypeId, transferId, priority, orEmpty(payload), len) < 0) {
    fStats.txQueueFull++;
    return false;
  }
  flush();
  return true;
}

bool Node::respond(const CanardRxTransfer &request, uint64_t signature, const uint8_t *payload, uint16_t len) {
  if (!canSend()) return false;
  uint8_t tid = request.transfer_id;
  if (canardRequestOrRespond(&fCanard, request.source_node_id, signature, (uint8_t)request.data_type_id, &tid,
                             request.priority, CanardResponse, orEmpty(payload), len) < 0) {
    fStats.txQueueFull++;
    return false;
  }
  flush();
  return true;
}

bool Node::queueRequest(const CallSpec &spec, uint8_t *tid, const uint8_t *payload, uint16_t len) {
  if (canardRequestOrRespond(&fCanard, spec.dest, spec.signature, spec.serviceId, tid, spec.priority,
                             CanardRequest, orEmpty(payload), len) < 0) {
    fStats.txQueueFull++;
    return false;
  }
  flush();
  return true;
}

// Moves queued frames to the bus until it won't take more.
void Node::flush() {
  if (!canSend() || !fBus) return;
  for (const CanardCANFrame *f; (f = canardPeekTxQueue(&fCanard)) != nullptr;) {
    if (!fBus->send(*f)) {
      fStats.busRefused++;
      return;
    }
    canardPopTxQueue(&fCanard);
  }
}

// ---- Registration ----------------------------------------------------------------

bool Node::subscribe(const Subscription &s) {
  if (!s.handler || fSubCount >= fMaxSubs) return false;
  fSubs[fSubCount++] = s;
  return true;
}

bool Node::listen(const NodeListener &l) {
  if (!l.onEvent || fListenerCount >= fMaxListeners) return false;
  fListeners[fListenerCount++] = l;
  return true;
}

const Subscription *Node::subscription(CanardTransferType type, uint16_t dataTypeId) const {
  for (uint8_t i = 0; i < fSubCount; i++) {
    if (fSubs[i].type == type && fSubs[i].dataTypeId == dataTypeId) return &fSubs[i];
  }
  return nullptr;
}

// ---- Receiving -------------------------------------------------------------------

bool Node::shouldAccept(const CanardInstance *ins, uint64_t *signature, uint16_t dataTypeId,
                        CanardTransferType type, uint8_t source) {
  const Node *self = static_cast<const Node *>(canardGetUserReference(const_cast<CanardInstance *>(ins)));
  return self->accept(signature, dataTypeId, type, source);
}

bool Node::accept(uint64_t *signature, uint16_t dataTypeId, CanardTransferType type, uint8_t source) const {
  if (type == CanardTransferTypeResponse) return fClient.expects(source, dataTypeId, signature);
  const Subscription *s = subscription(type, dataTypeId);
  if (!s) return false;
  if (s->acceptFrom && !s->acceptFrom(s->ctx, *this, source)) return false;
  *signature = s->signature;
  return true;
}

void Node::onTransfer(CanardInstance *ins, CanardRxTransfer *t) {
  static_cast<Node *>(canardGetUserReference(ins))->handle(*t);
}

void Node::handle(const CanardRxTransfer &t) {
  fStats.rxTransfers++;
  if (detail::NodeSlot *s = slot(t.source_node_id)) seen(*s);
  if (t.transfer_type == CanardTransferTypeResponse) {
    fClient.onResponse(t);
    return;
  }
  const Subscription *s = subscription((CanardTransferType)t.transfer_type, t.data_type_id);
  if (s) s->handler(s->ctx, *this, t);
}

// ---- Own status ------------------------------------------------------------------

void Node::publishStatus() {
  uavcan_protocol_NodeStatus msg;
  memset(&msg, 0, sizeof(msg));
  msg.uptime_sec = uptimeS();
  msg.health = fHealth;
  msg.mode = fMode;
  msg.vendor_specific_status_code = fVendorStatus;
  uint8_t buf[UAVCAN_PROTOCOL_NODESTATUS_MAX_SIZE];
  uint32_t len = uavcan_protocol_NodeStatus_encode(&msg, buf);
  broadcast(UAVCAN_PROTOCOL_NODESTATUS_SIGNATURE, UAVCAN_PROTOCOL_NODESTATUS_ID, &fStatusTid,
            CANARD_TRANSFER_PRIORITY_LOW, buf, (uint16_t)len);
}

void Node::answerNodeInfo(const CanardRxTransfer &t) {
  if (!canSend()) return;
  uavcan_protocol_GetNodeInfoResponse res;
  memset(&res, 0, sizeof(res));
  res.status.uptime_sec = uptimeS();
  res.status.health = fHealth;
  res.status.mode = fMode;
  res.status.vendor_specific_status_code = fVendorStatus;
  res.software_version.major = fIdentity.swMajor;
  res.software_version.minor = fIdentity.swMinor;
  if (fIdentity.vcsCommit) {
    res.software_version.optional_field_flags = UAVCAN_PROTOCOL_SOFTWAREVERSION_OPTIONAL_FIELD_FLAG_VCS_COMMIT;
    res.software_version.vcs_commit = fIdentity.vcsCommit;
  }
  res.hardware_version.major = fIdentity.hwMajor;
  res.hardware_version.minor = fIdentity.hwMinor;
  memcpy(res.hardware_version.unique_id, fIdentity.uniqueId, sizeof(res.hardware_version.unique_id));
  size_t len = fIdentity.name ? strlen(fIdentity.name) : 0;
  if (len > sizeof(res.name.data)) len = sizeof(res.name.data);
  res.name.len = (uint8_t)len;
  if (len) memcpy(res.name.data, fIdentity.name, len);
  uint8_t buf[UAVCAN_PROTOCOL_GETNODEINFO_RESPONSE_MAX_SIZE];
  uint32_t size = uavcan_protocol_GetNodeInfoResponse_encode(&res, buf);
  respond(t, UAVCAN_PROTOCOL_GETNODEINFO_SIGNATURE, buf, (uint16_t)size);
}

// ---- Node table ------------------------------------------------------------------

detail::NodeSlot *Node::slot(uint8_t id) {
  if (id == 0) return nullptr;
  for (uint8_t i = 0; i < fMaxNodes; i++) {
    if (fSlots[i].info.id == id) return &fSlots[i];
  }
  return nullptr;
}

const NodeInfo *Node::find(uint8_t id) const {
  if (id == 0) return nullptr;
  for (uint8_t i = 0; i < fMaxNodes; i++) {
    if (fSlots[i].info.id == id) return &fSlots[i].info;
  }
  return nullptr;
}

const NodeInfo *Node::findByName(const char *name, uint8_t after) const {
  const NodeInfo *best = nullptr;
  for (uint8_t i = 0; i < fMaxNodes; i++) {
    const NodeInfo &n = fSlots[i].info;
    if (n.id <= after || !n.online || n.info != NodeInfo::Info::kKnown || strcmp(n.name, name) != 0) continue;
    if (!best || n.id < best->id) best = &n;
  }
  return best;
}

// A free slot, or the one whose node has been offline longest. A node that
// is online is never evicted.
bool Node::pin(uint8_t id) {
  if (id == 0 || id > CANARD_MAX_NODE_ID) return false;
  if (pinned(id)) return true;
  for (uint8_t i = 0; i < fMaxPins; i++) {
    if (fPins[i] == 0) {
      fPins[i] = id;
      return true;
    }
  }
  return false;
}

void Node::unpin(uint8_t id) {
  for (uint8_t i = 0; i < fMaxPins; i++) {
    if (fPins[i] == id) fPins[i] = 0;
  }
}

bool Node::pinned(uint8_t id) const {
  if (id == 0) return false;
  for (uint8_t i = 0; i < fMaxPins; i++) {
    if (fPins[i] == id) return true;
  }
  return false;
}

// Row a was heard from less recently than row b (or there is no b).
static bool olderThan(const detail::NodeSlot &a, const detail::NodeSlot *b, uint32_t now) {
  return !b || (uint32_t)(now - a.info.lastSeenMs) > (uint32_t)(now - b->info.lastSeenMs);
}

detail::NodeSlot *Node::addSlot(uint8_t id) {
  detail::NodeSlot *pick = nullptr;
  for (uint8_t i = 0; i < fMaxNodes; i++) {
    detail::NodeSlot &s = fSlots[i];
    if (s.info.id == 0) { pick = &s; break; }
    if (s.info.online || pinned(s.info.id)) continue;
    if (olderThan(s, pick, fNowMs)) pick = &s;
  }
  if (!pick && pinned(id)) {
    // Full of online nodes: a pinned one takes the quietest unpinned row.
    for (uint8_t i = 0; i < fMaxNodes; i++) {
      detail::NodeSlot &s = fSlots[i];
      if (!pinned(s.info.id) && olderThan(s, pick, fNowMs)) pick = &s;
    }
    if (pick) {
      fStats.evicted++;
      if (pick->info.online) {
        pick->info.online = false;
        emit(pick->info, NodeEvent::kOffline);
      }
    }
  }
  if (!pick) return nullptr;
  if (pick->infoCall) fClient.cancel(pick->infoCall);
  *pick = detail::NodeSlot();
  pick->info.id = id;
  return pick;
}

// NodeStatus never reaches libcanard. libcanard keeps a receive state for
// every (type, source) whose transfer it accepts and frees it only after 2 s
// of silence, so NodeStatus (1 Hz from every node) would hold one pool block
// per node on the bus for good: on a full bus, more than a SmallNode or
// BridgeNode has. A NodeStatus is one frame, and a repeat of one only
// refreshes the same row, so libcanard's transfer-ID checks aren't needed. A
// frame that isn't a whole NodeStatus, or comes from an anonymous node, is
// dropped.
void Node::onNodeStatusFrame(const CanardCANFrame &frame) {
  uint8_t source = frameSource(frame.id & CANARD_CAN_EXT_ID_MASK);
  if (source == 0 || !isWholeNodeStatus(frame)) return;
  CanardRxTransfer t = {};
  t.payload_head = frame.data;
  t.payload_len = UAVCAN_PROTOCOL_NODESTATUS_MAX_SIZE;
  t.data_type_id = UAVCAN_PROTOCOL_NODESTATUS_ID;
  t.transfer_type = CanardTransferTypeBroadcast;
  t.source_node_id = source;
  uavcan_protocol_NodeStatus msg;
  if (uavcan_protocol_NodeStatus_decode(&t, &msg)) return;
  fStats.rxTransfers++;
  onNodeStatus(source, msg);
}

// GetNodeInfo requests to us skip libcanard too, for the same reason: every
// node that hears us asks, and each asker would hold a receive state here for
// 2 s or more. That's 45 pool blocks when a full bus starts together, more
// than a SmallNode has. The request is empty, so always one frame (a tail
// byte that starts and ends the transfer), and answering a repeat twice does
// no harm. Anything else is dropped.
void Node::onNodeInfoRequestFrame(const CanardCANFrame &frame) {
  uint32_t id = frame.id & CANARD_CAN_EXT_ID_MASK;
  if (frame.data_len != 1 || !isSingleFrame(frame)) return;
  CanardRxTransfer t = {};
  t.payload_head = frame.data;
  t.data_type_id = UAVCAN_PROTOCOL_GETNODEINFO_ID;
  t.transfer_type = CanardTransferTypeRequest;
  t.transfer_id = (uint8_t)(frame.data[0] & 0x1Fu);
  t.priority = framePriority(id);
  t.source_node_id = frameSource(id);
  fStats.rxTransfers++;
  if (detail::NodeSlot *s = slot(t.source_node_id)) seen(*s);
  answerNodeInfo(t);
}

void Node::onNodeStatus(uint8_t source, const uavcan_protocol_NodeStatus &msg) {
  detail::NodeSlot *s = slot(source);
  bool appeared = false, restarted = false, back = false;
  if (!s) {
    s = addSlot(source);
    if (!s) {
      fStats.tableFull++;
      return;
    }
    appeared = true;
    wantInfo(*s);
  } else {
    restarted = msg.uptime_sec < s->info.uptimeS;
    back = !s->info.online;
  }
  NodeInfo &n = s->info;
  n.health = msg.health;
  n.mode = msg.mode;
  n.vendorStatus = msg.vendor_specific_status_code;
  n.uptimeS = msg.uptime_sec;
  n.lastSeenMs = fNowMs;
  n.online = true;
  if (appeared) {
    emit(n, NodeEvent::kAppeared);
  } else if (restarted) {
    askAgain(*s);
    emit(n, NodeEvent::kRestarted);
  } else if (back) {
    askAgain(*s);
    emit(n, NodeEvent::kBackOnline);
  }
  emit(n, NodeEvent::kStatus);
}

// Any other transfer from a node in the table.
void Node::seen(detail::NodeSlot &s) {
  s.info.lastSeenMs = fNowMs;
  if (s.info.online) return;
  s.info.online = true;
  askAgain(s);
  emit(s.info, NodeEvent::kBackOnline);
}

// After a restart or a return: ask GetNodeInfo again, keeping a known
// identity until the answer (a filter on the name must still pass the node's
// first messages). A node that never answered may have been reflashed.
void Node::askAgain(detail::NodeSlot &s) {
  if (s.infoCall) fClient.cancel(s.infoCall);
  if (s.info.info == NodeInfo::Info::kKnown) s.info.refreshing = true;
  else s.info.info = NodeInfo::Info::kUnknown;
  wantInfo(s);
  s.infoTries = 0;
}

void Node::wantInfo(detail::NodeSlot &s) {
  s.ask = true;
  s.askAtMs = fNowMs + askDelayMs();
}

void Node::tickNodes() {
  for (uint8_t i = 0; i < fMaxNodes; i++) {
    detail::NodeSlot &s = fSlots[i];
    if (s.info.id == 0) continue;
    if (s.info.online && (uint32_t)(fNowMs - s.info.lastSeenMs) >= kOfflineMs) {
      s.info.online = false;
      emit(s.info, NodeEvent::kOffline);
    }
    if (s.ask && !s.infoCall && s.info.online && canSend() && (int32_t)(fNowMs - s.askAtMs) >= 0) ask(s);
  }
}

// One GetNodeInfo try. One that can't be queued isn't counted: tickNodes()
// tries again next time.
void Node::ask(detail::NodeSlot &s) {
  CallSpec spec;
  spec.dest = s.info.id;
  spec.serviceId = UAVCAN_PROTOCOL_GETNODEINFO_ID;
  spec.signature = UAVCAN_PROTOCOL_GETNODEINFO_SIGNATURE;
  spec.timeoutMs = kInfoTimeoutMs;
  CallHandle h = fClient.call(spec, nullptr, 0, onNodeInfo, &s);
  if (!h) return;
  s.infoCall = h;
  if (s.info.info == NodeInfo::Info::kUnknown) s.info.info = NodeInfo::Info::kAsking;
}

void Node::onNodeInfo(void *ctx, Node &node, CallStatus status, const CanardRxTransfer *t) {
  detail::NodeSlot &s = *static_cast<detail::NodeSlot *>(ctx);
  s.infoCall = 0;
  if (status == CallStatus::kCancelled) return;
  NodeInfo &n = s.info;
  if (status == CallStatus::kOk) {
    uavcan_protocol_GetNodeInfoResponse res;
    if (!uavcan_protocol_GetNodeInfoResponse_decode(t, &res)) {
      uint8_t len = res.name.len < sizeof(n.name) - 1 ? res.name.len : (uint8_t)(sizeof(n.name) - 1);
      memcpy(n.name, res.name.data, len);
      n.name[len] = '\0';
      memcpy(n.uniqueId, res.hardware_version.unique_id, sizeof(n.uniqueId));
      n.swMajor = res.software_version.major;
      n.swMinor = res.software_version.minor;
      n.vcsCommit = (res.software_version.optional_field_flags &
                     UAVCAN_PROTOCOL_SOFTWAREVERSION_OPTIONAL_FIELD_FLAG_VCS_COMMIT)
                        ? res.software_version.vcs_commit
                        : 0;
      n.hwMajor = res.hardware_version.major;
      n.hwMinor = res.hardware_version.minor;
      n.info = NodeInfo::Info::kKnown;
      n.refreshing = false;
      s.ask = false;
      s.infoTries = 0;
      node.emit(n, NodeEvent::kIdentified);
      return;
    }
    // An answer that doesn't decode counts as no answer.
  }
  if (++s.infoTries < kInfoTries) return;  // tickNodes() asks again
  uint8_t id = n.id;
  bool online = n.online;
  uint32_t lastSeen = n.lastSeenMs;
  uint8_t health = n.health, mode = n.mode;
  uint16_t vendor = n.vendorStatus;
  uint32_t uptime = n.uptimeS;
  n = NodeInfo();
  n.id = id;
  n.online = online;
  n.lastSeenMs = lastSeen;
  n.health = health;
  n.mode = mode;
  n.vendorStatus = vendor;
  n.uptimeS = uptime;
  n.info = NodeInfo::Info::kNone;
  s.ask = false;
  s.infoTries = 0;
  node.emit(n, NodeEvent::kNoInfo);
}

void Node::emit(const NodeInfo &info, NodeEvent ev) {
  for (uint8_t i = 0; i < fListenerCount; i++) fListeners[i].onEvent(fListeners[i].ctx, *this, info, ev);
}

}  // namespace punder_can
