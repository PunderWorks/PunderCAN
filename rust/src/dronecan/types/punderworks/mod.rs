//! The PunderWorks vendor types, one module per namespace in `../dsdl/punderworks/`. Their IDs are
//! assigned in `../docs/ids.md`; `tests/dsdl_signatures.rs` and `scripts/check_ids.py` check every
//! one against its definition and the register.

pub mod audio;
pub mod capi;
pub mod command;
pub mod power;
pub mod protocol;
pub mod serial;
pub mod wireless;
