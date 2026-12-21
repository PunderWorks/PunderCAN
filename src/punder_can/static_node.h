// static_node.h
// A Node with all of its storage inside the object, sized at compile time.
// It never allocates, so it can live in static memory, on a task's stack, or
// be built with placement new in memory the caller provides (e.g. PSRAM).
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "punder_can/node.h"

namespace punder_can {

namespace detail {
// The arrays, in a base class listed before Node so they are fully built
// before Node's constructor takes their addresses.
template <size_t PoolBytes, uint8_t MaxNodes, uint8_t MaxSubs, uint8_t MaxListeners, uint8_t MaxPending,
          uint8_t MaxTransferIds, uint16_t MaxRetryPayload, uint8_t MaxPins>
struct StaticNodeArrays {
  alignas(8) uint8_t pool[PoolBytes];
  NodeSlot slots[MaxNodes];
  Subscription subs[MaxSubs ? MaxSubs : 1];
  NodeListener listeners[MaxListeners ? MaxListeners : 1];
  Client::Pending pending[MaxPending];
  uint8_t retry[(size_t)MaxPending * (MaxRetryPayload ? MaxRetryPayload : 1)];
  TransferIds::Entry tids[MaxTransferIds];
  uint8_t pins[MaxPins ? MaxPins : 1];
};
}  // namespace detail

// PoolBytes:       libcanard's pool: queued frames and multi-frame transfers
//                  being received, in 32-byte blocks.
// MaxNodes:        rows in the node table.
// MaxSubs:         subscriptions (broadcast and request types handled).
// MaxListeners:    node-table event listeners.
// MaxPending:      calls in flight at once, including discovery.
// MaxTransferIds:  (dest, service) pairs whose transfer ID is remembered.
// MaxRetryPayload: largest payload a call with tries > 1 can keep to resend.
// MaxPins:         nodes pinned in the table at once (Node::pin), e.g. one
//                  per bridge a SerialHost links to.
template <size_t PoolBytes, uint8_t MaxNodes, uint8_t MaxSubs, uint8_t MaxListeners, uint8_t MaxPending,
          uint8_t MaxTransferIds, uint16_t MaxRetryPayload, uint8_t MaxPins = Node::kDefaultPins>
class StaticNode
    : private detail::StaticNodeArrays<PoolBytes, MaxNodes, MaxSubs, MaxListeners, MaxPending, MaxTransferIds,
                                       MaxRetryPayload, MaxPins>,
      public Node {
  static_assert(PoolBytes >= 256, "libcanard needs a few blocks");
  static_assert(MaxNodes > 0 && MaxPending > 0 && MaxTransferIds > 0, "need at least one of each");
  typedef detail::StaticNodeArrays<PoolBytes, MaxNodes, MaxSubs, MaxListeners, MaxPending, MaxTransferIds,
                                   MaxRetryPayload, MaxPins>
      Arrays;

public:
  StaticNode() : Arrays(), Node(storage(*this)) {}

private:
  static Storage storage(Arrays &a) {
    Storage s;
    s.pool = a.pool;
    s.poolSize = PoolBytes;
    s.slots = a.slots;
    s.maxNodes = MaxNodes;
    s.subs = a.subs;
    s.maxSubs = MaxSubs;
    s.listeners = a.listeners;
    s.maxListeners = MaxListeners;
    s.pins = a.pins;
    s.maxPins = MaxPins;
    s.client.pending = a.pending;
    s.client.maxPending = MaxPending;
    s.client.retryBuf = a.retry;
    s.client.retryCap = MaxRetryPayload;
    s.client.tids = a.tids;
    s.client.maxTids = MaxTransferIds;
    return s;
  }
};

// Amidala: every node on a full bus (DPS and its circuits, the body, the dome,
// WirelessCAN gateways and up to 30 bridges), each bridge pinned for its
// SerialHost link, discovery of all of them at once on top of DPS catalog,
// parameter and GetPortInfo reads and a Configure to every bridge in flight
// together, and a pool for the replies that brings.
typedef StaticNode<8192, 48, 24, 4, 64, 64, 16, 32> AmidalaNode;
// Small boards (the body controller, the dome): every node on the bus fits
// the table, with room for a few more.
typedef StaticNode<1024, 8, 8, 2, 2, 4, 8> SmallNode;
// The STM32 bridge: serial streams both ways need pool room (a full
// serial.Data is 10 frames), on top of SmallNode's peers.
typedef StaticNode<2048, 8, 12, 4, 4, 8, 8> BridgeNode;

}  // namespace punder_can
