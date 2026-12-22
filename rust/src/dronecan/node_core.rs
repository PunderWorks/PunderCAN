//! A DroneCAN node: NodeStatus, the GetNodeInfo server, a table of the other nodes on the bus
//! with discovery and pins, request calls with retries and timeouts, and subscriptions. The Rust
//! side of C++ `Node` (docs/design.md, "Node core"), with the same behaviour and constants.
//!
//! No heap and no I/O of its own: the firmware hands every received frame to
//! [`Node::on_frame`], calls [`Node::tick`] every loop, and passes the [`CanBus`] to each call
//! that may send. Where the C++ node runs callbacks, this one returns what happened:
//!
//! - [`Node::on_frame`] returns a transfer for the application ([`Received`]): a message or
//!   request it subscribed to, or the response to one of its calls. Decode it before the next
//!   frame; it borrows the node's receive buffer.
//! - Node-table events and calls that ended without a response queue up as [`Event`]s, read
//!   with [`Node::next_event`].

use super::client::{CallHandle, CallSpec, CallStatus, Client, Done, Owner, Sender};
use super::frame::{Frame, Header, TailByte, TransferKind, priority};
use super::rx::{Reassembler, RxError, Transfer};
use super::tx::TransferId;
use super::tx_queue::{QueueStats, TxQueue};
use super::types::protocol::{
    GetNodeInfo, GetNodeInfoResponse, HardwareVersion, Health, NodeStatus, SoftwareVersion,
};
use super::types::{Bytes, Message, Payload, Service};
use crate::update::descriptor::AppDescriptor;

/// Anything that can put a frame on the bus: a TWAI driver, a simulated bus in tests.
pub trait CanBus {
    /// Non-blocking. False when it can't take the frame now; the node offers it again on its
    /// next flush.
    fn send(&mut self, frame: &Frame) -> bool;
}

/// A node together with the bus it sends on: what the service helpers (`safety`,
/// `text_command`, `capi_exchange`) send through. [`Node::on_bus`] gives one; tests can fake it.
pub trait Transport {
    fn now_ms(&self) -> u32;
    /// As [`Node::broadcast`].
    fn broadcast(
        &mut self,
        data_type_id: u16,
        signature: u64,
        transfer_id: &mut TransferId,
        prio: u8,
        payload: &[u8],
    ) -> bool;
    /// As [`Node::respond`].
    fn respond(
        &mut self,
        request: &Header,
        transfer_id: u8,
        signature: u64,
        payload: &[u8],
    ) -> bool;
    /// As [`Node::call`].
    fn call(&mut self, spec: &CallSpec, payload: &[u8]) -> Option<CallHandle>;
    /// As [`Node::cancel`].
    fn cancel(&mut self, handle: CallHandle);
    /// As [`Node::node_id`].
    fn node_id(&self) -> u8;
    /// As [`Node::queue_free`]: frames the transmit queue has room for.
    fn queue_free(&self) -> usize;
    /// As [`Node::pin`].
    fn pin(&mut self, id: u8) -> bool;
    /// As [`Node::unpin`].
    fn unpin(&mut self, id: u8);
    /// A copy of node `id`'s row in the table ([`Node::find`]).
    fn node_info(&self, id: u8) -> Option<NodeInfo>;
}

/// A node and its bus, borrowed together ([`Node::on_bus`]).
pub struct OnBus<'a, N, B> {
    pub node: &'a mut N,
    pub bus: &'a mut B,
}

/// What this node reports when asked (GetNodeInfo).
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Identity {
    /// e.g. `com.punderworks.amidala`.
    pub name: Bytes<80>,
    pub sw_major: u8,
    pub sw_minor: u8,
    /// 0: unknown, and left out of GetNodeInfo.
    pub vcs_commit: u32,
    pub hw_major: u8,
    pub hw_minor: u8,
    /// eFuse MAC, STM32 UID, ... zero-padded.
    pub unique_id: [u8; 16],
}

/// This image's identity from its app descriptor, so GetNodeInfo and the image can't disagree
/// (C++ `identityFrom`). The hardware minor is the board's own; set `unique_id` separately.
pub fn identity_from(d: &AppDescriptor, hw_minor: u8) -> Identity {
    Identity {
        name: Bytes::from_slice(d.board_name()),
        sw_major: d.sw_major,
        sw_minor: d.sw_minor,
        vcs_commit: d.vcs_commit,
        hw_major: d.hw_major,
        hw_minor,
        unique_id: [0; 16],
    }
}

/// A message or request type the application handles. Responses never need one: they go to the
/// call that asked.
#[derive(Clone, Copy, Debug)]
pub struct Subscription {
    /// [`TransferKind::Message`] or [`TransferKind::Request`].
    pub kind: TransferKind,
    pub data_type_id: u16,
    pub signature: u64,
    /// Optional, checked on a transfer's first frame: false drops it. Gets the sender's row in
    /// the node table (if it has one) and its ID.
    pub accept_from: Option<fn(Option<&NodeInfo>, u8) -> bool>,
}

impl Subscription {
    pub fn message<M: Message>() -> Self {
        Self {
            kind: TransferKind::Message,
            data_type_id: M::ID,
            signature: M::SIGNATURE,
            accept_from: None,
        }
    }

    /// Requests to this node for service `S`.
    pub fn request<S: Service>() -> Self {
        Self {
            kind: TransferKind::Request,
            data_type_id: S::ID as u16,
            signature: S::SIGNATURE,
            accept_from: None,
        }
    }

