// text_command.cpp -- see text_command.h.
#include "punder_can/text_command.h"

#include <string.h>

#include <punderworks.command.Text.h>

#include "punder_can/node.h"

namespace punder_can {

static_assert(text::kMaxText == sizeof(((punderworks_command_TextRequest *)0)->text.data), "text size");
static_assert(text::kMaxReply == sizeof(((punderworks_command_TextResponse *)0)->reply.data), "reply size");

// ---- TextCommandServer

bool TextCommandServer::attach(Node &node, Handler handler, void *ctx) {
  if (!handler) return false;
  fHandler = handler;
  fCtx = ctx;
  Subscription s;
  s.type = CanardTransferTypeRequest;
  s.dataTypeId = PUNDERWORKS_COMMAND_TEXT_REQUEST_ID;
  s.signature = PUNDERWORKS_COMMAND_TEXT_REQUEST_SIGNATURE;
  s.handler = onText;
  s.ctx = this;
  return node.subscribe(s);
}

void TextCommandServer::onText(void *ctx, Node &node, const CanardRxTransfer &t) {
  TextCommandServer &s = *static_cast<TextCommandServer *>(ctx);
  punderworks_command_TextRequest req;
  if (punderworks_command_TextRequest_decode(&t, &req)) {
    s.fStats.malformed++;
    return;
  }
  char text[text::kMaxText + 1];
  memcpy(text, req.text.data, req.text.len);
  text[req.text.len] = '\0';

  punderworks_command_TextResponse res;
  uint8_t replyLen = 0;
  res.result = s.fHandler(s.fCtx, t.source_node_id, text, (char *)res.reply.data, text::kMaxReply, &replyLen);
  res.reply.len = replyLen > text::kMaxReply ? text::kMaxReply : replyLen;
  s.fStats.commands++;

  uint8_t buf[PUNDERWORKS_COMMAND_TEXT_RESPONSE_MAX_SIZE];
  uint32_t len = punderworks_command_TextResponse_encode(&res, buf);
  if (!node.respond(t, PUNDERWORKS_COMMAND_TEXT_RESPONSE_SIGNATURE, buf, (uint16_t)len)) s.fStats.replyFailed++;
}

// ---- TextCommandSender

CallHandle TextCommandSender::send(Node &node, uint8_t dest, const char *text, uint32_t timeoutMs, Callback cb,
                                   void *ctx) {
  size_t n = text ? strlen(text) : 0;
  Slot *slot = nullptr;
  for (Slot &s : fSlots) {
    if (!s.used) {
      slot = &s;
      break;
    }
  }
  if (!text || n > text::kMaxText || !slot) {
    fStats.notSent++;
    return 0;
  }

  punderworks_command_TextRequest req;
  req.text.len = (uint8_t)n;
  memcpy(req.text.data, text, n);
  uint8_t buf[PUNDERWORKS_COMMAND_TEXT_REQUEST_MAX_SIZE];
  uint32_t len = punderworks_command_TextRequest_encode(&req, buf);

  CallSpec spec;
  spec.dest = dest;
  spec.serviceId = PUNDERWORKS_COMMAND_TEXT_REQUEST_ID;
  spec.signature = PUNDERWORKS_COMMAND_TEXT_REQUEST_SIGNATURE;
  spec.priority = text::kPriority;
  spec.tries = 1;  // a command: never resent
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

uint8_t TextCommandSender::inFlight() const {
  uint8_t n = 0;
  for (const Slot &s : fSlots) n += s.used ? 1 : 0;
  return n;
}

void TextCommandSender::onAnswer(void *ctx, Node &, CallStatus status, const CanardRxTransfer *t) {
  Slot &slot = *static_cast<Slot *>(ctx);
  TextCommandSender &self = *slot.owner;
  Callback cb = slot.cb;
  void *cbCtx = slot.ctx;
  slot.used = false;  // free before the callback, which may send again

  uint8_t result = 0;
  char reply[text::kMaxReply + 1];
  reply[0] = '\0';
  if (status == CallStatus::kOk) {
    self.fStats.answered++;
    punderworks_command_TextResponse res;
    if (punderworks_command_TextResponse_decode(t, &res)) {
      result = text::kInvalid;
    } else {
      result = res.result;
      memcpy(reply, res.reply.data, res.reply.len);
      reply[res.reply.len] = '\0';
    }
  } else {
    self.fStats.timeouts++;
  }
  if (cb) cb(cbCtx, status, result, reply);
}

}  // namespace punder_can
