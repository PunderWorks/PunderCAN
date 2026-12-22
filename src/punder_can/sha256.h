// sha256.h
// SHA-256 (FIPS 180-4), streamed: no heap, no platform library, so the ESP
// image check runs natively and on every chip. The Rust crate uses the sha2
// crate for the same job.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace punder_can {

class Sha256 {
public:
  static constexpr size_t kDigestLen = 32;

  Sha256() { reset(); }
  void reset();
  void update(const uint8_t *data, size_t len);
  // The digest of everything fed so far. Doesn't change the state, so
  // feeding can go on afterwards.
  void digest(uint8_t out[kDigestLen]) const;

private:
  void block(const uint8_t *p);

  uint32_t fH[8];
  uint8_t fBuf[64];
  size_t fBufLen;
  uint64_t fTotal;  // bytes
};

}  // namespace punder_can