    pub fn accept_from(self, filter: fn(Option<&NodeInfo>, u8) -> bool) -> Self {
        Self {
            accept_from: Some(filter),
            ..self
        }
    }
}

/// How much of a node's identity is known.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub enum Info {
    /// Not asked yet.
    #[default]
    Unknown,
    /// GetNodeInfo in progress, never answered.
    Asking,
    /// Answered: the name and identity are valid.
    Known,
    /// Didn't answer [`INFO_TRIES`] requests (C++ `kNone`).
    NoAnswer,
}

/// A row of the node table.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct NodeInfo {
    /// 0: free row.
    pub id: u8,
    pub health: Health,
    pub mode: u8,
    /// NodeStatus `vendor_specific_status_code`.
    pub vendor_status: u16,
    pub uptime_s: u32,
    /// Any transfer from it that this node accepted.
    pub last_seen_ms: u32,
    /// Heard within [`OFFLINE_MS`].
    pub online: bool,
    pub info: Info,
    /// [`Info::Known`], but asking again after a restart or a return. The name and identity are
    /// kept until the answer replaces them, so a filter on the name still passes the node's first
    /// messages after it reboots.
    pub refreshing: bool,
    pub name: Bytes<80>,
    pub unique_id: [u8; 16],
    pub sw_major: u8,
    pub sw_minor: u8,
    pub hw_major: u8,
    pub hw_minor: u8,
    pub vcs_commit: u32,
}

impl NodeInfo {
    const EMPTY: Self = Self {
        id: 0,
        health: Health::Ok,
        mode: 0,
        vendor_status: 0,
        uptime_s: 0,
        last_seen_ms: 0,
        online: false,
        info: Info::Unknown,
        refreshing: false,
        name: Bytes::new(),
        unique_id: [0; 16],
        sw_major: 0,
        sw_minor: 0,
        hw_major: 0,
        hw_minor: 0,
        vcs_commit: 0,
    };
}

impl Default for NodeInfo {
    fn default() -> Self {
        Self::EMPTY
    }
}

/// What happened to a node in the table.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum NodeEvent {
    /// First NodeStatus from this ID (or since its row was reused).
    Appeared,
    /// Every NodeStatus: health, mode, vendor status and uptime updated.
    Status,
    /// GetNodeInfo answered (again after every restart or return).
    Identified,
    /// GetNodeInfo unanswered [`INFO_TRIES`] times: name and identity cleared.
    NoInfo,
    /// Its uptime went backwards.
    Restarted,
    /// Heard again after [`OFFLINE_MS`] of silence.
    BackOnline,
    /// Nothing from it for [`OFFLINE_MS`], or its row was taken by a pinned node.
    Offline,
}

/// Read with [`Node::next_event`].
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Event {
    /// Look the node up with [`Node::find`]. A node dropped from a full table for a pinned one
    /// gets `Offline` after its row was reused, so `find` no longer has it.
    Node { id: u8, event: NodeEvent },
    /// One of the application's calls ended without a response.
    CallEnded {
        handle: CallHandle,
        status: CallStatus,
    },
}

/// A transfer for the application, from [`Node::on_frame`].
#[derive(Debug, PartialEq, Eq)]
pub enum Received<'a> {
    /// A message or request it subscribed to. Answer a request with [`Node::respond`].
    Transfer(Transfer<'a>),
    /// The response to the call `handle`.
    Response {
        handle: CallHandle,
        transfer: Transfer<'a>,
    },
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum State {
    Off,
    Listening,
    Online,
    IdConflict,
}

pub const STATUS_PERIOD_MS: u32 = 1000;
pub const LISTEN_MS: u32 = 1500;
pub const OFFLINE_MS: u32 = 3000;
pub const INFO_TRIES: u8 = 3;
pub const INFO_TIMEOUT_MS: u32 = 1000;
/// A node waits [`Node::ask_delay_ms`] before asking GetNodeInfo of a node that appeared,
/// restarted or came back: (own ID % `ASK_STEPS`) * `ASK_STEP_MS`.
pub const ASK_STEP_MS: u32 = 25;
pub const ASK_STEPS: u8 = 64;

#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Stats {
    /// Transfers the transmit queue had no room for.
    pub tx_queue_full: u32,
    /// Times [`CanBus::send`] refused a frame (offered again later).
    pub bus_refused: u32,
    pub rx_transfers: u32,
    /// Frames dropped because no receive slot or buffer had room (their transfer is lost).
    pub rx_out_of_memory: u32,
    /// A new node found no free or offline row.
    pub table_full: u32,
    /// Nodes dropped from a full table to make room for a pinned one.
    pub evicted: u32,
    pub id_conflicts: u32,
    /// Frames with our source ID that weren't a conflict.
    pub own_id_echoes: u32,
    /// Events dropped because the event queue was full. Read events every loop.
    pub events_lost: u32,
}

#[derive(Clone, Copy)]
struct NodeSlot {
    info: NodeInfo,
    /// Unanswered GetNodeInfo requests so far.
    info_tries: u8,
    /// The GetNodeInfo in flight.
    info_call: Option<CallHandle>,
    /// GetNodeInfo wanted.
    ask: bool,
    /// Not before this time.
    ask_at_ms: u32,
}

impl NodeSlot {
    const EMPTY: Self = Self {
        info: NodeInfo::EMPTY,
        info_tries: 0,
        info_call: None,
        ask: false,
        ask_at_ms: 0,
    };
}

struct EventQueue<const N: usize> {
    buf: [Option<Event>; N],
    head: usize,
    len: usize,
}

