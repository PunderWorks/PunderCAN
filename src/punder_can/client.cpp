// client.cpp -- see client.h.
#include "punder_can/client.h"

#include <string.h>

#include "punder_can/node.h"

namespace punder_can {

Client::Client(Node &node, const Storage &s) : fNode(node), fS(s), fTids(s.tids, s.maxTids) {}

CallHandle Client::call(const CallSpec &spec, const uint8_t *payload, uint16_t len, CallCallback cb, void *ctx) {
  if (!fNode.canSend()) return 0;
  uint8_t tries = spec.tries ? spec.tries : 1;
  if (tries > 1 && len > fS.retryCap) return 0;
  int slot = -1;
  for (uint8_t i = 0; i < fS.maxPending; i++) {
    if (fS.pending[i].handle == 0) { slot = i; break; }
  }
  if (slot < 0) return 0;

  Pending &p = fS.pending[slot];
  p = Pending();
  p.spec = spec;
  p.spec.tries = tries;
  p.cb = cb;
  p.ctx = ctx;
  p.len = len;
  if (tries > 1 && len) memcpy(retryPayload((uint8_t)slot), payload, len);
  // The handle is set before sending, so a reply that arrives at once still
  // finds its call.
  if (++fNextHandle == 0) fNextHandle = 1;
  p.handle = fNextHandle;
  if (!send((uint8_t)slot, payload)) {
    p = Pending();
    return 0;
  }
  return fNextHandle;
}

bool Client::pending(CallHandle h) const { return find(h) >= 0; }

void Client::cancel(CallHandle h) {
  int i = find(h);
  if (i >= 0) finish((uint8_t)i, CallStatus::kCancelled, nullptr);
}

int Client::find(CallHandle h) const {
  if (h == 0) return -1;
  for (uint8_t i = 0; i < fS.maxPending; i++) {
    if (fS.pending[i].handle == h) return i;
  }
  return -1;
}

bool Client::send(uint8_t i, const uint8_t *payload) {
  Pending &p = fS.pending[i];
  uint8_t *tid = fTids.get(p.spec.dest, p.spec.serviceId);
  if (!tid) return false;
  uint8_t used = *tid;
  if (!fNode.queueRequest(p.spec, tid, payload, p.len)) return false;
  p.tid = used;
  p.triesSent++;
  p.sentMs = fNode.nowMs();
  p.needSend = false;
  return true;
}

void Client::tick(uint32_t nowMs) {
  for (uint8_t i = 0; i < fS.maxPending; i++) {
    Pending &p = fS.pending[i];
    if (p.handle == 0) continue;
    bool expired = (uint32_t)(nowMs - p.sentMs) >= p.spec.timeoutMs;
    if (p.needSend) {
      // A retry waiting for room in libcanard's pool. It gets one timeout's
      // worth of waiting (sentMs was set when it started to wait); after
      // that the call gives up, so a pool that stays full can't hold its
      // slot forever.
      if (!send(i, retryPayload(i)) && expired) finish(i, CallStatus::kTimeout, nullptr);
      continue;
    }
    if (!expired) continue;
    if (p.triesSent < p.spec.tries) {
      p.needSend = true;  // until it is queued, a reply to the old try doesn't count
      p.sentMs = nowMs;   // the wait for room starts now
      send(i, retryPayload(i));
    } else {
      finish(i, CallStatus::kTimeout, nullptr);
    }
  }
}

bool Client::expects(uint8_t source, uint16_t serviceId, uint64_t *signature) const {
  for (uint8_t i = 0; i < fS.maxPending; i++) {
    const Pending &p = fS.pending[i];
    if (p.handle && p.spec.dest == source && p.spec.serviceId == serviceId) {
      *signature = p.spec.signature;
      return true;
    }
  }
  return false;
}

bool Client::onResponse(const CanardRxTransfer &t) {
  for (uint8_t i = 0; i < fS.maxPending; i++) {
    const Pending &p = fS.pending[i];
    if (p.handle && !p.needSend && p.spec.dest == t.source_node_id && p.spec.serviceId == t.data_type_id &&
        p.tid == t.transfer_id) {
      finish(i, CallStatus::kOk, &t);
      return true;
    }
  }
  return false;
}

void Client::finish(uint8_t i, CallStatus status, const CanardRxTransfer *response) {
  // Free the slot first: the callback may start the next call.
  CallCallback cb = fS.pending[i].cb;
  void *ctx = fS.pending[i].ctx;
  fS.pending[i] = Pending();
  if (cb) cb(ctx, fNode, status, response);
}

void Client::cancelAll() {
  for (uint8_t i = 0; i < fS.maxPending; i++) {
    if (fS.pending[i].handle) finish(i, CallStatus::kCancelled, nullptr);
  }
}

void Client::reset() {
  cancelAll();
  fTids.clear();
}

}  // namespace punder_can
