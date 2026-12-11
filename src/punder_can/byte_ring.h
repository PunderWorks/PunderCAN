// byte_ring.h
// A byte FIFO over a caller-provided buffer: no heap. Not thread-safe; a
// UART interrupt hands bytes to the main loop through its own buffer.
#pragma once

#include <stdint.h>

namespace punder_can {

class ByteRing {
public:
  ByteRing() {}
  ByteRing(uint8_t *buf, uint16_t cap) : fBuf(buf), fCap(buf ? cap : 0) {}

  uint16_t size() const { return fSize; }
  uint16_t capacity() const { return fCap; }
  uint16_t space() const { return (uint16_t)(fCap - fSize); }

  // Appends up to n bytes; returns how many fit.
  uint16_t push(const uint8_t *data, uint16_t n) {
    if (n > space()) n = space();
    for (uint16_t i = 0; i < n; i++) fBuf[(uint32_t)(fHead + fSize + i) % fCap] = data[i];
    fSize = (uint16_t)(fSize + n);
    return n;
  }
  // Copies up to n bytes from the front without removing them.
  uint16_t peek(uint8_t *out, uint16_t n) const {
    if (n > fSize) n = fSize;
    for (uint16_t i = 0; i < n; i++) out[i] = fBuf[(uint32_t)(fHead + i) % fCap];
    return n;
  }
  void drop(uint16_t n) {
    if (n > fSize) n = fSize;
    if (fCap) fHead = (uint16_t)((fHead + n) % fCap);
    fSize = (uint16_t)(fSize - n);
  }
  uint16_t pop(uint8_t *out, uint16_t n) {
    n = peek(out, n);
    drop(n);
    return n;
  }
  void clear() { fHead = fSize = 0; }

private:
  uint8_t *fBuf = nullptr;
  uint16_t fCap = 0;
  uint16_t fHead = 0;
  uint16_t fSize = 0;
};

}  // namespace punder_can
