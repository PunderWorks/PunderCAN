// updatee.h
// The updating node's side of a firmware update over CAN (docs/design.md,
// "Firmware update"): answers uavcan.protocol.file.BeginFirmwareUpdate,
// pulls the image from the server with file.GetInfo and file.Read, writes it
// through a FirmwareSink while checking its app descriptor, and asks the
// sink to switch and restart. Every decision is here; the sink is a thin
// platform adapter (esp32/esp32_ota.h on the ESP32).
#pragma once

#include <stdint.h>

#include "punder_can/app_descriptor.h"
#include "punder_can/types.h"

namespace punder_can {

// Where the image goes: the inactive OTA slot on an ESP32, memory in tests.
class FirmwareSink {
public:
  virtual ~FirmwareSink() {}
  // nullptr if updates can work in this build, else why not (e.g. "rollback
  // disabled in this build"). Sent to the updater as the refusal.
  virtual const char *unusableReason() const = 0;
  virtual uint32_t capacity() const = 0;  // the inactive slot's size
  // Starts an image of `size` bytes. Erasing happens in write(), sector by
  // sector, never all at once here: a long erase would silence the node.
  virtual bool begin(uint32_t size) = 0;
  // Bytes in order from offset 0. Called between reads, never with one in
  // flight, so it may erase (and stall the CPU) as it goes.
  virtual bool write(uint32_t offset, const uint8_t *data, uint16_t len) = 0;
  // The platform's own image check; then writes the update marker naming the
  // new slot and `sourceNode`, then selects the new slot. In that order.
  virtual bool finish(uint8_t sourceNode) = 0;
  virtual void abort() = 0;
  virtual void restart() = 0;  // into the selected image; doesn't return on hardware

  // Called once BeginFirmwareUpdate is answered OK. A sink that hands
  // updates to a bootloader (handoff.h) records the source and path and
  // returns true: the Updatee then restarts instead of reading the image.
  virtual bool handoff(uint8_t source, const uint8_t *path, uint8_t pathLen) {
    (void)source;
    (void)path;
    (void)pathLen;
    return false;
  }
};

class Updatee {
public:
  static constexpr uint8_t kPriority = CANARD_TRANSFER_PRIORITY_LOW;  // 24
  static constexpr uint8_t kReadTries = 3;
  static constexpr uint32_t kReadTimeoutMs = 500;
  static constexpr uint32_t kSendRetryMs = 5000;    // a call that can't be queued, retried this long
  static constexpr uint32_t kRestartDelayMs = 100;  // so the last frames go out
  static constexpr uint32_t kWarningMs = 10000;     // health WARNING after a failure
  static constexpr uint16_t kChunk = 256;
  static constexpr uint8_t kMaxPath = 200;

  enum class State : uint8_t { kIdle, kGetInfo, kReading, kRestarting };

  enum class Result : uint8_t {
    kNone,          // no update finished or failed yet
    kOk,            // switched; restarting
    kServerError,   // the server answered with an error
    kNoResponse,    // a request timed out on every try, or was cancelled
    kSendFailed,    // a request couldn't be queued for kSendRetryMs
    kTooBig,        // larger than the slot, or empty
    kSizeMismatch,  // the reads didn't add up to GetInfo's size
    kNoDescriptor,  // not exactly one valid app descriptor
    kWrongBoard,    // the descriptor is for another board or hardware
    kSinkFailed,    // begin or write failed
    kImageInvalid,  // finish (the platform's own check) failed
    kHandedOff,     // handed to the bootloader; restarting into it
  };

  // Optional. Called on BeginFirmwareUpdate: nullptr to accept, or why not
  // now (e.g. "load is on"), sent back with ERROR_INVALID_MODE.
  typedef const char *(*BusyCheck)(void *ctx);

  // Registers the BeginFirmwareUpdate handler. Call once at boot, before
  // start(). False if the node's subscription table is full.
  bool attach(Node &node, FirmwareSink &sink);
  // Starts an update with no BeginFirmwareUpdate request: the bootloader,
  // given a HandoffRecord. Call after Node::start(); GetInfo goes out once
  // the node is online (it is retried for kSendRetryMs). False if an update
  // is already running or the path is empty or too long.
  bool startFrom(uint8_t source, const uint8_t *path, uint8_t pathLen);
  void setBusyCheck(BusyCheck check, void *ctx) {
    fBusy = check;
    fBusyCtx = ctx;
  }

  // Call every loop.
  void tick(uint32_t nowMs);

  State state() const { return fState; }
  Result lastResult() const { return fResult; }
  uint8_t sourceNode() const { return fSource; }
  uint32_t size() const { return fSize; }
  uint32_t received() const { return fOffset; }
  static const char *resultName(Result r);

private:
  enum class Want : uint8_t { kNothing, kGetInfo, kRead };

  static void onBegin(void *ctx, Node &node, const CanardRxTransfer &t);
  static void onInfo(void *ctx, Node &node, CallStatus st, const CanardRxTransfer *t);
  static void onRead(void *ctx, Node &node, CallStatus st, const CanardRxTransfer *t);
  void respondBegin(const CanardRxTransfer &t, uint8_t error, const char *message);
  void beginUpdate(uint8_t source, const uint8_t *path, uint8_t pathLen);
  bool sendWanted();
  void gotChunk();
  void finishImage();
  void fail(Result r);

  Node *fNode = nullptr;
  FirmwareSink *fSink = nullptr;
  BusyCheck fBusy = nullptr;
  void *fBusyCtx = nullptr;

  State fState = State::kIdle;
  Result fResult = Result::kNone;
  Want fWant = Want::kNothing;
  uint32_t fWantSinceMs = 0;
  uint8_t fSource = 0;
  uint8_t fPath[kMaxPath] = {};
  uint8_t fPathLen = 0;
  uint32_t fSize = 0;
  uint32_t fOffset = 0;
  uint8_t fChunk[kChunk] = {};
  uint16_t fChunkLen = 0;
  bool fChunkReady = false;
  uint32_t fRestartAtMs = 0;
  bool fRestartCalled = false;
  uint8_t fSavedMode = 0;
  uint8_t fSavedHealth = 0;
  bool fWarning = false;
  uint32_t fWarningEndMs = 0;
  AppDescriptorScanner fScan;
};

}  // namespace punder_can
