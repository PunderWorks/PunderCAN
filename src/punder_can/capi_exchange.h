// capi_exchange.h
// CAPI (Capabilities API) lines over CAN (docs/design.md, "CAPI exchange"):
// the same text lines a board reads and writes on its serial port, sent to one
// node with punderworks.capi.Exchange, so the board runs one handler for both
// links. A multi-line reply is read one line per call, by index. PunderCAN
// doesn't parse the lines: the format is CapabilitiesAPI's.
#pragma once

#include <stdint.h>

#include <canard.h>

#include "punder_can/types.h"

namespace punder_can {

namespace capi {
constexpr uint8_t kMaxRequest = 63;   // request line, checksum included
constexpr uint8_t kMaxReply = 179;    // one reply line, checksum included
constexpr uint8_t kPriority = 16;
}  // namespace capi

// The board's side: answers Exchange requests with its CAPI handler.
class CapiExchangeServer {
public:
  // Handles one call. `line` is NUL-terminated and lives only during the
  // call. Index 0 runs the request and returns reply line 0; index N > 0
  // returns reply line N and must not run a write. Write up to `replyCap`
  // bytes into `reply`, set `*replyLen` (it starts at 0) and `*more` (it
  // starts false) when another line follows. Leave the line empty where
  // serial would stay silent. An empty line is always sent with more = false.
  typedef void (*Handler)(void *ctx, uint8_t callerId, const char *line, uint8_t index, char *reply,
                          uint8_t replyCap, uint8_t *replyLen, bool *more);

  struct Stats {
    uint32_t requests = 0;      // handled and answered (or tried to)
    uint32_t malformed = 0;     // couldn't decode: no answer
    uint32_t replyFailed = 0;   // Node::respond refused (e.g. the pool is full)
  };

  // Registers the Exchange request handler. Call once at boot, before
  // start(). False with a null handler or when the node's subscription table
  // is full.
  bool attach(Node &node, Handler handler, void *ctx);

  const Stats &stats() const { return fStats; }

private:
  static void onRequest(void *ctx, Node &node, const CanardRxTransfer &t);

  Handler fHandler = nullptr;
  void *fCtx = nullptr;
  Stats fStats;
};

// The client's side: sends request lines and decodes the reply lines.
class CapiExchangeClient {
public:
  // Calls that may wait for an answer at once. The node's Client must also
  // have a free slot for each.
  static constexpr uint8_t kSlots = 8;

  // Runs exactly once per sent call. With kOk, `line` (NUL-terminated, valid
  // only during the call) is the reply line and `more` says whether another
  // follows; otherwise line is "" and more is false. A response that fails to
  // decode arrives as kOk with an empty line (no reply), and is counted in
  // stats().malformed.
  typedef void (*Callback)(void *ctx, CallStatus status, const char *line, bool more);

  struct Stats {
    uint32_t sent = 0;
    uint32_t answered = 0;
    uint32_t malformed = 0;     // answered, but the response didn't decode
    uint32_t timeouts = 0;      // includes cancelled calls
    uint32_t notSent = 0;       // too long, no slot, or the Client refused
  };

  // Sends `line` (at most capi::kMaxRequest bytes) with reply index `index`
  // to node `dest`, once: a call is never resent, so a late answer can't run
  // a write twice. Returns the call's handle, or 0 (and no callback) if it
  // wasn't sent.
  CallHandle send(Node &node, uint8_t dest, const char *line, uint8_t index, uint32_t timeoutMs, Callback cb,
                  void *ctx);

  uint8_t inFlight() const;
  const Stats &stats() const { return fStats; }

private:
  struct Slot {
    CapiExchangeClient *owner = nullptr;
    Callback cb = nullptr;
    void *ctx = nullptr;
    bool used = false;
  };

  static void onAnswer(void *ctx, Node &node, CallStatus status, const CanardRxTransfer *t);

  Slot fSlots[kSlots];
  Stats fStats;
};

}  // namespace punder_can
