// Native tests for the ESP image check (EspImageCheck), its SHA-256 and the
// update marker: the same cases as the Rust crate's update::image and
// update::marker, plus the golden image both languages accept
// (test/fixtures/esp_image.hex) and the marker's golden bytes.
#include <stdio.h>
#include <string.h>
#include <unity.h>

#include <string>
#include <vector>

#include "punder_can/esp_image.h"
#include "punder_can/sha256.h"
#include "punder_can/update_marker.h"

using namespace punder_can;
using Err = EspImageCheck::Error;

void setUp() {}
void tearDown() {}

namespace {

std::string hex(const uint8_t *d, size_t n) {
  std::string s;
  char b[3];
  for (size_t i = 0; i < n; i++) {
    snprintf(b, sizeof(b), "%02x", d[i]);
    s += b;
  }
  return s;
}

std::string sha(const std::string &s) {
  Sha256 h;
  h.update((const uint8_t *)s.data(), s.size());
  uint8_t d[32];
  h.digest(d);
  return hex(d, 32);
}

// As the Rust crate's update::testing::image.
std::vector<uint8_t> image(uint16_t chip, const std::vector<std::vector<uint8_t>> &segs, bool hash) {
  std::vector<uint8_t> img = {0xE9, (uint8_t)segs.size(), 2, 0x20, 0x00, 0x00, 0x80, 0x40, 0xEE, 0, 0, 0,
                              (uint8_t)chip, (uint8_t)(chip >> 8)};
  img.resize(23, 0);
  img.push_back(hash ? 1 : 0);
  uint8_t checksum = 0xEF;
  for (size_t i = 0; i < segs.size(); i++) {
    uint32_t addr = 0x42000000u + (uint32_t)i * 0x1000;
    uint32_t len = (uint32_t)segs[i].size();
    for (int k = 0; k < 4; k++) img.push_back((uint8_t)(addr >> (8 * k)));
    for (int k = 0; k < 4; k++) img.push_back((uint8_t)(len >> (8 * k)));
    for (uint8_t b : segs[i]) {
      img.push_back(b);
      checksum ^= b;
    }
  }
  while (img.size() % 16 != 15) img.push_back(0);
  img.push_back(checksum);
  if (hash) {
    Sha256 h;
    h.update(img.data(), img.size());
    uint8_t d[32];
    h.digest(d);
    img.insert(img.end(), d, d + 32);
  }
  return img;
}

std::vector<uint8_t> sample() {
  std::vector<uint8_t> a, b;
  for (uint32_t i = 0; i < 1000; i++) a.push_back((uint8_t)(i * 13));
  for (uint32_t i = 0; i < 36; i++) b.push_back((uint8_t)(i * 7 + 1));
  return image(kEspChipEsp32C5, {a, b, {}}, true);
}

Err check(const std::vector<uint8_t> &img, size_t chunk, uint32_t *len = nullptr, uint32_t max = 0x1F0000) {
  EspImageCheck c(kEspChipEsp32C5, max);
  for (size_t at = 0; at < img.size(); at += chunk) {
    size_t n = img.size() - at < chunk ? img.size() - at : chunk;
    c.feed(img.data() + at, n);
  }
  uint32_t l = 0;
  Err e = c.finish(&l);
  if (len) *len = l;
  return e;
}

std::vector<uint8_t> golden() {
  std::string path = __FILE__;
  path = path.substr(0, path.find_last_of('/')) + "/../fixtures/esp_image.hex";
  FILE *f = fopen(path.c_str(), "r");
  TEST_ASSERT_NOT_NULL_MESSAGE(f, path.c_str());
  std::vector<uint8_t> bytes;
  char line[256];
  while (fgets(line, sizeof(line), f)) {
    if (line[0] == '#') continue;
    for (const char *p = line; p[0] && p[1] && p[0] != '\n'; p += 2) {
      unsigned v = 0;
      TEST_ASSERT_EQUAL(1, sscanf(p, "%2x", &v));
      bytes.push_back((uint8_t)v);
    }
  }
  fclose(f);
  return bytes;
}

}  // namespace

