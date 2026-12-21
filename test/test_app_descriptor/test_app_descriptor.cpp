// Native tests for the app descriptor, its scanner and identityFrom().
#include <stdio.h>
#include <string.h>
#include <unity.h>

#include <string>
#include <vector>

#include "punder_can/app_descriptor.h"
#include "punder_can/types.h"

using punder_can::AppDescriptor;
using punder_can::AppDescriptorScanner;

void setUp() {}
void tearDown() {}

PUNDERCAN_APP_DESCRIPTOR(kDesc, "com.punderworks.body", 1, 0, 3, 2, 5, 7, 0x1a2b3c4d);

static std::vector<uint8_t> bytesOf(const AppDescriptor &d) {
  const uint8_t *p = reinterpret_cast<const uint8_t *>(&d);
  return std::vector<uint8_t>(p, p + sizeof(d));
}

// An image: `before` filler bytes, the descriptor, `after` filler bytes.
static std::vector<uint8_t> image(size_t before, const AppDescriptor &d, size_t after) {
  std::vector<uint8_t> img;
  for (size_t i = 0; i < before; i++) img.push_back((uint8_t)(i * 7 + 3));
  std::vector<uint8_t> db = bytesOf(d);
  img.insert(img.end(), db.begin(), db.end());
  for (size_t i = 0; i < after; i++) img.push_back((uint8_t)(i * 13 + 1));
  return img;
}

static AppDescriptorScanner scan(const std::vector<uint8_t> &img, size_t chunk = 0) {
  AppDescriptorScanner s;
  if (!chunk) chunk = img.size();
  for (size_t i = 0; i < img.size(); i += chunk) {
    size_t n = img.size() - i < chunk ? img.size() - i : chunk;
    s.feed(img.data() + i, n);
  }
  return s;
}

static void test_layout_matches_the_design() {
  std::vector<uint8_t> b = bytesOf(kDesc);
  TEST_ASSERT_EQUAL_MEMORY("PWAppDsc", b.data(), 8);
  TEST_ASSERT_EQUAL_UINT8(1, b[8]);   // layout
  TEST_ASSERT_EQUAL_UINT8(1, b[9]);   // hw_major
  TEST_ASSERT_EQUAL_UINT8(0, b[10]);  // hw_minor_min
  TEST_ASSERT_EQUAL_UINT8(3, b[11]);  // hw_minor_max
  TEST_ASSERT_EQUAL_UINT8(2, b[12]);  // sw_major
  TEST_ASSERT_EQUAL_UINT8(5, b[13]);  // sw_minor
  TEST_ASSERT_EQUAL_UINT8(7, b[14]);  // sw_patch
  TEST_ASSERT_EQUAL_UINT8(0, b[15]);
  const uint8_t vcs[4] = {0x4d, 0x3c, 0x2b, 0x1a};  // little-endian
  TEST_ASSERT_EQUAL_MEMORY(vcs, &b[16], 4);
  for (int i = 20; i < 32; i++) TEST_ASSERT_EQUAL_UINT8(0, b[i]);
  TEST_ASSERT_EQUAL_STRING("com.punderworks.body", (const char *)&b[32]);
  for (size_t i = 32 + strlen("com.punderworks.body"); i < 80; i++) TEST_ASSERT_EQUAL_UINT8(0, b[i]);
  TEST_ASSERT_EQUAL(0, (uintptr_t)&kDesc % 8);
}

static void test_validity() {
  TEST_ASSERT_TRUE(punder_can::appDescriptorValid(kDesc));
  AppDescriptor d = kDesc;
  d.magic[7] = 'x';
  TEST_ASSERT_FALSE(punder_can::appDescriptorValid(d));
  d = kDesc;
  d.layout = 2;
  TEST_ASSERT_FALSE(punder_can::appDescriptorValid(d));
  d = kDesc;
  d.board[0] = '\0';
  TEST_ASSERT_FALSE(punder_can::appDescriptorValid(d));
  d = kDesc;
  memset(d.board, 'a', sizeof(d.board));  // no NUL
  TEST_ASSERT_FALSE(punder_can::appDescriptorValid(d));
}

static void test_fits() {
  TEST_ASSERT_TRUE(kDesc.fits("com.punderworks.body", 1, 0));
  TEST_ASSERT_TRUE(kDesc.fits("com.punderworks.body", 1, 3));
  TEST_ASSERT_FALSE(kDesc.fits("com.punderworks.body", 1, 4));
  TEST_ASSERT_FALSE(kDesc.fits("com.punderworks.body", 2, 0));
  TEST_ASSERT_FALSE(kDesc.fits("com.punderworks.bod", 1, 0));
  TEST_ASSERT_FALSE(kDesc.fits("com.punderworks.body2", 1, 0));
  TEST_ASSERT_FALSE(kDesc.fits(nullptr, 1, 0));
}

static void test_finds_it_at_any_aligned_offset_in_any_chunks() {
  const size_t offsets[] = {0, 4, 8, 0x120, 1000};
  const size_t chunks[] = {1, 3, 7, 80, 256, 0};
  for (size_t o : offsets) {
    for (size_t c : chunks) {
      std::vector<uint8_t> img = image(o, kDesc, 300);
      AppDescriptorScanner s = scan(img, c);
      TEST_ASSERT_EQUAL_UINT32(1, s.count());
      TEST_ASSERT_EQUAL_UINT32(o, s.foundAt());
      TEST_ASSERT_EQUAL_MEMORY(&kDesc, &s.found(), sizeof(kDesc));
      TEST_ASSERT_EQUAL_UINT32(img.size(), s.size());
    }
  }
}

