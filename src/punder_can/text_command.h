// text_command.h
// Text commands over CAN (docs/design.md, "Text commands"): the board's own
// command strings (BD:STOP, :OP01), sent to one node with
// punderworks.command.Text and answered with a result and an optional reply.
// PunderCAN doesn't parse them: TextCommandServer hands the text to the
// board's dispatcher, the same one its serial port uses.
#pragma once

#include <stdint.h>

#include <canard.h>

#include "punder_can/types.h"

namespace punder_can {

namespace text {
// punderworks.command.Text's result codes.
constexpr uint8_t kOk = 0;
constexpr uint8_t kUnknown = 1;   // not a command this board knows
constexpr uint8_t kBusy = 2;
constexpr uint8_t kRefused = 3;   // understood, but not now (e.g. stopped by Safety)
constexpr uint8_t kInvalid = 4;   // a known command with bad arguments

constexpr uint8_t kMaxText = 120;
constexpr uint8_t kMaxReply = 100;
constexpr uint8_t kPriority = 16;
}  // namespace text

// The board's side: answers Text requests with its dispatcher.
class TextCommandServer {
public:
  // Runs the command. `text` is NUL-terminated and lives only during the
  // call. Write up to `replyCap` bytes of answer into `reply` and set
  // `*replyLen` (it starts at 0). Returns a text::k* result.
  typedef uint8_t (*Handler)(void *ctx, uint8_t callerId, const char *text, char *reply,
                             uint8_t replyCap, uint8_t *replyLen);

  struct Stats {
    uint32_t commands = 0;      // handled and answered (or tried to)
    uint32_t malformed = 0;     // couldn't decode: no answer
    uint32_t replyFailed = 0;   // Node::respond refused
  };

  // Registers the Text request handler. Call once at boot, before start().
  // False with a null handler or when the node's subscription table is full.
  bool attach(Node &node, Handler handler, void *ctx);

  const Stats &stats() const { return fStats; }

private:
  static void onText(void *ctx, Node &node, const CanardRxTransfer &t);

  Handler fHandler = nullptr;
  void *fCtx = nullptr;
  Stats fStats;
};

// The caller's side (Amidala): sends commands and decodes the answers.
class TextCommandSender {
public:
  // Commands that may wait for an answer at once. The node's Client must
  // also have a free slot for each.
  static constexpr uint8_t kSlots = 8;

  // Runs exactly once per sent command. With kOk, `result` and `reply`
  // (NUL-terminated, valid only during the call) hold the answer; otherwise
  // result is 0 and reply is "". A response that fails to decode arrives as
  // kOk with result text::kInvalid.
  typedef void (*Callback)(void *ctx, CallStatus status, uint8_t result, const char *reply);

  struct Stats {
    uint32_t sent = 0;
    uint32_t answered = 0;
    uint32_t timeouts = 0;      // includes cancelled calls
    uint32_t notSent = 0;       // too long, no slot, or the Client refused
  };

  // Sends `text` (at most text::kMaxText bytes) to node `dest`, once: a
  // command is never resent. Keep timeoutMs short for a stream of commands,
  // so a lost answer frees its slot quickly. Returns the call's handle, or 0
  // (and no callback) if it wasn't sent.
  CallHandle send(Node &node, uint8_t dest, const char *text, uint32_t timeoutMs, Callback cb, void *ctx);

  uint8_t inFlight() const;
  const Stats &stats() const { return fStats; }

private:
  struct Slot {
    TextCommandSender *owner = nullptr;
    Callback cb = nullptr;
    void *ctx = nullptr;
    bool used = false;
  };

  static void onAnswer(void *ctx, Node &node, CallStatus status, const CanardRxTransfer *t);

  Slot fSlots[kSlots];
  Stats fStats;
};

}  // namespace punder_can