impl<const N: usize> EventQueue<N> {
    fn new() -> Self {
        Self {
            buf: [None; N],
            head: 0,
            len: 0,
        }
    }

    fn push(&mut self, e: Event) -> bool {
        if self.len == N {
            return false;
        }
        self.buf[(self.head + self.len) % N] = Some(e);
        self.len += 1;
        true
    }

    fn pop(&mut self) -> Option<Event> {
        if self.len == 0 {
            return None;
        }
        let e = self.buf[self.head].take();
        self.head = (self.head + 1) % N;
        self.len -= 1;
        e
    }
}

// The raw identifier fields, as C++ reads them: a message's type ID unmasked even when anonymous.
fn frame_is_service(id: u32) -> bool {
    id & 0x80 != 0
}

fn is_node_status(id: u32) -> bool {
    !frame_is_service(id) && (id >> 8) & 0xFFFF == NodeStatus::ID as u32
}

fn is_node_info_request(id: u32) -> bool {
    frame_is_service(id) && id & 0x8000 != 0 && (id >> 16) & 0xFF == GetNodeInfo::ID as u32
}

fn is_single_frame(frame: &Frame) -> bool {
    frame.tail().is_some_and(|t| t.start && t.end)
}

/// A NodeStatus is always one frame: 7 bytes and a tail byte that starts and ends the transfer.
fn is_whole_node_status(frame: &Frame) -> bool {
    frame.len as usize == NodeStatus::MAX_SIZE + 1 && is_single_frame(frame)
}

/// Everything but the receive buffers, so a received transfer can borrow those while the rest
/// changes.
struct Core<
    const NODES: usize,
    const SUBS: usize,
    const PINS: usize,
    const PENDING: usize,
    const RETRY: usize,
    const TIDS: usize,
    const TX: usize,
    const EVENTS: usize,
> {
    identity: Identity,
    state: State,
    node_id: u8,
    health: Health,
    mode: u8,
    vendor_status: u16,
    status_tid: TransferId,
    start_ms: u32,
    now_ms: u32,
    last_status_ms: u32,
    /// Since going online.
    status_sent: bool,
    /// Since start, for the uptime; doesn't wrap with the millisecond counter.
    elapsed_ms: u64,
    slots: [NodeSlot; NODES],
    subs: [Option<Subscription>; SUBS],
    pins: [u8; PINS],
    client: Client<PENDING, RETRY, TIDS>,
    tx: TxQueue<TX>,
    events: EventQueue<EVENTS>,
    stats: Stats,
}

/// What became of a received transfer.
enum Delivery {
    Consumed,
    App,
    Response(CallHandle),
}

impl<
    const NODES: usize,
    const SUBS: usize,
    const PINS: usize,
    const PENDING: usize,
    const RETRY: usize,
    const TIDS: usize,
    const TX: usize,
    const EVENTS: usize,
