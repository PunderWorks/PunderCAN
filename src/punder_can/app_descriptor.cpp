// app_descriptor.cpp -- see app_descriptor.h.
#include "punder_can/app_descriptor.h"

namespace punder_can {

namespace {

// "PWAppDsc", each byte inverted: the scanner never holds the magic itself.
constexpr uint8_t kMagicInv[8] = {
    (uint8_t)~'P', (uint8_t)~'W', (uint8_t)~'A', (uint8_t)~'p',
    (uint8_t)~'p', (uint8_t)~'D', (uint8_t)~'s', (uint8_t)~'c',
};

bool magicAt(const uint8_t *b, size_t i) { return (uint8_t)~b[i] == kMagicInv[i]; }

}  // namespace

bool appDescriptorValid(const AppDescriptor &d) {
  const uint8_t *b = reinterpret_cast<const uint8_t *>(&d);
  for (size_t i = 0; i < sizeof(d.magic); i++) {
    if (!magicAt(b, i)) return false;
  }
  if (d.layout != AppDescriptor::kLayout) return false;
  if (d.board[0] == '\0') return false;
  return memchr(d.board, '\0', AppDescriptor::kBoardLen) != nullptr;
}

void AppDescriptorScanner::feed(const uint8_t *data, size_t len) {
  for (size_t i = 0; i < len; i++) step(data[i]);
}

// The last 80 bytes are kept in a ring. When the byte that completes an
// 80-byte window arrives and the window starts at a 4-aligned offset with
// the magic's first byte, the window is copied out and checked in full.
// Every aligned start is checked, overlapping ones included, with constant
// stack and work only on a first-byte match.
void AppDescriptorScanner::step(uint8_t b) {
  constexpr uint32_t kLen = sizeof(AppDescriptor);
  fRing[fHead] = b;
  fHead = (uint8_t)((fHead + 1) % kLen);  // now the window's first byte
  uint32_t pos = fPos++;
  if (pos + 1 < kLen) return;
  uint32_t start = pos + 1 - kLen;
  if (start % 4 != 0 || (uint8_t)~fRing[fHead] != kMagicInv[0]) return;
  AppDescriptor d;
  uint8_t *out = reinterpret_cast<uint8_t *>(&d);
  memcpy(out, fRing + fHead, kLen - fHead);
  memcpy(out + (kLen - fHead), fRing, fHead);
  if (!appDescriptorValid(d)) return;
  if (fCount++ == 0) {
    fFound = d;
    fFoundAt = start;
  }
}

}  // namespace punder_can