static void test_finds_it_at_the_very_end_and_start() {
  TEST_ASSERT_EQUAL_UINT32(1, scan(image(0, kDesc, 0)).count());
  TEST_ASSERT_EQUAL_UINT32(1, scan(image(12, kDesc, 0)).count());
}

static void test_ignores_it_off_alignment() {
  TEST_ASSERT_EQUAL_UINT32(0, scan(image(2, kDesc, 100)).count());
  TEST_ASSERT_EQUAL_UINT32(0, scan(image(6, kDesc, 100)).count());
}

static void test_counts_two() {
  std::vector<uint8_t> img = image(16, kDesc, 4);
  std::vector<uint8_t> second = bytesOf(kDesc);
  img.insert(img.end(), second.begin(), second.end());
  AppDescriptorScanner s = scan(img, 5);
  TEST_ASSERT_EQUAL_UINT32(2, s.count());
  TEST_ASSERT_EQUAL_UINT32(16, s.foundAt());  // the first
}

static void test_a_real_one_inside_a_false_start_is_found() {
  // A bare magic with a bad layout, then a real descriptor 8 bytes later:
  // the false start overlaps the real one.
  std::vector<uint8_t> img;
  const char *m = "PWAppDsc";
  img.insert(img.end(), m, m + 8);
  std::vector<uint8_t> real = image(0, kDesc, 40);
  img.insert(img.end(), real.begin(), real.end());
  AppDescriptorScanner s = scan(img, 3);
  TEST_ASSERT_EQUAL_UINT32(1, s.count());
  TEST_ASSERT_EQUAL_UINT32(8, s.foundAt());
}

static void test_short_or_empty_images_have_none() {
  AppDescriptorScanner s;
  s.feed(nullptr, 0);
  TEST_ASSERT_EQUAL_UINT32(0, s.count());
  std::vector<uint8_t> img = bytesOf(kDesc);
  img.pop_back();
  TEST_ASSERT_EQUAL_UINT32(0, scan(img).count());
}

static void test_reset_starts_over() {
  std::vector<uint8_t> img = image(4, kDesc, 4);
  AppDescriptorScanner s = scan(img);
  s.reset();
  TEST_ASSERT_EQUAL_UINT32(0, s.count());
  TEST_ASSERT_EQUAL_UINT32(0, s.size());
  s.feed(img.data(), img.size());
  TEST_ASSERT_EQUAL_UINT32(1, s.count());
  TEST_ASSERT_EQUAL_UINT32(4, s.foundAt());
}

static void test_identity_from_descriptor() {
  punder_can::Identity id = punder_can::identityFrom(kDesc, 2);
  TEST_ASSERT_EQUAL_STRING("com.punderworks.body", id.name);
  TEST_ASSERT_EQUAL_UINT8(2, id.swMajor);
  TEST_ASSERT_EQUAL_UINT8(5, id.swMinor);
  TEST_ASSERT_EQUAL_HEX32(0x1a2b3c4d, id.vcsCommit);
  TEST_ASSERT_EQUAL_UINT8(1, id.hwMajor);
  TEST_ASSERT_EQUAL_UINT8(2, id.hwMinor);
}

// The golden descriptor in test/fixtures/app_descriptor.hex, which the Rust
// crate's test decodes too: both languages read the same 80 bytes.
static std::vector<uint8_t> golden() {
  std::string path = __FILE__;
  path = path.substr(0, path.find_last_of('/')) + "/../fixtures/app_descriptor.hex";
  FILE *f = fopen(path.c_str(), "r");
  TEST_ASSERT_NOT_NULL_MESSAGE(f, path.c_str());
  std::vector<uint8_t> bytes;
  char line[128];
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

static void test_golden_fixture_decodes() {
  std::vector<uint8_t> b = golden();
  TEST_ASSERT_EQUAL(sizeof(AppDescriptor), b.size());
  AppDescriptor d;
  memcpy(&d, b.data(), sizeof(d));
  TEST_ASSERT_TRUE(appDescriptorValid(d));
  TEST_ASSERT_EQUAL_STRING("com.punderworks.example", d.board);
  TEST_ASSERT_EQUAL_UINT8(2, d.hwMajor);
  TEST_ASSERT_EQUAL_UINT8(1, d.hwMinorMin);
  TEST_ASSERT_EQUAL_UINT8(3, d.hwMinorMax);
  TEST_ASSERT_EQUAL_UINT8(1, d.swMajor);
  TEST_ASSERT_EQUAL_UINT8(2, d.swMinor);
  TEST_ASSERT_EQUAL_UINT8(3, d.swPatch);
  TEST_ASSERT_EQUAL_HEX32(0x1a2b3c4d, d.vcsCommit);
  AppDescriptorScanner s;
  s.feed(b.data(), b.size());
  TEST_ASSERT_EQUAL_UINT32(1, s.count());
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_golden_fixture_decodes);
  RUN_TEST(test_layout_matches_the_design);
  RUN_TEST(test_validity);
  RUN_TEST(test_fits);
  RUN_TEST(test_finds_it_at_any_aligned_offset_in_any_chunks);
  RUN_TEST(test_finds_it_at_the_very_end_and_start);
  RUN_TEST(test_ignores_it_off_alignment);
  RUN_TEST(test_counts_two);
  RUN_TEST(test_a_real_one_inside_a_false_start_is_found);
  RUN_TEST(test_short_or_empty_images_have_none);
  RUN_TEST(test_reset_starts_over);
  RUN_TEST(test_identity_from_descriptor);
  return UNITY_END();
}