> Core<NODES, SUBS, PINS, PENDING, RETRY, TIDS, TX, EVENTS>
{
    fn new() -> Self {
        Self {
            identity: Identity::default(),
            state: State::Off,
            node_id: 0,
            health: Health::Ok,
            mode: 0,
            vendor_status: 0,
            status_tid: TransferId::default(),
            start_ms: 0,
            now_ms: 0,
            last_status_ms: 0,
            status_sent: false,
            elapsed_ms: 0,
            slots: [NodeSlot::EMPTY; NODES],
            subs: [None; SUBS],
            pins: [0; PINS],
            client: Client::new(),
            tx: TxQueue::new(),
            events: EventQueue::new(),
            stats: Stats::default(),
        }
    }

    fn can_send(&self) -> bool {
        self.state == State::Online
    }

    fn advance(&mut self, now_ms: u32) {
        self.elapsed_ms += now_ms.wrapping_sub(self.now_ms) as u64;
        self.now_ms = now_ms;
    }

    fn uptime_s(&self) -> u32 {
        if self.state == State::Off {
            0
        } else {
            (self.elapsed_ms / 1000) as u32
        }
    }

    fn ask_delay_ms(&self) -> u32 {
        (self.node_id % ASK_STEPS) as u32 * ASK_STEP_MS
    }

    fn sender(&mut self) -> (&mut Client<PENDING, RETRY, TIDS>, Sender<'_, TX>) {
        (
            &mut self.client,
            Sender {
                tx: &mut self.tx,
                source: self.node_id,
                now_ms: self.now_ms,
                queue_full: &mut self.stats.tx_queue_full,
            },
        )
    }

    fn emit(&mut self, id: u8, event: NodeEvent) {
        if !self.events.push(Event::Node { id, event }) {
            self.stats.events_lost += 1;
        }
    }

    /// A call that ended: the application's become events, the node's own update its table.
    fn dispatch(&mut self, done: Done, response: Option<&[u8]>) {
        match done.owner {
            Owner::App => {
                if let Some(status) = done.status
                    && !self.events.push(Event::CallEnded {
                        handle: done.handle,
                        status,
                    })
                {
                    self.stats.events_lost += 1;
                }
            }
            Owner::NodeInfo => self.info_call_ended(done, response),
        }
    }

    fn stop(&mut self) {
        // Off first, so nothing the cancels below lead to can send.
        self.state = State::Off;
        let ended = self.client.reset();
        for d in ended.iter() {
            self.dispatch(d, None);
        }
        self.slots = [NodeSlot::EMPTY; NODES];
    }

    // ---- Sending ----------------------------------------------------------------------------

    fn flush<B: CanBus>(&mut self, bus: &mut B) {
        if !self.can_send() {
            return;
        }
        while let Some(f) = self.tx.peek() {
            if !bus.send(f) {
                self.stats.bus_refused += 1;
                return;
            }
            self.tx.pop();
        }
    }

    fn broadcast(
        &mut self,
        data_type_id: u16,
        signature: u64,
        transfer_id: &mut TransferId,
        prio: u8,
        payload: &[u8],
    ) -> bool {
        if !self.can_send() {
            return false;
        }
        let header = Header::message(prio, data_type_id, self.node_id);
        if !self
            .tx
            .push_transfer(&header, transfer_id.value(), signature, payload)
        {
            self.stats.tx_queue_full += 1;
            return false;
        }
        transfer_id.take_next();
        true
    }

    fn respond(
        &mut self,
        request: &Header,
        transfer_id: u8,
        signature: u64,
        payload: &[u8],
    ) -> bool {
        if !self.can_send() {
            return false;
        }
        let header = Header {
            source: self.node_id,
            ..Header::response_to(request)
        };
        if !self
            .tx
            .push_transfer(&header, transfer_id, signature, payload)
        {
            self.stats.tx_queue_full += 1;
            return false;
        }
        true
    }

    fn own_status(&self) -> NodeStatus {
        NodeStatus {
            uptime_sec: self.uptime_s(),
            health: self.health,
            mode: self.mode,
            sub_mode: 0,
            vendor_specific_status_code: self.vendor_status,
        }
    }

    fn publish_status(&mut self) {
        let mut buf = [0u8; NodeStatus::MAX_SIZE];
        let len = self.own_status().encode(&mut buf).unwrap_or(0);
        let mut tid = self.status_tid;
        self.broadcast(
            NodeStatus::ID,
            NodeStatus::SIGNATURE,
            &mut tid,
            priority::LOW,
            &buf[..len],
        );
        self.status_tid = tid;
    }

    fn answer_node_info(&mut self, request: &Header, transfer_id: u8) {
        if !self.can_send() {
            return;
        }
        let id = &self.identity;
        let res = GetNodeInfoResponse {
            status: self.own_status(),
            software_version: SoftwareVersion {
                major: id.sw_major,
                minor: id.sw_minor,
                optional_field_flags: if id.vcs_commit != 0 {
                    SoftwareVersion::FLAG_VCS_COMMIT
                } else {
                    0
                },
                vcs_commit: id.vcs_commit,
                ..Default::default()
            },
            hardware_version: HardwareVersion {
                major: id.hw_major,
                minor: id.hw_minor,
                unique_id: id.unique_id,
                ..Default::default()
            },
            name: id.name,
        };
        let mut buf = [0u8; GetNodeInfoResponse::MAX_SIZE];
        let len = res.encode(&mut buf).unwrap_or(0);
        self.respond(request, transfer_id, GetNodeInfo::SIGNATURE, &buf[..len]);
    }

    // ---- Receiving --------------------------------------------------------------------------

    fn subscription(&self, kind: TransferKind, data_type_id: u16) -> Option<&Subscription> {
        self.subs
            .iter()
            .flatten()
            .find(|s| s.kind == kind && s.data_type_id == data_type_id)
    }

    /// The signature of a transfer this node takes, from its first frame's header.
    fn accept(&self, h: &Header) -> Option<u64> {
        if h.kind == TransferKind::Response {
            return self.client.expects(h.source, h.data_type_id);
        }
        let s = self.subscription(h.kind, h.data_type_id)?;
        if let Some(filter) = s.accept_from
            && !filter(self.find(h.source), h.source)
        {
            return None;
        }
        Some(s.signature)
    }

    fn handle(&mut self, header: &Header, transfer_id: u8, payload: &[u8]) -> Delivery {
        self.stats.rx_transfers += 1;
        if let Some(i) = self.slot(header.source) {
            self.seen(i);
        }
        if header.kind == TransferKind::Response {
            return match self.client.on_response(header, transfer_id) {
                Some(done) if done.owner == Owner::App => Delivery::Response(done.handle),
                Some(done) => {
                    self.dispatch(done, Some(payload));
                    Delivery::Consumed
                }
                None => Delivery::Consumed,
            };
        }
        if self
            .subscription(header.kind, header.data_type_id)
            .is_some()
        {
            Delivery::App
        } else {
            Delivery::Consumed
        }
    }

    /// A frame carrying our own source ID: either another node with our ID, or one of ours
    /// handed back by a bridge. Only a NodeStatus with a different uptime proves a conflict (an
    /// echo carries ours); before we have sent anything, any NodeStatus does. Never passed on.
    fn own_frame(&mut self, frame: &Frame) -> bool {
        if (frame.id & 0x7F) as u8 != self.node_id {
            return false;
        }
        if is_node_status(frame.id)
            && is_whole_node_status(frame)
            && self.state != State::IdConflict
        {
            let d = &frame.data;
            let uptime = u32::from_le_bytes([d[0], d[1], d[2], d[3]]);
            if self.state == State::Listening || uptime.abs_diff(self.uptime_s()) > 1 {
                self.conflict();
                return true;
            }
        }
        self.stats.own_id_echoes += 1;
        true
    }

    fn conflict(&mut self) {
        self.state = State::IdConflict;
        self.stats.id_conflicts += 1;
        let ended = self.client.cancel_all();
        for d in ended.iter() {
            self.dispatch(d, None);
        }
    }

    /// NodeStatus never goes through the reassembler, as in C++ (which keeps it out of
    /// libcanard's pool): it is one frame, and a repeat only refreshes the same row. A frame that
    /// isn't a whole NodeStatus, or comes from an anonymous node, is dropped.
    fn on_node_status_frame(&mut self, frame: &Frame) {
        let source = (frame.id & 0x7F) as u8;
        if source == 0 || !is_whole_node_status(frame) {
            return;
        }
        let Ok(msg) = NodeStatus::decode(&frame.data[..NodeStatus::MAX_SIZE]) else {
            return;
        };
        self.stats.rx_transfers += 1;
        self.on_node_status(source, &msg);
    }

    /// GetNodeInfo requests to us skip the reassembler too: the request is empty, so always one
    /// frame, and answering a repeat twice does no harm. Anything else is dropped.
    fn on_node_info_request_frame(&mut self, frame: &Frame) {
        if frame.len != 1 || !is_single_frame(frame) {
            return;
        }
        let header = frame.header();
        let tid = TailByte::from_byte(frame.data[0]).transfer_id;
        self.stats.rx_transfers += 1;
        if let Some(i) = self.slot(header.source) {
            self.seen(i);
        }
        self.answer_node_info(&header, tid);
    }

    // ---- Node table -------------------------------------------------------------------------

    fn slot(&self, id: u8) -> Option<usize> {
        if id == 0 {
            return None;
        }
        self.slots.iter().position(|s| s.info.id == id)
    }

    fn find(&self, id: u8) -> Option<&NodeInfo> {
        self.slot(id).map(|i| &self.slots[i].info)
    }

    fn pinned(&self, id: u8) -> bool {
        id != 0 && self.pins.contains(&id)
    }

    /// Row `a` was heard from less recently than row `b` (or there is no `b`).
    fn older(&self, a: usize, b: Option<usize>) -> bool {
        let age = |i: usize| self.now_ms.wrapping_sub(self.slots[i].info.last_seen_ms);
        b.is_none_or(|b| age(a) > age(b))
    }

    /// A free row, or the one whose node has been offline longest. An online node is never
    /// evicted, except by a pinned one when the table is full of online nodes.
    fn add_slot(&mut self, id: u8) -> Option<usize> {
        let mut pick = None;
        for i in 0..NODES {
            let s = &self.slots[i].info;
            if s.id == 0 {
                pick = Some(i);
                break;
            }
            if s.online || self.pinned(s.id) {
                continue;
            }
            if self.older(i, pick) {
                pick = Some(i);
            }
        }
        if pick.is_none() && self.pinned(id) {
            // Full of online nodes: a pinned one takes the quietest unpinned row.
            for i in 0..NODES {
                if !self.pinned(self.slots[i].info.id) && self.older(i, pick) {
                    pick = Some(i);
                }
            }
            if let Some(p) = pick {
                self.stats.evicted += 1;
                if self.slots[p].info.online {
                    self.slots[p].info.online = false;
                    self.emit(self.slots[p].info.id, NodeEvent::Offline);
                }
            }
        }
        let p = pick?;
        if let Some(h) = self.slots[p].info_call.take() {
            self.client.cancel(h);
        }
        self.slots[p] = NodeSlot::EMPTY;
        self.slots[p].info.id = id;
        Some(p)
    }

    fn on_node_status(&mut self, source: u8, msg: &NodeStatus) {
        let (i, appeared, restarted, back) = match self.slot(source) {
            Some(i) => {
                let n = &self.slots[i].info;
                (i, false, msg.uptime_sec < n.uptime_s, !n.online)
            }
            None => {
                let Some(i) = self.add_slot(source) else {
                    self.stats.table_full += 1;
                    return;
                };
                self.want_info(i);
                (i, true, false, false)
            }
        };
        let now = self.now_ms;
        let n = &mut self.slots[i].info;
        n.health = msg.health;
        n.mode = msg.mode;
        n.vendor_status = msg.vendor_specific_status_code;
        n.uptime_s = msg.uptime_sec;
        n.last_seen_ms = now;
        n.online = true;
        if appeared {
            self.emit(source, NodeEvent::Appeared);
        } else if restarted {
            self.ask_again(i);
            self.emit(source, NodeEvent::Restarted);
        } else if back {
            self.ask_again(i);
            self.emit(source, NodeEvent::BackOnline);
        }
        self.emit(source, NodeEvent::Status);
    }

    /// Any other transfer from a node in the table.
    fn seen(&mut self, i: usize) {
        let s = &mut self.slots[i].info;
        s.last_seen_ms = self.now_ms;
        if s.online {
            return;
        }
        s.online = true;
        let id = s.id;
        self.ask_again(i);
        self.emit(id, NodeEvent::BackOnline);
    }

    /// After a restart or a return: ask GetNodeInfo again, keeping a known identity until the
    /// answer. A node that never answered may have been reflashed.
    fn ask_again(&mut self, i: usize) {
        if let Some(h) = self.slots[i].info_call.take() {
            self.client.cancel(h);
        }
        let s = &mut self.slots[i];
        if s.info.info == Info::Known {
            s.info.refreshing = true;
        } else {
            s.info.info = Info::Unknown;
        }
        s.info_tries = 0;
        self.want_info(i);
    }

    fn want_info(&mut self, i: usize) {
        let at = self.now_ms.wrapping_add(self.ask_delay_ms());
        let s = &mut self.slots[i];
        s.ask = true;
        s.ask_at_ms = at;
    }

    fn tick_nodes(&mut self) {
        let now = self.now_ms;
        for i in 0..NODES {
            let s = &mut self.slots[i];
            if s.info.id == 0 {
                continue;
            }
            if s.info.online && now.wrapping_sub(s.info.last_seen_ms) >= OFFLINE_MS {
                s.info.online = false;
                let id = s.info.id;
                self.emit(id, NodeEvent::Offline);
            }
            let s = &self.slots[i];
            if s.ask
                && s.info_call.is_none()
                && s.info.online
                && self.can_send()
                && now.wrapping_sub(s.ask_at_ms) as i32 >= 0
            {
                self.ask(i);
            }
        }
    }

    /// One GetNodeInfo try. One that can't be queued isn't counted: tick_nodes tries again.
    fn ask(&mut self, i: usize) {
        let spec = CallSpec {
            timeout_ms: INFO_TIMEOUT_MS,
            ..CallSpec::to::<GetNodeInfo>(self.slots[i].info.id)
        };
        let (client, mut s) = self.sender();
        let Some(h) = client.call(&spec, &[], Owner::NodeInfo, &mut s) else {
            return;
        };
        let s = &mut self.slots[i];
        s.info_call = Some(h);
        if s.info.info == Info::Unknown {
            s.info.info = Info::Asking;
        }
    }

    fn info_call_ended(&mut self, done: Done, response: Option<&[u8]>) {
        let Some(i) = self
            .slots
            .iter()
            .position(|s| s.info.id == done.dest && s.info_call == Some(done.handle))
        else {
            return;
        };
        let s = &mut self.slots[i];
        s.info_call = None;
        if done.status == Some(CallStatus::Cancelled) {
            return;
        }
        // An answer that doesn't decode counts as no answer.
        if let Some(res) = response.and_then(|p| GetNodeInfoResponse::decode(p).ok()) {
            let n = &mut s.info;
            n.name = res.name;
            n.unique_id = res.hardware_version.unique_id;
            n.sw_major = res.software_version.major;
            n.sw_minor = res.software_version.minor;
            n.vcs_commit = if res.software_version.optional_field_flags
                & SoftwareVersion::FLAG_VCS_COMMIT
                != 0
            {
                res.software_version.vcs_commit
            } else {
                0
            };
            n.hw_major = res.hardware_version.major;
            n.hw_minor = res.hardware_version.minor;
            n.info = Info::Known;
            n.refreshing = false;
            s.ask = false;
            s.info_tries = 0;
            let id = n.id;
            self.emit(id, NodeEvent::Identified);
            return;
        }
        s.info_tries += 1;
        if s.info_tries < INFO_TRIES {
            return; // tick_nodes asks again
        }
        let old = s.info;
        s.info = NodeInfo {
            id: old.id,
            online: old.online,
            last_seen_ms: old.last_seen_ms,
            health: old.health,
            mode: old.mode,
            vendor_status: old.vendor_status,
            uptime_s: old.uptime_s,
            info: Info::NoAnswer,
            ..NodeInfo::EMPTY
        };
        s.ask = false;
        s.info_tries = 0;
        self.emit(old.id, NodeEvent::NoInfo);
    }
}

