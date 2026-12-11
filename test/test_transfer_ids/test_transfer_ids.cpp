// Native tests for punder_can::TransferIds.
#include <unity.h>

#include "punder_can/transfer_ids.h"

using punder_can::TransferIds;

void setUp() {}
void tearDown() {}

static void test_each_pair_has_its_own_id() {
  TransferIds::Entry e[4];
  TransferIds t(e, 4);
  uint8_t *a = t.get(61, 11);
  uint8_t *b = t.get(62, 11);
  uint8_t *c = t.get(61, 10);
  TEST_ASSERT_TRUE(a != b && a != c && b != c);
  *a = 5;
  TEST_ASSERT_EQUAL_PTR(a, t.get(61, 11));
  TEST_ASSERT_EQUAL_UINT8(5, *t.get(61, 11));
  TEST_ASSERT_EQUAL_UINT8(0, *b);
}

static void test_full_table_reuses_least_recently_used() {
  TransferIds::Entry e[2];
  TransferIds t(e, 2);
  *t.get(1, 1) = 7;
  *t.get(2, 1) = 9;
  t.get(1, 1);  // (1,1) is now the most recent
  uint8_t *n = t.get(3, 1);
  TEST_ASSERT_EQUAL_UINT8(0, *n);      // starts again from 0
  TEST_ASSERT_EQUAL_UINT8(7, *t.get(1, 1));  // kept
  TEST_ASSERT_EQUAL_UINT8(0, *t.get(2, 1));  // was evicted, starts again
}

static void test_prefers_a_free_entry() {
  TransferIds::Entry e[3];
  TransferIds t(e, 3);
  *t.get(1, 1) = 4;
  t.get(2, 1);
  t.get(1, 1);
  t.get(3, 1);  // takes the free third entry, not (2,1)
  TEST_ASSERT_EQUAL_UINT8(4, *t.get(1, 1));
  *t.get(2, 1) = 6;
  TEST_ASSERT_EQUAL_UINT8(6, *t.get(2, 1));
}

static void test_clear_forgets_everything() {
  TransferIds::Entry e[2];
  TransferIds t(e, 2);
  *t.get(1, 1) = 3;
  t.clear();
  TEST_ASSERT_EQUAL_UINT8(0, *t.get(1, 1));
}

static void test_empty_table_returns_null() {
  TransferIds t(nullptr, 0);
  TEST_ASSERT_NULL(t.get(1, 1));
}

int main(int, char **) {
  UNITY_BEGIN();
  RUN_TEST(test_each_pair_has_its_own_id);
  RUN_TEST(test_full_table_reuses_least_recently_used);
  RUN_TEST(test_prefers_a_free_entry);
  RUN_TEST(test_clear_forgets_everything);
  RUN_TEST(test_empty_table_returns_null);
  return UNITY_END();
}
