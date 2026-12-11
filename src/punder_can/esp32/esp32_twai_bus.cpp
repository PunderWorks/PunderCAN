// esp32_twai_bus.cpp -- see esp32_twai_bus.h.
#include "punder_can/esp32/esp32_twai_bus.h"

#if defined(ESP_PLATFORM)

#include <string.h>

namespace punder_can {

bool Esp32TwaiBus::begin(const Esp32TwaiConfig &cfg) {
  if (fState == State::kRunning || fState == State::kRecovering) return true;
  twai_general_config_t g =
      TWAI_GENERAL_CONFIG_DEFAULT((gpio_num_t)cfg.txPin, (gpio_num_t)cfg.rxPin, TWAI_MODE_NORMAL);
  g.tx_queue_len = cfg.txQueueLen;
  g.rx_queue_len = cfg.rxQueueLen;
  if (twai_driver_install(&g, &cfg.timing, &cfg.filter) != ESP_OK) {
    fState = State::kFailed;
    return false;
  }
  if (twai_start() != ESP_OK) {
    twai_driver_uninstall();
    fState = State::kFailed;
    return false;
  }
  fMonitor.reset();
  fState = State::kRunning;
  return true;
}

void Esp32TwaiBus::end() {
  if (fState == State::kRunning || fState == State::kRecovering) {
    twai_stop();
    twai_driver_uninstall();
  }
  fState = State::kOff;
}

bool Esp32TwaiBus::send(const CanardCANFrame &frame) {
  if (fState != State::kRunning) {
    fMonitor.countTx(false);
    return false;
  }
  twai_message_t m;
  memset(&m, 0, sizeof(m));
  m.extd = 1;
  m.identifier = frame.id & CANARD_CAN_EXT_ID_MASK;
  m.data_length_code = frame.data_len;
  memcpy(m.data, frame.data, frame.data_len);
  bool ok = twai_transmit(&m, 0) == ESP_OK;
  fMonitor.countTx(ok);
  return ok;
}

bool Esp32TwaiBus::receive(CanardCANFrame *frame) {
  if (fState != State::kRunning) return false;
  twai_message_t m;
  while (twai_receive(&m, 0) == ESP_OK) {
    bool ok = canardFrameFrom(m.identifier, m.extd, m.rtr, m.data_length_code, m.data, frame);
    fMonitor.countRx(ok);
    if (ok) return true;
  }
  return false;
}

void Esp32TwaiBus::service(uint32_t nowMs) {
  if (fState != State::kRunning && fState != State::kRecovering) return;
  twai_status_info_t info;
  if (twai_get_status_info(&info) != ESP_OK) return;
  ControllerStatus s;
  switch (info.state) {
  case TWAI_STATE_RUNNING: s.state = ControllerStatus::State::kRunning; break;
  case TWAI_STATE_BUS_OFF: s.state = ControllerStatus::State::kBusOff; break;
  case TWAI_STATE_RECOVERING: s.state = ControllerStatus::State::kRecovering; break;
  default: s.state = ControllerStatus::State::kStopped; break;
  }
  s.tec = info.tx_error_counter;
  s.rec = info.rx_error_counter;
  s.txFailed = info.tx_failed_count;
  s.rxMissed = info.rx_missed_count;
  s.rxOverrun = info.rx_overrun_count;
  s.arbLost = info.arb_lost_count;
  s.busErrors = info.bus_error_count;
  switch (fMonitor.update(s, nowMs)) {
  case BusMonitor::Action::kStartRecovery:
    twai_initiate_recovery();
    fState = State::kRecovering;
    break;
  case BusMonitor::Action::kRestart:
    if (twai_start() == ESP_OK) fState = State::kRunning;
    break;
  default:
    break;
  }
}

const char *Esp32TwaiBus::stateName(State s) {
  switch (s) {
  case State::kRunning: return "running";
  case State::kRecovering: return "bus off, recovering";
  case State::kFailed: return "failed to start";
  default: return "off";
  }
}

}  // namespace punder_can

#endif  // ESP_PLATFORM
