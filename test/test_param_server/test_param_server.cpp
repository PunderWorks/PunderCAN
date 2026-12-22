// Native tests for punder_can's parameter server (answerGetSet and the
// ExecuteOpcode helpers), the same cases as the Rust crate's dronecan::param.
#include <string.h>

#include <string>
#include <unity.h>

#include "punder_can/param_server.h"

using namespace punder_can;

void setUp() {}
void tearDown() {}

namespace {

// Two parameters: a real limit (5..60, default 40) and an integer flag
// (0..1, default 1).
const ParamDef kDefs[2] = {
    {"LIMIT_A", ParamValue::real(40), ParamValue::real(5), ParamValue::real(60)},
    {"FLAG", ParamValue::integer(1), ParamValue::integer(0), ParamValue::integer(1)},
};

struct Table : ParamTable {
  float limit = 40;
  int64_t flag = 1;
  int byName(const char *name, uint8_t len) const override {
    for (int i = 0; i < 2; i++) {
      if (strlen(kDefs[i].name) == len && memcmp(kDefs[i].name, name, len) == 0) return i;
    }
    return kNone;
  }
  int byIndex(uint16_t index) const override { return index < 2 ? index : kNone; }
  ParamDef def(int id) const override { return kDefs[id]; }
  ParamValue get(int id) const override {
    return id == 0 ? ParamValue::real(limit) : ParamValue::integer(flag);
  }
  bool set(int id, ParamValue v) override {
    ParamValue old = get(id);
    if (id == 0 && v.kind == ParamValue::Kind::kReal && v.r >= 5 && v.r <= 60) {
      limit = v.r;
    } else if (id == 0 && v.kind == ParamValue::Kind::kInt && v.i >= 5 && v.i <= 60) {
      limit = (float)v.i;
    } else if (id == 1 && v.kind == ParamValue::Kind::kInt && v.i >= 0 && v.i <= 1) {
      flag = v.i;
    } else {
      return false;
    }
    return get(id) != old;
  }
};

uavcan_protocol_param_GetSetRequest byName(const char *name) {
  uavcan_protocol_param_GetSetRequest r;
  memset(&r, 0, sizeof(r));
  r.name.len = (uint8_t)strlen(name);
  memcpy(r.name.data, name, r.name.len);
  r.value.union_tag = UAVCAN_PROTOCOL_PARAM_VALUE_EMPTY;
  return r;
}

uavcan_protocol_param_GetSetRequest byIndex(uint16_t index) {
  uavcan_protocol_param_GetSetRequest r;
  memset(&r, 0, sizeof(r));
  r.index = index;
  return r;
}

void setInt(uavcan_protocol_param_GetSetRequest *r, int64_t v) {
  r->value.union_tag = UAVCAN_PROTOCOL_PARAM_VALUE_INTEGER_VALUE;
  r->value.integer_value = v;
}

void setReal(uavcan_protocol_param_GetSetRequest *r, float v) {
  r->value.union_tag = UAVCAN_PROTOCOL_PARAM_VALUE_REAL_VALUE;
  r->value.real_value = v;
}

std::string nameOf(const uavcan_protocol_param_GetSetResponse &r) {
  return std::string((const char *)r.name.data, r.name.len);
}

}  // namespace

static void test_get_by_name() {
  Table t;
  uavcan_protocol_param_GetSetResponse r;
  TEST_ASSERT_EQUAL_INT(ParamTable::kNone, answerGetSet(t, byName("LIMIT_A"), &r));
  TEST_ASSERT_EQUAL_STRING("LIMIT_A", nameOf(r).c_str());
  TEST_ASSERT_EQUAL(UAVCAN_PROTOCOL_PARAM_VALUE_REAL_VALUE, r.value.union_tag);
  TEST_ASSERT_EQUAL_FLOAT(40, r.value.real_value);
  TEST_ASSERT_EQUAL_FLOAT(40, r.default_value.real_value);
  TEST_ASSERT_EQUAL(UAVCAN_PROTOCOL_PARAM_NUMERICVALUE_REAL_VALUE, r.min_value.union_tag);
  TEST_ASSERT_EQUAL_FLOAT(5, r.min_value.real_value);
  TEST_ASSERT_EQUAL_FLOAT(60, r.max_value.real_value);
  answerGetSet(t, byName("FLAG"), &r);
  TEST_ASSERT_EQUAL(UAVCAN_PROTOCOL_PARAM_VALUE_INTEGER_VALUE, r.value.union_tag);
  TEST_ASSERT_EQUAL(UAVCAN_PROTOCOL_PARAM_NUMERICVALUE_INTEGER_VALUE, r.max_value.union_tag);
  TEST_ASSERT_EQUAL_INT64(1, r.max_value.integer_value);
}

static void test_get_by_index_walks_the_table() {
  Table t;
  uavcan_protocol_param_GetSetResponse r;
  for (uint16_t i = 0; i < 2; i++) {
    answerGetSet(t, byIndex(i), &r);
    TEST_ASSERT_EQUAL_STRING(kDefs[i].name, nameOf(r).c_str());
  }
  TEST_ASSERT_EQUAL_INT(ParamTable::kNone, answerGetSet(t, byIndex(2), &r));
  TEST_ASSERT_EQUAL_UINT8(0, r.name.len);
}

