#include "punder_can/esp_image.h"

#include <string.h>

namespace punder_can {

namespace {
constexpr uint8_t kMagic = 0xE9;
constexpr uint8_t kMaxSegments = 16;
constexpr size_t kHeaderLen = 24;
constexpr size_t kSegmentHeaderLen = 8;
constexpr uint8_t kChecksumSeed = 0xEF;
}  // namespace

EspImageCheck::EspImageCheck(uint16_t chipId, uint32_t maxLen)
    : fChipId(chipId), fMaxLen(maxLen), fChecksum(kChecksumSeed) {
  memset(fBuf, 0, sizeof(fBuf));
}

void EspImageCheck::feed(const uint8_t *data, size_t len) {
  while (len > 0) {
    if (fState == State::kFailed) return;
    if ((uint64_t)fPos + len > fMaxLen) {
      fail(Error::kTooLarge);
      return;
    }
    // May consume nothing when it only changes state (a zero-length pad).
    size_t used = step(data, len);
    fPos += (uint32_t)used;
    data += used;
    len -= used;
  }
}

size_t EspImageCheck::collect(const uint8_t *data, size_t len, size_t want) {
  size_t n = want - fBufLen;
  if (n > len) n = len;
  fSha.update(data, n);
  memcpy(fBuf + fBufLen, data, n);
  fBufLen += n;
  return n;
}

void EspImageCheck::checkHeader() {
  uint16_t chip = (uint16_t)(fBuf[12] | fBuf[13] << 8);
  if (fBuf[0] != kMagic) {
    fail(Error::kBadMagic);
  } else if (fBuf[1] < 1 || fBuf[1] > kMaxSegments) {
    fBadValue = fBuf[1];
    fail(Error::kBadSegmentCount);
  } else if (chip != fChipId) {
    fBadValue = chip;
    fail(Error::kWrongChip);
  } else if (fBuf[23] != 1) {
    fail(Error::kNoHash);
  } else {
    fSegmentsLeft = fBuf[1];
    fState = State::kSegmentHeader;
  }
}

// After a segment: the next one, or the padding before the checksum (which
// may be empty).
void EspImageCheck::afterSegment() {
  fState = fSegmentsLeft > 0 ? State::kSegmentHeader : State::kPadding;
}

size_t EspImageCheck::step(const uint8_t *data, size_t len) {
  switch (fState) {
    case State::kHeader: {
      size_t n = collect(data, len, kHeaderLen);
      if (fBufLen == kHeaderLen) {
        fBufLen = 0;
        checkHeader();
      }
      return n;
    }
    case State::kSegmentHeader: {
      size_t n = collect(data, len, kSegmentHeaderLen);
      if (fBufLen == kSegmentHeaderLen) {
        fBufLen = 0;
        fSegmentsLeft--;
        fRemaining = (uint32_t)fBuf[4] | (uint32_t)fBuf[5] << 8 | (uint32_t)fBuf[6] << 16 |
                     (uint32_t)fBuf[7] << 24;
        if (fRemaining == 0) afterSegment();
        else fState = State::kSegmentData;
      }
      return n;
    }
    case State::kSegmentData: {
      size_t n = len < fRemaining ? len : fRemaining;
      for (size_t i = 0; i < n; i++) fChecksum ^= data[i];
      fSha.update(data, n);
      fRemaining -= (uint32_t)n;
      if (fRemaining == 0) afterSegment();
      return n;
    }
    case State::kPadding: {
      // Pad so the checksum byte's offset + 1 is a multiple of 16.
      size_t toChecksum = 15 - fPos % 16;
      size_t n = len < toChecksum ? len : toChecksum;
      fSha.update(data, n);
      if (n == toChecksum) fState = State::kChecksum;
      return n;
    }
    case State::kChecksum:
      fSha.update(data, 1);
      if (data[0] == fChecksum) fState = State::kHash;
      else fail(Error::kBadChecksum);
      return 1;
    case State::kHash: {
      size_t n = Sha256::kDigestLen - fBufLen;
      if (n > len) n = len;
      memcpy(fBuf + fBufLen, data, n);
      fBufLen += n;
      if (fBufLen == Sha256::kDigestLen) {
        uint8_t d[Sha256::kDigestLen];
        fSha.digest(d);
        if (memcmp(d, fBuf, sizeof(d)) == 0) fState = State::kDone;
        else fail(Error::kBadHash);
      }
      return n;
    }
    case State::kDone:
      fail(Error::kTrailingData);
      return len;
    case State::kFailed:
    default:
      return len;
  }
}

EspImageCheck::Error EspImageCheck::finish(uint32_t *len) const {
  if (fState == State::kDone) {
    if (len) *len = fPos;
    return Error::kNone;
  }
  if (fState == State::kFailed) return fError;
  return Error::kTruncated;
}

}  // namespace punder_can
