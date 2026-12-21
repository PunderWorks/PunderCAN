// serial_bridge.h
// Serial bridging (docs/design.md, "Serial bridging"): a serial device on
// the bus through DroidCANBridge. The bridge side is here: SerialBridge owns
// the node's subscriptions and routes them to up to kMaxPorts
// SerialBridgePorts, one per UART. The host side is serial_link.h.
#pragma once

#include <stdint.h>

#include <canard.h>

#include "punder_can/byte_ring.h"
#include "punder_can/types.h"

namespace punder_can {

namespace serial {
// punderworks.serial.Configure's formats and results.
constexpr uint8_t kFormat8N1 = 0;
constexpr uint8_t kFormat8E1 = 1;
constexpr uint8_t kFormat8O1 = 2;
constexpr uint8_t kFormat8N2 = 3;
constexpr uint8_t kResultOk = 0;
constexpr uint8_t kResultNoPort = 1;
constexpr uint8_t kResultBadBaud = 2;
constexpr uint8_t kResultBadFormat = 3;

// punderworks.serial.GetPortInfo's profiles: what a port is connected to.
// Bridges store these numbers, so a value never changes meaning.
constexpr uint8_t kProfileCustom = 0;
constexpr uint8_t kProfileAstroPixels = 1;
constexpr uint8_t kProfilePsiPro = 2;
constexpr uint8_t kProfileMaestro = 3;
constexpr uint8_t kProfileHcr = 4;

constexpr uint8_t kMaxData = 64;          // bytes in one Data message
constexpr uint8_t kMaxLabel = 32;         // characters in a port's label
constexpr uint8_t kDataPriority = 16;     // Data and Credit
constexpr uint8_t kConfigurePriority = 24;
constexpr uint8_t kPortInfoPriority = 24;
// Pool blocks Data never takes: room to receive, and to send NodeStatus,
// Credit and answers, while a busy bus keeps frames queued.
constexpr uint16_t kPoolReserve = 8;
}  // namespace serial

// The UART behind a port: the STM32 adapter in DroidCANBridge's repo.
class UartControl {
public:
  virtual ~UartControl() {}
  // Applies a baud rate (0: keep the current one) and a serial::kFormat*
  // (already checked). Sets *actualBaud to the rate now in use. Returns
  // serial::kResultOk or kResultBadBaud.
  virtual uint8_t apply(uint32_t baud, uint8_t format, uint32_t *actualBaud) = 0;
  // The baud rate and serial::kFormat* in use now, however they were set
  // (Configure, or the firmware's own defaults at boot). GetPortInfo
  // reports them.
  virtual uint32_t baud() const = 0;
  virtual uint8_t format() const = 0;
};

// One UART: its two byte buffers and its host. The bridge pins the host in
// the node table (Node::pin) while it has one, so it always notices the host
// going offline, however many boards share the bus. The firmware moves bytes
// between the UART and the port; SerialBridge moves them over CAN.
class SerialBridgePort {
public:
  struct Stats {
    uint32_t fromDevice = 0;    // bytes sent to the host
    uint32_t noHost = 0;        // device bytes dropped: no host
    uint32_t rxFull = 0;        // device bytes dropped: buffer full
    uint32_t toDevice = 0;      // bytes from the host, accepted
    uint32_t overrun = 0;       // host bytes dropped: past its credit
    uint32_t lost = 0;          // host messages missed (gaps in seq)
    uint32_t credits = 0;       // Credit messages sent
  };

  // `rx` holds the device's bytes until they go over CAN; `tx` holds the
  // host's until the UART takes them. Its size is the credit window.
  SerialBridgePort(uint8_t port, uint8_t *rx, uint16_t rxCap, uint8_t *tx, uint16_t txCap, UartControl &uart)
      : fPort(port), fRx(rx, rxCap), fTx(tx, txCap), fUart(uart) {}

  // Bytes the device sent (from the UART's RX). Returns how many were kept:
  // none until a host configures the port.
  uint16_t onUartRx(const uint8_t *data, uint16_t len, uint32_t nowMs);
  // Up to `max` of the host's bytes for the UART's TX; returns the count.
  uint16_t nextUartTx(uint8_t *out, uint16_t max);

  // Sets what GetPortInfo reports: a serial::kProfile* (any value; a newer
  // bridge may know profiles this library doesn't name) and the builder's
  // label, NUL-terminated, at most serial::kMaxLabel printable ASCII
  // characters (null or "": none). Returns false, changing nothing, for a
  // label too long or with other characters.
  bool setInfo(uint8_t profile, const char *label);

  uint8_t port() const { return fPort; }
  uint8_t host() const { return fHost; }  // 0: none
  uint8_t profile() const { return fProfile; }
  const char *label() const { return fLabel; }
  uint16_t pendingToHost() const { return fRx.size(); }
  uint16_t pendingToDevice() const { return fTx.size(); }
  const Stats &stats() const { return fStats; }

private:
  friend class SerialBridge;

  void setHost(uint8_t host);

  uint8_t fPort;
  ByteRing fRx;
  ByteRing fTx;
  UartControl &fUart;
  uint8_t fHost = 0;
  uint8_t fProfile = serial::kProfileCustom;
  char fLabel[serial::kMaxLabel + 1] = {};
  uint8_t fSendSeq = 0;         // next Data seq to the host
  uint8_t fExpectSeq = 0;       // next Data seq from the host
  bool fCreditDue = false;
  uint16_t fDrained = 0;        // bytes the UART took since the last Credit
  uint32_t fLastCreditMs = 0;
  uint32_t fLastRxMs = 0;
  Stats fStats;
};

class SerialBridge {
public:
  static constexpr uint8_t kMaxPorts = 4;
  static constexpr uint32_t kQuietMs = 2;          // send a partial batch after this
  static constexpr uint32_t kCreditPeriodMs = 1000;

  struct Stats {
    uint32_t sendFailed = 0;    // broadcasts the node refused (retried)
    uint32_t poolWaits = 0;     // Data held back to keep serial::kPoolReserve free
    uint32_t replyFailed = 0;   // Configure and GetPortInfo answers the node refused
    uint32_t hostsLost = 0;     // hosts forgotten when they went offline or restarted
    uint32_t pinFailed = 0;     // a host couldn't be pinned (Node::maxPins() taken)
  };

  // Registers Data, Configure, GetPortInfo and a node listener. Call once at
  // boot, before start(). False if a table is full.
  bool attach(Node &node);
  // Adds a port (before start()). False when full or the number is taken.
  bool add(SerialBridgePort &port);
  // Sends batched device bytes and Credit. Call every loop.
  void tick(uint32_t nowMs);

  const Stats &stats() const { return fStats; }

private:
  static void onData(void *ctx, Node &node, const CanardRxTransfer &t);
  static void onConfigure(void *ctx, Node &node, const CanardRxTransfer &t);
  static void onPortInfo(void *ctx, Node &node, const CanardRxTransfer &t);
  static void onNode(void *ctx, Node &node, const NodeInfo &info, NodeEvent ev);
  SerialBridgePort *find(uint8_t port) const;
  void setHost(SerialBridgePort &p, uint8_t host);
  bool hosting(uint8_t host) const;
  bool sendCredit(SerialBridgePort &p, uint32_t nowMs);
  void sendData(SerialBridgePort &p, uint32_t nowMs);

  Node *fNode = nullptr;
  SerialBridgePort *fPorts[kMaxPorts] = {};
  uint8_t fCount = 0;
  uint8_t fDataTid = 0;
  uint8_t fCreditTid = 0;
  Stats fStats;
};

}  // namespace punder_can
