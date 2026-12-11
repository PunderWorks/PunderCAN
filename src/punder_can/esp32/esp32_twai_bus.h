// esp32_twai_bus.h
// The ESP32-S3 / ESP32-C3 CAN controller (TWAI) as a punder_can::CanBus, on
// ESP-IDF's legacy TWAI driver (driver/twai.h, still in IDF 5.5). A thin
// adapter: frames go between the driver and the node, and the status goes
// to a BusMonitor (bus_monitor.h), which holds the logic and the stats.
// Compiled only for ESP-IDF targets (ESP_PLATFORM).
#pragma once

#if defined(ESP_PLATFORM)

#include <driver/twai.h>

#include "punder_can/bus_monitor.h"
#include "punder_can/types.h"

namespace punder_can {

// The PunderWorks bus standard on an ESP32-S3 or C3: 1 Mbit/s, sample point
// 80 %. TWAI runs from the 80 MHz APB clock; BRP 4 gives 20 MHz quanta, and
// 1 + 15 + 4 = 20 quanta per bit, sampled after 16. SJW 3. Use this, not
// TWAI_TIMING_CONFIG_1MBITS(), whose sample point differs by chip (75 % on
// the S3 and C3). See docs/design.md, "Bit timing".
inline twai_timing_config_t punderworksTiming() {
  twai_timing_config_t t = {};
  t.clk_src = TWAI_CLK_SRC_DEFAULT;
  t.quanta_resolution_hz = 20000000;
  t.brp = 0;
  t.tseg_1 = 15;
  t.tseg_2 = 4;
  t.sjw = 3;
  t.triple_sampling = false;
  return t;
}

struct Esp32TwaiConfig {
  int txPin = -1;
  int rxPin = -1;
  uint32_t txQueueLen = 32;
  uint32_t rxQueueLen = 64;
  twai_timing_config_t timing = punderworksTiming();
  // Everything; standard-ID and remote frames are dropped in software (the
  // controller's acceptance filter can't tell 11-bit from 29-bit IDs).
  twai_filter_config_t filter = TWAI_FILTER_CONFIG_ACCEPT_ALL();
};

class Esp32TwaiBus : public CanBus {
public:
  enum class State : uint8_t { kOff, kRunning, kRecovering, kFailed };

  // Installs and starts the driver. False (and kFailed) if it won't.
  bool begin(const Esp32TwaiConfig &cfg);
  // Stops and removes the driver.
  void end();

  // Non-blocking: false when the TX queue is full or the bus isn't running.
  bool send(const CanardCANFrame &frame) override;
  // The next received DroneCAN frame, without waiting. Others are dropped
  // and counted.
  bool receive(CanardCANFrame *frame);
  // Reads the controller's status into the stats and handles bus-off:
  // starts recovery, then restarts the controller. Call every loop.
  void service(uint32_t nowMs);

  State state() const { return fState; }
  const BusStats &stats() const { return fMonitor.stats(); }
  static const char *stateName(State s);

private:
  State fState = State::kOff;
  BusMonitor fMonitor;
};

}  // namespace punder_can

#endif  // ESP_PLATFORM
