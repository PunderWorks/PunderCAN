// safety.h
// Safety stop (docs/design.md, "Safety stop"): the controller (Amidala)
// broadcasts a motion permit, punderworks.protocol.Safety, at 10 Hz and on
// every change; boards that move things move a group only while that permit
// is fresh and leaves the group unstopped.
#pragma once

#include <stdint.h>

#include "punder_can/types.h"

namespace punder_can {

// The groups (punderworks.protocol.Safety GROUP_*).
namespace safety {
constexpr uint8_t kDrive = 1;
constexpr uint8_t kDome = 2;
constexpr uint8_t kBody = 4;
constexpr uint8_t kOther = 8;
constexpr uint8_t kAll = 255;
// A reason of the monitor's own, beside the message's REASON_*: no fresh
// permit from the controller (never heard, or timed out).
constexpr uint8_t kReasonNoPermit = 254;
}  // namespace safety

// Amidala: publishes the permit.
class SafetyPublisher {
public:
  static constexpr uint32_t kPeriodMs = 100;
  static constexpr uint8_t kPriority = CANARD_TRANSFER_PRIORITY_HIGHEST;
  static constexpr uint16_t kDefaultTimeoutMs = 500;

  struct Stats {
    uint32_t sent = 0;
    uint32_t failed = 0;  // not online, or the pool was full: sent again next tick
  };

  void attach(Node &node) { fNode = &node; }
  // The groups that must not move, and why. Publishes at once when either
  // changes. Starts with everything stopped until the first set().
  void set(uint8_t stopped, uint8_t reason);
  // How long boards wait for the next permit before stopping everything.
  void setTimeout(uint16_t ms);
  // Every loop: publishes every kPeriodMs, and anything set() couldn't send.
  void tick(uint32_t nowMs);

  uint8_t stopped() const { return fStopped; }
  uint8_t reason() const { return fReason; }
  uint16_t timeout() const { return fTimeoutMs; }
  const Stats &stats() const { return fStats; }

private:
  bool publish();

  Node *fNode = nullptr;
  uint8_t fStopped = safety::kAll;
  uint8_t fReason = 0;
  uint16_t fTimeoutMs = kDefaultTimeoutMs;
  bool fDue = true;
  uint32_t fLastMs = 0;
  uint8_t fTid = 0;
  Stats fStats;
};

// Boards: follows the controller's permit for the groups the board owns.
class SafetyMonitor {
public:
  static constexpr uint16_t kDefaultTimeoutMs = 500;  // until the first permit says otherwise
  static constexpr uint16_t kMinTimeoutMs = 100;
  static constexpr uint16_t kMaxTimeoutMs = 2000;

  struct Stats {
    uint32_t permits = 0;   // Safety messages from the controller
    uint32_t ignored = 0;   // Safety messages from any other node
    uint32_t stops = 0;     // times an owned group went from allowed to stopped
    uint32_t timeouts = 0;  // of those, because the permit went stale
  };

  // Called when the owned groups that are stopped change: at once when a
  // permit stops one (from inside Node::onFrame), and from tick() when the
  // permit goes stale. `stopped` is the owned groups now stopped.
  typedef void (*Listener)(void *ctx, uint8_t stopped, uint8_t reason);

  // Registers the Safety subscription. `controllerId` is the controller's
  // node ID (a board setting, default 10); `groups` the ones this board
  // moves. Call once at boot, before start(). False if the node's
  // subscription table is full.
  bool attach(Node &node, uint8_t controllerId, uint8_t groups);
  void setController(uint8_t id) { fController = id; }
  void setListener(Listener l, void *ctx) {
    fListener = l;
    fListenerCtx = ctx;
  }

  // Every loop: applies the timeout.
  void tick(uint32_t nowMs);

  // May `group` move now? Checks the permit's age against nowMs, so it's
  // right even between ticks.
  bool allowed(uint8_t group, uint32_t nowMs) const;
  // The owned groups stopped as of the last message or tick.
  uint8_t stopped() const { return fEffective; }
  // The controller's reason, or safety::kReasonNoPermit.
  uint8_t reason() const;
  uint16_t timeout() const { return fTimeoutMs; }
  uint8_t controller() const { return fController; }
  const Stats &stats() const { return fStats; }

private:
  static void onSafety(void *ctx, Node &node, const CanardRxTransfer &t);
  bool fresh(uint32_t nowMs) const;
  void evaluate(uint32_t nowMs);

  uint8_t fController = 10;
  uint8_t fGroups = 0;
  bool fHeard = false;
  uint32_t fLastMs = 0;
  uint8_t fStopped = safety::kAll;  // from the latest permit
  uint8_t fReason = 0;
  uint16_t fTimeoutMs = kDefaultTimeoutMs;
  uint8_t fEffective = 0;  // set by attach(): every owned group, until a permit
  bool fFresh = false;
  Listener fListener = nullptr;
  void *fListenerCtx = nullptr;
  Stats fStats;
};

}  // namespace punder_can
