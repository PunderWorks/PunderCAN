// client.h
// Requests to other nodes' services: one pending slot per call, matched to
// its response by (source, service, transfer ID), with per-call retries and
// timeouts. Owned by a Node; see Node::client().
#pragma once

#include <stdint.h>

#include <canard.h>

#include "punder_can/transfer_ids.h"
#include "punder_can/types.h"

namespace punder_can {

class Client {
public:
  struct Pending {
    CallHandle handle = 0;      // 0: free
    CallSpec spec;
    CallCallback cb = nullptr;
    void *ctx = nullptr;
    uint8_t tid = 0;            // of the latest try
    uint8_t triesSent = 0;
    bool needSend = false;      // a retry that couldn't be queued yet
    uint32_t sentMs = 0;
    uint16_t len = 0;           // payload kept for retries (tries > 1 only)
  };

  struct Storage {
    Pending *pending;
    uint8_t maxPending;
    uint8_t *retryBuf;          // maxPending * retryCap bytes
    uint16_t retryCap;
    TransferIds::Entry *tids;
    uint8_t maxTids;
  };

  Client(Node &node, const Storage &s);

  // Sends a request now. The callback (which may be null) runs exactly once:
  // with the response, after the last try times out, or with kCancelled. A
  // call with tries > 1 keeps a copy of the payload to resend, which must fit
  // the retry buffer. Each try takes a new transfer ID, so a late reply to an
  // earlier try, or to a call that already timed out, is dropped.
  // Returns 0, and never calls back, if the request isn't sent: the node
  // isn't online, every slot is busy, the payload is too big to keep, or
  // libcanard's pool is full.
  CallHandle call(const CallSpec &spec, const uint8_t *payload, uint16_t len, CallCallback cb, void *ctx);

  bool pending(CallHandle h) const;
  void cancel(CallHandle h);

private:
  friend class Node;

  void tick(uint32_t nowMs);
  // True if a call to `source`'s service `serviceId` is waiting; sets its signature.
  bool expects(uint8_t source, uint16_t serviceId, uint64_t *signature) const;
  // Hands a response to the call it answers. False if none does.
  bool onResponse(const CanardRxTransfer &t);
  void cancelAll();
  void reset();

  int find(CallHandle h) const;
  uint8_t *retryPayload(uint8_t i) { return fS.retryBuf + (uint32_t)i * fS.retryCap; }
  bool send(uint8_t i, const uint8_t *payload);
  void finish(uint8_t i, CallStatus status, const CanardRxTransfer *response);

  Node &fNode;
  Storage fS;
  TransferIds fTids;
  CallHandle fNextHandle = 0;
};

}  // namespace punder_can
