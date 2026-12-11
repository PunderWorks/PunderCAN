// image_check.cpp -- see image_check.h.
#include "punder_can/image_check.h"

namespace punder_can {

// reserved[0] and reserved[1]: read as 0 for the CRC.
static constexpr uint32_t kStampAt = offsetof(AppDescriptor, reserved);
static constexpr uint32_t kStampLen = 8;

uint32_t crc32(const uint8_t *data, size_t len, uint32_t crc) {
  crc = ~crc;
  for (size_t i = 0; i < len; i++) {
    crc ^= data[i];
    for (int b = 0; b < 8; b++) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
  }
  return ~crc;
}

uint32_t imageCrc(const uint8_t *image, uint32_t size, uint32_t descOffset) {
  static const uint8_t zeros[kStampLen] = {};
  uint32_t a = descOffset + kStampAt;
  uint32_t crc = crc32(image, a);
  crc = crc32(zeros, kStampLen, crc);
  return crc32(image + a + kStampLen, size - a - kStampLen, crc);
}

ImageCheck checkImage(const uint8_t *region, uint32_t regionSize) {
  ImageCheck out;
  AppDescriptorScanner scan;
  // Find the first descriptor; it says how far the image goes.
  const uint32_t kStep = 256;
  uint32_t pos = 0;
  while (pos < regionSize && scan.count() == 0) {
    uint32_t n = regionSize - pos < kStep ? regionSize - pos : kStep;
    scan.feed(region + pos, n);
    pos += n;
  }
  if (scan.count() == 0) return out;
  out.descOffset = scan.foundAt();
  out.desc = scan.found();
  if (!imageStamped(out.desc)) {
    out.status = ImageCheck::Status::kNotStamped;
    return out;
  }
  out.size = out.desc.reserved[0];
  if (out.size > regionSize || out.size < out.descOffset + sizeof(AppDescriptor)) {
    out.status = ImageCheck::Status::kBadSize;
    return out;
  }
  // Exactly one descriptor within the image. The scanner may have read past
  // the image's end looking for the first; count only what lies inside.
  if (pos > out.size) {
    scan.reset();
    scan.feed(region, out.size);
  } else {
    scan.feed(region + pos, out.size - pos);
  }
  if (scan.count() != 1) {
    out.status = ImageCheck::Status::kNoDescriptor;
    return out;
  }
  out.status = imageCrc(region, out.size, out.descOffset) == out.desc.reserved[1] ? ImageCheck::Status::kOk
                                                                                    : ImageCheck::Status::kBadCrc;
  return out;
}

}  // namespace punder_can
