// esp_image.h
// Checks an ESP application image (the .bin espflash or esptool writes) as
// it streams in, the way ESP-IDF's esp_image_verify does for what matters
// here: the header, the chip, the segment layout, the XOR checksum and the
// appended SHA-256. The C++ side of the Rust crate's update::image
// (docs/design.md, "ESP image check").
//
// A board without ESP-IDF's OTA (esp_ota_end checks the image) checks a
// received image itself before selecting its slot.
//
// The layout (ESP-IDF esp_app_format.h):
// - a 24-byte header: magic 0xE9, the segment count, flash settings, the
//   entry point, then an extended part with the chip ID (bytes 12-13) and
//   hash_appended (byte 23);
// - each segment: an 8-byte header (load address, data length), then data;
// - zero padding so the checksum byte ends on a 16-byte boundary, then the
//   checksum: 0xEF XORed with every byte of segment data;
// - with hash_appended, the SHA-256 of everything before it.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "punder_can/sha256.h"

namespace punder_can {

// Chip IDs in the image header (ESP-IDF esp_chip_id_t).
constexpr uint16_t kEspChipEsp32C3 = 5;
constexpr uint16_t kEspChipEsp32S3 = 9;
constexpr uint16_t kEspChipEsp32C5 = 23;

class EspImageCheck {
public:
  enum class Error : uint8_t {
    kNone,
    kBadMagic,
    kWrongChip,        // built for another chip: see badValue()
    kBadSegmentCount,  // see badValue()
    kNoHash,           // without an appended SHA-256 there is nothing to check against
    kTooLarge,         // longer than the slot
    kTruncated,        // ended before the image did
    kTrailingData,     // more bytes after the image
    kBadChecksum,
    kBadHash,
  };

  // Checks an image for chipId that must fit in maxLen bytes (the slot).
  EspImageCheck(uint16_t chipId, uint32_t maxLen);

  // Feeds the next bytes. After an error, further bytes are ignored.
  void feed(const uint8_t *data, size_t len);
  // kNone, with the image length in *len, once it is complete and correct;
  // otherwise why not (kTruncated if it simply isn't finished).
  Error finish(uint32_t *len) const;
  // The chip ID or segment count that kWrongChip or kBadSegmentCount saw.
  uint16_t badValue() const { return fBadValue; }
  // Bytes fed so far.
  uint32_t fed() const { return fPos; }

private:
  enum class State : uint8_t { kHeader, kSegmentHeader, kSegmentData, kPadding, kChecksum, kHash, kDone, kFailed };

  size_t step(const uint8_t *data, size_t len);
  size_t collect(const uint8_t *data, size_t len, size_t want);
  void checkHeader();
  void afterSegment();
  void fail(Error e) {
    fState = State::kFailed;
    fError = e;
  }

  uint16_t fChipId;
  uint32_t fMaxLen;
  State fState = State::kHeader;
  Error fError = Error::kNone;
  uint16_t fBadValue = 0;
  uint32_t fPos = 0;
  uint8_t fSegmentsLeft = 0;
  uint32_t fRemaining = 0;  // of the current segment's data
  uint8_t fBuf[Sha256::kDigestLen];
  size_t fBufLen = 0;
  uint8_t fChecksum;
  Sha256 fSha;
};

}  // namespace punder_can
