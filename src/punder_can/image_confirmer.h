// image_confirmer.h
// Decides, after a restart into a new image, whether to keep it or roll
// back (docs/design.md, "Rollback"). An image that came over CAN (the update
// marker names the running slot) is kept only once it has worked on the bus
// for kHealthyMs with the node that sent it heard; any other pending image
// (Wi-Fi OTA, say) is kept as Arduino would keep it, subject only to the
// board's own check. The platform calls are behind BootState
// (esp32/esp32_ota.h on the ESP32).
#pragma once

#include <stdint.h>

namespace punder_can {

class Node;

class BootState {
public:
  virtual ~BootState() {}
  // The running image is new and unconfirmed (ESP-IDF PENDING_VERIFY).
  virtual bool pendingVerify() = 0;
  // True, with the node that sent the image, if the update marker names the
  // running slot.
  virtual bool markerForRunning(uint8_t *sourceNode) = 0;
  virtual void clearMarker() = 0;
  virtual void confirm() = 0;
  virtual void rollback() = 0;  // marks the image invalid and restarts; doesn't return on hardware
};

class ImageConfirmer {
public:
  static constexpr uint32_t kHealthyMs = 10000;
  static constexpr uint32_t kDeadlineMs = 60000;

  enum class State : uint8_t {
    kIdle,        // begin() not called
    kNothing,     // the running image was already confirmed
    kWaiting,     // pending: waiting for the conditions
    kConfirmed,   // confirmed by this boot
    kRolledBack,  // rolled back (on hardware, the restart follows at once)
  };

  // Optional, for the board's own checks: true when they pass.
  typedef bool (*Check)(void *ctx);
  void setCheck(Check check, void *ctx) {
    fCheck = check;
    fCheckCtx = ctx;
  }

  // Once, early in setup(), after the NVS is ready.
  void begin(BootState &boot, uint32_t nowMs);
  // Every loop. `node` is this board's node.
  void tick(const Node &node, uint32_t nowMs);

  State state() const { return fState; }
  bool cameOverCan() const { return fOverCan; }
  uint8_t sourceNode() const { return fSource; }

private:
  bool checkPasses() const { return !fCheck || fCheck(fCheckCtx); }
  void confirm();
  void rollback();

  BootState *fBoot = nullptr;
  Check fCheck = nullptr;
  void *fCheckCtx = nullptr;
  State fState = State::kIdle;
  bool fOverCan = false;
  uint8_t fSource = 0;
  uint32_t fBootMs = 0;
  bool fHealthy = false;
  uint32_t fHealthySinceMs = 0;
  uint32_t fBusRefused = 0;
};

}  // namespace punder_can
