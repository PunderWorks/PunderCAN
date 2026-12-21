//! The PunderWorks DroneCAN crate: what every Rust board on the PunderWorks CAN bus needs to agree
//! on, so no board keeps its own copy of the protocol. The C++ boards get the same from PunderCAN's
//! library (`../src`); both follow `../docs/design.md`.
//!
//! - [`dronecan`]: classic CAN 2.0B DroneCAN (UAVCAN v0): wire encoding, frames, transfers in and
//!   out, the bus bit timing, and the data types (standard and `punderworks.*`).
//! - [`update`]: firmware update over CAN for a board that receives images: the app descriptor,
//!   the ESP image check, the update marker, the transfer and the confirm-or-roll-back step.
//! - [`node_ids`]: the bus's static node IDs.
//! - [`crc32`]: the CRC-32 the update marker uses.
//!
//! Everything is plain `no_std` code with no heap and no hardware: a board's firmware keeps only
//! thin adapters that move bytes between this crate and its peripherals.

#![cfg_attr(not(test), no_std)]

pub mod crc32;
pub mod dronecan;
pub mod node_ids;
pub mod update;
