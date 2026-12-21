// serial_bridge.cpp -- see serial_bridge.h.
#include "punder_can/serial_bridge.h"

#include <string.h>

#include <punderworks.serial.Configure.h>
#include <punderworks.serial.Credit.h>
#include <punderworks.serial.Data.h>
#include <punderworks.serial.GetPortInfo.h>

#include "punder_can/node.h"

namespace punder_can {

static_assert(serial::kMaxData == sizeof(((punderworks_serial_Data *)0)->data.data), "Data size");
static_assert(serial::kMaxLabel == sizeof(((punderworks_serial_GetPortInfoResponse *)0)->label.data), "label size");
static_assert(serial::kProfileMaestro == PUNDERWORKS_SERIAL_GETPORTINFO_RESPONSE_PROFILE_MAESTRO, "profiles");
static_assert(serial::kProfileHcr == PUNDERWORKS_SERIAL_GETPORTINFO_RESPONSE_PROFILE_HCR, "profiles");
static_assert(serial::kResultNoPort == PUNDERWORKS_SERIAL_GETPORTINFO_RESPONSE_RESULT_NO_PORT, "results");

// ---- SerialBridgePort

uint16_t SerialBridgePort::onUartRx(const uint8_t *data, uint16_t len, uint32_t nowMs) {
  if (!fHost) {
    fStats.noHost += len;
    return 0;
  }
  uint16_t kept = fRx.push(data, len);
  fStats.rxFull += (uint32_t)(len - kept);
  if (kept) fLastRxMs = nowMs;
  return kept;
}

uint16_t SerialBridgePort::nextUartTx(uint8_t *out, uint16_t max) {
  uint16_t n = fTx.pop(out, max);
  fDrained = (uint16_t)(fDrained + n);
  return n;
}

bool SerialBridgePort::setInfo(uint8_t profile, const char *label) {
  if (!label) label = "";
  size_t n = 0;
  for (; label[n]; n++) {
    if (n >= serial::kMaxLabel || label[n] < 0x20 || label[n] > 0x7E) return false;
  }
  fProfile = profile;
  memcpy(fLabel, label, n);
  fLabel[n] = '\0';
  return true;
}

// A new host starts a new session: both directions from seq 0, nothing left
// over from the last host.
void SerialBridgePort::setHost(uint8_t host) {
  fHost = host;
  fSendSeq = 0;
  fExpectSeq = 0;
  fRx.clear();
  fTx.clear();
  fDrained = 0;
  fCreditDue = host != 0;
}

// ---- SerialBridge

bool SerialBridge::attach(Node &node) {
  fNode = &node;
  Subscription data;
  data.type = CanardTransferTypeBroadcast;
  data.dataTypeId = PUNDERWORKS_SERIAL_DATA_ID;
  data.signature = PUNDERWORKS_SERIAL_DATA_SIGNATURE;
  data.handler = onData;
  data.ctx = this;
  Subscription conf = data;
  conf.type = CanardTransferTypeRequest;
  conf.dataTypeId = PUNDERWORKS_SERIAL_CONFIGURE_ID;
  conf.signature = PUNDERWORKS_SERIAL_CONFIGURE_SIGNATURE;
  conf.handler = onConfigure;
  Subscription info = conf;
  info.dataTypeId = PUNDERWORKS_SERIAL_GETPORTINFO_ID;
  info.signature = PUNDERWORKS_SERIAL_GETPORTINFO_SIGNATURE;
  info.handler = onPortInfo;
  NodeListener l;
  l.onEvent = onNode;
  l.ctx = this;
  return node.subscribe(data) && node.subscribe(conf) && node.subscribe(info) && node.listen(l);
}

bool SerialBridge::add(SerialBridgePort &port) {
  if (fCount >= kMaxPorts || find(port.port())) return false;
  fPorts[fCount++] = &port;
  return true;
}

SerialBridgePort *SerialBridge::find(uint8_t port) const {
  for (uint8_t i = 0; i < fCount; i++) {
    if (fPorts[i]->port() == port) return fPorts[i];
  }
  return nullptr;
}

void SerialBridge::onConfigure(void *ctx, Node &node, const CanardRxTransfer &t) {
  SerialBridge &b = *static_cast<SerialBridge *>(ctx);
  punderworks_serial_ConfigureRequest req;
  if (punderworks_serial_ConfigureRequest_decode(&t, &req)) return;  // malformed: no answer
  punderworks_serial_ConfigureResponse res;
  res.result = serial::kResultOk;
  res.baud = 0;
  SerialBridgePort *p = b.find(req.port);
  if (!p) {
    res.result = serial::kResultNoPort;
  } else if (req.format > serial::kFormat8N2) {
    res.result = serial::kResultBadFormat;
  } else {
    res.result = p->fUart.apply(req.baud, req.format, &res.baud);
    if (res.result == serial::kResultOk) b.setHost(*p, t.source_node_id);
  }
  uint8_t buf[PUNDERWORKS_SERIAL_CONFIGURE_RESPONSE_MAX_SIZE];
  uint32_t len = punderworks_serial_ConfigureResponse_encode(&res, buf);
  if (!node.respond(t, PUNDERWORKS_SERIAL_CONFIGURE_RESPONSE_SIGNATURE, buf, (uint16_t)len)) b.fStats.replyFailed++;
}

void SerialBridge::onPortInfo(void *ctx, Node &node, const CanardRxTransfer &t) {
  SerialBridge &b = *static_cast<SerialBridge *>(ctx);
  punderworks_serial_GetPortInfoRequest req;
  if (punderworks_serial_GetPortInfoRequest_decode(&t, &req)) return;  // malformed: no answer
  punderworks_serial_GetPortInfoResponse res;
  memset(&res, 0, sizeof(res));
  SerialBridgePort *p = b.find(req.port);
  if (!p) {
    res.result = serial::kResultNoPort;
  } else {
    res.result = serial::kResultOk;
    res.profile = p->fProfile;
    res.baud = p->fUart.baud();
    res.format = p->fUart.format();
    res.host = p->fHost;
    res.label.len = (uint8_t)strlen(p->fLabel);
    memcpy(res.label.data, p->fLabel, res.label.len);
  }
  uint8_t buf[PUNDERWORKS_SERIAL_GETPORTINFO_RESPONSE_MAX_SIZE];
  uint32_t len = punderworks_serial_GetPortInfoResponse_encode(&res, buf);
  if (!node.respond(t, PUNDERWORKS_SERIAL_GETPORTINFO_RESPONSE_SIGNATURE, buf, (uint16_t)len)) b.fStats.replyFailed++;
}

void SerialBridge::onData(void *ctx, Node &node, const CanardRxTransfer &t) {
  SerialBridge &b = *static_cast<SerialBridge *>(ctx);
  punderworks_serial_Data msg;
  if (punderworks_serial_Data_decode(&t, &msg)) return;
  if (msg.peer != node.nodeId()) return;  // to someone else
  SerialBridgePort *p = b.find(msg.port);
  if (!p || !p->fHost || t.source_node_id != p->fHost) return;
  p->fStats.lost += (uint8_t)(msg.seq - p->fExpectSeq);
  p->fExpectSeq = (uint8_t)(msg.seq + 1);
  uint16_t kept = p->fTx.push(msg.data.data, msg.data.len);
  p->fStats.toDevice += kept;
  p->fStats.overrun += (uint32_t)(msg.data.len - kept);
}

void SerialBridge::onNode(void *ctx, Node &, const NodeInfo &info, NodeEvent ev) {
  if (ev != NodeEvent::kOffline && ev != NodeEvent::kRestarted) return;
  SerialBridge &b = *static_cast<SerialBridge *>(ctx);
  for (uint8_t i = 0; i < b.fCount; i++) {
    if (b.fPorts[i]->fHost == info.id) {
      b.setHost(*b.fPorts[i], 0);
      b.fStats.hostsLost++;
    }
  }
}

bool SerialBridge::hosting(uint8_t host) const {
  for (uint8_t i = 0; i < fCount; i++) {
    if (fPorts[i]->fHost == host) return true;
  }
  return false;
}

// Moves the port to a new host (0: none), keeping the host pinned while any
// port has it.
void SerialBridge::setHost(SerialBridgePort &p, uint8_t host) {
  uint8_t old = p.fHost;
  p.setHost(host);
  if (old && old != host && !hosting(old)) fNode->unpin(old);
  if (host && !fNode->pin(host)) fStats.pinFailed++;
}

bool SerialBridge::sendCredit(SerialBridgePort &p, uint32_t nowMs) {
  punderworks_serial_Credit msg;
  msg.peer = p.fHost;
  msg.port = p.fPort;
  msg.next_seq = p.fExpectSeq;
  msg.window = p.fTx.space();
  uint8_t buf[PUNDERWORKS_SERIAL_CREDIT_MAX_SIZE];
  uint32_t len = punderworks_serial_Credit_encode(&msg, buf);
  if (!fNode->broadcast(PUNDERWORKS_SERIAL_CREDIT_SIGNATURE, PUNDERWORKS_SERIAL_CREDIT_ID, &fCreditTid,
                        serial::kDataPriority, buf, (uint16_t)len)) {
    fStats.sendFailed++;
    return false;
  }
  p.fCreditDue = false;
  p.fDrained = 0;
  p.fLastCreditMs = nowMs;
  p.fStats.credits++;
  return true;
}

// Full batches at once; a partial one after kQuietMs without new bytes.
void SerialBridge::sendData(SerialBridgePort &p, uint32_t nowMs) {
  while (p.fRx.size() >= serial::kMaxData || (p.fRx.size() && nowMs - p.fLastRxMs >= kQuietMs)) {
    punderworks_serial_Data msg;
    msg.peer = p.fHost;
    msg.port = p.fPort;
    msg.seq = p.fSendSeq;
    msg.data.len = (uint8_t)p.fRx.peek(msg.data.data, serial::kMaxData);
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
    p.fRx.drop(msg.data.len);
    p.fSendSeq++;
    p.fStats.fromDevice += msg.data.len;
  }
}

void SerialBridge::tick(uint32_t nowMs) {
  if (!fNode) return;
  for (uint8_t i = 0; i < fCount; i++) {
    SerialBridgePort &p = *fPorts[i];
    if (!p.fHost) continue;
    if (p.fCreditDue || (p.fDrained && p.fDrained >= p.fTx.capacity() / 4) || nowMs - p.fLastCreditMs >= kCreditPeriodMs) {
      sendCredit(p, nowMs);
    }
    sendData(p, nowMs);
  }
}

}  // namespace punder_can
