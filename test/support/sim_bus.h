// sim_bus.h
// A simulated CAN bus for native tests: several Nodes in one process. A
// frame a node sends is queued and delivered to every other node on the next
// deliver() or step(), the way a real bus delivers to everyone but the
// sender. Tests can drop frames, make a node's adapter refuse frames, inject
// raw frames (another node, an echo) and inspect everything that was sent.
#pragma once

#include <stdint.h>
#include <string.h>

#include <vector>

#include <canard.h>
#include <uavcan.protocol.NodeStatus.h>

#include "punder_can/node.h"

namespace sim {

struct Sent {
  int from;
  CanardCANFrame frame;
};

class SimBus {
public:
  // A full bus: Amidala and every node it tracks.
  static constexpr int kMaxPorts = 64;

  // Connects a node; returns the CanBus to pass to Node::start(), or null
  // when the bus is full.
  punder_can::CanBus *attach(punder_can::Node &node) {
    if (fCount >= kMaxPorts) return nullptr;
    Port &p = fPorts[fCount];
    p.bus = this;
    p.index = fCount;
    p.node = &node;
    fCount++;
    return &p;
  }

  // The port's adapter refuses every frame while set (a full TX queue).
  void refuse(punder_can::CanBus *port, bool on) { static_cast<Port *>(port)->refusing = on; }

  // Drop the frames this returns true for (from, to: port indexes; to = -1
  // for frames injected with inject()).
  void setDrop(bool (*drop)(void *ctx, const CanardCANFrame &f, int from, int to), void *ctx) {
    fDrop = drop;
    fDropCtx = ctx;
  }

  // Delivers every queued frame, and any sent in response, at time `nowMs`.
  void deliver(uint32_t nowMs) {
    for (int guard = 0; guard < 10000 && !fQueue.empty(); guard++) {
      Sent s = fQueue.front();
      fQueue.erase(fQueue.begin());
      for (int i = 0; i < fCount; i++) {
        if (i == s.from) continue;
        if (fDrop && fDrop(fDropCtx, s.frame, s.from, i)) continue;
        fPorts[i].node->onFrame(s.frame, nowMs);
      }
    }
  }

  // Ticks every node at `nowMs`, then delivers.
  void step(uint32_t nowMs) {
    for (int i = 0; i < fCount; i++) fPorts[i].node->tick(nowMs);
    deliver(nowMs);
  }

  // Steps from `fromMs` to `toMs` inclusive, every `stepMs`.
  void run(uint32_t fromMs, uint32_t toMs, uint32_t stepMs = 10) {
    for (uint32_t t = fromMs;; t += stepMs) {
      step(t);
      if ((uint32_t)(toMs - t) < stepMs) break;
    }
  }

  // A frame from outside the simulated nodes, delivered to all of them now.
  void inject(const CanardCANFrame &f, uint32_t nowMs) {
    for (int i = 0; i < fCount; i++) {
      if (fDrop && fDrop(fDropCtx, f, -1, i)) continue;
      fPorts[i].node->onFrame(f, nowMs);
    }
  }

  // Every frame each port has put on the bus, in order.
  const std::vector<Sent> &sent() const { return fSent; }
  void clearSent() { fSent.clear(); }
  int sentBy(int port) const {
    int n = 0;
    for (const Sent &s : fSent) n += s.from == port;
    return n;
  }

private:
  struct Port : punder_can::CanBus {
    SimBus *bus = nullptr;
    int index = 0;
    punder_can::Node *node = nullptr;
    bool refusing = false;
    bool send(const CanardCANFrame &f) override {
      if (refusing) return false;
      Sent s{index, f};
      bus->fQueue.push_back(s);
      bus->fSent.push_back(s);
      return true;
    }
  };

  Port fPorts[kMaxPorts];
  int fCount = 0;
  std::vector<Sent> fQueue;
  std::vector<Sent> fSent;
  bool (*fDrop)(void *, const CanardCANFrame &, int, int) = nullptr;
  void *fDropCtx = nullptr;
};

// ---- Frame helpers ---------------------------------------------------------------

inline uint8_t frameSource(const CanardCANFrame &f) { return (uint8_t)(f.id & 0x7F); }
inline bool frameIsService(const CanardCANFrame &f) { return (f.id & 0x80) != 0; }
inline uint16_t frameMessageType(const CanardCANFrame &f) { return (uint16_t)((f.id >> 8) & 0xFFFF); }

inline bool isNodeStatus(const CanardCANFrame &f) {
  return !frameIsService(f) && frameMessageType(f) == UAVCAN_PROTOCOL_NODESTATUS_ID;
}

// A single-frame NodeStatus from `source`, as some other node would send it.
inline CanardCANFrame nodeStatusFrame(uint8_t source, uint32_t uptimeS, uint8_t tid = 0, uint8_t health = 0,
                                      uint8_t mode = 0, uint16_t vendor = 0) {
  uavcan_protocol_NodeStatus msg;
  memset(&msg, 0, sizeof(msg));
  msg.uptime_sec = uptimeS;
  msg.health = health;
  msg.mode = mode;
  msg.vendor_specific_status_code = vendor;
  CanardCANFrame f;
  memset(&f, 0, sizeof(f));
  uint32_t len = uavcan_protocol_NodeStatus_encode(&msg, f.data);
  f.data[len] = (uint8_t)(0xC0 | (tid & 0x1F));  // start + end of transfer
  f.data_len = (uint8_t)(len + 1);
  f.id = ((uint32_t)CANARD_TRANSFER_PRIORITY_LOW << 24) | ((uint32_t)UAVCAN_PROTOCOL_NODESTATUS_ID << 8) | source |
         CANARD_CAN_FRAME_EFF;
  return f;
}

}  // namespace sim
