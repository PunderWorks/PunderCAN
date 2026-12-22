// update_marker.h
// The PunderWorks update marker (docs/design.md, "Rollback"): written just
// before a board switches to an image it received over CAN, so the new image
// knows it came over CAN and which node sent it. The C++ side of the Rust
// crate's update::marker, byte for byte.
//
// A board keeps it alone in a flash sector of its own choosing that survives
// every kind of reset. Writing it means erasing that sector and programming
// UpdateMarker::encode(); clearing it means erasing the sector. An erased
// sector reads as no marker. ESP-IDF boards using esp32/esp32_ota.h keep
// their own marker there instead; this one is for boards without it.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace punder_can {

struct UpdateMarker {
  static constexpr size_t kSize = 16;

  // Flash address of the OTA slot the new image was written to.
  uint32_t slotAddress = 0;
  // The node to hear from before confirming: BeginFirmwareUpdate's
  // source_node_id, or the node that sent the request when that is 0.
  uint8_t sourceNode = 0;

  // Layout: magic "DPUM" (it started in DroidPowerSense), slot address (LE),
  // source node, 3 zero bytes, CRC-32 of the first 12 bytes (LE).
  void encode(uint8_t out[kSize]) const;
  // The marker in bytes (len at least kSize), or false for erased flash, a
  // torn write or anything else that isn't a whole marker.
  static bool decode(const uint8_t *bytes, size_t len, UpdateMarker *out);
};

}  // namespace punder_can