/// A node with room for `NODES` table rows, `SUBS` subscriptions, `PINS` pins, `PENDING` calls
/// (each keeping up to `RETRY` payload bytes for retries) with transfer IDs for `TIDS`
/// (destination, service) pairs, `TX` queued frames, `RX_SLOTS` multi-frame transfers of up to
/// `RX_CAP` bytes being received, and `EVENTS` unread events.
pub struct Node<
    const NODES: usize = 16,
    const SUBS: usize = 8,
    const PINS: usize = 4,
    const PENDING: usize = 8,
    const RETRY: usize = 64,
    const TIDS: usize = 16,
    const TX: usize = 64,
    const RX_SLOTS: usize = 4,
    const RX_CAP: usize = 512,
    const EVENTS: usize = 32,
> {
    rx: Reassembler<RX_SLOTS, RX_CAP>,
    core: Core<NODES, SUBS, PINS, PENDING, RETRY, TIDS, TX, EVENTS>,
}

impl<
    const NODES: usize,
    const SUBS: usize,
    const PINS: usize,
    const PENDING: usize,
    const RETRY: usize,
    const TIDS: usize,
    const TX: usize,
    const RX_SLOTS: usize,
    const RX_CAP: usize,
    const EVENTS: usize,
> Default for Node<NODES, SUBS, PINS, PENDING, RETRY, TIDS, TX, RX_SLOTS, RX_CAP, EVENTS>
{
    fn default() -> Self {
        Self::new()
    }
}

