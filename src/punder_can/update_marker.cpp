#include "punder_can/update_marker.h"

#include <string.h>

#include "punder_can/image_check.h"  // crc32()

namespace punder_can {

constexpr size_t UpdateMarker::kSize;

namespace {
const uint8_t kMagic[4] = {'D', 'P', 'U', 'M'};
}

void UpdateMarker::encode(uint8_t out[kSize]) const {
  memset(out, 0, kSize);
  memcpy(out, kMagic, 4);
  for (int i = 0; i < 4; i++) out[4 + i] = (uint8_t)(slotAddress >> (8 * i));
  out[8] = sourceNode;
  uint32_t crc = crc32(out, 12);
  for (int i = 0; i < 4; i++) out[12 + i] = (uint8_t)(crc >> (8 * i));
}

bool UpdateMarker::decode(const uint8_t *b, size_t len, UpdateMarker *out) {
  if (len < kSize || memcmp(b, kMagic, 4) != 0 || b[9] || b[10] || b[11]) return false;
  uint32_t crc = crc32(b, 12);
  for (int i = 0; i < 4; i++) {
    if (b[12 + i] != (uint8_t)(crc >> (8 * i))) return false;
  }
  if (b[8] < 1 || b[8] > 127) return false;
  out->slotAddress = (uint32_t)b[4] | (uint32_t)b[5] << 8 | (uint32_t)b[6] << 16 | (uint32_t)b[7] << 24;
  out->sourceNode = b[8];
  return true;
}

}  // namespace punder_can
