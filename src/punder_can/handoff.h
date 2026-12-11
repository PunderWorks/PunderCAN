// handoff.h
// How the STM32 bridge's application hands a firmware update to its CAN
// bootloader (docs/design.md, "STM32 bridge CAN bootloader"). The
// application accepts BeginFirmwareUpdate, writes a HandoffRecord to RAM
// that survives a reset (a .noinit section at an address both images
// agree on), and resets; the bootloader takes the record and runs the
// update itself.
#pragma once

#include <stdint.h>

#include "punder_can/updatee.h"

namespace punder_can {

struct HandoffRecord {
  static constexpr uint32_t kMagic = 0x464F4448;  // "HDOF"
  static constexpr uint8_t kMaxPath = Updatee::kMaxPath;

  uint32_t magic;
  uint8_t source;       // the file server's node ID
  uint8_t pathLen;
  uint8_t reserved[2];
  uint8_t path[kMaxPath];
  uint32_t crc;         // CRC-32 of everything above: RAM after power-up is noise

  // Writes a record into `area` (at least sizeof(HandoffRecord) bytes; any
  // alignment).
  static void write(void *area, uint8_t source, const uint8_t *path, uint8_t pathLen);
  // Reads the record in `area` into *out and clears it, so it is used once.
  // False, and still cleared, if there's no valid record.
  static bool take(void *area, HandoffRecord *out);
};

static_assert(sizeof(HandoffRecord) == 212, "the bootloader and the application share this layout");

// The application's FirmwareSink: it never writes flash. On
// BeginFirmwareUpdate the Updatee answers OK, calls handoff() (which writes
// the record) and, after Updatee::kRestartDelayMs, restart().
class HandoffSink : public FirmwareSink {
public:
  // `area`: the .noinit RAM the bootloader reads. `reset`: the MCU reset
  // (NVIC_SystemReset on the STM32).
  HandoffSink(void *area, void (*reset)(void *ctx), void *ctx) : fArea(area), fReset(reset), fCtx(ctx) {}

  const char *unusableReason() const override { return fArea && fReset ? nullptr : "no bootloader handoff"; }
  bool handoff(uint8_t source, const uint8_t *path, uint8_t pathLen) override {
    HandoffRecord::write(fArea, source, path, pathLen);
    return true;
  }
  void restart() override { fReset(fCtx); }

  // The bootloader writes the image; the application never does.
  uint32_t capacity() const override { return 0; }
  bool begin(uint32_t) override { return false; }
  bool write(uint32_t, const uint8_t *, uint16_t) override { return false; }
  bool finish(uint8_t) override { return false; }
  void abort() override {}

private:
  void *fArea;
  void (*fReset)(void *ctx);
  void *fCtx;
};

}  // namespace punder_can
