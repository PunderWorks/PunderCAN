//! Serving `param.GetSet` and `param.ExecuteOpcode` from a board's own parameter table.
//!
//! The board implements [`ParamTable`] over its table; [`get_set`] answers GetSet as the standard
//! asks. Saving and erasing are flash work the firmware does: [`opcode`] says which one a request
//! asks for, and [`execute_opcode_response`] builds the answer.

use super::types::protocol::{
    ExecuteOpcodeRequest, ExecuteOpcodeResponse, GetSetRequest, GetSetResponse, NumericValue, Value,
};

/// A parameter's value. Booleans are integers (0 or 1); string parameters aren't supported.
#[derive(Clone, Copy, Debug, PartialEq)]
pub enum ParamValue {
    Int(i64),
    Real(f32),
}

/// What a parameter is: its name, default and range.
#[derive(Clone, Copy, Debug, PartialEq)]
pub struct ParamDef {
    pub name: &'static str,
    pub default: ParamValue,
    pub min: ParamValue,
    pub max: ParamValue,
}

/// A board's parameter table, as GetSet sees it.
pub trait ParamTable {
    /// Names one parameter.
    type Id: Copy;

    /// The parameter called `name`, or `None`.
    fn by_name(&self, name: &str) -> Option<Self::Id>;
    /// The parameter at `index` (0, 1, 2, ... in a fixed order), or `None` past the end, so a
    /// client can walk the table.
    fn by_index(&self, index: usize) -> Option<Self::Id>;
    fn def(&self, id: Self::Id) -> ParamDef;
    fn get(&self, id: Self::Id) -> ParamValue;
    /// Sets `value`, converting between integer and real as the parameter needs. Returns true if
    /// the value changed; false, changing nothing, for a value out of range or the same value.
    fn set(&mut self, id: Self::Id, value: ParamValue) -> bool;
}

fn to_value(v: ParamValue) -> Value {
    match v {
        ParamValue::Int(i) => Value::Integer(i),
        ParamValue::Real(r) => Value::Real(r),
    }
}

fn to_numeric(v: ParamValue) -> NumericValue {
    match v {
        ParamValue::Int(i) => NumericValue::Integer(i),
        ParamValue::Real(r) => NumericValue::Real(r),
    }
}

/// Answers a GetSet request. The parameter is found by `name`, or by `index` when the name is
/// empty; an unknown one gets an empty response (empty name), as the standard requires. A
/// non-empty `value` is set first; a value the table refuses is ignored and the current value
/// returned, so the client sees it didn't take. Returns the response and, if the value changed,
/// which parameter (the board decides when to save).
pub fn get_set<T: ParamTable>(
    table: &mut T,
    req: &GetSetRequest,
) -> (GetSetResponse, Option<T::Id>) {
    let id = if req.name.is_empty() {
        table.by_index(req.index as usize)
    } else {
        core::str::from_utf8(req.name.as_slice())
            .ok()
            .and_then(|name| table.by_name(name))
    };
    let Some(id) = id else {
        return (GetSetResponse::default(), None);
    };

    let new_value = match req.value {
        Value::Integer(i) => Some(ParamValue::Int(i)),
        Value::Real(r) => Some(ParamValue::Real(r)),
        Value::Boolean(b) => Some(ParamValue::Int(b as i64)),
        Value::Empty | Value::String(_) => None,
    };
    let changed = new_value.is_some_and(|v| table.set(id, v));

    let def = table.def(id);
    let response = GetSetResponse {
        value: to_value(table.get(id)),
        default_value: to_value(def.default),
        max_value: to_numeric(def.max),
        min_value: to_numeric(def.min),
        name: def.name.into(),
    };
    (response, changed.then_some(id))
}

/// What an ExecuteOpcode request asks for.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Opcode {
    /// Save the current parameters to flash.
    Save,
    /// Restore the defaults and clear the saved record.
    Erase,
}

/// `None` for an opcode the standard doesn't define; reply with [`execute_opcode_response`]`(false)`.
pub fn opcode(req: &ExecuteOpcodeRequest) -> Option<Opcode> {
    match req.opcode {
        ExecuteOpcodeRequest::SAVE => Some(Opcode::Save),
        ExecuteOpcodeRequest::ERASE => Some(Opcode::Erase),
        _ => None,
    }
}

