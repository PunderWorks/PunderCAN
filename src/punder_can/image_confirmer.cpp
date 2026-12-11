// image_confirmer.cpp -- see image_confirmer.h.
#include "punder_can/image_confirmer.h"

#include "punder_can/node.h"

namespace punder_can {

void ImageConfirmer::begin(BootState &boot, uint32_t nowMs) {
  fBoot = &boot;
  fBootMs = nowMs;
  fHealthy = false;
  bool pending = boot.pendingVerify();
  uint8_t source = 0;
  bool marker = boot.markerForRunning(&source);
  if (!pending) {
    // Confirmed already, or flashed over USB. A marker left by a rollback,
    // a failed restart or a later install names nothing useful.
    boot.clearMarker();
    fState = State::kNothing;
    return;
  }
  fOverCan = marker;
  fSource = marker ? source : 0;
  if (!marker) boot.clearMarker();  // one for the other slot, if any
  fState = State::kWaiting;
}

void ImageConfirmer::tick(const Node &node, uint32_t nowMs) {
  if (fState != State::kWaiting) return;
  if (!fOverCan) {
    // Not from CAN: never waits for the bus.
    if (checkPasses()) return confirm();
  } else {
    // Online (out of listening, no ID conflict), the sender heard (receive
    // works), and no frame refused by the controller (transmit works): for
    // kHealthyMs without a break.
    const NodeInfo *src = node.find(fSource);
    uint32_t refused = node.stats().busRefused;
    bool healthy = node.state() == Node::State::kOnline && src && src->online && refused == fBusRefused;
    fBusRefused = refused;
    if (!healthy) {
      fHealthy = false;
    } else if (!fHealthy) {
      fHealthy = true;
      fHealthySinceMs = nowMs;
    } else if (nowMs - fHealthySinceMs >= kHealthyMs && checkPasses()) {
      return confirm();
    }
  }
  if (nowMs - fBootMs >= kDeadlineMs) rollback();
}

void ImageConfirmer::confirm() {
  fBoot->clearMarker();
  fBoot->confirm();
  fState = State::kConfirmed;
}

void ImageConfirmer::rollback() {
  fBoot->clearMarker();
  fState = State::kRolledBack;
  fBoot->rollback();
}

}  // namespace punder_can
