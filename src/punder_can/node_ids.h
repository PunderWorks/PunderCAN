// node_ids.h
// The bus's static node IDs (docs/design.md, "The bus"), in one place so
// every board checks against the same numbers.
#pragma once

#include <stdint.h>

namespace punder_can {
namespace node_ids {

constexpr uint8_t kAmidala = 10;          // Amidala's default
constexpr uint8_t kDpsBase = 60;          // DroidPowerSense; its circuits follow (61, 62)
// DroidCANBridge's block: every bridge takes an ID here, and no other board
// may.
constexpr uint8_t kBridgeMin = 70;
constexpr uint8_t kBridgeMax = 99;

constexpr bool isBridge(uint8_t id) { return id >= kBridgeMin && id <= kBridgeMax; }

}  // namespace node_ids
}  // namespace punder_can