static void test_sha256_vectors() {
  TEST_ASSERT_EQUAL_STRING("e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855", sha("").c_str());
  TEST_ASSERT_EQUAL_STRING("ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad",
                           sha("abc").c_str());
  TEST_ASSERT_EQUAL_STRING("248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1",
                           sha("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq").c_str());
  // A million 'a's, fed in uneven pieces.
  Sha256 h;
  std::string chunk(997, 'a');
  size_t left = 1000000;
  while (left) {
    size_t n = left < chunk.size() ? left : chunk.size();
    h.update((const uint8_t *)chunk.data(), n);
    left -= n;
  }
  uint8_t d[32];
  h.digest(d);
  TEST_ASSERT_EQUAL_STRING("cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0", hex(d, 32).c_str());
  // digest() leaves the state alone.
  Sha256 g;
  g.update((const uint8_t *)"ab", 2);
  g.digest(d);
  g.update((const uint8_t *)"c", 1);
  g.digest(d);
  TEST_ASSERT_EQUAL_STRING(sha("abc").c_str(), hex(d, 32).c_str());
}

static void test_accepts_a_good_image_in_any_chunking() {
  std::vector<uint8_t> img = sample();
  size_t chunks[] = {1, 2, 7, 24, 256, img.size()};
  for (size_t c : chunks) {
    uint32_t len = 0;
    TEST_ASSERT_EQUAL(Err::kNone, check(img, c, &len));
    TEST_ASSERT_EQUAL_UINT32(img.size(), len);
  }
}

static void test_handles_an_image_needing_no_padding() {
  for (size_t len = 0; len < 20; len++) {
    std::vector<uint8_t> img = image(kEspChipEsp32C5, {std::vector<uint8_t>(len, 0x5A)}, true);
    TEST_ASSERT_EQUAL(Err::kNone, check(img, 5));
  }
}

static void test_rejects_corruption_anywhere() {
  std::vector<uint8_t> good = sample();
  std::vector<uint8_t> data = good;
  data[100] ^= 1;
  TEST_ASSERT_EQUAL(Err::kBadChecksum, check(data, 64));
  std::vector<uint8_t> pad = good;
  pad[good.size() - 32 - 2] ^= 1;
  TEST_ASSERT_EQUAL(Err::kBadHash, check(pad, 64));
  std::vector<uint8_t> hash = good;
  hash.back() ^= 1;
  TEST_ASSERT_EQUAL(Err::kBadHash, check(hash, 64));
}

static void test_rejects_bad_headers() {
  std::vector<uint8_t> img = sample();
  img[0] = 0xE8;
  TEST_ASSERT_EQUAL(Err::kBadMagic, check(img, 64));
  EspImageCheck c(kEspChipEsp32C5, 0x1F0000);
  std::vector<uint8_t> c6 = image(13, {{1, 2, 3, 4}}, true);
  c.feed(c6.data(), c6.size());
  TEST_ASSERT_EQUAL(Err::kWrongChip, c.finish(nullptr));
  TEST_ASSERT_EQUAL_UINT16(13, c.badValue());
  TEST_ASSERT_EQUAL(Err::kNoHash, check(image(kEspChipEsp32C5, {{1, 2, 3, 4}}, false), 64));
  std::vector<uint8_t> zero = sample();
  zero[1] = 0;
  TEST_ASSERT_EQUAL(Err::kBadSegmentCount, check(zero, 64));
  zero[1] = 17;
  TEST_ASSERT_EQUAL(Err::kBadSegmentCount, check(zero, 64));
}

