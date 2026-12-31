// node_ids.h
// The bus's static node IDs (docs/design.md, "The bus"), in one place so
// every board checks against the same numbers. The Rust crate mirrors them
// in rust/src/node_ids.rs.
#pragma once

#include <stdint.h>

namespace punder_can {
namespace node_ids {

constexpr uint8_t kAmidala = 10;          // Amidala's default
// WirelessCAN gateways' block: every gateway takes an ID here, and no other
// board may.
constexpr uint8_t kWirelessMin = 40;
constexpr uint8_t kWirelessMax = 49;
// Vocalizer CAN (the HCR vocalizer's own CAN node): one ID, no other board
// may take it.
constexpr uint8_t kVocalizer = 50;
constexpr uint8_t kDpsBase = 60;          // DroidPowerSense; its circuits follow (61, 62)
// DroidCANBridge's block: every bridge takes an ID here, and no other board
// may.
constexpr uint8_t kBridgeMin = 70;
constexpr uint8_t kBridgeMax = 99;
// MaestroCAN's block: every MaestroCAN picks a free ID here for itself and
// keeps it, and no other board may take one.
constexpr uint8_t kMaestroMin = 100;
constexpr uint8_t kMaestroMax = 119;

constexpr bool isWireless(uint8_t id) { return id >= kWirelessMin && id <= kWirelessMax; }
constexpr bool isBridge(uint8_t id) { return id >= kBridgeMin && id <= kBridgeMax; }
constexpr bool isMaestro(uint8_t id) { return id >= kMaestroMin && id <= kMaestroMax; }

}  // namespace node_ids
}  // namespace punder_can