pub fn execute_opcode_response(ok: bool) -> ExecuteOpcodeResponse {
    ExecuteOpcodeResponse { argument: 0, ok }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::dronecan::types::Bytes;

    /// Two parameters: a real limit (5..60, default 40) and an integer flag (0..1, default 1).
    #[derive(Default)]
    struct Table {
        limit: Option<f32>,
        flag: Option<i64>,
    }

    const DEFS: [ParamDef; 2] = [
        ParamDef {
            name: "LIMIT_A",
            default: ParamValue::Real(40.0),
            min: ParamValue::Real(5.0),
            max: ParamValue::Real(60.0),
        },
        ParamDef {
            name: "FLAG",
            default: ParamValue::Int(1),
            min: ParamValue::Int(0),
            max: ParamValue::Int(1),
        },
    ];

    impl ParamTable for Table {
        type Id = usize;
        fn by_name(&self, name: &str) -> Option<usize> {
            DEFS.iter().position(|d| d.name == name)
        }
        fn by_index(&self, index: usize) -> Option<usize> {
            (index < DEFS.len()).then_some(index)
        }
        fn def(&self, id: usize) -> ParamDef {
            DEFS[id]
        }
        fn get(&self, id: usize) -> ParamValue {
            match id {
                0 => ParamValue::Real(self.limit.unwrap_or(40.0)),
                _ => ParamValue::Int(self.flag.unwrap_or(1)),
            }
        }
        fn set(&mut self, id: usize, value: ParamValue) -> bool {
            let old = self.get(id);
            match (id, value) {
                (0, ParamValue::Real(r)) if (5.0..=60.0).contains(&r) => self.limit = Some(r),
                (0, ParamValue::Int(i)) if (5..=60).contains(&i) => self.limit = Some(i as f32),
                (1, ParamValue::Int(i)) if (0..=1).contains(&i) => self.flag = Some(i),
                _ => return false,
            }
            self.get(id) != old
        }
    }

    fn by_name(name: &str, value: Value) -> GetSetRequest {
        GetSetRequest {
            index: 0,
            value,
            name: name.into(),
        }
    }

    #[test]
    fn get_by_name() {
        let mut t = Table::default();
        let (r, changed) = get_set(&mut t, &by_name("LIMIT_A", Value::Empty));
        assert_eq!(changed, None);
        assert_eq!(r.name.as_slice(), b"LIMIT_A");
        assert_eq!(r.value, Value::Real(40.0));
        assert_eq!(r.default_value, Value::Real(40.0));
        assert_eq!(r.min_value, NumericValue::Real(5.0));
        assert_eq!(r.max_value, NumericValue::Real(60.0));
    }

    #[test]
    fn get_by_index_walks_the_table() {
        let mut t = Table::default();
        for (i, d) in DEFS.iter().enumerate() {
            let req = GetSetRequest {
                index: i as u16,
                value: Value::Empty,
                name: Bytes::new(),
            };
            let (r, _) = get_set(&mut t, &req);
            assert_eq!(r.name.as_slice(), d.name.as_bytes());
        }
        let past = GetSetRequest {
            index: DEFS.len() as u16,
            value: Value::Empty,
            name: Bytes::new(),
        };
        let (r, changed) = get_set(&mut t, &past);
        assert!(r.name.is_empty());
        assert_eq!(changed, None);
    }

    #[test]
    fn unknown_names_get_an_empty_response() {
        let mut t = Table::default();
        let (r, _) = get_set(&mut t, &by_name("NOPE", Value::Integer(3)));
        assert!(r.name.is_empty());
        assert_eq!(r.value, Value::Empty);
        let bad_utf8 = GetSetRequest {
            index: 0,
            value: Value::Empty,
            name: Bytes::from_slice(&[0xFF, 0xFE]),
        };
        assert!(get_set(&mut t, &bad_utf8).0.name.is_empty());
    }

    #[test]
    fn set_reports_a_change_once() {
        let mut t = Table::default();
        let (r, changed) = get_set(&mut t, &by_name("LIMIT_A", Value::Real(30.0)));
        assert_eq!(changed, Some(0));
        assert_eq!(r.value, Value::Real(30.0));
        let (_, again) = get_set(&mut t, &by_name("LIMIT_A", Value::Real(30.0)));
        assert_eq!(again, None);
        // Integers and booleans convert.
        let (r, changed) = get_set(&mut t, &by_name("LIMIT_A", Value::Integer(20)));
        assert_eq!((r.value, changed), (Value::Real(20.0), Some(0)));
        let (r, changed) = get_set(&mut t, &by_name("FLAG", Value::Boolean(0)));
        assert_eq!((r.value, changed), (Value::Integer(0), Some(1)));
    }

    #[test]
    fn refused_values_return_the_current_one() {
        let mut t = Table::default();
        for v in [Value::Real(99.0), Value::String("x".into())] {
            let (r, changed) = get_set(&mut t, &by_name("LIMIT_A", v));
            assert_eq!(changed, None);
            assert_eq!(r.value, Value::Real(40.0));
        }
    }

    #[test]
    fn opcodes() {
        let req = |opcode| ExecuteOpcodeRequest {
            opcode,
            argument: 0,
        };
        assert_eq!(opcode(&req(ExecuteOpcodeRequest::SAVE)), Some(Opcode::Save));
        assert_eq!(
            opcode(&req(ExecuteOpcodeRequest::ERASE)),
            Some(Opcode::Erase)
        );
        assert_eq!(opcode(&req(7)), None);
        let r = execute_opcode_response(true);
        assert!(r.ok);
        assert_eq!(r.argument, 0);
    }
}
