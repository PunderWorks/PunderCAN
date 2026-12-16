// capi_exchange.cpp -- see capi_exchange.h.
#include "punder_can/capi_exchange.h"

#include <string.h>

#include <punderworks.capi.Exchange.h>

#include "punder_can/node.h"

namespace punder_can {

static_assert(capi::kMaxRequest == sizeof(((punderworks_capi_ExchangeRequest *)0)->line.data), "request size");
static_assert(capi::kMaxReply == sizeof(((punderworks_capi_ExchangeResponse *)0)->line.data), "reply size");

// ---- CapiExchangeServer

bool CapiExchangeServer::attach(Node &node, Handler handler, void *ctx) {
  if (!handler) return false;
  fHandler = handler;
  fCtx = ctx;
  Subscription s;
  s.type = CanardTransferTypeRequest;
  s.dataTypeId = PUNDERWORKS_CAPI_EXCHANGE_REQUEST_ID;
  s.signature = PUNDERWORKS_CAPI_EXCHANGE_REQUEST_SIGNATURE;
  s.handler = onRequest;
  s.ctx = this;
  return node.subscribe(s);
}

void CapiExchangeServer::onRequest(void *ctx, Node &node, const CanardRxTransfer &t) {
  CapiExchangeServer &s = *static_cast<CapiExchangeServer *>(ctx);
  punderworks_capi_ExchangeRequest req;
  if (punderworks_capi_ExchangeRequest_decode(&t, &req)) {
    s.fStats.malformed++;
    return;
  }
  char line[capi::kMaxRequest + 1];
  memcpy(line, req.line.data, req.line.len);
  line[req.line.len] = '\0';

  punderworks_capi_ExchangeResponse res;
  uint8_t replyLen = 0;
  bool more = false;
  s.fHandler(s.fCtx, t.source_node_id, line, req.index, (char *)res.line.data, capi::kMaxReply, &replyLen, &more);
  res.line.len = replyLen > capi::kMaxReply ? capi::kMaxReply : replyLen;
  res.more = more && res.line.len > 0;  // an empty line ends the reply
  s.fStats.requests++;

  uint8_t buf[PUNDERWORKS_CAPI_EXCHANGE_RESPONSE_MAX_SIZE];
  uint32_t len = punderworks_capi_ExchangeResponse_encode(&res, buf);
  if (!node.respond(t, PUNDERWORKS_CAPI_EXCHANGE_RESPONSE_SIGNATURE, buf, (uint16_t)len)) s.fStats.replyFailed++;
}

// ---- CapiExchangeClient

CallHandle CapiExchangeClient::send(Node &node, uint8_t dest, const char *line, uint8_t index, uint32_t timeoutMs,
                                    Callback cb, void *ctx) {
  size_t n = line ? strlen(line) : 0;
  Slot *slot = nullptr;
  for (Slot &s : fSlots) {
    if (!s.used) {
      slot = &s;
      break;
    }
  }
  if (!line || n > capi::kMaxRequest || !slot) {
    fStats.notSent++;
    return 0;
  }

  punderworks_capi_ExchangeRequest req;
  req.index = index;
  req.line.len = (uint8_t)n;
  memcpy(req.line.data, line, n);
  uint8_t buf[PUNDERWORKS_CAPI_EXCHANGE_REQUEST_MAX_SIZE];
  uint32_t len = punderworks_capi_ExchangeRequest_encode(&req, buf);

  CallSpec spec;
  spec.dest = dest;
  spec.serviceId = PUNDERWORKS_CAPI_EXCHANGE_REQUEST_ID;
  spec.signature = PUNDERWORKS_CAPI_EXCHANGE_REQUEST_SIGNATURE;
  spec.priority = capi::kPriority;
  spec.tries = 1;  // never resent: a late answer must not run a write twice
  spec.timeoutMs = timeoutMs;

  slot->owner = this;
  slot->cb = cb;
  slot->ctx = ctx;
  slot->used = true;
  CallHandle h = node.client().call(spec, buf, (uint16_t)len, onAnswer, slot);
  if (!h) {
    slot->used = false;
    fStats.notSent++;
    return 0;
  }
  fStats.sent++;
  return h;
}

uint8_t CapiExchangeClient::inFlight() const {
  uint8_t n = 0;
  for (const Slot &s : fSlots) n += s.used ? 1 : 0;
  return n;
}

void CapiExchangeClient::onAnswer(void *ctx, Node &, CallStatus status, const CanardRxTransfer *t) {
  Slot &slot = *static_cast<Slot *>(ctx);
  CapiExchangeClient &self = *slot.owner;
  Callback cb = slot.cb;
  void *cbCtx = slot.ctx;
  slot.used = false;  // free before the callback, which may send again

  char line[capi::kMaxReply + 1];
  line[0] = '\0';
  bool more = false;
  if (status == CallStatus::kOk) {
    self.fStats.answered++;
    punderworks_capi_ExchangeResponse res;
    if (punderworks_capi_ExchangeResponse_decode(t, &res)) {
      self.fStats.malformed++;
    } else {
      memcpy(line, res.line.data, res.line.len);
      line[res.line.len] = '\0';
      more = res.more && res.line.len > 0;
    }
  } else {
    self.fStats.timeouts++;
  }
  if (cb) cb(cbCtx, status, line, more);
}

}  // namespace punder_can