impl<
    const NODES: usize,
    const SUBS: usize,
    const PINS: usize,
    const PENDING: usize,
    const RETRY: usize,
    const TIDS: usize,
    const TX: usize,
    const RX_SLOTS: usize,
    const RX_CAP: usize,
    const EVENTS: usize,
> Node<NODES, SUBS, PINS, PENDING, RETRY, TIDS, TX, RX_SLOTS, RX_CAP, EVENTS>
{
    pub fn new() -> Self {
        Self {
            rx: Reassembler::new(0),
            core: Core::new(),
        }
    }

    pub fn set_identity(&mut self, id: Identity) {
        self.core.identity = id;
    }

    pub fn identity(&self) -> &Identity {
        &self.core.identity
    }

    // ---- Lifecycle --------------------------------------------------------------------------

    /// Joins the bus as `node_id` (1-125): it listens for [`LISTEN_MS`], then goes online unless
    /// another node uses the ID. Calling it again (e.g. with a new ID) stops first. False, and
    /// off, for a bad ID.
    pub fn start(&mut self, node_id: u8, now_ms: u32) -> bool {
        self.stop();
        if !(1..=125).contains(&node_id) {
            return false;
        }
        let c = &mut self.core;
        c.node_id = node_id;
        c.state = State::Listening;
        c.start_ms = now_ms;
        c.now_ms = now_ms;
        c.elapsed_ms = 0;
        c.status_tid = TransferId::default();
        c.last_status_ms = 0;
        c.status_sent = false;
        c.tx.clear();
        self.rx.reset(node_id);
        true
    }

    /// Leaves the bus. Forgets the node table, transfer IDs and pending calls (each of the
    /// application's ends with [`CallStatus::Cancelled`]); subscriptions and pins stay.
    pub fn stop(&mut self) {
        self.core.stop();
    }

    /// Hands the node a received frame. Returns the transfer it completes, if that is one for the
    /// application.
    pub fn on_frame<B: CanBus>(
        &mut self,
        frame: &Frame,
        now_ms: u32,
        bus: &mut B,
    ) -> Option<Received<'_>> {
        let c = &mut self.core;
        if c.state == State::Off {
            return None;
        }
        c.advance(now_ms);
        if c.own_frame(frame) {
            return None;
        }
        if is_node_status(frame.id) {
            c.on_node_status_frame(frame);
            c.flush(bus);
            return None;
        }
        if is_node_info_request(frame.id) && ((frame.id >> 8) & 0x7F) as u8 == c.node_id {
            c.on_node_info_request_frame(frame);
            c.flush(bus);
            return None;
        }
        let core = &self.core;
        let result = self.rx.accept(frame, now_ms, |h| core.accept(h));
        let c = &mut self.core;
        let out = match result {
            Ok(Some(t)) => match c.handle(&t.header, t.transfer_id, t.payload) {
                Delivery::Consumed => None,
                Delivery::App => Some(Received::Transfer(t)),
                Delivery::Response(handle) => Some(Received::Response {
                    handle,
                    transfer: t,
                }),
            },
            Err(RxError::NoSlot | RxError::TooLong) => {
                c.stats.rx_out_of_memory += 1;
                None
            }
            _ => None,
        };
        c.flush(bus);
        out
    }

    /// Call every loop: goes online after listening, sends NodeStatus, times out calls, keeps
    /// the node table, and moves queued frames to the bus.
    pub fn tick<B: CanBus>(&mut self, now_ms: u32, bus: &mut B) {
        let c = &mut self.core;
        if c.state == State::Off {
            return;
        }
        c.advance(now_ms);
        if c.state == State::Listening && now_ms.wrapping_sub(c.start_ms) >= LISTEN_MS {
            c.state = State::Online;
        }
        if c.state == State::Online
            && (!c.status_sent || now_ms.wrapping_sub(c.last_status_ms) >= STATUS_PERIOD_MS)
        {
            c.status_sent = true;
            c.last_status_ms = now_ms;
            c.publish_status();
        }
        let (client, mut s) = c.sender();
        let ended = client.tick(&mut s);
        for d in ended.iter() {
            c.dispatch(d, None);
        }
        c.tick_nodes();
        c.flush(bus);
    }

    /// The next node-table event or ended call, oldest first.
    pub fn next_event(&mut self) -> Option<Event> {
        self.core.events.pop()
    }

    // ---- Registration -----------------------------------------------------------------------

    /// Normally once at boot. False when the table is full, or for a response type (responses go
    /// to the call that asked).
    pub fn subscribe(&mut self, s: Subscription) -> bool {
        if s.kind == TransferKind::Response {
            return false;
        }
        match self.core.subs.iter_mut().find(|e| e.is_none()) {
            Some(e) => {
                *e = Some(s);
                true
            }
            None => false,
        }
    }

    // ---- Sending ----------------------------------------------------------------------------

    /// False unless online, or when the transmit queue is full.
    pub fn broadcast<B: CanBus>(
        &mut self,
        data_type_id: u16,
        signature: u64,
        transfer_id: &mut TransferId,
        prio: u8,
        payload: &[u8],
        bus: &mut B,
    ) -> bool {
        let ok = self
            .core
            .broadcast(data_type_id, signature, transfer_id, prio, payload);
        self.core.flush(bus);
        ok
    }

    /// Answers a request this node received (its header and transfer ID). False unless online,
    /// or when the transmit queue is full.
    pub fn respond<B: CanBus>(
        &mut self,
        request: &Header,
        transfer_id: u8,
        signature: u64,
        payload: &[u8],
        bus: &mut B,
    ) -> bool {
        let ok = self.core.respond(request, transfer_id, signature, payload);
        self.core.flush(bus);
        ok
    }

    /// Sends a request now. It ends exactly once: with its response from [`Node::on_frame`],
    /// or with an [`Event::CallEnded`] after the last try times out or when cancelled. A call
    /// with tries > 1 keeps a copy of the payload to resend, which must fit `RETRY`. `None`, and
    /// no event, if it isn't sent: not online, every slot busy, the payload too big to keep, or
    /// the transmit queue full.
    pub fn call<B: CanBus>(
        &mut self,
        spec: &CallSpec,
        payload: &[u8],
        bus: &mut B,
    ) -> Option<CallHandle> {
        if !self.core.can_send() {
            return None;
        }
        let (client, mut s) = self.core.sender();
        let h = client.call(spec, payload, Owner::App, &mut s);
        self.core.flush(bus);
        h
    }

    pub fn pending(&self, handle: CallHandle) -> bool {
        self.core.client.pending(handle)
    }

    /// Ends the call with [`CallStatus::Cancelled`].
    pub fn cancel(&mut self, handle: CallHandle) {
        if let Some(d) = self.core.client.cancel(handle) {
            self.core.dispatch(d, None);
        }
    }

    // ---- Own status -------------------------------------------------------------------------

    pub fn set_health(&mut self, h: Health) {
        self.core.health = h;
    }

    pub fn set_mode(&mut self, m: u8) {
        self.core.mode = m;
    }

    pub fn set_vendor_status(&mut self, v: u16) {
        self.core.vendor_status = v;
    }

    pub fn health(&self) -> Health {
        self.core.health
    }

    pub fn mode(&self) -> u8 {
        self.core.mode
    }

    pub fn state(&self) -> State {
        self.core.state
    }

    /// 0 when off.
    pub fn node_id(&self) -> u8 {
        if self.core.state == State::Off {
            0
        } else {
            self.core.node_id
        }
    }

    pub fn now_ms(&self) -> u32 {
        self.core.now_ms
    }

    pub fn uptime_s(&self) -> u32 {
        self.core.uptime_s()
    }

    // ---- Pins -------------------------------------------------------------------------------

    /// Nodes this one must always track (its controller, a serial host): when the table is
    /// full, a pinned node takes the row of the unpinned node heard from least recently, which
    /// gets [`NodeEvent::Offline`]; and an unpinned newcomer never takes a pinned node's row.
    /// Pins outlive [`stop`](Self::stop). False for a bad ID or when `PINS` are pinned.
    pub fn pin(&mut self, id: u8) -> bool {
        if id == 0 || id > 127 {
            return false;
        }
        if self.core.pinned(id) {
            return true;
        }
        match self.core.pins.iter_mut().find(|p| **p == 0) {
            Some(p) => {
                *p = id;
                true
            }
            None => false,
        }
    }

    pub fn unpin(&mut self, id: u8) {
        for p in self.core.pins.iter_mut().filter(|p| **p == id) {
            *p = 0;
        }
    }

    pub fn pinned(&self, id: u8) -> bool {
        self.core.pinned(id)
    }

    pub fn max_pins(&self) -> usize {
        PINS
    }

    /// How long this node waits before asking GetNodeInfo of a node that appeared, restarted or
    /// came back (0 to 1575 ms), so a bus of nodes that started together don't all ask the same
    /// node at once. The same for each retry.
    pub fn ask_delay_ms(&self) -> u32 {
        self.core.ask_delay_ms()
    }

    // ---- The node table ---------------------------------------------------------------------

    pub fn find(&self, id: u8) -> Option<&NodeInfo> {
        self.core.find(id)
    }

    /// The online, identified node with this name and the lowest ID above `after`.
    pub fn find_by_name(&self, name: &[u8], after: u8) -> Option<&NodeInfo> {
        self.core
            .slots
            .iter()
            .map(|s| &s.info)
            .filter(|n| {
                n.id > after && n.online && n.info == Info::Known && n.name.as_slice() == name
            })
            .min_by_key(|n| n.id)
    }

    pub fn node_capacity(&self) -> usize {
        NODES
    }

    /// Row `i` (< [`node_capacity`](Self::node_capacity)); a row with id 0 is free.
    pub fn node_at(&self, i: usize) -> &NodeInfo {
        &self.core.slots[i].info
    }

    pub fn stats(&self) -> &Stats {
        &self.core.stats
    }

    /// The transmit queue, in frames (C++ `poolStats`, for sizing `TX`).
    pub fn queue_stats(&self) -> QueueStats {
        self.core.tx.stats()
    }

    pub fn queue_free(&self) -> usize {
        self.core.tx.free()
    }

    /// This node with the bus it sends on, for the service helpers.
    pub fn on_bus<'a, B: CanBus>(&'a mut self, bus: &'a mut B) -> OnBus<'a, Self, B> {
        OnBus { node: self, bus }
    }
}