static void test_rejects_short_long_and_oversized() {
  std::vector<uint8_t> img = sample();
  std::vector<uint8_t> shorter(img.begin(), img.end() - 1);
  TEST_ASSERT_EQUAL(Err::kTruncated, check(shorter, 64));
  std::vector<uint8_t> longer = img;
  longer.push_back(0);
  TEST_ASSERT_EQUAL(Err::kTrailingData, check(longer, 64));
  TEST_ASSERT_EQUAL(Err::kTooLarge, check(img, 64, nullptr, (uint32_t)img.size() - 1));
  EspImageCheck c(kEspChipEsp32C5, 100);
  c.feed(img.data(), 10);
  TEST_ASSERT_EQUAL_UINT32(10, c.fed());
}

static void test_golden_image_matches_both_languages() {
  std::vector<uint8_t> g = golden();
  TEST_ASSERT_EQUAL(1120, g.size());
  TEST_ASSERT_TRUE(g == sample());  // the same builder as Rust's
  TEST_ASSERT_EQUAL(Err::kNone, check(g, 100));
  g[500] ^= 0x10;
  TEST_ASSERT_TRUE(check(g, 100) != Err::kNone);
}

static void test_marker_round_trips_and_matches_rust() {
  UpdateMarker m;
  m.slotAddress = 0x200000;
  m.sourceNode = 10;
  uint8_t b[UpdateMarker::kSize];
  m.encode(b);
  const uint8_t expected[16] = {0x44, 0x50, 0x55, 0x4D, 0x00, 0x00, 0x20, 0x00,
                                0x0A, 0x00, 0x00, 0x00, 0xCA, 0xDB, 0xFF, 0x28};
  TEST_ASSERT_EQUAL_HEX8_ARRAY(expected, b, 16);
  UpdateMarker got;
  TEST_ASSERT_TRUE(UpdateMarker::decode(b, sizeof(b), &got));
  TEST_ASSERT_EQUAL_HEX32(0x200000, got.slotAddress);
  TEST_ASSERT_EQUAL_UINT8(10, got.sourceNode);
  // A whole sector read decodes from its start.
  std::vector<uint8_t> sector(0x1000, 0xFF);
  memcpy(sector.data(), b, 16);
  TEST_ASSERT_TRUE(UpdateMarker::decode(sector.data(), sector.size(), &got));
}

static void test_marker_rejects_erased_short_flipped_and_bad_nodes() {
  UpdateMarker m;
  m.slotAddress = 0x200000;
  m.sourceNode = 10;
  uint8_t good[16];
  m.encode(good);
  UpdateMarker got;
  uint8_t erased[16];
  memset(erased, 0xFF, sizeof(erased));
  TEST_ASSERT_FALSE(UpdateMarker::decode(erased, 16, &got));
  TEST_ASSERT_FALSE(UpdateMarker::decode(good, 15, &got));
  for (int byte = 0; byte < 16; byte++) {
    for (int bit = 0; bit < 8; bit++) {
      uint8_t b[16];
      memcpy(b, good, 16);
      b[byte] ^= (uint8_t)(1 << bit);
      TEST_ASSERT_FALSE(UpdateMarker::decode(b, 16, &got));
    }
  }
  uint8_t nodes[] = {0, 128, 255};
  for (uint8_t n : nodes) {
    m.sourceNode = n;
    uint8_t b[16];
    m.encode(b);
    TEST_ASSERT_FALSE(UpdateMarker::decode(b, 16, &got));
  }
}

int main(int, char **) {
  UNITY_BEGIN();
  RUN_TEST(test_sha256_vectors);
  RUN_TEST(test_accepts_a_good_image_in_any_chunking);
  RUN_TEST(test_handles_an_image_needing_no_padding);
  RUN_TEST(test_rejects_corruption_anywhere);
  RUN_TEST(test_rejects_bad_headers);
  RUN_TEST(test_rejects_short_long_and_oversized);
  RUN_TEST(test_golden_image_matches_both_languages);
  RUN_TEST(test_marker_round_trips_and_matches_rust);
  RUN_TEST(test_marker_rejects_erased_short_flipped_and_bad_nodes);
  return UNITY_END();
}
