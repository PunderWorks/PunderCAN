//! A [`Transport`] that records what the service helpers send, for their unit tests.

use super::client::{CallHandle, CallSpec};
use super::frame::Header;
use super::node_core::{NodeInfo, Transport};
use super::tx::TransferId;

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct Broadcast {
    pub data_type_id: u16,
    pub signature: u64,
    pub transfer_id: u8,
    pub prio: u8,
    pub payload: Vec<u8>,
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct Response {
    pub request: Header,
    pub transfer_id: u8,
    pub signature: u64,
    pub payload: Vec<u8>,
}

#[derive(Default)]
pub struct FakeTransport {
    pub now_ms: u32,
    /// Refuse every send.
    pub refuse: bool,
    pub broadcasts: Vec<Broadcast>,
    pub responses: Vec<Response>,
    pub calls: Vec<(CallSpec, Vec<u8>)>,
    pub cancelled: Vec<CallHandle>,
    pub next_handle: CallHandle,
    pub node_id: u8,
    /// Frames of room in the queue; `None`: plenty.
    pub queue_free: Option<usize>,
    pub pins: Vec<u8>,
    /// How many pins it holds.
    pub max_pins: usize,
    pub nodes: Vec<NodeInfo>,
}

impl FakeTransport {
    /// Node 61, room for 4 pins.
    pub fn new() -> Self {
        Self {
            node_id: 61,
            max_pins: 4,
            ..Default::default()
        }
    }
}

impl Transport for FakeTransport {
    fn now_ms(&self) -> u32 {
        self.now_ms
    }

    fn broadcast(
        &mut self,
        data_type_id: u16,
        signature: u64,
        transfer_id: &mut TransferId,
        prio: u8,
        payload: &[u8],
    ) -> bool {
        if self.refuse {
            return false;
        }
        self.broadcasts.push(Broadcast {
            data_type_id,
            signature,
            transfer_id: transfer_id.take_next(),
            prio,
            payload: payload.to_vec(),
        });
        true
    }

    fn respond(
        &mut self,
        request: &Header,
        transfer_id: u8,
        signature: u64,
        payload: &[u8],
    ) -> bool {
        if self.refuse {
            return false;
        }
        self.responses.push(Response {
            request: *request,
            transfer_id,
            signature,
            payload: payload.to_vec(),
        });
        true
    }

    fn call(&mut self, spec: &CallSpec, payload: &[u8]) -> Option<CallHandle> {
        if self.refuse {
            return None;
        }
        self.calls.push((*spec, payload.to_vec()));
        self.next_handle += 1;
        Some(self.next_handle)
    }

    fn cancel(&mut self, handle: CallHandle) {
        self.cancelled.push(handle);
    }

    fn node_id(&self) -> u8 {
        self.node_id
    }

    fn queue_free(&self) -> usize {
        self.queue_free.unwrap_or(1000)
    }

    fn pin(&mut self, id: u8) -> bool {
        if self.pins.contains(&id) {
            return true;
        }
        if self.pins.len() >= self.max_pins {
            return false;
        }
        self.pins.push(id);
        true
    }

    fn unpin(&mut self, id: u8) {
        self.pins.retain(|p| *p != id);
    }

    fn node_info(&self, id: u8) -> Option<NodeInfo> {
        self.nodes.iter().find(|n| n.id == id).copied()
    }
}
