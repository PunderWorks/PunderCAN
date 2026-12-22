// param_server.h
// Serving uavcan.protocol.param.GetSet and ExecuteOpcode from a board's own
// parameter table: the C++ side of the Rust crate's dronecan::param.
//
// The board implements ParamTable over its table; answerGetSet() answers
// GetSet as the standard asks. Saving and erasing are flash work the
// firmware does: paramOpcode() says which one a request asks for, and
// executeOpcodeResponse() builds the answer. These are plain functions over
// the generated structs: the board decodes the request in its handler, calls
// them, and encodes the response (docs/design.md, "Parameters").
#pragma once

#include <stdint.h>

#include <uavcan.protocol.param.ExecuteOpcode.h>
#include <uavcan.protocol.param.GetSet.h>

namespace punder_can {

// A parameter's value. Booleans are integers (0 or 1); string parameters
// aren't supported.
struct ParamValue {
  enum class Kind : uint8_t { kInt, kReal };
  Kind kind = Kind::kInt;
  int64_t i = 0;
  float r = 0;

  static ParamValue integer(int64_t v) {
    ParamValue p;
    p.kind = Kind::kInt;
    p.i = v;
    return p;
  }
  static ParamValue real(float v) {
    ParamValue p;
    p.kind = Kind::kReal;
    p.r = v;
    return p;
  }
  bool operator==(const ParamValue &o) const {
    return kind == o.kind && (kind == Kind::kInt ? i == o.i : r == o.r);
  }
  bool operator!=(const ParamValue &o) const { return !(*this == o); }
};

// What a parameter is: its name, default and range.
struct ParamDef {
  const char *name;
  ParamValue defaultValue;
  ParamValue min;
  ParamValue max;
};

// A board's parameter table, as GetSet sees it. A parameter is named by an
// index into the table (0, 1, 2, ... in a fixed order).
class ParamTable {
public:
  static constexpr int kNone = -1;
  virtual ~ParamTable() {}
  // The parameter called name (len bytes, not NUL-terminated), or kNone.
  virtual int byName(const char *name, uint8_t len) const = 0;
  // The parameter at index, or kNone past the end, so a client can walk
  // the table.
  virtual int byIndex(uint16_t index) const = 0;
  virtual ParamDef def(int id) const = 0;
  virtual ParamValue get(int id) const = 0;
  // Sets value, converting between integer and real as the parameter needs.
  // True if the value changed; false, changing nothing, for a value out of
  // range or the same value.
  virtual bool set(int id, ParamValue value) = 0;
};

// Answers a GetSet request into res. The parameter is found by name, or by
// index when the name is empty; an unknown one (or a name that isn't valid
// UTF-8) gets an empty response (empty name), as the standard requires. A
// non-empty value is set first; a value the table refuses is ignored and
// the current value returned, so the client sees it didn't take. Returns the
// parameter whose value changed, or ParamTable::kNone (the board decides
// when to save).
int answerGetSet(ParamTable &table, const uavcan_protocol_param_GetSetRequest &req,
                 uavcan_protocol_param_GetSetResponse *res);

// What an ExecuteOpcode request asks for.
enum class ParamOpcode : uint8_t {
  kSave,     // save the current parameters to flash
  kErase,    // restore the defaults and clear the saved record
  kUnknown,  // not one the standard defines: reply executeOpcodeResponse(false)
};

ParamOpcode paramOpcode(const uavcan_protocol_param_ExecuteOpcodeRequest &req);
uavcan_protocol_param_ExecuteOpcodeResponse executeOpcodeResponse(bool ok);

// True if bytes (len of them) are valid UTF-8, as Rust's str::from_utf8
// checks: no overlong forms, surrogates or values past U+10FFFF.
bool validUtf8(const uint8_t *bytes, uint8_t len);

}  // namespace punder_can