static void test_unknown_names_get_an_empty_response() {
  Table t;
  uavcan_protocol_param_GetSetResponse r;
  uavcan_protocol_param_GetSetRequest q = byName("NOPE");
  setInt(&q, 3);
  TEST_ASSERT_EQUAL_INT(ParamTable::kNone, answerGetSet(t, q, &r));
  TEST_ASSERT_EQUAL_UINT8(0, r.name.len);
  TEST_ASSERT_EQUAL(UAVCAN_PROTOCOL_PARAM_VALUE_EMPTY, r.value.union_tag);
  uavcan_protocol_param_GetSetRequest bad = byName("x");
  bad.name.len = 2;
  bad.name.data[0] = 0xFF;
  bad.name.data[1] = 0xFE;
  answerGetSet(t, bad, &r);
  TEST_ASSERT_EQUAL_UINT8(0, r.name.len);
}

static void test_set_reports_a_change_once() {
  Table t;
  uavcan_protocol_param_GetSetResponse r;
  uavcan_protocol_param_GetSetRequest q = byName("LIMIT_A");
  setReal(&q, 30);
  TEST_ASSERT_EQUAL_INT(0, answerGetSet(t, q, &r));
  TEST_ASSERT_EQUAL_FLOAT(30, r.value.real_value);
  TEST_ASSERT_EQUAL_INT(ParamTable::kNone, answerGetSet(t, q, &r));
  // Integers and booleans convert.
  setInt(&q, 20);
  TEST_ASSERT_EQUAL_INT(0, answerGetSet(t, q, &r));
  TEST_ASSERT_EQUAL_FLOAT(20, r.value.real_value);
  uavcan_protocol_param_GetSetRequest f = byName("FLAG");
  f.value.union_tag = UAVCAN_PROTOCOL_PARAM_VALUE_BOOLEAN_VALUE;
  f.value.boolean_value = 0;
  TEST_ASSERT_EQUAL_INT(1, answerGetSet(t, f, &r));
  TEST_ASSERT_EQUAL_INT64(0, r.value.integer_value);
}

static void test_refused_values_return_the_current_one() {
  Table t;
  uavcan_protocol_param_GetSetResponse r;
  uavcan_protocol_param_GetSetRequest q = byName("LIMIT_A");
  setReal(&q, 99);
  TEST_ASSERT_EQUAL_INT(ParamTable::kNone, answerGetSet(t, q, &r));
  TEST_ASSERT_EQUAL_FLOAT(40, r.value.real_value);
  q.value.union_tag = UAVCAN_PROTOCOL_PARAM_VALUE_STRING_VALUE;
  q.value.string_value.len = 1;
  q.value.string_value.data[0] = 'x';
  TEST_ASSERT_EQUAL_INT(ParamTable::kNone, answerGetSet(t, q, &r));
  TEST_ASSERT_EQUAL_FLOAT(40, r.value.real_value);
}

static void test_opcodes() {
  uavcan_protocol_param_ExecuteOpcodeRequest q;
  memset(&q, 0, sizeof(q));
  q.opcode = UAVCAN_PROTOCOL_PARAM_EXECUTEOPCODE_REQUEST_OPCODE_SAVE;
  TEST_ASSERT_EQUAL(ParamOpcode::kSave, paramOpcode(q));
  q.opcode = UAVCAN_PROTOCOL_PARAM_EXECUTEOPCODE_REQUEST_OPCODE_ERASE;
  TEST_ASSERT_EQUAL(ParamOpcode::kErase, paramOpcode(q));
  q.opcode = 7;
  TEST_ASSERT_EQUAL(ParamOpcode::kUnknown, paramOpcode(q));
  uavcan_protocol_param_ExecuteOpcodeResponse r = executeOpcodeResponse(true);
  TEST_ASSERT_TRUE(r.ok);
  TEST_ASSERT_EQUAL_INT64(0, r.argument);
}

static void test_utf8_is_checked_as_rust_does() {
  auto ok = [](const char *s, uint8_t len) { return validUtf8((const uint8_t *)s, len); };
  TEST_ASSERT_TRUE(ok("", 0));
  TEST_ASSERT_TRUE(ok("LIMIT_A", 7));
  TEST_ASSERT_TRUE(ok("\xC3\xA9", 2));          // é
  TEST_ASSERT_TRUE(ok("\xE2\x82\xAC", 3));      // €
  TEST_ASSERT_TRUE(ok("\xF0\x9F\x98\x80", 4));  // U+1F600
  TEST_ASSERT_FALSE(ok("\xC3", 1));             // cut short
  TEST_ASSERT_FALSE(ok("\xE2\x82", 2));
  TEST_ASSERT_FALSE(ok("\xC0\x80", 2));          // overlong
  TEST_ASSERT_FALSE(ok("\xE0\x80\x80", 3));      // overlong
  TEST_ASSERT_FALSE(ok("\xED\xA0\x80", 3));      // surrogate
  TEST_ASSERT_FALSE(ok("\xF4\x90\x80\x80", 4));  // past U+10FFFF
  TEST_ASSERT_FALSE(ok("\xF8\x88\x80\x80", 4));  // no such lead byte
  TEST_ASSERT_FALSE(ok("\x80", 1));              // a lone continuation byte
  TEST_ASSERT_FALSE(ok("\xC3\x28", 2));          // not a continuation byte
}

int main(int, char **) {
  UNITY_BEGIN();
  RUN_TEST(test_get_by_name);
  RUN_TEST(test_get_by_index_walks_the_table);
  RUN_TEST(test_unknown_names_get_an_empty_response);
  RUN_TEST(test_set_reports_a_change_once);
  RUN_TEST(test_refused_values_return_the_current_one);
  RUN_TEST(test_opcodes);
  RUN_TEST(test_utf8_is_checked_as_rust_does);
  return UNITY_END();
}
