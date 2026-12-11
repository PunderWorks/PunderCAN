// Native tests for punder_can::UsecClock.
#include <unity.h>

#include "punder_can/usec_clock.h"

using punder_can::UsecClock;

void setUp() {}
void tearDown() {}

static void test_starts_at_one_microsecond() {
  UsecClock c;
  c.reset(5000);
  TEST_ASSERT_EQUAL_UINT64(1, c.now());
  TEST_ASSERT_EQUAL_UINT64(1, c.advance(5000));
}

static void test_counts_elapsed_milliseconds() {
  UsecClock c;
  c.reset(100);
  TEST_ASSERT_EQUAL_UINT64(1 + 250000ull, c.advance(350));
  TEST_ASSERT_EQUAL_UINT64(1 + 1000000ull, c.advance(1100));
  TEST_ASSERT_EQUAL_UINT64(1 + 1000000ull, c.now());
}

static void test_survives_millisecond_wrap() {
  UsecClock c;
  c.reset(0xFFFFFF00u);
  // 0x100 ms later, the 32-bit counter has wrapped to 0.
  TEST_ASSERT_EQUAL_UINT64(1 + 0x100ull * 1000u, c.advance(0));
  TEST_ASSERT_EQUAL_UINT64(1 + 0x200ull * 1000u, c.advance(0x100));
}

static void test_runs_past_32_bit_microseconds() {
  UsecClock c;
  c.reset(0);
  // 5000 s is more than 2^32 us (~4295 s).
  for (uint32_t ms = 1000000; ms <= 5000000; ms += 1000000) c.advance(ms);
  TEST_ASSERT_EQUAL_UINT64(1 + 5000000000ull, c.now());
}

static void test_reset_starts_over() {
  UsecClock c;
  c.reset(0);
  c.advance(10000);
  c.reset(20000);
  TEST_ASSERT_EQUAL_UINT64(1 + 1000ull, c.advance(20001));
}

int main(int, char **) {
  UNITY_BEGIN();
  RUN_TEST(test_starts_at_one_microsecond);
  RUN_TEST(test_counts_elapsed_milliseconds);
  RUN_TEST(test_survives_millisecond_wrap);
  RUN_TEST(test_runs_past_32_bit_microseconds);
  RUN_TEST(test_reset_starts_over);
  return UNITY_END();
}
