//! DroneCAN (UAVCAN v0) on classic CAN 2.0B: framing, serialization and the data types.
//!
//! - [`bit_timing`]: the PunderWorks bus timing, 1 Mbit/s sampling at 80 %.
//! - [`bits`], [`float16`], [`crc`]: the wire encoding, matching libcanard bit for bit.
//! - [`frame`]: 29-bit identifiers and tail bytes; [`tx`] splits a transfer into frames and
//!   [`rx`] reassembles incoming ones.
//! - [`types`]: the messages and services, standard and `punderworks.*`.
//! - [`param`]: `param.GetSet` and `param.ExecuteOpcode` over a board's own table.
//! - [`node`]: NodeStatus and GetNodeInfo helpers.
//! - [`node_core`]: the node itself (C++ `Node`): NodeStatus, the GetNodeInfo server, the node
//!   table with discovery and pins, request calls ([`client`]) and subscriptions, sending through
//!   [`tx_queue`] with per-pair transfer IDs ([`transfer_ids`]).
//!
//! - [`safety`], [`text_command`], [`capi_exchange`]: the PunderWorks service helpers over the
//!   node; [`bus_monitor`]: the portable half of a CAN adapter.
//! - [`serial_bridge`] and [`serial_link`]: serial bridging, the bridge's and the host's sides.
//!
//! The vendor definitions are in `../dsdl/punderworks/`.

pub mod bit_timing;
pub mod bits;
pub mod bus_monitor;
pub mod byte_ring;
pub mod capi_exchange;
pub mod client;
pub mod crc;
#[cfg(test)]
pub(crate) mod fake;
pub mod float16;
pub mod frame;
pub mod node;
pub mod node_core;
pub mod param;
pub mod rx;
pub mod safety;
pub mod serial_bridge;
pub mod serial_link;
pub mod text_command;
pub mod transfer_ids;
pub mod tx;
pub mod tx_queue;
pub mod types;

use frame::{Header, TransferKind};

/// A filter for [`rx::Reassembler::accept`] from a list of `(data type ID, signature)` pairs:
/// the signature for a transfer of `kind` whose type is in `types`, `None` for anything else.
///
/// A board lists the requests it serves (kind [`TransferKind::Request`]), the responses it waits
/// for ([`TransferKind::Response`]) and the messages it reads ([`TransferKind::Message`]), each
/// with its own call.
pub fn signature_for(header: &Header, kind: TransferKind, types: &[(u16, u64)]) -> Option<u64> {
    if header.kind != kind {
        return None;
    }
    types
        .iter()
        .find(|(id, _)| *id == header.data_type_id)
        .map(|(_, signature)| *signature)
}
