// app_descriptor.h
// The PunderWorks app descriptor: a fixed 80-byte struct in every firmware
// image that says which board and hardware it is for and which version it
// is (docs/design.md, "App descriptor"). Amidala reads it from an uploaded
// image before offering it to a node, and the node checks it again before
// switching to a new image.
//
// Needs only <stdint.h> and <string.h>: a sketch that isn't a PunderCAN node
// (Amidala V1, Amidala's own Wi-Fi OTA) can define and scan descriptors.
#pragma once

#include <stddef.h>
#include <stdint.h>
#include <string.h>

namespace punder_can {

// The layout is fixed and the same on every MCU and in Rust (DPS):
// little-endian, 8-byte aligned. Change it only with a new `layout` value.
struct AppDescriptor {
  static constexpr uint8_t kLayout = 1;
  static constexpr size_t kBoardLen = 48;

  char magic[8];        // 'P','W','A','p','p','D','s','c' (no NUL)
  uint8_t layout;       // kLayout
  uint8_t hwMajor;      // the hardware this image runs on
  uint8_t hwMinorMin;
  uint8_t hwMinorMax;   // inclusive
  uint8_t swMajor;      // reported in GetNodeInfo
  uint8_t swMinor;      // reported in GetNodeInfo
  uint8_t swPatch;      // shown by Amidala; GetNodeInfo has no field for it
  uint8_t reserved0;
  uint32_t vcsCommit;   // short git hash; reported in GetNodeInfo
  uint32_t reserved[3];
  char board[kBoardLen];  // the node name, e.g. "com.punderworks.body"; NUL-padded

  // The hardware version (major, minor) is one this image runs on.
  bool fits(uint8_t major, uint8_t minor) const {
    return major == hwMajor && minor >= hwMinorMin && minor <= hwMinorMax;
  }
  // The image is for this node name and hardware.
  bool fits(const char *name, uint8_t major, uint8_t minor) const {
    return name && strncmp(board, name, kBoardLen) == 0 && fits(major, minor);
  }
};

static_assert(sizeof(AppDescriptor) == 80, "the descriptor is 80 bytes on every target");
static_assert(offsetof(AppDescriptor, layout) == 8, "layout");
static_assert(offsetof(AppDescriptor, vcsCommit) == 16, "layout");
static_assert(offsetof(AppDescriptor, board) == 32, "layout");

// True for a well-formed descriptor: the magic, a known layout, and a board
// name that is non-empty and NUL-terminated.
bool appDescriptorValid(const AppDescriptor &d);

// Finds the descriptor in an image fed to it in pieces, in order, as it
// streams in or from memory in one call. Looks at every 4-byte-aligned
// offset (an ESP32 image file keeps segments only 4-byte aligned).
//
// It holds the magic bit-inverted, so the scanner's own code doesn't put a
// second copy of the magic in the image that contains it.
class AppDescriptorScanner {
public:
  void reset() { *this = AppDescriptorScanner(); }
  void feed(const uint8_t *data, size_t len);

  // Valid descriptors seen so far. An image is usable only with exactly one.
  uint32_t count() const { return fCount; }
  // The first one, and its offset in the image; valid when count() > 0.
  const AppDescriptor &found() const { return fFound; }
  uint32_t foundAt() const { return fFoundAt; }
  // Bytes fed so far.
  uint32_t size() const { return fPos; }

private:
  void step(uint8_t b);

  uint8_t fRing[sizeof(AppDescriptor)] = {};
  uint8_t fHead = 0;
  uint32_t fPos = 0;
  uint32_t fCount = 0;
  uint32_t fFoundAt = 0;
  AppDescriptor fFound = {};
};

}  // namespace punder_can

// Defines this image's descriptor as `name`, kept by the linker. Use once,
// at namespace scope, in one .cpp file:
//
//   PUNDERCAN_APP_DESCRIPTOR(kAppDesc, "com.punderworks.body", 1, 0, 3, 2, 0, 1, 0x1a2b3c4d);
//   ...
//   node.setIdentity(punder_can::identityFrom(kAppDesc, hwMinor));
//
// hwMajor, hwMinorMin, hwMinorMax, then swMajor, swMinor, swPatch, vcsCommit.
//
// The linker keeps it only if something reads it (--gc-sections; `retain`
// isn't honoured by every toolchain, e.g. the ESP32-S3's). A node reads it
// through identityFrom(); a sketch that isn't a node must read it somewhere
// too, e.g. to print its version. CI checks an example image carries it.
#define PUNDERCAN_APP_DESCRIPTOR(name, board_, hwMajor_, hwMinorMin_, hwMinorMax_, swMajor_, swMinor_, swPatch_, \
                                 vcsCommit_)                                                                     \
  alignas(8) __attribute__((used)) const ::punder_can::AppDescriptor name = {                  \
      {'P', 'W', 'A', 'p', 'p', 'D', 's', 'c'},                                                                   \
      ::punder_can::AppDescriptor::kLayout,                                                                       \
      (hwMajor_),                                                                                                 \
      (hwMinorMin_),                                                                                              \
      (hwMinorMax_),                                                                                              \
      (swMajor_),                                                                                                 \
      (swMinor_),                                                                                                 \
      (swPatch_),                                                                                                 \
      0,                                                                                                          \
      (vcsCommit_),                                                                                               \
      {0, 0, 0},                                                                                                  \
      board_}
