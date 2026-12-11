// updater.h
// Amidala's side of a firmware update over CAN (docs/design.md, "Firmware
// update"): checks the staged image against the target, sends
// uavcan.protocol.file.BeginFirmwareUpdate, serves the image through a
// FileServer while watching the target, and verifies the version it comes
// back with. One update at a time.
#pragma once

#include <stdint.h>

#include "punder_can/app_descriptor.h"
#include "punder_can/file_server.h"
#include "punder_can/types.h"

namespace punder_can {

class Updater {
public:
  static constexpr uint8_t kPriority = CANARD_TRANSFER_PRIORITY_LOW;  // 24
  static constexpr uint32_t kBeginTimeoutMs = 1000;
  static constexpr uint32_t kNoReadMs = 10000;  // no file.Read for this long: failed
  static constexpr uint32_t kBackMs = 30000;    // not back this long after the last read (or a restart)
  static constexpr uint32_t kSettleMs = 60000;  // after it comes back, watch for a rollback
  // A status without SOFTWARE_UPDATE this long after the target accepted
  // means it gave up (its NodeStatus period is 1 s).
  static constexpr uint32_t kStatusSettleMs = 1500;

  enum class State : uint8_t {
    kIdle,          // never started
    kBeginning,     // BeginFirmwareUpdate sent
    kTransferring,  // the target is reading the image
    kRestarting,    // the last byte was read; waiting for the target to restart
    kVerifying,     // it restarted; waiting for its GetNodeInfo
    kSettling,      // the new version is running; watching for a rollback
    kDone,          // see result()
  };

  enum class Result : uint8_t {
    kNone,          // not finished
    kOk,            // the new version ran through kSettleMs
    kBusy,          // start(): an update is already running
    kNoDescriptor,  // start(): the image hasn't exactly one valid app descriptor
    kNoTarget,      // start(): the target isn't online and identified
    kWrongBoard,    // start(): the image is for another board or hardware
    kSendFailed,    // start(): BeginFirmwareUpdate couldn't be queued
    kRefused,       // the target refused; refusal() says why
    kNoAnswer,      // BeginFirmwareUpdate wasn't answered
    kNoReads,       // the target stopped reading for kNoReadMs
    kAborted,       // the target left SOFTWARE_UPDATE without restarting
    kNotBack,       // the target didn't come back (and identify) in time
    kOldVersion,    // it came back with the version it had
    kWrongVersion,  // it came back with neither version
    kRolledBack,    // the new version ran, then the old one came back
  };

  // Registers the node listener. Call once at boot, before start(). False if
  // the node's listener table is full.
  bool attach(Node &node, FileServer &server);

  // The image's descriptor, if it has exactly one valid one. Reads it all.
  static bool readDescriptor(ImageSource &image, AppDescriptor *out);
  // The image is for this node: identified, same name, hardware in range.
  static bool fits(const AppDescriptor &d, const NodeInfo &n);

  // Starts updating `target` with `image`, which must stay valid until the
  // update is done. kNone when started; otherwise why not, and nothing
  // changes.
  Result start(uint8_t target, ImageSource &image, uint32_t nowMs);
  // Call every loop.
  void tick(uint32_t nowMs);

  State state() const { return fState; }
  Result result() const { return fResult; }
  // Until the target settles: block Amidala's own OTA and restart meanwhile.
  bool busy() const { return fState != State::kIdle && fState != State::kDone; }
  uint8_t target() const { return fTarget; }
  const AppDescriptor &descriptor() const { return fDesc; }
  uint32_t size() const { return fSize; }
  uint32_t sent() const { return fSent; }        // bytes the target has read
  // A target that restarted before reading anything handed the update to
  // its bootloader (the STM32 bridge); the update carries on.
  bool handedOff() const { return fHandoffs != 0; }
  const char *refusal() const { return fRefusal; }  // with kRefused
  static const char *stateName(State s);
  static const char *resultName(Result r);

private:
  static void onBegin(void *ctx, Node &node, CallStatus st, const CanardRxTransfer *t);
  static void onNodeEvent(void *ctx, Node &node, const NodeInfo &info, NodeEvent ev);
  void onTargetEvent(const NodeInfo &info, NodeEvent ev);
  void verify(const NodeInfo &info);
  bool isNew(const NodeInfo &n) const;
  void noteReads();
  void endTransfer();
  void finish(Result r);

  Node *fNode = nullptr;
  FileServer *fServer = nullptr;
  ImageSource *fImage = nullptr;
  State fState = State::kIdle;
  Result fResult = Result::kNone;
  uint8_t fTarget = 0;
  AppDescriptor fDesc = {};
  uint8_t fOldMajor = 0, fOldMinor = 0;
  uint32_t fOldVcs = 0;
  uint32_t fSize = 0;
  uint32_t fSent = 0;
  bool fReadSeen = false;    // the target has read the image at least once
  uint8_t fHandoffs = 0;     // restarts before the first read (STM32 bootloader)
  uint32_t fLastReadMs = 0;  // or when reading may start
  uint32_t fBeganMs = 0;
  uint32_t fRestartMs = 0;
  uint32_t fSettleEndMs = 0;
  bool fSawUpdating = false;
  bool fRechecking = false;  // restarted again while settling
  char fRefusal[128] = {};
};

}  // namespace punder_can
