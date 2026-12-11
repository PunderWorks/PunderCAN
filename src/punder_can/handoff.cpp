// handoff.cpp -- see handoff.h.
#include "punder_can/handoff.h"

#include <stddef.h>
#include <string.h>

#include "punder_can/image_check.h"

namespace punder_can {

static constexpr size_t kCovered = offsetof(HandoffRecord, crc);

void HandoffRecord::write(void *area, uint8_t source, const uint8_t *path, uint8_t pathLen) {
  HandoffRecord r;
  memset(&r, 0, sizeof(r));
  r.magic = kMagic;
  r.source = source;
  r.pathLen = pathLen > kMaxPath ? kMaxPath : pathLen;
  if (r.pathLen) memcpy(r.path, path, r.pathLen);
  r.crc = crc32(reinterpret_cast<const uint8_t *>(&r), kCovered);
  memcpy(area, &r, sizeof(r));
}

bool HandoffRecord::take(void *area, HandoffRecord *out) {
  HandoffRecord r;
  memcpy(&r, area, sizeof(r));
  memset(area, 0, sizeof(r));
  bool ok = r.magic == kMagic && r.pathLen > 0 && r.pathLen <= kMaxPath &&
            r.crc == crc32(reinterpret_cast<const uint8_t *>(&r), kCovered);
  if (ok) *out = r;
  return ok;
}

}  // namespace punder_can
