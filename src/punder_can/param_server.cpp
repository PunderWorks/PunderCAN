#include "punder_can/param_server.h"

#include <string.h>

namespace punder_can {

constexpr int ParamTable::kNone;

namespace {

void toValue(ParamValue v, uavcan_protocol_param_Value *out) {
  memset(out, 0, sizeof(*out));
  if (v.kind == ParamValue::Kind::kInt) {
    out->union_tag = UAVCAN_PROTOCOL_PARAM_VALUE_INTEGER_VALUE;
    out->integer_value = v.i;
  } else {
    out->union_tag = UAVCAN_PROTOCOL_PARAM_VALUE_REAL_VALUE;
    out->real_value = v.r;
  }
}

void toNumeric(ParamValue v, uavcan_protocol_param_NumericValue *out) {
  memset(out, 0, sizeof(*out));
  if (v.kind == ParamValue::Kind::kInt) {
    out->union_tag = UAVCAN_PROTOCOL_PARAM_NUMERICVALUE_INTEGER_VALUE;
    out->integer_value = v.i;
  } else {
    out->union_tag = UAVCAN_PROTOCOL_PARAM_NUMERICVALUE_REAL_VALUE;
    out->real_value = v.r;
  }
}

}  // namespace

bool validUtf8(const uint8_t *s, uint8_t len) {
  uint16_t i = 0;
  while (i < len) {
    uint8_t c = s[i];
    uint8_t n;
    uint32_t min, cp;
    if (c < 0x80) {
      i++;
      continue;
    } else if ((c & 0xE0) == 0xC0) {
      n = 1;
      min = 0x80;
      cp = c & 0x1F;
    } else if ((c & 0xF0) == 0xE0) {
      n = 2;
      min = 0x800;
      cp = c & 0x0F;
    } else if ((c & 0xF8) == 0xF0) {
      n = 3;
      min = 0x10000;
      cp = c & 0x07;
    } else {
      return false;
    }
    if ((uint16_t)(i + n) >= len) return false;  // its continuation bytes run past the end
    for (uint8_t k = 1; k <= n; k++) {
      uint8_t cc = s[i + k];
      if ((cc & 0xC0) != 0x80) return false;
      cp = (cp << 6) | (cc & 0x3F);
    }
    if (cp < min || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) return false;
    i = (uint16_t)(i + n + 1);
  }
  return true;
}

int answerGetSet(ParamTable &table, const uavcan_protocol_param_GetSetRequest &req,
                 uavcan_protocol_param_GetSetResponse *res) {
  memset(res, 0, sizeof(*res));
  int id;
  if (req.name.len == 0) {
    id = table.byIndex(req.index);
  } else if (validUtf8(req.name.data, req.name.len)) {
    id = table.byName((const char *)req.name.data, req.name.len);
  } else {
    id = ParamTable::kNone;
  }
  if (id == ParamTable::kNone) return ParamTable::kNone;

  bool changed = false;
  switch (req.value.union_tag) {
    case UAVCAN_PROTOCOL_PARAM_VALUE_INTEGER_VALUE:
      changed = table.set(id, ParamValue::integer(req.value.integer_value));
      break;
    case UAVCAN_PROTOCOL_PARAM_VALUE_REAL_VALUE:
      changed = table.set(id, ParamValue::real(req.value.real_value));
      break;
    case UAVCAN_PROTOCOL_PARAM_VALUE_BOOLEAN_VALUE:
      changed = table.set(id, ParamValue::integer(req.value.boolean_value ? 1 : 0));
      break;
    default:  // empty or a string: a read
      break;
  }

  ParamDef d = table.def(id);
  toValue(table.get(id), &res->value);
  toValue(d.defaultValue, &res->default_value);
  toNumeric(d.max, &res->max_value);
  toNumeric(d.min, &res->min_value);
  size_t len = d.name ? strlen(d.name) : 0;
  if (len > sizeof(res->name.data)) len = sizeof(res->name.data);
  res->name.len = (uint8_t)len;
  if (len) memcpy(res->name.data, d.name, len);
  return changed ? id : ParamTable::kNone;
}

ParamOpcode paramOpcode(const uavcan_protocol_param_ExecuteOpcodeRequest &req) {
  switch (req.opcode) {
    case UAVCAN_PROTOCOL_PARAM_EXECUTEOPCODE_REQUEST_OPCODE_SAVE:
      return ParamOpcode::kSave;
    case UAVCAN_PROTOCOL_PARAM_EXECUTEOPCODE_REQUEST_OPCODE_ERASE:
      return ParamOpcode::kErase;
    default:
      return ParamOpcode::kUnknown;
  }
}

uavcan_protocol_param_ExecuteOpcodeResponse executeOpcodeResponse(bool ok) {
  uavcan_protocol_param_ExecuteOpcodeResponse r;
  r.argument = 0;
  r.ok = ok;
  return r;
}

}  // namespace punder_can
