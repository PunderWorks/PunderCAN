// serial_link.cpp -- see serial_link.h.
#include "punder_can/serial_link.h"

#include <string.h>

#include <punderworks.serial.Configure.h>
#include <punderworks.serial.Credit.h>
#include <punderworks.serial.Data.h>

#include "punder_can/node.h"

namespace punder_can {

// Credits more than this many messages behind what was sent belong to an
// earlier session.
static constexpr uint8_t kMaxUnacked = 128;

// ---- SerialLink

CallHandle SerialLink::configure(uint32_t baud, uint8_t format, ConfigureCallback cb, void *ctx) {
  if (!fNode || fConfiguring) return 0;
  punderworks_serial_ConfigureRequest req;
  req.port = fPort;
  req.baud = baud;
  req.format = format;
  uint8_t buf[PUNDERWORKS_SERIAL_CONFIGURE_REQUEST_MAX_SIZE];
  uint32_t len = punderworks_serial_ConfigureRequest_encode(&req, buf);
  CallSpec spec;
  spec.dest = fBridge;
  spec.serviceId = PUNDERWORKS_SERIAL_CONFIGURE_ID;
  spec.signature = PUNDERWORKS_SERIAL_CONFIGURE_SIGNATURE;
  spec.priority = serial::kConfigurePriority;
  spec.tries = 1;  // a write: never resent
  spec.timeoutMs = 1000;
  // The bridge may send its first Credit before its answer arrives, so the
  // session starts now.
  newSession();
  fConfigured = false;
  fConfigureCb = cb;
  fConfigureCtx = ctx;
  fConfiguring = fNode->client().call(spec, buf, (uint16_t)len, onConfigured, this);
  return fConfiguring;
}

void SerialLink::onConfigured(void *ctx, Node &, CallStatus status, const CanardRxTransfer *t) {
  SerialLink &l = *static_cast<SerialLink *>(ctx);
  l.fConfiguring = 0;
  uint8_t result = 0;
  uint32_t baud = 0;
  if (status == CallStatus::kOk) {
    punderworks_serial_ConfigureResponse res;
    if (punderworks_serial_ConfigureResponse_decode(t, &res)) {
      result = serial::kResultBadFormat;  // can't tell; not configured
    } else {
      result = res.result;
      baud = res.baud;
    }
    l.fConfigured = result == serial::kResultOk;
  }
  if (l.fConfigureCb) l.fConfigureCb(l.fConfigureCtx, status, result, baud);
}

uint16_t SerialLink::write(const uint8_t *data, uint16_t len) {
  uint16_t n = fTx.push(data, len);
  fStats.refused += (uint32_t)(len - n);
  return n;
}

uint16_t SerialLink::allowance() const {
  uint32_t inFlight = 0;
  uint8_t unacked = (uint8_t)(fSendSeq - fAckSeq);
  if (unacked >= kMaxUnacked) return 0;  // keep seq unambiguous
  for (uint8_t i = 0; i < unacked; i++) inFlight += fSentLen[(uint8_t)(fAckSeq + i)];
  return fWindow > inFlight ? (uint16_t)(fWindow - inFlight) : 0;
}

void SerialLink::newSession() {
  fSendSeq = 0;
  fExpectSeq = 0;
  fAckSeq = 0;
  fWindow = 0;
}

void SerialLink::lostBridge() {
  fConfigured = false;
  fWindow = 0;
}

void SerialLink::onData(const uint8_t *data, uint8_t len, uint8_t seq) {
  fStats.lost += (uint8_t)(seq - fExpectSeq);
  fExpectSeq = (uint8_t)(seq + 1);
  fStats.received += len;
  if (fReceiver && len) fReceiver(fReceiverCtx, data, len);
}

void SerialLink::onCredit(uint8_t nextSeq, uint16_t window) {
  if ((uint8_t)(fSendSeq - nextSeq) > kMaxUnacked) {
    fStats.staleCredits++;
    return;
  }
  fAckSeq = nextSeq;
  fWindow = window;
  fStats.credits++;
}

// ---- SerialHost

bool SerialHost::attach(Node &node) {
  fNode = &node;
  Subscription data;
  data.type = CanardTransferTypeBroadcast;
  data.dataTypeId = PUNDERWORKS_SERIAL_DATA_ID;
  data.signature = PUNDERWORKS_SERIAL_DATA_SIGNATURE;
  data.handler = onData;
  data.ctx = this;
  Subscription credit = data;
  credit.dataTypeId = PUNDERWORKS_SERIAL_CREDIT_ID;
  credit.signature = PUNDERWORKS_SERIAL_CREDIT_SIGNATURE;
  credit.handler = onCredit;
  NodeListener l;
  l.onEvent = onNode;
  l.ctx = this;
  return node.subscribe(data) && node.subscribe(credit) && node.listen(l);
}

bool SerialHost::add(SerialLink &link) {
  if (!fNode || fCount >= kMaxLinks || find(link.bridge(), link.port())) return false;
  link.fNode = fNode;
  fLinks[fCount++] = &link;
  if (!fNode->pin(link.bridge())) fStats.pinFailed++;
  return true;
}

SerialLink *SerialHost::find(uint8_t bridge, uint8_t port) const {
  for (uint8_t i = 0; i < fCount; i++) {
    if (fLinks[i]->bridge() == bridge && fLinks[i]->port() == port) return fLinks[i];
  }
  return nullptr;
}

void SerialHost::onData(void *ctx, Node &node, const CanardRxTransfer &t) {
  SerialHost &h = *static_cast<SerialHost *>(ctx);
  punderworks_serial_Data msg;
  if (punderworks_serial_Data_decode(&t, &msg) || msg.peer != node.nodeId()) return;
  SerialLink *l = h.find(t.source_node_id, msg.port);
  if (l) l->onData(msg.data.data, msg.data.len, msg.seq);
}

void SerialHost::onCredit(void *ctx, Node &node, const CanardRxTransfer &t) {
  SerialHost &h = *static_cast<SerialHost *>(ctx);
  punderworks_serial_Credit msg;
  if (punderworks_serial_Credit_decode(&t, &msg) || msg.peer != node.nodeId()) return;
  SerialLink *l = h.find(t.source_node_id, msg.port);
  if (l) l->onCredit(msg.next_seq, msg.window);
}

void SerialHost::onNode(void *ctx, Node &, const NodeInfo &info, NodeEvent ev) {
  if (ev != NodeEvent::kOffline && ev != NodeEvent::kRestarted) return;
  SerialHost &h = *static_cast<SerialHost *>(ctx);
  for (uint8_t i = 0; i < h.fCount; i++) {
    if (h.fLinks[i]->bridge() == info.id) h.fLinks[i]->lostBridge();
  }
}

void SerialHost::send(SerialLink &l) {
  for (;;) {
    uint16_t n = l.allowance();
    if (n > l.fTx.size()) n = l.fTx.size();
    if (n > serial::kMaxData) n = serial::kMaxData;
    if (!n) return;
    punderworks_serial_Data msg;
    msg.peer = l.fBridge;
    msg.port = l.fPort;
    msg.seq = l.fSendSeq;
    msg.data.len = (uint8_t)l.fTx.peek(msg.data.data, n);
    uint8_t buf[PUNDERWORKS_SERIAL_DATA_MAX_SIZE];
    uint32_t len = punderworks_serial_Data_encode(&msg, buf);
    if (fNode->poolFree() < Node::framesFor((uint16_t)len) + serial::kPoolReserve) {
      fStats.poolWaits++;
      return;  // the bus is busy; send once frames drain
    }
    if (!fNode->broadcast(PUNDERWORKS_SERIAL_DATA_SIGNATURE, PUNDERWORKS_SERIAL_DATA_ID, &fDataTid,
                          serial::kDataPriority, buf, (uint16_t)len)) {
      fStats.sendFailed++;
      return;  // keep the bytes; try again next tick
    }
    l.fTx.drop(msg.data.len);
    l.fSentLen[l.fSendSeq] = msg.data.len;
    l.fSendSeq++;
    l.fStats.sent += msg.data.len;
  }
}

void SerialHost::tick(uint32_t) {
  for (uint8_t i = 0; i < fCount; i++) send(*fLinks[i]);
}

}  // namespace punder_can
