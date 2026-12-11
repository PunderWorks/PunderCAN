// bus_monitor.cpp -- see bus_monitor.h.
#include "punder_can/bus_monitor.h"

#include <string.h>

namespace punder_can {

namespace {
constexpr uint32_t kErrorPassive = 128;
}

BusMonitor::Action BusMonitor::update(const ControllerStatus &s, uint32_t nowMs) {
  fStats.tec = s.tec;
  fStats.rec = s.rec;
  fStats.txFailed = s.txFailed;
  fStats.rxMissed = s.rxMissed;
  fStats.rxOverrun = s.rxOverrun;
  fStats.arbLost = s.arbLost;
  fStats.busErrors = s.busErrors;

  bool passive = s.state == ControllerStatus::State::kRunning && (s.tec >= kErrorPassive || s.rec >= kErrorPassive);
  if (passive && !fPassive) fStats.errorPassive++;
  fPassive = passive;

  switch (s.state) {
  case ControllerStatus::State::kBusOff:
    if (!fOffBus) {
      fOffBus = true;
      fStats.busOff++;
      fStats.lastBusOffMs = nowMs ? nowMs : 1;
    }
    if (fRecoveryStarted) return Action::kNone;
    fRecoveryStarted = true;
    return Action::kStartRecovery;
  case ControllerStatus::State::kRecovering:
    return Action::kNone;
  case ControllerStatus::State::kStopped:
    if (!fOffBus) return Action::kNone;  // stopped on purpose
    // Recovery finished: the controller waits, stopped, to be started.
    // Asked again on every reading until it is running.
    if (!fRecovered) fStats.recoveries++;
    fRecovered = true;
    return Action::kRestart;
  case ControllerStatus::State::kRunning:
  default:
    fOffBus = false;
    fRecoveryStarted = false;
    fRecovered = false;
    return Action::kNone;
  }
}

bool canardFrameFrom(uint32_t id, bool extended, bool remote, uint8_t dlc, const uint8_t *data,
                     CanardCANFrame *out) {
  if (!extended || remote || dlc > 8) return false;
  memset(out, 0, sizeof(*out));
  out->id = (id & CANARD_CAN_EXT_ID_MASK) | CANARD_CAN_FRAME_EFF;
  out->data_len = dlc;
  if (dlc) memcpy(out->data, data, dlc);
  return true;
}

}  // namespace punder_can
