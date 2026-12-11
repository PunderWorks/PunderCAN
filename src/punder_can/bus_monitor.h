// bus_monitor.h
// The hardware-agnostic half of a CAN adapter: it turns the controller's
// status into bus statistics and decides when to recover from bus-off and
// when to restart afterwards, and it filters received frames down to the
// ones DroneCAN uses. The ESP32 TWAI adapter (esp32/esp32_twai_bus.h) is a
// thin layer over this; an STM32 FDCAN adapter can reuse it the same way.
#pragma once

#include <stdint.h>

#include <canard.h>

namespace punder_can {

// One reading of the controller, in the adapter's own terms. The counters
// are cumulative since the driver was started.
struct ControllerStatus {
  enum class State : uint8_t { kStopped, kRunning, kBusOff, kRecovering };
  State state = State::kStopped;
  uint32_t tec = 0;          // transmit error counter
  uint32_t rec = 0;          // receive error counter
  uint32_t txFailed = 0;     // frames the controller gave up sending
  uint32_t rxMissed = 0;     // lost because the driver's RX queue was full
  uint32_t rxOverrun = 0;    // lost because the controller's RX FIFO overran
  uint32_t arbLost = 0;      // arbitration losses (normal on a busy bus)
  uint32_t busErrors = 0;
};

struct BusStats {
  // Counted by the adapter.
  uint32_t txFrames = 0;     // frames handed to the controller
  uint32_t txRefused = 0;    // send() refused: TX queue full or bus not running
  uint32_t rxFrames = 0;     // DroneCAN frames received
  uint32_t rxIgnored = 0;    // standard-ID, remote or oversized frames dropped
  // From the controller (cumulative since begin).
  uint32_t txFailed = 0;
  uint32_t rxMissed = 0;
  uint32_t rxOverrun = 0;
  uint32_t arbLost = 0;
  uint32_t busErrors = 0;
  uint32_t tec = 0;
  uint32_t rec = 0;
  // Events.
  uint32_t errorPassive = 0; // times TEC or REC reached 128
  uint32_t busOff = 0;       // times the controller went bus-off
  uint32_t recoveries = 0;   // bus-off recoveries completed
  uint32_t lastBusOffMs = 0; // when it last went bus-off (0: never)
};

class BusMonitor {
public:
  enum class Action : uint8_t {
    kNone,
    kStartRecovery,  // bus-off: start the 128 x 11 recessive bits recovery
    kRestart,        // recovery done, the controller is stopped: start it again
  };

  // A fresh start (driver installed): forgets every count.
  void reset() { *this = BusMonitor(); }

  // Call with each status reading; do what it returns.
  Action update(const ControllerStatus &s, uint32_t nowMs);

  void countTx(bool accepted) { accepted ? fStats.txFrames++ : fStats.txRefused++; }
  void countRx(bool dronecan) { dronecan ? fStats.rxFrames++ : fStats.rxIgnored++; }

  // In bus-off or recovering from it: sending is pointless.
  bool offBus() const { return fOffBus; }
  const BusStats &stats() const { return fStats; }

private:
  BusStats fStats;
  bool fPassive = false;
  bool fOffBus = false;
  bool fRecoveryStarted = false;
  bool fRecovered = false;
};

// A received frame as libcanard wants it. False, leaving `out` alone, for a
// frame DroneCAN never uses: a standard (11-bit) ID, a remote frame, or more
// than 8 data bytes.
bool canardFrameFrom(uint32_t id, bool extended, bool remote, uint8_t dlc, const uint8_t *data,
                     CanardCANFrame *out);

}  // namespace punder_can