impl<
    B: CanBus,
    const NODES: usize,
    const SUBS: usize,
    const PINS: usize,
    const PENDING: usize,
    const RETRY: usize,
    const TIDS: usize,
    const TX: usize,
    const RX_SLOTS: usize,
    const RX_CAP: usize,
    const EVENTS: usize,
> Transport
    for OnBus<'_, Node<NODES, SUBS, PINS, PENDING, RETRY, TIDS, TX, RX_SLOTS, RX_CAP, EVENTS>, B>
{
    fn now_ms(&self) -> u32 {
        self.node.now_ms()
    }

    fn broadcast(
        &mut self,
        data_type_id: u16,
        signature: u64,
        transfer_id: &mut TransferId,
        prio: u8,
        payload: &[u8],
    ) -> bool {
        self.node.broadcast(
            data_type_id,
            signature,
            transfer_id,
            prio,
            payload,
            self.bus,
        )
    }

    fn respond(
        &mut self,
        request: &Header,
        transfer_id: u8,
        signature: u64,
        payload: &[u8],
    ) -> bool {
        self.node
            .respond(request, transfer_id, signature, payload, self.bus)
    }

    fn call(&mut self, spec: &CallSpec, payload: &[u8]) -> Option<CallHandle> {
        self.node.call(spec, payload, self.bus)
    }

    fn cancel(&mut self, handle: CallHandle) {
        self.node.cancel(handle);
    }

    fn node_id(&self) -> u8 {
        self.node.node_id()
    }

    fn queue_free(&self) -> usize {
        self.node.queue_free()
    }

    fn pin(&mut self, id: u8) -> bool {
        self.node.pin(id)
    }

    fn unpin(&mut self, id: u8) {
        self.node.unpin(id);
    }

    fn node_info(&self, id: u8) -> Option<NodeInfo> {
        self.node.find(id).copied()
    }
}
