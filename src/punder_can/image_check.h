// image_check.h
// The STM32 bridge's image check and boot decision (docs/design.md, "STM32
// bridge CAN bootloader"). scripts/stamp_image.py writes the image size and
// a CRC-32 into the app descriptor's reserved words after the build; the
// bootloader checks them on every boot and runs only an intact image.
// ESP32 images are never stamped.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "punder_can/app_descriptor.h"

namespace punder_can {

// reserved[2] of a stamped descriptor: "STMP".
constexpr uint32_t kImageStamp = 0x53544D50;

// CRC-32 (IEEE 802.3, as zlib's crc32()), bit by bit: no table, so it fits a
// 32 KB bootloader. Chain calls by passing the last result as `crc`.
uint32_t crc32(const uint8_t *data, size_t len, uint32_t crc = 0);

// The descriptor says stamp_image.py stamped its image: reserved[0] is the
// image size and reserved[1] its CRC.
inline bool imageStamped(const AppDescriptor &d) { return d.reserved[2] == kImageStamp; }

// The CRC stamp_image.py computes: the whole image with the descriptor's
// reserved[0] and reserved[1] read as 0. `descOffset` is where the
// descriptor starts.
uint32_t imageCrc(const uint8_t *image, uint32_t size, uint32_t descOffset);

struct ImageCheck {
  enum class Status : uint8_t {
    kOk,
    kNoDescriptor,   // none, or more than one, within the stamped size
    kNotStamped,
    kBadSize,        // the stamped size doesn't fit the region or the descriptor
    kBadCrc,
  };
  Status status = Status::kNoDescriptor;
  uint32_t descOffset = 0;   // valid unless kNoDescriptor
  uint32_t size = 0;         // the stamped size, valid from kBadSize on
  AppDescriptor desc = {};   // valid unless kNoDescriptor
};

// Checks the image at the start of `region` (the application's flash): one
// valid descriptor, stamped, with a size that fits and a matching CRC.
// Erased flash (0xFF) has no descriptor.
ImageCheck checkImage(const uint8_t *region, uint32_t regionSize);

// What the bootloader does at reset.
enum class BootAction : uint8_t {
  kRunApp,       // no handoff, and the application checks out
  kUpdate,       // a handoff record: update from its source and path
  kMaintenance,  // no good application: stay on the bus, accept an update
};

inline BootAction bootDecision(bool haveHandoff, ImageCheck::Status app) {
  if (haveHandoff) return BootAction::kUpdate;
  return app == ImageCheck::Status::kOk ? BootAction::kRunApp : BootAction::kMaintenance;
}

}  // namespace punder_can
