// types.h
// The plain types of the PunderCAN node core: the bus interface, the node's
// identity, subscriptions, node-table rows and events, and request calls.
// See docs/design.md ("Node core") for how they fit together.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include <canard.h>

#include "punder_can/app_descriptor.h"

namespace punder_can {

class Node;

// ---- Bus ---------------------------------------------------------------------

// Anything that can put a frame on the bus: the ESP32 TWAI adapter, the
// bridge's FDCAN adapter, the simulated bus in tests.
class CanBus {
public:
  virtual ~CanBus() {}
  // Non-blocking. False when it can't take the frame now; the node offers it
  // again on its next flush.
  virtual bool send(const CanardCANFrame &frame) = 0;
};

// ---- Identity ----------------------------------------------------------------

// What this node reports when asked (GetNodeInfo).
struct Identity {
  const char *name = "";        // e.g. "com.punderworks.amidala"; at most 80 chars are sent
  uint8_t swMajor = 0;
  uint8_t swMinor = 0;
  uint32_t vcsCommit = 0;       // 0: unknown
  uint8_t hwMajor = 0;
  uint8_t hwMinor = 0;
  uint8_t uniqueId[16] = {0};   // eFuse MAC, STM32 UID, ... zero-padded
};

// This image's identity from its app descriptor (app_descriptor.h), so
// GetNodeInfo and the image can't disagree. `d` must outlive the node (it's
// the image's own descriptor, a static): the name points into it. The
// hardware minor is the board's own; set uniqueId separately.
inline Identity identityFrom(const AppDescriptor &d, uint8_t hwMinor) {
  Identity id;
  id.name = d.board;
  id.swMajor = d.swMajor;
  id.swMinor = d.swMinor;
  id.vcsCommit = d.vcsCommit;
  id.hwMajor = d.hwMajor;
  id.hwMinor = hwMinor;
  return id;
}

// ---- Receiving ---------------------------------------------------------------

// A feature registers one Subscription per broadcast or request type it
// handles. Responses never need one: they go to the Client call that asked.
struct Subscription {
  CanardTransferType type = CanardTransferTypeBroadcast;  // ...Broadcast or ...Request
  uint16_t dataTypeId = 0;
  uint64_t signature = 0;
  // Decode `t` before returning and never keep it: libcanard frees a
  // multi-frame transfer's buffers when the callback returns.
  void (*handler)(void *ctx, Node &node, const CanardRxTransfer &t) = nullptr;
  void *ctx = nullptr;
  // Optional. Called from libcanard's accept callback, before any frame is
  // stored: false drops the transfer.
  bool (*acceptFrom)(void *ctx, const Node &node, uint8_t sourceId) = nullptr;
};

// ---- Node table --------------------------------------------------------------

struct NodeInfo {
  enum class Info : uint8_t {
    kUnknown,  // not asked yet
    kAsking,   // GetNodeInfo in progress, never answered
    kKnown,    // answered: name and identity below are valid
    kNone,     // didn't answer kInfoTries requests
  };

  uint8_t id = 0;               // 0: free slot
  uint8_t health = 0;
  uint8_t mode = 0;
  uint16_t vendorStatus = 0;    // NodeStatus vendor_specific_status_code
  uint32_t uptimeS = 0;
  uint32_t lastSeenMs = 0;      // any transfer from it that this node accepted
  bool online = false;          // heard within Node::kOfflineMs
  Info info = Info::kUnknown;
  // kKnown, but asking again after a restart or a return. The name and
  // identity below are kept until the answer replaces them, so a filter on
  // the name still passes the node's first messages after it reboots.
  bool refreshing = false;
  char name[81] = {0};          // NUL-terminated
  uint8_t uniqueId[16] = {0};
  uint8_t swMajor = 0;
  uint8_t swMinor = 0;
  uint8_t hwMajor = 0;
  uint8_t hwMinor = 0;
  uint32_t vcsCommit = 0;
};

enum class NodeEvent : uint8_t {
  kAppeared,    // first NodeStatus from this ID (or since its slot was reused)
  kStatus,      // every NodeStatus: health, mode, vendorStatus and uptime updated
  kIdentified,  // GetNodeInfo answered (again after every restart or return)
  kNoInfo,      // GetNodeInfo unanswered kInfoTries times: name and identity cleared
  kRestarted,   // its uptime went backwards
  kBackOnline,  // heard again after kOfflineMs of silence
  kOffline,     // nothing from it for kOfflineMs
};

struct NodeListener {
  void (*onEvent)(void *ctx, Node &node, const NodeInfo &info, NodeEvent ev) = nullptr;
  void *ctx = nullptr;
};

// ---- Requests ----------------------------------------------------------------

struct CallSpec {
  uint8_t dest = 0;
  uint8_t serviceId = 0;
  uint64_t signature = 0;
  uint8_t priority = CANARD_TRANSFER_PRIORITY_MEDIUM;
  // More than 1 only for idempotent reads, never for writes or commands: a
  // resent write whose first reply was only late would run twice.
  uint8_t tries = 1;
  uint32_t timeoutMs = 1000;    // per try
};

enum class CallStatus : uint8_t { kOk, kTimeout, kCancelled };

// `response` is non-null only with kOk, and valid only during the callback.
typedef void (*CallCallback)(void *ctx, Node &node, CallStatus status, const CanardRxTransfer *response);

// 0: not sent.
typedef uint16_t CallHandle;

}  // namespace punder_can
