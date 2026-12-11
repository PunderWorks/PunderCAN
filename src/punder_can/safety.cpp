// safety.cpp -- see safety.h.
#include "punder_can/safety.h"

#include <punderworks.protocol.Safety.h>

#include "punder_can/node.h"

namespace punder_can {

// ---- SafetyPublisher ------------------------------------------------------------

void SafetyPublisher::set(uint8_t stopped, uint8_t reason) {
  if (stopped == fStopped && reason == fReason) return;
  fStopped = stopped;
  fReason = reason;
  fDue = true;
  publish();
}

void SafetyPublisher::setTimeout(uint16_t ms) {
  if (ms == fTimeoutMs) return;
  fTimeoutMs = ms;
  fDue = true;
  publish();
}

bool SafetyPublisher::publish() {
  if (!fNode) return false;
  punderworks_protocol_Safety msg;
  msg.stopped = fStopped;
  msg.reason = fReason;
  msg.timeout_ms = fTimeoutMs;
  uint8_t buf[PUNDERWORKS_PROTOCOL_SAFETY_MAX_SIZE];
  uint32_t len = punderworks_protocol_Safety_encode(&msg, buf);
  if (!fNode->broadcast(PUNDERWORKS_PROTOCOL_SAFETY_SIGNATURE, PUNDERWORKS_PROTOCOL_SAFETY_ID, &fTid, kPriority, buf,
                        (uint16_t)len)) {
    fStats.failed++;
    return false;
  }
  fStats.sent++;
  fDue = false;
  fLastMs = fNode->nowMs();
  return true;
}

void SafetyPublisher::tick(uint32_t nowMs) {
  if (!fNode) return;
  if (fDue || nowMs - fLastMs >= kPeriodMs) {
    fDue = true;
    publish();
  }
}

// ---- SafetyMonitor ----------------------------------------------------------------

bool SafetyMonitor::attach(Node &node, uint8_t controllerId, uint8_t groups) {
  fController = controllerId;
  fGroups = groups;
  fEffective = groups;  // nothing moves before the first permit
  Subscription s;
  s.type = CanardTransferTypeBroadcast;
  s.dataTypeId = PUNDERWORKS_PROTOCOL_SAFETY_ID;
  s.signature = PUNDERWORKS_PROTOCOL_SAFETY_SIGNATURE;
  s.handler = onSafety;
  s.ctx = this;
  return node.subscribe(s);
}

void SafetyMonitor::onSafety(void *ctx, Node &node, const CanardRxTransfer &t) {
  SafetyMonitor &m = *static_cast<SafetyMonitor *>(ctx);
  if (t.source_node_id != m.fController) {
    m.fStats.ignored++;
    return;
  }
  punderworks_protocol_Safety msg;
  if (punderworks_protocol_Safety_decode(&t, &msg)) return;
  uint16_t timeout = msg.timeout_ms;
  if (timeout < kMinTimeoutMs) timeout = kMinTimeoutMs;
  if (timeout > kMaxTimeoutMs) timeout = kMaxTimeoutMs;
  m.fStats.permits++;
  m.fHeard = true;
  m.fLastMs = node.nowMs();
  m.fStopped = msg.stopped;
  m.fReason = msg.reason;
  m.fTimeoutMs = timeout;
  m.evaluate(node.nowMs());
}

bool SafetyMonitor::fresh(uint32_t nowMs) const { return fHeard && nowMs - fLastMs < fTimeoutMs; }

bool SafetyMonitor::allowed(uint8_t group, uint32_t nowMs) const {
  return fresh(nowMs) && (fStopped & group) == 0;
}

uint8_t SafetyMonitor::reason() const { return fFresh ? fReason : safety::kReasonNoPermit; }

void SafetyMonitor::tick(uint32_t nowMs) { evaluate(nowMs); }

void SafetyMonitor::evaluate(uint32_t nowMs) {
  bool fresh = this->fresh(nowMs);
  uint8_t effective = fresh ? (uint8_t)(fStopped & fGroups) : fGroups;
  bool wasFresh = fFresh;
  fFresh = fresh;
  if (effective == fEffective) return;
  // Newly stopped groups count as a stop (and a timeout, if the permit went stale).
  if (effective & ~fEffective) {
    fStats.stops++;
    if (!fresh && wasFresh) fStats.timeouts++;
  }
  fEffective = effective;
  if (fListener) fListener(fListenerCtx, effective, reason());
}

}  // namespace punder_can
